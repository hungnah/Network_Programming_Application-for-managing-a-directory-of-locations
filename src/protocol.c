#include "protocol.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

bool proto_has_forbidden_chars(const char *s) {
    if (!s) {
        return false;
    }
    for (const char *p = s; *p != '\0'; ++p) {
        if (*p == '|' || *p == '\n' || *p == '\r') {
            return true;
        }
    }
    return false;
}

bool proto_is_valid_username(const char *u) {
    if (!u) {
        return false;
    }
    size_t len = strlen(u);
    if (len < PROTO_MIN_USERNAME || len > PROTO_MAX_USERNAME) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char ch = (unsigned char)u[i];
        if (!isalnum(ch) && ch != '_') {
            return false;
        }
    }
    return true;
}

bool proto_is_valid_password(const char *p) {
    if (!p) {
        return false;
    }
    size_t len = strlen(p);
    if (len < PROTO_MIN_PASSWORD || len > PROTO_MAX_PASSWORD) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        unsigned char ch = (unsigned char)p[i];
        if (ch == '|' || ch == '\n' || ch == '\r' || isspace(ch) || iscntrl(ch)) {
            return false;
        }
    }
    return true;
}

bool proto_parse_positive_int(const char *s, int *out) {
    if (!s || *s == '\0' || !out) {
        return false;
    }
    for (const char *p = s; *p != '\0'; ++p) {
        if (!isdigit((unsigned char)*p)) {
            return false;
        }
    }
    errno = 0;
    char *end = NULL;
    long val = strtol(s, &end, 10);
    if (errno == ERANGE || end == s || *end != '\0' || val <= 0 || val > INT_MAX) {
        return false;
    }
    *out = (int)val;
    return true;
}

static const char *skip_spaces(const char *s) {
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    return s;
}

static void trim_inplace(char *s) {
    if (!s) {
        return;
    }
    char *start = s;
    while (*start == ' ' || *start == '\t') {
        start++;
    }
    if (start != s) {
        memmove(s, start, strlen(start) + 1);
    }
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
}

static bool copy_bounded(char *dst, size_t cap, const char *src, const char *field_name,
                         char *err_msg, size_t err_sz) {
    size_t len = strlen(src);
    if (len >= cap) {
        snprintf(err_msg, err_sz, "%s exceeds max length (%zu)", field_name, cap - 1);
        return false;
    }
    if (proto_has_forbidden_chars(src)) {
        snprintf(err_msg, err_sz, "%s contains forbidden character ('|' or newline)", field_name);
        return false;
    }
    memcpy(dst, src, len + 1);
    return true;
}

static int split_whitespace_args(const char *rest, char *buf, size_t buf_sz,
                                 char *argv[], int max_args) {
    if (strlen(rest) >= buf_sz) {
        return -1;
    }
    strcpy(buf, rest);

    int argc = 0;
    char *p = buf;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (argc >= max_args) {
            return -2; /* Quá số tham số cho phép */
        }
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p != '\0') {
            *p++ = '\0';
        }
    }
    return argc;
}

static int split_pipe_fields(const char *rest, char *buf, size_t buf_sz,
                             char *fields[], int expected_fields) {
    if (strlen(rest) >= buf_sz) {
        return -1;
    }
    strcpy(buf, rest);

    int count = 0;
    char *p = buf;
    while (1) {
        if (count >= expected_fields) {
            /* Tìm thấy nhiều dấu '|' hơn dự kiến */
            return -2;
        }
        fields[count++] = p;
        char *bar = strchr(p, '|');
        if (!bar) {
            break;
        }
        *bar = '\0';
        p = bar + 1;
    }
    return count;
}

