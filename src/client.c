#include "net.h"
#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define CLIENT_SEND_CAP 8192
#define CLIENT_RECV_CAP 8192
#define CMD_QUEUE_CAP 64

typedef enum {
    RESP_SIMPLE = 0,
    RESP_LIST_CATEGORIES,
    RESP_LIST_PLACES,
    RESP_LIST_FRIEND_REQS,
    RESP_LIST_FRIENDS,
    RESP_LIST_INBOX
} ExpectedRespKind;

typedef struct {
    int fd;
    char recv_buf[CLIENT_RECV_CAP];
    size_t recv_len;
    char stdin_buf[CLIENT_RECV_CAP];
    size_t stdin_len;

    char send_buf[CLIENT_SEND_CAP];
    size_t send_len;

    ExpectedRespKind cmd_queue[CMD_QUEUE_CAP];
    size_t q_head;
    size_t q_tail;
    size_t q_count;

    int remaining_list_lines;
    ExpectedRespKind active_list_kind;

    bool stdin_eof;
    bool server_closed;
} ClientState;

static void print_help(void) {
    printf("\n=== HƯỚNG DẪN LỆNH ===\n");
    printf("Tài khoản:\n");
    printf("  REGISTER <user> <pass>\n");
    printf("  LOGIN <user> <pass>\n");
    printf("  LOGOUT\n");
    printf("  CHANGE_PASS <old> <new>\n");
    printf("  WHOAMI\n");
    printf("Địa điểm:\n");
    printf("  CATEGORIES\n");
    printf("  ADD_PLACE <tên>|<danh mục>|<địa chỉ>|<ghi chú>\n");
    printf("  LIST_PLACES [danh mục]\n");
    printf("  EDIT_PLACE <id>|<tên>|<danh mục>|<địa chỉ>|<ghi chú>\n");
    printf("  DELETE_PLACE <id>\n");
    printf("Bạn bè:\n");
    printf("  FRIEND_ADD <user>\n");
    printf("  FRIEND_REQUESTS\n");
    printf("  FRIEND_ACCEPT <user>\n");
    printf("  FRIEND_REJECT <user>\n");
    printf("  FRIEND_REMOVE <user>\n");
    printf("  FRIEND_LIST\n");
    printf("Chia sẻ:\n");
    printf("  SHARE <place_id> <user1>[,<user2>...]\n");
    printf("  SHARED_INBOX\n");
    printf("  SHARE_SAVE <share_id>\n");
    printf("  SHARE_DISMISS <share_id>\n");
    printf("Khác (cục bộ): HELP, QUIT\n\n");
}

static ExpectedRespKind classify_command(const char *line) {
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    char cmd[32];
    size_t i = 0;
    while (line[i] != '\0' && line[i] != ' ' && line[i] != '\t' && i + 1 < sizeof(cmd)) {
        cmd[i] = line[i];
        i++;
    }
    cmd[i] = '\0';

    if (strcasecmp(cmd, "CATEGORIES") == 0) return RESP_LIST_CATEGORIES;
    if (strcasecmp(cmd, "LIST_PLACES") == 0) return RESP_LIST_PLACES;
    if (strcasecmp(cmd, "FRIEND_REQUESTS") == 0) return RESP_LIST_FRIEND_REQS;
    if (strcasecmp(cmd, "FRIEND_LIST") == 0) return RESP_LIST_FRIENDS;
    if (strcasecmp(cmd, "SHARED_INBOX") == 0) return RESP_LIST_INBOX;
    return RESP_SIMPLE;
}

static void queue_push(ClientState *st, ExpectedRespKind kind) {
    if (st->q_count >= CMD_QUEUE_CAP) {
        return;
    }
    st->cmd_queue[st->q_tail] = kind;
    st->q_tail = (st->q_tail + 1) % CMD_QUEUE_CAP;
    st->q_count++;
}

