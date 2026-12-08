#include "friend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int friend_store_init(FriendStore *store) {
    if (!store) {
        return -1;
    }
    store->count = 0;
    store->capacity = 64;
    store->items = calloc(store->capacity, sizeof(FriendRecord));
    return store->items ? 0 : -1;
}

void friend_store_free(FriendStore *store) {
    if (!store) {
        return;
    }
    free(store->items);
    store->items = NULL;
    store->count = 0;
    store->capacity = 0;
}

static int ensure_friend_capacity(FriendStore *store) {
    if (store->count < store->capacity) {
        return 0;
    }
    size_t new_cap = store->capacity * 2;
    FriendRecord *new_items = realloc(store->items, new_cap * sizeof(FriendRecord));
    if (!new_items) {
        return -1;
    }
    store->items = new_items;
    store->capacity = new_cap;
    return 0;
}

int friend_add_raw(FriendStore *store,
                   const char *requester,
                   const char *addressee,
                   FriendStatus status) {
    if (!store || !requester || !addressee) {
        return -1;
    }
    if (ensure_friend_capacity(store) < 0) {
        return -1;
    }
    FriendRecord *r = &store->items[store->count++];
    snprintf(r->requester, sizeof(r->requester), "%s", requester);
    snprintf(r->addressee, sizeof(r->addressee), "%s", addressee);
    r->status = status;
    return 0;
}

static void remove_at(FriendStore *store, size_t idx) {
    if (idx + 1 < store->count) {
        memmove(&store->items[idx], &store->items[idx + 1],
                (store->count - idx - 1) * sizeof(FriendRecord));
    }
    store->count--;
}

bool friend_are_friends(const FriendStore *store, const char *u1, const char *u2) {
    if (!store || !u1 || !u2) {
        return false;
    }
    for (size_t i = 0; i < store->count; ++i) {
        const FriendRecord *r = &store->items[i];
        if (r->status != FRIEND_ACCEPTED) {
            continue;
        }
        if ((strcmp(r->requester, u1) == 0 && strcmp(r->addressee, u2) == 0) ||
            (strcmp(r->requester, u2) == 0 && strcmp(r->addressee, u1) == 0)) {
            return true;
        }
    }
    return false;
}

int friend_send_request(FriendStore *store,
                        const AccountStore *accounts,
                        const char *from_user,
                        const char *to_user,
                        char *err_msg,
                        size_t err_sz) {
    if (strcmp(from_user, to_user) == 0) {
        snprintf(err_msg, err_sz, "Cannot send friend request to yourself");
        return ERR_BAD_REQUEST;
    }
    if (account_find(accounts, to_user) == NULL) {
        snprintf(err_msg, err_sz, "User '%s' does not exist", to_user);
        return ERR_NOT_FOUND;
    }

    for (size_t i = 0; i < store->count; ++i) {
        const FriendRecord *r = &store->items[i];
        bool same_dir = (strcmp(r->requester, from_user) == 0 && strcmp(r->addressee, to_user) == 0);
        bool rev_dir = (strcmp(r->requester, to_user) == 0 && strcmp(r->addressee, from_user) == 0);
        if (same_dir || rev_dir) {
            if (r->status == FRIEND_ACCEPTED) {
                snprintf(err_msg, err_sz, "Already friends with '%s'", to_user);
            } else if (same_dir) {
                snprintf(err_msg, err_sz, "Friend request already sent to '%s'", to_user);
            } else {
                snprintf(err_msg, err_sz, "'%s' already sent you a friend request (use FRIEND_ACCEPT)", to_user);
            }
            return ERR_CONFLICT;
        }
    }

    if (friend_add_raw(store, from_user, to_user, FRIEND_PENDING) < 0) {
        snprintf(err_msg, err_sz, "Failed to save friend request");
        return ERR_SERVER;
    }
    return 0;
}

int friend_accept(FriendStore *store,
                  const char *current_user,
                  const char *requester,
                  char *err_msg,
                  size_t err_sz) {
    for (size_t i = 0; i < store->count; ++i) {
        FriendRecord *r = &store->items[i];
        if (r->status == FRIEND_PENDING &&
            strcmp(r->requester, requester) == 0 &&
            strcmp(r->addressee, current_user) == 0) {
            r->status = FRIEND_ACCEPTED;
            return 0;
        }
    }
    snprintf(err_msg, err_sz, "No pending friend request from '%s'", requester);
    return ERR_NOT_FOUND;
}

int friend_reject(FriendStore *store,
                  const char *current_user,
                  const char *requester,
                  char *err_msg,
                  size_t err_sz) {
    for (size_t i = 0; i < store->count; ++i) {
        FriendRecord *r = &store->items[i];
        if (r->status == FRIEND_PENDING &&
            strcmp(r->requester, requester) == 0 &&
            strcmp(r->addressee, current_user) == 0) {
            remove_at(store, i);
            return 0;
        }
    }
    snprintf(err_msg, err_sz, "No pending friend request from '%s'", requester);
    return ERR_NOT_FOUND;
}

int friend_remove(FriendStore *store,
                  const char *current_user,
                  const char *target,
                  char *err_msg,
                  size_t err_sz) {
    for (size_t i = 0; i < store->count; ++i) {
        FriendRecord *r = &store->items[i];
        if (r->status == FRIEND_ACCEPTED &&
            ((strcmp(r->requester, current_user) == 0 && strcmp(r->addressee, target) == 0) ||
             (strcmp(r->requester, target) == 0 && strcmp(r->addressee, current_user) == 0))) {
            remove_at(store, i);
            return 0;
        }
    }
    snprintf(err_msg, err_sz, "'%s' is not in your friend list", target);
    return ERR_NOT_FOUND;
}
