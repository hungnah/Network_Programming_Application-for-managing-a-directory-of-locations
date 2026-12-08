#ifndef ACCOUNT_H
#define ACCOUNT_H

#include "protocol.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char username[PROTO_USER_CAP];
    char password[PROTO_PASS_CAP]; /* Lưu dạng văn bản thường theo yêu cầu đề bài */
} Account;

typedef struct {
    Account *items;
    size_t count;
    size_t capacity;
} AccountStore;

/* Khởi tạo / giải phóng kho tài khoản */
int account_store_init(AccountStore *store);
void account_store_free(AccountStore *store);

/* Tìm tài khoản theo username (trả về NULL nếu không tồn tại) */
Account *account_find(const AccountStore *store, const char *username);

/* Thêm tài khoản đã kiểm tra hợp lệ (dùng cả khi nạp từ file hoặc REGISTER) */
int account_add_raw(AccountStore *store, const char *username, const char *password);

/* Đăng ký tài khoản mới; trả về 0 (OK) hoặc mã lỗi giao thức (400/409/500) */
int account_register(AccountStore *store,
                     const char *username,
                     const char *password,
                     char *err_msg,
                     size_t err_sz);

/* Xác thực đăng nhập; trả về 0 nếu đúng, 401 nếu sai */
int account_authenticate(const AccountStore *store, const char *username, const char *password);

/* Đổi mật khẩu; trả về 0 (OK) hoặc mã lỗi (400/403/404) */
int account_change_password(AccountStore *store,
                            const char *username,
                            const char *old_pass,
                            const char *new_pass,
                            char *err_msg,
                            size_t err_sz);

#endif /* ACCOUNT_H */
