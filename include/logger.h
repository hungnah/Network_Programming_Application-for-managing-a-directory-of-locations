#ifndef LOGGER_H
#define LOGGER_H

#include <stdint.h>

/* Khởi tạo logger, mở file log (ví dụ data/server.log) ở chế độ append */
int logger_init(const char *log_path);

/* Đóng file log an toàn */
void logger_close(void);

/*
 * Ghi log hoạt động của client:
 *   [YYYY-MM-DD HH:MM:SS] [LEVEL] IP:port user=<username|-> cmd=<action> result=<result>
 */
void logger_log_client(const char *level,
                       const char *ip,
                       uint16_t port,
                       const char *username,
                       const char *action,
                       const char *result);

/* Ghi log hệ thống (khởi động, tắt server, lỗi I/O) */
void logger_log_sys(const char *level, const char *fmt, ...);

#endif /* LOGGER_H */