static bool parse_share_targets(const char *csv, ParsedCommand *cmd,
                                char *err_msg, size_t err_sz) {
    if (!csv || *csv == '\0') {
        snprintf(err_msg, err_sz, "Missing recipient username(s)");
        return false;
    }
    if (proto_has_forbidden_chars(csv)) {
        snprintf(err_msg, err_sz, "Recipients contain forbidden character");
        return false;
    }

    char buf[1024];
    if (strlen(csv) >= sizeof(buf)) {
        snprintf(err_msg, err_sz, "Recipient list too long");
        return false;
    }
    strcpy(buf, csv);

    cmd->target_count = 0;
    char *p = buf;
    while (1) {
        char *comma = strchr(p, ',');
        if (comma) {
            *comma = '\0';
        }
        if (*p == '\0') {
            snprintf(err_msg, err_sz, "Empty username in recipient list");
            return false;
        }
        if (strlen(p) >= PROTO_USER_CAP) {
            snprintf(err_msg, err_sz, "Recipient username too long");
            return false;
        }
        if (cmd->target_count >= PROTO_MAX_SHARE_USERS) {
            snprintf(err_msg, err_sz, "Too many recipients (max %d)", PROTO_MAX_SHARE_USERS);
            return false;
        }
        /* Loại bỏ trùng lặp ngay trong cùng 1 lệnh SHARE */
        bool dup = false;
        for (int i = 0; i < cmd->target_count; ++i) {
            if (strcmp(cmd->targets[i], p) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            strcpy(cmd->targets[cmd->target_count++], p);
        }

        if (!comma) {
            break;
        }
        p = comma + 1;
    }
    return cmd->target_count > 0;
}

bool proto_parse_line(const char *line, ParsedCommand *cmd, char *err_msg, size_t err_sz) {
    if (!cmd || !err_msg || err_sz == 0) {
        return false;
    }
    memset(cmd, 0, sizeof(*cmd));
    err_msg[0] = '\0';

    if (!line) {
        cmd->type = CMD_EMPTY;
        return true;
    }

    const char *p = skip_spaces(line);
    if (*p == '\0') {
        cmd->type = CMD_EMPTY;
        return true;
    }

    /* Tách tên lệnh đầu dòng */
    size_t cmd_len = 0;
    while (p[cmd_len] != '\0' && p[cmd_len] != ' ' && p[cmd_len] != '\t') {
        cmd_len++;
    }
    if (cmd_len >= sizeof(cmd->raw_cmd)) {
        cmd->type = CMD_UNKNOWN;
        snprintf(err_msg, err_sz, "Command name too long");
        return false;
    }
    memcpy(cmd->raw_cmd, p, cmd_len);
    cmd->raw_cmd[cmd_len] = '\0';

    const char *rest = skip_spaces(p + cmd_len);

    char arg_buf[1024];
    char *args[8];

    /* Nhóm lệnh Tài khoản */
    if (strcasecmp(cmd->raw_cmd, "REGISTER") == 0) {
        cmd->type = CMD_REGISTER;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 2);
        if (n != 2) {
            snprintf(err_msg, err_sz, "Usage: REGISTER <user> <pass>");
            return false;
        }
        return copy_bounded(cmd->username, sizeof(cmd->username), args[0], "username", err_msg, err_sz) &&
               copy_bounded(cmd->password, sizeof(cmd->password), args[1], "password", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "LOGIN") == 0) {
        cmd->type = CMD_LOGIN;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 2);
        if (n != 2) {
            snprintf(err_msg, err_sz, "Usage: LOGIN <user> <pass>");
            return false;
        }
        return copy_bounded(cmd->username, sizeof(cmd->username), args[0], "username", err_msg, err_sz) &&
               copy_bounded(cmd->password, sizeof(cmd->password), args[1], "password", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "LOGOUT") == 0) {
        cmd->type = CMD_LOGOUT;
        if (*rest != '\0') {
            snprintf(err_msg, err_sz, "Usage: LOGOUT");
            return false;
        }
        return true;
    }

    if (strcasecmp(cmd->raw_cmd, "CHANGE_PASS") == 0) {
        cmd->type = CMD_CHANGE_PASS;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 2);
        if (n != 2) {
            snprintf(err_msg, err_sz, "Usage: CHANGE_PASS <old> <new>");
            return false;
        }
        return copy_bounded(cmd->password, sizeof(cmd->password), args[0], "old password", err_msg, err_sz) &&
               copy_bounded(cmd->new_password, sizeof(cmd->new_password), args[1], "new password", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "WHOAMI") == 0) {
        cmd->type = CMD_WHOAMI;
        if (*rest != '\0') {
            snprintf(err_msg, err_sz, "Usage: WHOAMI");
            return false;
        }
        return true;
    }

    /* Nhóm lệnh Địa điểm */
    if (strcasecmp(cmd->raw_cmd, "CATEGORIES") == 0) {
        cmd->type = CMD_CATEGORIES;
        if (*rest != '\0') {
            snprintf(err_msg, err_sz, "Usage: CATEGORIES");
            return false;
        }
        return true;
    }

    if (strcasecmp(cmd->raw_cmd, "ADD_PLACE") == 0) {
        cmd->type = CMD_ADD_PLACE;
        char *fields[4];
        int n = split_pipe_fields(rest, arg_buf, sizeof(arg_buf), fields, 4);
        if (n != 4) {
            snprintf(err_msg, err_sz, "Usage: ADD_PLACE <name>|<category>|<address>|<note>");
            return false;
        }
        for (int i = 0; i < 4; ++i) {
            trim_inplace(fields[i]);
        }
        if (fields[0][0] == '\0' || fields[1][0] == '\0' || fields[2][0] == '\0') {
            snprintf(err_msg, err_sz, "Name, category and address must not be empty");
            return false;
        }
        return copy_bounded(cmd->name, sizeof(cmd->name), fields[0], "name", err_msg, err_sz) &&
               copy_bounded(cmd->category, sizeof(cmd->category), fields[1], "category", err_msg, err_sz) &&
               copy_bounded(cmd->address, sizeof(cmd->address), fields[2], "address", err_msg, err_sz) &&
               copy_bounded(cmd->note, sizeof(cmd->note), fields[3], "note", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "LIST_PLACES") == 0) {
        cmd->type = CMD_LIST_PLACES;
        if (strlen(rest) >= sizeof(cmd->category)) {
            snprintf(err_msg, err_sz, "Category filter too long");
            return false;
        }
        strcpy(cmd->category, rest);
        trim_inplace(cmd->category);
        if (proto_has_forbidden_chars(cmd->category)) {
            snprintf(err_msg, err_sz, "Category contains forbidden character");
            return false;
        }
        return true;
    }

    if (strcasecmp(cmd->raw_cmd, "EDIT_PLACE") == 0) {
        cmd->type = CMD_EDIT_PLACE;
        char *fields[5];
        int n = split_pipe_fields(rest, arg_buf, sizeof(arg_buf), fields, 5);
        if (n != 5) {
            snprintf(err_msg, err_sz, "Usage: EDIT_PLACE <id>|<name>|<category>|<address>|<note>");
            return false;
        }
        for (int i = 0; i < 5; ++i) {
            trim_inplace(fields[i]);
        }
        if (!proto_parse_positive_int(fields[0], &cmd->id)) {
            snprintf(err_msg, err_sz, "Invalid place id");
            return false;
        }
        if (fields[1][0] == '\0' || fields[2][0] == '\0' || fields[3][0] == '\0') {
            snprintf(err_msg, err_sz, "Name, category and address must not be empty");
            return false;
        }
        return copy_bounded(cmd->name, sizeof(cmd->name), fields[1], "name", err_msg, err_sz) &&
               copy_bounded(cmd->category, sizeof(cmd->category), fields[2], "category", err_msg, err_sz) &&
               copy_bounded(cmd->address, sizeof(cmd->address), fields[3], "address", err_msg, err_sz) &&
               copy_bounded(cmd->note, sizeof(cmd->note), fields[4], "note", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "DELETE_PLACE") == 0) {
        cmd->type = CMD_DELETE_PLACE;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 1);
        if (n != 1 || !proto_parse_positive_int(args[0], &cmd->id)) {
            snprintf(err_msg, err_sz, "Usage: DELETE_PLACE <id>");
            return false;
        }
        return true;
    }

    /* Nhóm lệnh Bạn bè */
    if (strcasecmp(cmd->raw_cmd, "FRIEND_ADD") == 0) {
        cmd->type = CMD_FRIEND_ADD;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 1);
        if (n != 1) {
            snprintf(err_msg, err_sz, "Usage: FRIEND_ADD <user>");
            return false;
        }
        return copy_bounded(cmd->username, sizeof(cmd->username), args[0], "username", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "FRIEND_REQUESTS") == 0) {
        cmd->type = CMD_FRIEND_REQUESTS;
        if (*rest != '\0') {
            snprintf(err_msg, err_sz, "Usage: FRIEND_REQUESTS");
            return false;
        }
        return true;
    }

    if (strcasecmp(cmd->raw_cmd, "FRIEND_ACCEPT") == 0) {
        cmd->type = CMD_FRIEND_ACCEPT;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 1);
        if (n != 1) {
            snprintf(err_msg, err_sz, "Usage: FRIEND_ACCEPT <user>");
            return false;
        }
        return copy_bounded(cmd->username, sizeof(cmd->username), args[0], "username", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "FRIEND_REJECT") == 0) {
        cmd->type = CMD_FRIEND_REJECT;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 1);
        if (n != 1) {
            snprintf(err_msg, err_sz, "Usage: FRIEND_REJECT <user>");
            return false;
        }
        return copy_bounded(cmd->username, sizeof(cmd->username), args[0], "username", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "FRIEND_REMOVE") == 0) {
        cmd->type = CMD_FRIEND_REMOVE;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 1);
        if (n != 1) {
            snprintf(err_msg, err_sz, "Usage: FRIEND_REMOVE <user>");
            return false;
        }
        return copy_bounded(cmd->username, sizeof(cmd->username), args[0], "username", err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "FRIEND_LIST") == 0) {
        cmd->type = CMD_FRIEND_LIST;
        if (*rest != '\0') {
            snprintf(err_msg, err_sz, "Usage: FRIEND_LIST");
            return false;
        }
        return true;
    }

    /* Nhóm lệnh Chia sẻ */
    if (strcasecmp(cmd->raw_cmd, "SHARE") == 0) {
        cmd->type = CMD_SHARE;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 2);
        if (n != 2 || !proto_parse_positive_int(args[0], &cmd->id)) {
            snprintf(err_msg, err_sz, "Usage: SHARE <place_id> <user1>[,<user2>...]");
            return false;
        }
        return parse_share_targets(args[1], cmd, err_msg, err_sz);
    }

    if (strcasecmp(cmd->raw_cmd, "SHARED_INBOX") == 0) {
        cmd->type = CMD_SHARED_INBOX;
        if (*rest != '\0') {
            snprintf(err_msg, err_sz, "Usage: SHARED_INBOX");
            return false;
        }
        return true;
    }

    if (strcasecmp(cmd->raw_cmd, "SHARE_SAVE") == 0) {
        cmd->type = CMD_SHARE_SAVE;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 1);
        if (n != 1 || !proto_parse_positive_int(args[0], &cmd->id)) {
            snprintf(err_msg, err_sz, "Usage: SHARE_SAVE <share_id>");
            return false;
        }
        return true;
    }

    if (strcasecmp(cmd->raw_cmd, "SHARE_DISMISS") == 0) {
        cmd->type = CMD_SHARE_DISMISS;
        int n = split_whitespace_args(rest, arg_buf, sizeof(arg_buf), args, 1);
        if (n != 1 || !proto_parse_positive_int(args[0], &cmd->id)) {
            snprintf(err_msg, err_sz, "Usage: SHARE_DISMISS <share_id>");
            return false;
        }
        return true;
    }

    cmd->type = CMD_UNKNOWN;
    snprintf(err_msg, err_sz, "Unknown command: %s", cmd->raw_cmd);
    return false;
}
