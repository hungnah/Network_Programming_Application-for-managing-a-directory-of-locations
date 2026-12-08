#include "net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int net_set_nonblocking(int fd) {
    /* Chương 7: Đặt socket non-blocking để tránh treo khi dùng với poll() */
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return -1;
    }
    return 0;
}

int net_create_listen_socket(uint16_t port) {
    /* Chương 3: Tạo TCP socket, thiết lập địa chỉ và chuyển byte order bằng htons/htonl */
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }

    int opt = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt(SO_REUSEADDR)");
        close(fd);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(fd);
        return -1;
    }

    if (listen(fd, 128) < 0) {
        perror("listen");
        close(fd);
        return -1;
    }

    if (net_set_nonblocking(fd) < 0) {
        perror("fcntl(O_NONBLOCK)");
        close(fd);
        return -1;
    }

    return fd;
}

int net_server_init(NetServer *srv, uint16_t port) {
    if (!srv) {
        return -1;
    }
    memset(srv, 0, sizeof(*srv));

    srv->listen_fd = net_create_listen_socket(port);
    if (srv->listen_fd < 0) {
        return -1;
    }

    /* Chương 2: Cấp phát động mảng pollfd và danh sách client bằng calloc/malloc */
    srv->capacity = NET_INIT_CAPACITY;
    srv->pfds = calloc(srv->capacity, sizeof(struct pollfd));
    srv->clients = calloc(srv->capacity, sizeof(ClientConn *));
    if (!srv->pfds || !srv->clients) {
        free(srv->pfds);
        free(srv->clients);
        close(srv->listen_fd);
        srv->listen_fd = -1;
        return -1;
    }

    srv->pfds[0].fd = srv->listen_fd;
    srv->pfds[0].events = POLLIN;
    srv->pfds[0].revents = 0;
    srv->clients[0] = NULL;
    srv->nfds = 1;

    return 0;
}

void net_server_free(NetServer *srv) {
    if (!srv) {
        return;
    }
    for (size_t i = 1; i < srv->nfds; ++i) {
        if (srv->clients[i]) {
            if (srv->clients[i]->fd >= 0) {
                close(srv->clients[i]->fd);
            }
            free(srv->clients[i]->send_buf);
            free(srv->clients[i]);
        }
    }
    if (srv->listen_fd >= 0) {
        close(srv->listen_fd);
        srv->listen_fd = -1;
    }
    free(srv->pfds);
    free(srv->clients);
    srv->pfds = NULL;
    srv->clients = NULL;
    srv->nfds = 0;
    srv->capacity = 0;
}

static int net_ensure_capacity(NetServer *srv) {
    if (srv->nfds < srv->capacity) {
        return 0;
    }
    /* Chương 2: Mở rộng động bằng realloc khi số lượng client vượt dung lượng hiện tại */
    size_t new_cap = srv->capacity * 2;
    struct pollfd *new_pfds = realloc(srv->pfds, new_cap * sizeof(struct pollfd));
    if (!new_pfds) {
        return -1;
    }
    srv->pfds = new_pfds;

    ClientConn **new_clients = realloc(srv->clients, new_cap * sizeof(ClientConn *));
    if (!new_clients) {
        return -1;
    }
    srv->clients = new_clients;
    srv->capacity = new_cap;
    return 0;
}

int net_send_all(int fd, const char *data, size_t len, size_t *sent_out, bool *would_block) {
    /*
     * Chương 4 & 7: Gửi dữ liệu trên TCP non-blocking socket.
     * Xử lý gửi một phần (partial send), ngắt hệ thống (EINTR) và EAGAIN/EWOULDBLOCK.
     */
    size_t total = 0;
    if (would_block) {
        *would_block = false;
    }

    while (total < len) {
        ssize_t n = send(fd, data + total, len - total, 0);
        if (n > 0) {
            total += (size_t)n;
        } else if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (would_block) {
                    *would_block = true;
                }
                break;
            }
            if (sent_out) {
                *sent_out = total;
            }
            return -1;
        } else {
            break;
        }
    }

    if (sent_out) {
        *sent_out = total;
    }
    return 0;
}

static int client_append_send_buf(ClientConn *client, const char *data, size_t len) {
    if (len == 0) {
        return 0;
    }
    size_t needed = client->send_len + len;
    if (needed > client->send_cap) {
        size_t new_cap = client->send_cap == 0 ? 2048 : client->send_cap;
        while (new_cap < needed) {
            new_cap *= 2;
        }
        char *new_buf = realloc(client->send_buf, new_cap);
        if (!new_buf) {
            return -1;
        }
        client->send_buf = new_buf;
        client->send_cap = new_cap;
    }
    memcpy(client->send_buf + client->send_len, data, len);
    client->send_len += len;
    return 0;
}

