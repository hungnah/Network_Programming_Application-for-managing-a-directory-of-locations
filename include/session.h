#ifndef SESSION_H
#define SESSION_H

#include "net.h"
#include <stdbool.h>
#include <time.h>

/* Thời gian tối đa không hoạt động trước khi server tự đóng phiên (300 giây) */
#define SESSION_IDLE_TIMEOUT_SEC 300

/* Tìm kết nối đang đăng nhập với username (trả về NULL nếu offline) */
ClientConn *session_find_by_username(const NetServer *srv, const char *username);

/* Kiểm tra tài khoản có đang online hay không */
bool session_is_online(const NetServer *srv, const char *username);

/* Gắn phiên đăng nhập vào kết nối client */
void session_attach(ClientConn *client, const char *username);

/* Xóa trạng thái phiên khỏi kết nối client (LOGOUT / disconnect) */
void session_detach(ClientConn *client);

/*
 * Kiểm tra định kỳ các kết nối bị idle quá timeout_sec giây.
 * Gửi thông báo EVT TIMEOUT và đóng kết nối/phiên quá hạn.
 */
void session_check_idle_timeouts(NetServer *srv,
                                 time_t now,
                                 int timeout_sec,
                                 NetDisconnectCallback on_disc,
                                 void *ctx);

#endif /* SESSION_H */
