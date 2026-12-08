#ifndef NET_H
#define NET_H

#include <netinet/in.h>
#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* Kích thước bộ đệm nhận cho mỗi client (Chương 4 & 7: xử lý byte stream TCP) */
#define NET_RECV_BUF_SIZE 4096
/* Giới hạn tối đa 1 dòng message theo giao thức (tính cả '\n') */
#define NET_MAX_LINE_LEN 1024
/* Dung lượng khởi tạo mảng pollfd/client (>= 64 client đồng thời) */
#define NET_INIT_CAPACITY 128

typedef struct NetServer NetServer;

/*
 * Cấu trúc trạng thái cho mỗi kết nối client.
 * Lưu trữ fd, địa chỉ IP:port, bộ đệm nhận/gửi, trạng thái phiên và thời điểm hoạt động cuối.
 */
typedef struct {
    int fd;
    size_t poll_idx;
    char ip[INET_ADDRSTRLEN];
    uint16_t port;

    /* Bộ đệm nhận (recv buffer) để ghép các mảnh dữ liệu TCP đến khi gặp '\n' */
    char recv_buf[NET_RECV_BUF_SIZE];
    size_t recv_len;

    /* Hàng đợi gửi (send buffer) cấp phát động khi send() bị partial send / EAGAIN */
    char *send_buf;
    size_t send_len;
    size_t send_cap;

    /* Thông tin phiên gắn với kết nối */
    bool logged_in;
    char username[32];
    time_t last_active;

    /* Đánh dấu đóng kết nối sau khi xả hết send_buf hoặc khi gặp lỗi nghiêm trọng */
    bool close_after_send;
    bool fatal_error;
} ClientConn;

typedef void (*NetAcceptCallback)(NetServer *srv, ClientConn *client, void *ctx);
typedef void (*NetLineCallback)(NetServer *srv, ClientConn *client, const char *line, void *ctx);
typedef void (*NetDisconnectCallback)(NetServer *srv, ClientConn *client, const char *reason, void *ctx);

/*
 * Cấu trúc quản lý server I/O multiplexing dùng poll() (Chương 7).
 * pfds[0] luôn là socket lắng nghe (listen_fd); pfds[1..nfds-1] tương ứng clients[1..nfds-1].
 */
struct NetServer {
    int listen_fd;
    struct pollfd *pfds;
    ClientConn **clients;
    size_t nfds;
    size_t capacity;
};

/* Thiết lập file descriptor ở chế độ non-blocking bằng fcntl(O_NONBLOCK) */
int net_set_nonblocking(int fd);

/* Tạo TCP socket lắng nghe trên cổng port (bind + listen + SO_REUSEADDR) */
int net_create_listen_socket(uint16_t port);

/* Khởi tạo NetServer với cấp phát động cho >= 64 client */
int net_server_init(NetServer *srv, uint16_t port);

/* Giải phóng toàn bộ tài nguyên của NetServer */
void net_server_free(NetServer *srv);

/* Hàm gửi xử lý partial send, EINTR và EAGAIN/EWOULDBLOCK */
int net_send_all(int fd, const char *data, size_t len, size_t *sent_out, bool *would_block);

/* Đưa dữ liệu vào gửi ngay hoặc đẩy phần dư vào send_buf và bật POLLOUT */
int net_queue_send(NetServer *srv, ClientConn *client, const char *data, size_t len);

/* Định dạng và gửi một dòng message kết thúc bằng '\n' */
int net_send_line(NetServer *srv, ClientConn *client, const char *fmt, ...);

/* Xả dữ liệu đang chờ trong send_buf khi POLLOUT sẵn sàng */
int net_flush_send(NetServer *srv, ClientConn *client);

/* Chấp nhận tất cả kết nối đang chờ trên listen_fd (non-blocking loop) */
void net_accept_clients(NetServer *srv, NetAcceptCallback on_accept, void *ctx);

/* Đọc dữ liệu từ client, tách từng dòng theo '\n' và gọi on_line */
void net_read_client(NetServer *srv,
                     ClientConn *client,
                     NetLineCallback on_line,
                     NetDisconnectCallback on_disc,
                     void *ctx);

/* Đóng và xóa một client khỏi mảng pollfd (O(1) swap-with-last) */
void net_remove_client(NetServer *srv,
                       size_t poll_idx,
                       const char *reason,
                       NetDisconnectCallback on_disc,
                       void *ctx);

#endif /* NET_H */