int net_queue_send(NetServer *srv, ClientConn *client, const char *data, size_t len) {
    if (!srv || !client || !data || len == 0) {
        return 0;
    }
    if (client->fatal_error) {
        return -1;
    }

    size_t sent = 0;
    bool would_block = false;

    /* Nếu hàng đợi gửi đang trống thì thử gửi trực tiếp để giảm độ trễ */
    if (client->send_len == 0) {
        if (net_send_all(client->fd, data, len, &sent, &would_block) < 0) {
            client->fatal_error = true;
            return -1;
        }
        if (sent == len) {
            return 0;
        }
    }

    /* Phần chưa gửi hết đưa vào send_buf và bật cờ POLLOUT để poll() thông báo khi gửi tiếp được */
    if (client_append_send_buf(client, data + sent, len - sent) < 0) {
        client->fatal_error = true;
        return -1;
    }
    srv->pfds[client->poll_idx].events |= POLLOUT;
    return 0;
}

int net_send_line(NetServer *srv, ClientConn *client, const char *fmt, ...) {
    char stack_buf[2048];
    va_list args;
    va_list args_copy;

    va_start(args, fmt);
    va_copy(args_copy, args);
    int n = vsnprintf(stack_buf, sizeof(stack_buf), fmt, args);
    va_end(args);

    if (n < 0) {
        va_end(args_copy);
        return -1;
    }

    if ((size_t)n + 1 < sizeof(stack_buf)) {
        va_end(args_copy);
        size_t len = (size_t)n;
        if (len == 0 || stack_buf[len - 1] != '\n') {
            stack_buf[len++] = '\n';
            stack_buf[len] = '\0';
        }
        return net_queue_send(srv, client, stack_buf, len);
    }

    /* Nếu thông điệp dài hơn 2048 byte thì cấp phát động đủ kích thước */
    size_t alloc_sz = (size_t)n + 2;
    char *dyn_buf = malloc(alloc_sz);
    if (!dyn_buf) {
        va_end(args_copy);
        return -1;
    }
    vsnprintf(dyn_buf, alloc_sz, fmt, args_copy);
    va_end(args_copy);

    size_t len = (size_t)n;
    if (len == 0 || dyn_buf[len - 1] != '\n') {
        dyn_buf[len++] = '\n';
        dyn_buf[len] = '\0';
    }
    int rc = net_queue_send(srv, client, dyn_buf, len);
    free(dyn_buf);
    return rc;
}

int net_flush_send(NetServer *srv, ClientConn *client) {
    if (!srv || !client || client->send_len == 0) {
        return 0;
    }

    size_t sent = 0;
    bool would_block = false;
    if (net_send_all(client->fd, client->send_buf, client->send_len, &sent, &would_block) < 0) {
        client->fatal_error = true;
        return -1;
    }

    if (sent > 0) {
        size_t rem = client->send_len - sent;
        if (rem > 0) {
            memmove(client->send_buf, client->send_buf + sent, rem);
        }
        client->send_len = rem;
    }

    if (client->send_len == 0) {
        /* Đã gửi sạch hàng đợi -> tắt POLLOUT để tránh poll() báo liên tục (busy loop) */
        srv->pfds[client->poll_idx].events &= ~POLLOUT;
    }
    return 0;
}

void net_accept_clients(NetServer *srv, NetAcceptCallback on_accept, void *ctx) {
    /* Chương 3 & 7: Lặp accept() trên listen_fd non-blocking cho tới khi EAGAIN */
    while (1) {
        struct sockaddr_in cli_addr;
        socklen_t addr_len = sizeof(cli_addr);
        int cli_fd = accept(srv->listen_fd, (struct sockaddr *)&cli_addr, &addr_len);
        if (cli_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            perror("accept");
            break;
        }

        if (net_set_nonblocking(cli_fd) < 0) {
            close(cli_fd);
            continue;
        }

        if (net_ensure_capacity(srv) < 0) {
            const char *msg = "ERR 500 Server out of memory\n";
            size_t dummy = 0;
            net_send_all(cli_fd, msg, strlen(msg), &dummy, NULL);
            close(cli_fd);
            continue;
        }

        ClientConn *c = calloc(1, sizeof(ClientConn));
        if (!c) {
            close(cli_fd);
            continue;
        }
        c->fd = cli_fd;
        c->poll_idx = srv->nfds;
        if (!inet_ntop(AF_INET, &cli_addr.sin_addr, c->ip, sizeof(c->ip))) {
            snprintf(c->ip, sizeof(c->ip), "0.0.0.0");
        }
        c->port = ntohs(cli_addr.sin_port);
        c->last_active = time(NULL);

        srv->pfds[srv->nfds].fd = cli_fd;
        srv->pfds[srv->nfds].events = POLLIN;
        srv->pfds[srv->nfds].revents = 0;
        srv->clients[srv->nfds] = c;
        srv->nfds++;

        if (on_accept) {
            on_accept(srv, c, ctx);
        }
    }
}

