#ifndef PLACE_H
#define PLACE_H

#include "protocol.h"
#include <stddef.h>

#define PLACE_SOURCE_CAP 64

typedef struct {
    int id;
    char owner[PROTO_USER_CAP];
    char name[PROTO_NAME_CAP];
    char category[PROTO_CAT_CAP];
    char address[PROTO_ADDR_CAP];
    char note[PROTO_NOTE_CAP];
    char source[PLACE_SOURCE_CAP]; /* "OWN" hoặc "SHARED:<username>" */
} Place;

typedef struct {
    Place *items;
    size_t count;
    size_t capacity;
    int next_id;
} PlaceStore;

/* Danh sách danh mục gợi ý */
extern const char *const PLACE_SUGGESTED_CATEGORIES[];
extern const size_t PLACE_SUGGESTED_COUNT;

int place_store_init(PlaceStore *store);
void place_store_free(PlaceStore *store);

/* Nạp 1 bản ghi từ file lưu trữ (cập nhật next_id tự động) */
int place_add_raw(PlaceStore *store,
                  int id,
                  const char *owner,
                  const char *name,
                  const char *category,
                  const char *address,
                  const char *note,
                  const char *source);

/* Thêm địa điểm mới cho owner với source ("OWN" hoặc "SHARED:<user>") */
int place_add(PlaceStore *store,
              const char *owner,
              const char *name,
              const char *category,
              const char *address,
              const char *note,
              const char *source,
              int *out_id);

Place *place_find_by_id(const PlaceStore *store, int id);

/* Sửa địa điểm; trả về 0 (OK), 404 (không thấy), 403 (không có quyền) */
int place_edit(PlaceStore *store,
               int id,
               const char *username,
               const char *name,
               const char *category,
               const char *address,
               const char *note);

/* Xóa địa điểm; trả về 0 (OK), 404 (không thấy), 403 (không có quyền) */
int place_delete(PlaceStore *store, int id, const char *username);

#endif /* PLACE_H */
