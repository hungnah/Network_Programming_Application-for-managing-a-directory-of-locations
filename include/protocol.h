#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>

#define PROTO_MAX_USERNAME 20
#define PROTO_MIN_USERNAME 3
#define PROTO_MIN_PASSWORD 6
#define PROTO_MAX_PASSWORD 64

#define PROTO_NAME_CAP 128
#define PROTO_CAT_CAP 64
#define PROTO_ADDR_CAP 256
#define PROTO_NOTE_CAP 256
#define PROTO_USER_CAP 32
#define PROTO_PASS_CAP 65
#define PROTO_MAX_SHARE_USERS 16

/* Mã lỗi chuẩn theo đặc tả giao thức */
#define ERR_BAD_REQUEST 400
#define ERR_UNAUTHORIZED 401
#define ERR_FORBIDDEN 403
#define ERR_NOT_FOUND 404
#define ERR_CONFLICT 409
#define ERR_SERVER 500

typedef enum {
    CMD_EMPTY = 0,
    CMD_UNKNOWN,

    /* Tài khoản */
    CMD_REGISTER,
    CMD_LOGIN,
    CMD_LOGOUT,
    CMD_CHANGE_PASS,
    CMD_WHOAMI,

    /* Địa điểm */
    CMD_CATEGORIES,
    CMD_ADD_PLACE,
    CMD_LIST_PLACES,
    CMD_EDIT_PLACE,
    CMD_DELETE_PLACE,

    /* Bạn bè */
    CMD_FRIEND_ADD,
    CMD_FRIEND_REQUESTS,
    CMD_FRIEND_ACCEPT,
    CMD_FRIEND_REJECT,
    CMD_FRIEND_REMOVE,
    CMD_FRIEND_LIST,

    /* Chia sẻ */
    CMD_SHARE,
    CMD_SHARED_INBOX,
    CMD_SHARE_SAVE,
    CMD_SHARE_DISMISS
} CommandType;

typedef struct {
    CommandType type;
    char raw_cmd[32];

    /* Tham số tài khoản / bạn bè */
    char username[PROTO_USER_CAP];
    char password[PROTO_PASS_CAP];
    char new_password[PROTO_PASS_CAP];

    /* Tham số địa điểm / chia sẻ */
    int id;
    char name[PROTO_NAME_CAP];
    char category[PROTO_CAT_CAP];
    char address[PROTO_ADDR_CAP];
    char note[PROTO_NOTE_CAP];

    /* Danh sách bạn được tag trong lệnh SHARE */
    char targets[PROTO_MAX_SHARE_USERS][PROTO_USER_CAP];
    int target_count;
} ParsedCommand;

/* Kiểm tra chuỗi có chứa ký tự cấm ('|', '\n', '\r') hay không */
bool proto_has_forbidden_chars(const char *s);

/* Kiểm tra username: 3..20 ký tự [A-Za-z0-9_] */
bool proto_is_valid_username(const char *u);

/* Kiểm tra password: tối thiểu 6 ký tự, không khoảng trắng, không '|', '\n', '\r' */
bool proto_is_valid_password(const char *p);

/* Chuyển chuỗi thành số nguyên dương (> 0), trả về true nếu hợp lệ */
bool proto_parse_positive_int(const char *s, int *out);

/* Phân tích một dòng yêu cầu từ client thành ParsedCommand */
bool proto_parse_line(const char *line, ParsedCommand *cmd, char *err_msg, size_t err_sz);

#endif /* PROTOCOL_H */
