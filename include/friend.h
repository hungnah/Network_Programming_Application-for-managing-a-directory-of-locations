#ifndef FRIEND_H
#define FRIEND_H

#include "account.h"
#include "protocol.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    FRIEND_PENDING = 0,
    FRIEND_ACCEPTED = 1
} FriendStatus;

typedef struct {
    char requester[PROTO_USER_CAP];
    char addressee[PROTO_USER_CAP];
    FriendStatus status;
} FriendRecord;

typedef struct {
    FriendRecord *items;
    size_t count;
    size_t capacity;
} FriendStore;

int friend_store_init(FriendStore *store);
void friend_store_free(FriendStore *store);

/* Nạp 1 bản ghi quan hệ từ file */
int friend_add_raw(FriendStore *store,
                   const char *requester,
                   const char *addressee,
                   FriendStatus status);

/* Kiểm tra 2 người dùng đã là bạn bè (ACCEPTED) chưa */
bool friend_are_friends(const FriendStore *store, const char *u1, const char *u2);

/* Gửi lời mời kết bạn: trả về 0 (OK) hoặc 400/404/409/500 */
int friend_send_request(FriendStore *store,
                        const AccountStore *accounts,
                        const char *from_user,
                        const char *to_user,
                        char *err_msg,
                        size_t err_sz);

/* Chấp nhận lời mời từ requester -> current_user */
int friend_accept(FriendStore *store,
                  const char *current_user,
                  const char *requester,
                  char *err_msg,
                  size_t err_sz);

/* Từ chối lời mời từ requester -> current_user */
int friend_reject(FriendStore *store,
                  const char *current_user,
                  const char *requester,
                  char *err_msg,
                  size_t err_sz);

/* Hủy kết bạn giữa current_user và target */
int friend_remove(FriendStore *store,
                  const char *current_user,
                  const char *target,
                  char *err_msg,
                  size_t err_sz);

#endif /* FRIEND_H */
