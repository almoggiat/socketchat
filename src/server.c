#include <unistd.h>
#include <sys/socket.h>
#include <pthread.h>
#include <sys/un.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <stdbool.h>
#include <errno.h>
#include <poll.h>

#define CLIENT_NUM 3
#define USERNAME_SIZE 16
#define MESSAGE_SIZE 256
#define SOCKET_PATH "/tmp/server_socket"

int socket_fd;

int client_fds[CLIENT_NUM];
pthread_t client_threads[CLIENT_NUM];
bool thread_valid[CLIENT_NUM];

char clients[CLIENT_NUM][16];
char names[CLIENT_NUM][USERNAME_SIZE];

bool isfirst[CLIENT_NUM];

pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;

volatile sig_atomic_t stopping = 0;

typedef struct
{
    int index;
    int fd;
} ClientArg;


void sig_handler(int signum)
{
    (void)signum;
    stopping = 1;
}


void client_leave(int i, int fd)
{
    pthread_mutex_lock(&clients_mutex);

    if (client_fds[i] == fd)
    {
        char outgoing[USERNAME_SIZE + 32];

        if (names[i][0] != '\0' && !stopping)
        {
            snprintf(outgoing, sizeof(outgoing),
                     "%s has disconnected\n", names[i]);

            printf("%s", outgoing);

            for (int j = 0; j < CLIENT_NUM; j++)
            {
                if (j != i && client_fds[j] != -1)
                {
                    send(client_fds[j], outgoing,
                         strlen(outgoing), MSG_NOSIGNAL);
                }
            }
        }

        close(fd);

        client_fds[i] = -1;
        names[i][0] = '\0';
        isfirst[i] = true;
    }

    pthread_mutex_unlock(&clients_mutex);
}


void *client_handler(void *arg)
{
    ClientArg *client = (ClientArg *)arg;

    int i = client->index;
    int fd = client->fd;

    free(client);

    char message[MESSAGE_SIZE];

    while (1)
    {
        ssize_t bytes = read(fd, message, sizeof(message) - 1);

        if (bytes <= 0)
            break;

        message[bytes] = '\0';

        pthread_mutex_lock(&clients_mutex);

        if (isfirst[i])
        {
            snprintf(names[i], sizeof(names[i]), "%s", message);
            isfirst[i] = false;

            printf("%s connected as %s\n", clients[i], names[i]);

            pthread_mutex_unlock(&clients_mutex);
            continue;
        }

        char outgoing[USERNAME_SIZE + MESSAGE_SIZE + 2];

        snprintf(outgoing, sizeof(outgoing), "%s: %s",
                 names[i], message);

        for (int j = 0; j < CLIENT_NUM; j++)
        {
            if (j != i && client_fds[j] != -1)
            {
                send(client_fds[j], outgoing,
                     strlen(outgoing), MSG_NOSIGNAL);
            }
        }

        pthread_mutex_unlock(&clients_mutex);
    }

    client_leave(i, fd);

    return NULL;
}


int main(void)
{
    struct sockaddr_un name;

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));

    sa.sa_handler = sig_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    socket_fd = socket(PF_LOCAL, SOCK_STREAM, 0);

    if (socket_fd < 0)
    {
        perror("socket");
        return EXIT_FAILURE;
    }

    memset(&name, 0, sizeof(name));
    name.sun_family = AF_LOCAL;
    strcpy(name.sun_path, SOCKET_PATH);

    unlink(name.sun_path);

    if (bind(socket_fd, (struct sockaddr *)&name, SUN_LEN(&name)) < 0)
    {
        perror("bind");
        close(socket_fd);
        return EXIT_FAILURE;
    }

    for (int i = 0; i < CLIENT_NUM; i++)
    {
        snprintf(clients[i], sizeof(clients[i]), "cl%d", i);

        client_fds[i] = -1;
        thread_valid[i] = false;
        isfirst[i] = true;
    }

    if (listen(socket_fd, CLIENT_NUM) < 0)
    {
        perror("listen");
        close(socket_fd);
        unlink(name.sun_path);
        return EXIT_FAILURE;
    }

    printf("Server started. Press Ctrl+C to quit.\n");

    struct pollfd pfd;
    pfd.fd = socket_fd;
    pfd.events = POLLIN;

    while (!stopping)
    {
        int ready = poll(&pfd, 1, 500);

        if (stopping)
            break;

        if (ready < 0)
        {
            if (errno == EINTR)
                continue;

            perror("poll");
            break;
        }

        if (ready == 0)
            continue;

        if (!(pfd.revents & POLLIN))
            continue;

        int msg_fd = accept(socket_fd, NULL, NULL);

        if (msg_fd < 0)
        {
            if (stopping)
                break;

            perror("accept");
            continue;
        }

        if (stopping)
        {
            close(msg_fd);
            break;
        }

        pthread_mutex_lock(&clients_mutex);

        int i;

        for (i = 0; i < CLIENT_NUM; i++)
        {
            if (client_fds[i] == -1)
                break;
        }

        pthread_mutex_unlock(&clients_mutex);

        if (i == CLIENT_NUM)
        {
            close(msg_fd);
            continue;
        }

        if (thread_valid[i])
        {
            pthread_join(client_threads[i], NULL);
            thread_valid[i] = false;
        }

        ClientArg *arg = malloc(sizeof(ClientArg));

        if (arg == NULL)
        {
            perror("malloc");
            close(msg_fd);
            continue;
        }

        arg->index = i;
        arg->fd = msg_fd;

        pthread_mutex_lock(&clients_mutex);
        client_fds[i] = msg_fd;
        pthread_mutex_unlock(&clients_mutex);

        if (pthread_create(&client_threads[i], NULL,
                           client_handler, arg) != 0)
        {
            perror("pthread_create");

            free(arg);

            pthread_mutex_lock(&clients_mutex);
            client_fds[i] = -1;
            pthread_mutex_unlock(&clients_mutex);

            close(msg_fd);
            continue;
        }

        thread_valid[i] = true;
    }

    printf("\nShutting down server...\n");

    close(socket_fd);

    pthread_mutex_lock(&clients_mutex);

    for (int i = 0; i < CLIENT_NUM; i++)
    {
        if (client_fds[i] != -1)
        {
            shutdown(client_fds[i], SHUT_RDWR);
        }
    }

    pthread_mutex_unlock(&clients_mutex);

    for (int i = 0; i < CLIENT_NUM; i++)
    {
        if (thread_valid[i])
        {
            pthread_join(client_threads[i], NULL);
            thread_valid[i] = false;
        }
    }

    unlink(name.sun_path);

    pthread_mutex_destroy(&clients_mutex);

    printf("Server shutdown complete.\n");

    return EXIT_SUCCESS;
}