static ExpectedRespKind queue_pop(ClientState *st) {
    if (st->q_count == 0) {
        return RESP_SIMPLE;
    }
    ExpectedRespKind k = st->cmd_queue[st->q_head];
    st->q_head = (st->q_head + 1) % CMD_QUEUE_CAP;
    st->q_count--;
    return k;
}

static int connect_to_server(const char *host, const char *port_str) {
    /* Chương 3: Dùng getaddrinfo / connect kết nối tới server TCP */
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int gai = getaddrinfo(host, port_str, &hints, &res);
    if (gai != 0) {
        fprintf(stderr, "getaddrinfo(%s:%s): %s\n", host, port_str, gai_strerror(gai));
        return -1;
    }

    int fd = -1;
    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0) {
        perror("connect");
        return -1;
    }
    if (net_set_nonblocking(fd) < 0) {
        perror("fcntl(O_NONBLOCK)");
        close(fd);
        return -1;
    }
    return fd;
}

static int split_pipe(char *line, char *fields[], int max_fields) {
    int count = 0;
    char *p = line;
    while (count < max_fields) {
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

static void print_list_item(ExpectedRespKind kind, char *line) {
    char *f[8];
    if (kind == RESP_LIST_PLACES) {
        int n = split_pipe(line, f, 6);
        if (n == 6) {
            const char *src = f[5];
            char tag[96];
            if (strncmp(src, "SHARED:", 7) == 0) {
                snprintf(tag, sizeof(tag), "[Bạn bè: %s chia sẻ]", src + 7);
            } else {
                snprintf(tag, sizeof(tag), "[Của tôi]");
            }
            printf("  #%s | %s | %s | %s | Ghi chú: %s | %s\n",
                   f[0], f[1], f[2], f[3], f[4][0] ? f[4] : "-", tag);
        } else {
            printf("  %s\n", line);
        }
    } else if (kind == RESP_LIST_INBOX) {
        int n = split_pipe(line, f, 6);
        if (n == 6) {
            printf("  [Share #%s] Từ: %s | %s (%s) - %s | Ghi chú: %s\n",
                   f[0], f[1], f[2], f[3], f[4], f[5][0] ? f[5] : "-");
        } else {
            printf("  %s\n", line);
        }
    } else if (kind == RESP_LIST_FRIENDS) {
        int n = split_pipe(line, f, 2);
        if (n == 2) {
            printf("  - %s [%s]\n", f[0], f[1]);
        } else {
            printf("  %s\n", line);
        }
    } else if (kind == RESP_LIST_FRIEND_REQS) {
        printf("  - Lời mời kết bạn từ: %s\n", line);
    } else {
        printf("  - %s\n", line);
    }
}

static void handle_server_line(ClientState *st, char *line) {
    /* Xử lý thông báo đẩy từ server (EVT) ngay cả khi chưa nhận phản hồi lệnh */
    if (strncmp(line, "EVT ", 4) == 0) {
        if (strncmp(line + 4, "SHARE_PENDING ", 14) == 0) {
            printf("\n[THÔNG BÁO] Bạn có %s địa điểm mới được bạn bè chia sẻ! Gõ SHARED_INBOX để xem.\n",
                   line + 18);
        } else if (strncmp(line + 4, "TIMEOUT", 7) == 0) {
            printf("\n[HỆ THỐNG] %s\n", line + 4);
        } else {
            printf("\n[SỰ KIỆN] %s\n", line + 4);
        }
        fflush(stdout);
        return;
    }

    if (st->remaining_list_lines > 0) {
        print_list_item(st->active_list_kind, line);
        st->remaining_list_lines--;
        fflush(stdout);
        return;
    }

    ExpectedRespKind kind = queue_pop(st);
    if (strncmp(line, "OK ", 3) == 0 && kind != RESP_SIMPLE) {
        int count = 0;
        if (proto_parse_positive_int(line + 3, &count)) {
            printf("%s (Tổng: %d)\n", line, count);
            st->remaining_list_lines = count;
            st->active_list_kind = kind;
        } else if (strcmp(line + 3, "0") == 0) {
            printf("OK 0 (Danh sách trống)\n");
        } else {
            printf("%s\n", line);
        }
    } else {
        printf("%s\n", line);
    }
    fflush(stdout);
}

static int queue_client_send(ClientState *st, struct pollfd *sock_pfd, const char *data, size_t len) {
    size_t sent = 0;
    if (st->send_len == 0) {
        bool wb = false;
        if (net_send_all(st->fd, data, len, &sent, &wb) < 0) {
            return -1;
        }
        if (sent == len) {
            return 0;
        }
    }
    size_t rem = len - sent;
    if (st->send_len + rem > sizeof(st->send_buf)) {
        fprintf(stderr, "Client send buffer full\n");
        return -1;
    }
    memcpy(st->send_buf + st->send_len, data + sent, rem);
    st->send_len += rem;
    sock_pfd->events |= POLLOUT;
    return 0;
}

static void handle_stdin_line(ClientState *st, struct pollfd *sock_pfd, const char *line) {
    const char *p = line;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == '\0') {
        return;
    }
    if (strcasecmp(p, "HELP") == 0 || strcasecmp(p, "/help") == 0) {
        print_help();
        return;
    }
    if (strcasecmp(p, "QUIT") == 0 || strcasecmp(p, "EXIT") == 0) {
        st->stdin_eof = true;
        return;
    }

    char out[NET_MAX_LINE_LEN + 2];
    size_t len = strlen(line);
    if (len + 1 > NET_MAX_LINE_LEN) {
        fprintf(stderr, "Lỗi cục bộ: Dòng lệnh vượt quá 1024 byte\n");
        return;
    }
    memcpy(out, line, len);
    out[len++] = '\n';
    out[len] = '\0';

    queue_push(st, classify_command(p));
    if (queue_client_send(st, sock_pfd, out, len) < 0) {
        st->server_closed = true;
    }
}

static void read_from_server(ClientState *st) {
    while (1) {
        size_t space = sizeof(st->recv_buf) - st->recv_len;
        if (space == 0) {
            st->recv_len = 0;
            space = sizeof(st->recv_buf);
        }
        ssize_t n = recv(st->fd, st->recv_buf + st->recv_len, space, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            perror("recv");
            st->server_closed = true;
            return;
        }
        if (n == 0) {
            printf("\n[HỆ THỐNG] Server đã đóng kết nối.\n");
            st->server_closed = true;
            return;
        }
        st->recv_len += (size_t)n;

        while (1) {
            char *nl = memchr(st->recv_buf, '\n', st->recv_len);
            if (!nl) {
                break;
            }
            size_t line_len = (size_t)(nl - st->recv_buf) + 1;
            char line[CLIENT_RECV_CAP];
            size_t copy_len = line_len - 1;
            if (copy_len > 0 && st->recv_buf[copy_len - 1] == '\r') {
                copy_len--;
            }
            memcpy(line, st->recv_buf, copy_len);
            line[copy_len] = '\0';

            size_t rem = st->recv_len - line_len;
            if (rem > 0) {
                memmove(st->recv_buf, st->recv_buf + line_len, rem);
            }
            st->recv_len = rem;

            handle_server_line(st, line);
        }
    }
}

static void read_from_stdin(ClientState *st, struct pollfd *pfds) {
    char tmp[1024];
    ssize_t n = read(STDIN_FILENO, tmp, sizeof(tmp));
    if (n < 0) {
        if (errno == EINTR) {
            return;
        }
        st->stdin_eof = true;
        pfds[0].fd = -1;
        return;
    }
    if (n == 0) {
        /* Xử lý phần còn lại chưa có '\n' trước khi đóng stdin (khi dùng pipe) */
        if (st->stdin_len > 0) {
            st->stdin_buf[st->stdin_len] = '\0';
            handle_stdin_line(st, &pfds[1], st->stdin_buf);
            st->stdin_len = 0;
        }
        st->stdin_eof = true;
        pfds[0].fd = -1;
        return;
    }

    if (st->stdin_len + (size_t)n >= sizeof(st->stdin_buf)) {
        fprintf(stderr, "Lỗi cục bộ: Dữ liệu nhập quá dài\n");
        st->stdin_len = 0;
        return;
    }
    memcpy(st->stdin_buf + st->stdin_len, tmp, (size_t)n);
    st->stdin_len += (size_t)n;

    while (!st->server_closed && !st->stdin_eof) {
        char *nl = memchr(st->stdin_buf, '\n', st->stdin_len);
        if (!nl) {
            break;
        }
        size_t line_len = (size_t)(nl - st->stdin_buf) + 1;
        char line[CLIENT_RECV_CAP];
        size_t copy_len = line_len - 1;
        if (copy_len > 0 && st->stdin_buf[copy_len - 1] == '\r') {
            copy_len--;
        }
        memcpy(line, st->stdin_buf, copy_len);
        line[copy_len] = '\0';

        size_t rem = st->stdin_len - line_len;
        if (rem > 0) {
            memmove(st->stdin_buf, st->stdin_buf + line_len, rem);
        }
        st->stdin_len = rem;

        handle_stdin_line(st, &pfds[1], line);
    }
    if (st->stdin_eof) {
        pfds[0].fd = -1;
    }
}

int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <server_ip> <port>\n", argv[0]);
        return 1;
    }
    int port_int = 0;
    if (!proto_parse_positive_int(argv[2], &port_int) || port_int > 65535) {
        fprintf(stderr, "Invalid port: %s\n", argv[2]);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);

    ClientState st;
    memset(&st, 0, sizeof(st));
    st.fd = connect_to_server(argv[1], argv[2]);
    if (st.fd < 0) {
        return 1;
    }

    printf("Đã kết nối tới %s:%s. Gõ HELP để xem danh sách lệnh, QUIT để thoát.\n",
           argv[1], argv[2]);

    /*
     * Chương 7: Client dùng poll() theo dõi đồng thời STDIN_FILENO và socket.
     * Nhờ đó nhận và hiển thị ngay thông báo đẩy (EVT) từ server dù chưa gõ lệnh.
     */
    struct pollfd pfds[2];
    pfds[0].fd = STDIN_FILENO;
    pfds[0].events = POLLIN;
    pfds[1].fd = st.fd;
    pfds[1].events = POLLIN;

    while (!st.server_closed) {
        /* Khi stdin đã EOF (chạy script pipe), thoát ngay khi đã nhận hết phản hồi chờ */
        if (st.stdin_eof && st.q_count == 0 && st.remaining_list_lines == 0 && st.send_len == 0) {
            break;
        }

        int ready = poll(pfds, 2, 1000);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("poll");
            break;
        }
        if (ready == 0) {
            continue;
        }

        if (pfds[1].revents & POLLIN) {
            read_from_server(&st);
        }
        if (!st.server_closed && (pfds[1].revents & POLLOUT) && st.send_len > 0) {
            size_t sent = 0;
            if (net_send_all(st.fd, st.send_buf, st.send_len, &sent, NULL) < 0) {
                st.server_closed = true;
            } else if (sent > 0) {
                size_t rem = st.send_len - sent;
                if (rem > 0) {
                    memmove(st.send_buf, st.send_buf + sent, rem);
                }
                st.send_len = rem;
                if (st.send_len == 0) {
                    pfds[1].events &= ~POLLOUT;
                }
            }
        }
        if (!st.server_closed && (pfds[1].revents & (POLLERR | POLLHUP | POLLNVAL))) {
            st.server_closed = true;
        }

        if (!st.server_closed && pfds[0].fd >= 0 && (pfds[0].revents & (POLLIN | POLLHUP))) {
            read_from_stdin(&st, pfds);
        }
    }

    close(st.fd);
    return 0;
}
