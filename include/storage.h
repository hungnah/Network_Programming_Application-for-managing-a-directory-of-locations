#ifndef STORAGE_H
#define STORAGE_H

#include "account.h"
#include "friend.h"
#include "place.h"
#include "share.h"

typedef struct {
    char data_dir[256];
} Storage;

/* Khởi tạo thư mục dữ liệu (tạo mới nếu chưa tồn tại) */
int storage_init(Storage *st, const char *data_dir);

/* Nạp toàn bộ dữ liệu từ users.txt, places.txt, friends.txt, shares.txt vào RAM */
int storage_load_all(const Storage *st,
                     AccountStore *accounts,
                     PlaceStore *places,
                     FriendStore *friends,
                     ShareStore *shares);

/* Ghi nguyên tử từng file (ghi ra .tmp rồi rename() để tránh hỏng dữ liệu) */
int storage_save_users(const Storage *st, const AccountStore *accounts);
int storage_save_places(const Storage *st, const PlaceStore *places);
int storage_save_friends(const Storage *st, const FriendStore *friends);
int storage_save_shares(const Storage *st, const ShareStore *shares);

/* Ghi toàn bộ 4 file dữ liệu (dùng khi nhận SIGINT/SIGTERM) */
int storage_save_all(const Storage *st,
                     const AccountStore *accounts,
                     const PlaceStore *places,
                     const FriendStore *friends,
                     const ShareStore *shares);

#endif /* STORAGE_H */
