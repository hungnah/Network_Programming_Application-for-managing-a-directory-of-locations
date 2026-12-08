#include "logger.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static FILE *g_log_fp = NULL;

static void format_timestamp(char *buf, size_t sz) {
    time_t now = time(NULL);
    struct tm tm_now;
    if (localtime_r(&now, &tm_now) != NULL) {
        strftime(buf, sz, "%Y-%m-%d %H:%M:%S", &tm_now);
    } else {
        snprintf(buf, sz, "0000-00-00 00:00:00");
    }
}

static void ensure_parent_dir(const char *path) {
    char tmp[512];
    if (strlen(path) >= sizeof(tmp)) {
        return;
    }
    strcpy(tmp, path);
    char *slash = strrchr(tmp, '/');
    if (slash && slash != tmp) {
        *slash = '\0';
        if (mkdir(tmp, 0755) < 0 && errno != EEXIST) {
            perror("mkdir log dir");
        }
    }
}

int logger_init(const char *log_path) {
    if (!log_path) {
        return -1;
    }
    ensure_parent_dir(log_path);
    g_log_fp = fopen(log_path, "a");
    if (!g_log_fp) {
        perror("fopen server.log");
        return -1;
    }
    return 0;
}

void logger_close(void) {
    if (g_log_fp) {
        fflush(g_log_fp);
        fclose(g_log_fp);
        g_log_fp = NULL;
    }
}

void logger_log_client(const char *level,
                       const char *ip,
                       uint16_t port,
                       const char *username,
                       const char *action,
                       const char *result) {
    if (!g_log_fp) {
        return;
    }
    char ts[32];
    format_timestamp(ts, sizeof(ts));
    const char *u = (username && username[0] != '\0') ? username : "-";
    const char *lvl = level ? level : "INFO";
    const char *act = action ? action : "-";
    const char *res = result ? result : "-";
    const char *addr = ip ? ip : "0.0.0.0";

    fprintf(g_log_fp, "[%s] [%s] %s:%u user=%s cmd=%s result=%s\n",
            ts, lvl, addr, (unsigned)port, u, act, res);
    fflush(g_log_fp);
}

void logger_log_sys(const char *level, const char *fmt, ...) {
    if (!g_log_fp || !fmt) {
        return;
    }
    char ts[32];
    format_timestamp(ts, sizeof(ts));
    fprintf(g_log_fp, "[%s] [%s] ", ts, level ? level : "INFO");

    va_list args;
    va_start(args, fmt);
    vfprintf(g_log_fp, fmt, args);
    va_end(args);

    fprintf(g_log_fp, "\n");
    fflush(g_log_fp);
}
