#include "place.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const PLACE_SUGGESTED_CATEGORIES[] = {
    "Cửa hàng ăn uống",
    "Cửa hàng cà phê",
    "Rạp phim",
    "Cửa hàng thời trang",
    "Khác"
};

const size_t PLACE_SUGGESTED_COUNT =
    sizeof(PLACE_SUGGESTED_CATEGORIES) / sizeof(PLACE_SUGGESTED_CATEGORIES[0]);

int place_store_init(PlaceStore *store) {
    if (!store) {
        return -1;
    }
    store->count = 0;
    store->capacity = 64;
    store->next_id = 1;
    store->items = calloc(store->capacity, sizeof(Place));
    return store->items ? 0 : -1;
}

void place_store_free(PlaceStore *store) {
    if (!store) {
        return;
    }
    free(store->items);
    store->items = NULL;
    store->count = 0;
    store->capacity = 0;
    store->next_id = 1;
}

static int ensure_place_capacity(PlaceStore *store) {
    if (store->count < store->capacity) {
        return 0;
    }
    size_t new_cap = store->capacity * 2;
    Place *new_items = realloc(store->items, new_cap * sizeof(Place));
    if (!new_items) {
        return -1;
    }
    store->items = new_items;
    store->capacity = new_cap;
    return 0;
}

int place_add_raw(PlaceStore *store,
                  int id,
                  const char *owner,
                  const char *name,
                  const char *category,
                  const char *address,
                  const char *note,
                  const char *source) {
    if (!store || id <= 0 || !owner || !name || !category || !address || !source) {
        return -1;
    }
    if (ensure_place_capacity(store) < 0) {
        return -1;
    }

    Place *p = &store->items[store->count++];
    p->id = id;
    snprintf(p->owner, sizeof(p->owner), "%s", owner);
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->category, sizeof(p->category), "%s", category);
    snprintf(p->address, sizeof(p->address), "%s", address);
    snprintf(p->note, sizeof(p->note), "%s", note ? note : "");
    snprintf(p->source, sizeof(p->source), "%s", source);

    if (id >= store->next_id) {
        store->next_id = id + 1;
    }
    return 0;
}

int place_add(PlaceStore *store,
              const char *owner,
              const char *name,
              const char *category,
              const char *address,
              const char *note,
              const char *source,
              int *out_id) {
    if (!store) {
        return ERR_SERVER;
    }
    int new_id = store->next_id;
    if (place_add_raw(store, new_id, owner, name, category, address, note, source) < 0) {
        return ERR_SERVER;
    }
    if (out_id) {
        *out_id = new_id;
    }
    return 0;
}

Place *place_find_by_id(const PlaceStore *store, int id) {
    if (!store || id <= 0) {
        return NULL;
    }
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].id == id) {
            return &store->items[i];
        }
    }
    return NULL;
}

int place_edit(PlaceStore *store,
               int id,
               const char *username,
               const char *name,
               const char *category,
               const char *address,
               const char *note) {
    Place *p = place_find_by_id(store, id);
    if (!p) {
        return ERR_NOT_FOUND;
    }
    if (strcmp(p->owner, username) != 0) {
        return ERR_FORBIDDEN;
    }
    snprintf(p->name, sizeof(p->name), "%s", name);
    snprintf(p->category, sizeof(p->category), "%s", category);
    snprintf(p->address, sizeof(p->address), "%s", address);
    snprintf(p->note, sizeof(p->note), "%s", note ? note : "");
    return 0;
}

int place_delete(PlaceStore *store, int id, const char *username) {
    if (!store || id <= 0 || !username) {
        return ERR_BAD_REQUEST;
    }
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].id == id) {
            if (strcmp(store->items[i].owner, username) != 0) {
                return ERR_FORBIDDEN;
            }
            if (i + 1 < store->count) {
                memmove(&store->items[i], &store->items[i + 1],
                        (store->count - i - 1) * sizeof(Place));
            }
            store->count--;
            return 0;
        }
    }
    return ERR_NOT_FOUND;
}
