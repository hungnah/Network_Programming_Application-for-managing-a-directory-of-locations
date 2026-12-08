#include "account.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int account_store_init(AccountStore *store) {
    if (!store) {
        return -1;
    }
    store->count = 0;
    store->capacity = 32;
    store->items = calloc(store->capacity, sizeof(Account));
    return store->items ? 0 : -1;
}

void account_store_free(AccountStore *store) {
    if (!store) {
        return;
    }
    free(store->items);
    store->items = NULL;
    store->count = 0;
    store->capacity = 0;
}

Account *account_find(const AccountStore *store, const char *username) {
    if (!store || !username) {
        return NULL;
    }
    for (size_t i = 0; i < store->count; ++i) {
        if (strcmp(store->items[i].username, username) == 0) {
            return &store->items[i];
        }
    }
    return NULL;
}

int account_add_raw(AccountStore *store, const char *username, const char *password) {
    if (!store || !username || !password) {
        return -1;
    }
    if (account_find(store, username) != NULL) {
        return -1;
    }
    if (store->count >= store->capacity) {
        size_t new_cap = store->capacity * 2;
        Account *new_items = realloc(store->items, new_cap * sizeof(Account));
        if (!new_items) {
            return -1;
        }
        store->items = new_items;
        store->capacity = new_cap;
    }

    Account *acc = &store->items[store->count++];
    snprintf(acc->username, sizeof(acc->username), "%s", username);
    snprintf(acc->password, sizeof(acc->password), "%s", password);
    return 0;
}

int account_register(AccountStore *store,
                     const char *username,
                     const char *password,
                     char *err_msg,
                     size_t err_sz) {
    if (!proto_is_valid_username(username)) {
        snprintf(err_msg, err_sz, "Username must be 3-20 alphanumeric or '_' characters");
        return ERR_BAD_REQUEST;
    }
    if (!proto_is_valid_password(password)) {
        snprintf(err_msg, err_sz, "Password must be 6-64 chars without spaces or '|'");
        return ERR_BAD_REQUEST;
    }
    if (account_find(store, username) != NULL) {
        snprintf(err_msg, err_sz, "Username already exists");
        return ERR_CONFLICT;
    }
    if (account_add_raw(store, username, password) < 0) {
        snprintf(err_msg, err_sz, "Failed to allocate account");
        return ERR_SERVER;
    }
    return 0;
}

int account_authenticate(const AccountStore *store, const char *username, const char *password) {
    Account *acc = account_find(store, username);
    if (!acc) {
        return ERR_UNAUTHORIZED;
    }
    if (strcmp(acc->password, password) != 0) {
        return ERR_UNAUTHORIZED;
    }
    return 0;
}

int account_change_password(AccountStore *store,
                            const char *username,
                            const char *old_pass,
                            const char *new_pass,
                            char *err_msg,
                            size_t err_sz) {
    Account *acc = account_find(store, username);
    if (!acc) {
        snprintf(err_msg, err_sz, "Account not found");
        return ERR_NOT_FOUND;
    }
    if (strcmp(acc->password, old_pass) != 0) {
        snprintf(err_msg, err_sz, "Old password is incorrect");
        return ERR_FORBIDDEN;
    }
    if (!proto_is_valid_password(new_pass)) {
        snprintf(err_msg, err_sz, "New password must be 6-64 chars without spaces or '|'");
        return ERR_BAD_REQUEST;
    }
    snprintf(acc->password, sizeof(acc->password), "%s", new_pass);
    return 0;
}
