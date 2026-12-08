#include "share.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int share_store_init(ShareStore *store) {
    if (!store) {
        return -1;
    }
    store->count = 0;
    store->capacity = 64;
    store->next_id = 1;
    store->items = calloc(store->capacity, sizeof(ShareRecord));
    return store->items ? 0 : -1;
}

void share_store_free(ShareStore *store) {
    if (!store) {
        return;
    }
    free(store->items);
    store->items = NULL;
    store->count = 0;
    store->capacity = 0;
    store->next_id = 1;
}

const char *share_status_to_str(ShareStatus st) {
    switch (st) {
    case SHARE_PENDING:
        return "PENDING";
    case SHARE_SAVED:
        return "SAVED";
    case SHARE_DISMISSED:
        return "DISMISSED";
    default:
        return "PENDING";
    }
}

bool share_status_from_str(const char *s, ShareStatus *out) {
    if (!s || !out) {
        return false;
    }
    if (strcmp(s, "PENDING") == 0) {
        *out = SHARE_PENDING;
        return true;
    }
    if (strcmp(s, "SAVED") == 0) {
        *out = SHARE_SAVED;
        return true;
    }
    if (strcmp(s, "DISMISSED") == 0) {
        *out = SHARE_DISMISSED;
        return true;
    }
    return false;
}

static int ensure_share_capacity(ShareStore *store) {
    if (store->count < store->capacity) {
        return 0;
    }
    size_t new_cap = store->capacity * 2;
    ShareRecord *new_items = realloc(store->items, new_cap * sizeof(ShareRecord));
    if (!new_items) {
        return -1;
    }
    store->items = new_items;
    store->capacity = new_cap;
    return 0;
}

int share_add_raw(ShareStore *store,
                  int id,
                  int place_id,
                  const char *from_user,
                  const char *to_user,
                  ShareStatus status,
                  const char *place_name,
                  const char *category,
                  const char *address,
                  const char *note) {
    if (!store || id <= 0 || !from_user || !to_user || !place_name || !category || !address) {
        return -1;
    }
    if (ensure_share_capacity(store) < 0) {
        return -1;
    }

    ShareRecord *r = &store->items[store->count++];
    r->id = id;
    r->place_id = place_id;
    snprintf(r->from_user, sizeof(r->from_user), "%s", from_user);
    snprintf(r->to_user, sizeof(r->to_user), "%s", to_user);
    r->status = status;
    snprintf(r->place_name, sizeof(r->place_name), "%s", place_name);
    snprintf(r->category, sizeof(r->category), "%s", category);
    snprintf(r->address, sizeof(r->address), "%s", address);
    snprintf(r->note, sizeof(r->note), "%s", note ? note : "");

    if (id >= store->next_id) {
        store->next_id = id + 1;
    }
    return 0;
}

size_t share_count_pending(const ShareStore *store, const char *username) {
    if (!store || !username) {
        return 0;
    }
    size_t cnt = 0;
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].status == SHARE_PENDING &&
            strcmp(store->items[i].to_user, username) == 0) {
            cnt++;
        }
    }
    return cnt;
}

int share_create_batch(ShareStore *store,
                       const PlaceStore *places,
                       const AccountStore *accounts,
                       const FriendStore *friends,
                       const char *from_user,
                       int place_id,
                       const char targets[][PROTO_USER_CAP],
                       int target_count,
                       char *err_msg,
                       size_t err_sz) {
    Place *p = place_find_by_id(places, place_id);
    if (!p) {
        snprintf(err_msg, err_sz, "Place id %d not found", place_id);
        return ERR_NOT_FOUND;
    }
    if (strcmp(p->owner, from_user) != 0) {
        snprintf(err_msg, err_sz, "You can only share places in your own list");
        return ERR_FORBIDDEN;
    }
    if (target_count <= 0) {
        snprintf(err_msg, err_sz, "No recipients specified");
        return ERR_BAD_REQUEST;
    }

    /* Kiểm tra hợp lệ toàn bộ người nhận trước khi tạo bản ghi (tính nguyên tử) */
    for (int i = 0; i < target_count; ++i) {
        const char *target = targets[i];
        if (strcmp(target, from_user) == 0) {
            snprintf(err_msg, err_sz, "Cannot share a place with yourself");
            return ERR_BAD_REQUEST;
        }
        if (account_find(accounts, target) == NULL) {
            snprintf(err_msg, err_sz, "User '%s' does not exist", target);
            return ERR_NOT_FOUND;
        }
        if (!friend_are_friends(friends, from_user, target)) {
            snprintf(err_msg, err_sz, "'%s' is not in your friend list", target);
            return ERR_FORBIDDEN;
        }
    }

    for (int i = 0; i < target_count; ++i) {
        if (share_add_raw(store, store->next_id, p->id, from_user, targets[i],
                          SHARE_PENDING, p->name, p->category, p->address, p->note) < 0) {
            snprintf(err_msg, err_sz, "Failed to allocate share record");
            return ERR_SERVER;
        }
    }
    return 0;
}

static ShareRecord *find_share_by_id(ShareStore *store, int id) {
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].id == id) {
            return &store->items[i];
        }
    }
    return NULL;
}

int share_save(ShareStore *store,
               PlaceStore *places,
               const char *username,
               int share_id,
               int *out_new_place_id,
               char *err_msg,
               size_t err_sz) {
    ShareRecord *r = find_share_by_id(store, share_id);
    if (!r) {
        snprintf(err_msg, err_sz, "Share id %d not found", share_id);
        return ERR_NOT_FOUND;
    }
    if (strcmp(r->to_user, username) != 0) {
        snprintf(err_msg, err_sz, "You do not have permission for share id %d", share_id);
        return ERR_FORBIDDEN;
    }
    if (r->status != SHARE_PENDING) {
        snprintf(err_msg, err_sz, "Share id %d was already processed", share_id);
        return ERR_CONFLICT;
    }

    char source[PLACE_SOURCE_CAP];
    snprintf(source, sizeof(source), "SHARED:%s", r->from_user);

    int new_place_id = 0;
    int rc = place_add(places, username, r->place_name, r->category, r->address,
                       r->note, source, &new_place_id);
    if (rc != 0) {
        snprintf(err_msg, err_sz, "Failed to save place into personal list");
        return rc;
    }

    r->status = SHARE_SAVED;
    if (out_new_place_id) {
        *out_new_place_id = new_place_id;
    }
    return 0;
}

int share_dismiss(ShareStore *store,
                  const char *username,
                  int share_id,
                  char *err_msg,
                  size_t err_sz) {
    ShareRecord *r = find_share_by_id(store, share_id);
    if (!r) {
        snprintf(err_msg, err_sz, "Share id %d not found", share_id);
        return ERR_NOT_FOUND;
    }
    if (strcmp(r->to_user, username) != 0) {
        snprintf(err_msg, err_sz, "You do not have permission for share id %d", share_id);
        return ERR_FORBIDDEN;
    }
    if (r->status != SHARE_PENDING) {
        snprintf(err_msg, err_sz, "Share id %d was already processed", share_id);
        return ERR_CONFLICT;
    }
    r->status = SHARE_DISMISSED;
    return 0;
}
