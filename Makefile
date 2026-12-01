
CC = gcc
CFLAGS = -Wall -Wextra -g -pthread

BIN_DIR = bin
SRC_DIR = src

SERVER = $(BIN_DIR)/server
CLIENT = $(BIN_DIR)/client

.PHONY: all clean

all: $(SERVER) $(CLIENT)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(SERVER): $(SRC_DIR)/server.c | $(BIN_DIR)
	$(CC) $(CFLAGS) $< -o $@

$(CLIENT): $(SRC_DIR)/client.c | $(BIN_DIR)
	$(CC) $(CFLAGS) $< -o $@

clean:
	rm -f $(SERVER) $(CLIENT)