void net_read_client(NetServer *srv,
                     ClientConn *client,
                     NetLineCallback on_line,
                     NetDisconnectCallback on_disc,
                     void *ctx) {
    /*
     * Chương 4 & 7: Đọc byte stream từ TCP socket non-blocking.
     * Gom dữ liệu vào recv_buf để xử lý:
     *   - Một lần recv() nhận nửa dòng (partial recv)
     *   - Một lần recv() nhận nhiều dòng nối tiếp
     *   - Dòng vượt quá 1024 byte (trả lỗi 400 và đóng kết nối)
     */
    while (!client->close_after_send && !client->fatal_error) {
        size_t space = sizeof(client->recv_buf) - client->recv_len;
        if (space == 0) {
            /* Không thể xảy ra vì giới hạn 1024 < 4096, nhưng phòng thủ an toàn */
            client->recv_len = 0;
            net_send_line(srv, client, "ERR 400 Line too long (max 1024 bytes)");
            client->close_after_send = true;
            break;
        }

        ssize_t n = recv(client->fd, client->recv_buf + client->recv_len, space, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            client->fatal_error = true;
            net_remove_client(srv, client->poll_idx, "Connection reset/read error", on_disc, ctx);
            return;
        }
        if (n == 0) {
            /* recv() == 0: client đã đóng kết nối phía ghi (FIN) */
            net_remove_client(srv, client->poll_idx, "Client closed connection", on_disc, ctx);
            return;
        }

        client->recv_len += (size_t)n;
        client->last_active = time(NULL);

        /* Tách từng dòng hoàn chỉnh kết thúc bằng '\n' */
        while (!client->close_after_send && !client->fatal_error) {
            char *nl = memchr(client->recv_buf, '\n', client->recv_len);
            if (!nl) {
                break;
            }
            size_t line_len = (size_t)(nl - client->recv_buf) + 1;
            if (line_len > NET_MAX_LINE_LEN) {
                net_send_line(srv, client, "ERR 400 Line too long (max 1024 bytes)");
                client->close_after_send = true;
                client->recv_len = 0;
                break;
            }

            char line[NET_MAX_LINE_LEN + 1];
            size_t copy_len = line_len - 1; /* Bỏ '\n' */
            if (copy_len > 0 && client->recv_buf[copy_len - 1] == '\r') {
                copy_len--; /* Bỏ '\r' nếu client gửi CRLF */
            }
            memcpy(line, client->recv_buf, copy_len);
            line[copy_len] = '\0';

            size_t rem = client->recv_len - line_len;
            if (rem > 0) {
                memmove(client->recv_buf, client->recv_buf + line_len, rem);
            }
            client->recv_len = rem;

            if (on_line) {
                on_line(srv, client, line, ctx);
            }
        }

        /* Nếu chưa thấy '\n' mà độ dài tích lũy đã đạt >= 1024 byte -> dòng chắc chắn quá dài */
        if (!client->close_after_send && !client->fatal_error &&
            client->recv_len >= NET_MAX_LINE_LEN) {
            net_send_line(srv, client, "ERR 400 Line too long (max 1024 bytes)");
            client->close_after_send = true;
            client->recv_len = 0;
            break;
        }
    }

    if ((client->close_after_send && client->send_len == 0) || client->fatal_error) {
        const char *reason = client->fatal_error ? "Socket write error" : "Closed after error";
        net_remove_client(srv, client->poll_idx, reason, on_disc, ctx);
    }
}

void net_remove_client(NetServer *srv,
                       size_t poll_idx,
                       const char *reason,
                       NetDisconnectCallback on_disc,
                       void *ctx) {
    if (!srv || poll_idx == 0 || poll_idx >= srv->nfds) {
        return;
    }

    ClientConn *c = srv->clients[poll_idx];
    if (on_disc && c) {
        on_disc(srv, c, reason ? reason : "Disconnected", ctx);
    }

    if (c) {
        if (c->fd >= 0) {
            close(c->fd);
        }
        free(c->send_buf);
        free(c);
    }

    size_t last = srv->nfds - 1;
    if (poll_idx != last) {
        srv->pfds[poll_idx] = srv->pfds[last];
        srv->clients[poll_idx] = srv->clients[last];
        if (srv->clients[poll_idx]) {
            srv->clients[poll_idx]->poll_idx = poll_idx;
        }
    }
    srv->pfds[last].fd = -1;
    srv->pfds[last].events = 0;
    srv->pfds[last].revents = 0;
    srv->clients[last] = NULL;
    srv->nfds--;
}
