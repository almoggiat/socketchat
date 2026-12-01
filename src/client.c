#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <errno.h>

#define SOCKET_PATH "/tmp/server_socket"
#define MESSAGE_SIZE 256
#define USERNAME_SIZE 16

int socket_fd;

volatile sig_atomic_t stopping = 0;


void sig_handler(int signum)
{
    (void)signum;
    stopping = 1;
}


void *receive_messages(void *arg)
{
    (void)arg;

    char message[MESSAGE_SIZE];

    while (!stopping)
    {
        ssize_t bytes = read(socket_fd, message, sizeof(message) - 1);

        if (bytes <= 0)
            break;

        message[bytes] = '\0';

        printf("\n%s\n", message);
        printf("> ");
        fflush(stdout);
    }

    return NULL;
}


int main(int argc, char *argv[])
{
    if (argc != 2)
    {
        fprintf(stderr, "Usage: %s <username>\n", argv[0]);
        return EXIT_FAILURE;
    }

    if (strlen(argv[1]) >= USERNAME_SIZE)
    {
        fprintf(stderr, "Username must be shorter than %d characters\n",
                USERNAME_SIZE);
        return EXIT_FAILURE;
    }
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

    struct sockaddr_un server_addr;
    memset(&server_addr, 0, sizeof(server_addr));

    server_addr.sun_family = AF_LOCAL;
    strcpy(server_addr.sun_path, SOCKET_PATH);

    if (connect(socket_fd, (struct sockaddr *)&server_addr,
                SUN_LEN(&server_addr)) < 0)
    {
        perror("connect");
        close(socket_fd);
        return EXIT_FAILURE;
    }

    printf("Connected to server as %s\n", argv[1]);
    if (send(socket_fd, argv[1], strlen(argv[1]), MSG_NOSIGNAL) < 0)
    {
        perror("send");
        close(socket_fd);
        return EXIT_FAILURE;
    }
    pthread_t receiver_thread;

    if (pthread_create(&receiver_thread, NULL,
                       receive_messages, NULL) != 0)
    {
        perror("pthread_create");
        close(socket_fd);
        return EXIT_FAILURE;
    }

    char message[MESSAGE_SIZE];

    while (!stopping)
    {
        printf("> ");
        fflush(stdout);

        if (fgets(message, sizeof(message), stdin) == NULL)
        {
            if (stopping || errno == EINTR)
                break;

            break;
        }

        if (stopping)
            break;

        if (strcmp(message, "/quit\n") == 0)
            break;

        if (send(socket_fd, message, strlen(message), MSG_NOSIGNAL) < 0)
        {
            perror("send");
            break;
        }
    }

    printf("\nDisconnecting...\n");

    stopping = 1;
    shutdown(socket_fd, SHUT_RDWR);

    pthread_join(receiver_thread, NULL);
    close(socket_fd);

    printf("Disconnected from server.\n");

    return EXIT_SUCCESS;
}
