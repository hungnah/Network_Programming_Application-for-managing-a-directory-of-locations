#ifndef SHARE_H
#define SHARE_H

#include "account.h"
#include "friend.h"
#include "place.h"
#include "protocol.h"
#include <stddef.h>

typedef enum {
    SHARE_PENDING = 0,
    SHARE_SAVED = 1,
    SHARE_DISMISSED = 2
} ShareStatus;

typedef struct {
    int id;
    int place_id;
    char from_user[PROTO_USER_CAP];
    char to_user[PROTO_USER_CAP];
    ShareStatus status;
    char place_name[PROTO_NAME_CAP];
    char category[PROTO_CAT_CAP];
    char address[PROTO_ADDR_CAP];
    char note[PROTO_NOTE_CAP];
} ShareRecord;

typedef struct {
    ShareRecord *items;
    size_t count;
    size_t capacity;
    int next_id;
} ShareStore;

int share_store_init(ShareStore *store);
void share_store_free(ShareStore *store);

const char *share_status_to_str(ShareStatus st);
bool share_status_from_str(const char *s, ShareStatus *out);

/* Nạp 1 bản ghi chia sẻ từ file */
int share_add_raw(ShareStore *store,
                  int id,
                  int place_id,
                  const char *from_user,
                  const char *to_user,
                  ShareStatus status,
                  const char *place_name,
                  const char *category,
                  const char *address,
                  const char *note);

/* Đếm số địa điểm đang chờ (PENDING) của username */
size_t share_count_pending(const ShareStore *store, const char *username);

/* Chia sẻ địa điểm place_id cho danh sách bạn bè targets; trả về 0 hoặc mã lỗi */
int share_create_batch(ShareStore *store,
                       const PlaceStore *places,
                       const AccountStore *accounts,
                       const FriendStore *friends,
                       const char *from_user,
                       int place_id,
                       const char targets[][PROTO_USER_CAP],
                       int target_count,
                       char *err_msg,
                       size_t err_sz);

/* Lưu địa điểm được chia sẻ vào danh mục cá nhân với nguồn SHARED:<from_user> */
int share_save(ShareStore *store,
               PlaceStore *places,
               const char *username,
               int share_id,
               int *out_new_place_id,
               char *err_msg,
               size_t err_sz);

/* Bỏ qua một đề xuất chia sẻ đang chờ */
int share_dismiss(ShareStore *store,
                  const char *username,
                  int share_id,
                  char *err_msg,
                  size_t err_sz);

#endif /* SHARE_H */
