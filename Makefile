CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -Iinclude

BUILD_DIR = build

COMMON_SRCS = src/net.c src/protocol.c
SERVER_SRCS = $(COMMON_SRCS) src/logger.c src/account.c src/session.c \
              src/place.c src/friend.c src/share.c src/storage.c src/server.c
CLIENT_SRCS = $(COMMON_SRCS) src/client.c

SERVER_OBJS = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SERVER_SRCS))
CLIENT_OBJS = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(CLIENT_SRCS))

.PHONY: all clean asan

all: server client

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

server: $(SERVER_OBJS)
	$(CC) $(CFLAGS) $(SERVER_OBJS) -o $@

client: $(CLIENT_OBJS)
	$(CC) $(CFLAGS) $(CLIENT_OBJS) -o $@

asan: CFLAGS += -g -fsanitize=address,undefined
asan: clean all

clean:
	rm -rf $(BUILD_DIR) server client
