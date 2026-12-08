#include "session.h"

#include <stdio.h>
#include <string.h>

ClientConn *session_find_by_username(const NetServer *srv, const char *username) {
    if (!srv || !username) {
        return NULL;
    }
    for (size_t i = 1; i < srv->nfds; ++i) {
        ClientConn *c = srv->clients[i];
        if (c && c->logged_in && strcmp(c->username, username) == 0) {
            return c;
        }
    }
    return NULL;
}

bool session_is_online(const NetServer *srv, const char *username) {
    return session_find_by_username(srv, username) != NULL;
}

void session_attach(ClientConn *client, const char *username) {
    if (!client || !username) {
        return;
    }
    client->logged_in = true;
    snprintf(client->username, sizeof(client->username), "%s", username);
    client->last_active = time(NULL);
}

void session_detach(ClientConn *client) {
    if (!client) {
        return;
    }
    client->logged_in = false;
    client->username[0] = '\0';
}

void session_check_idle_timeouts(NetServer *srv,
                                 time_t now,
                                 int timeout_sec,
                                 NetDisconnectCallback on_disc,
                                 void *ctx) {
    if (!srv || timeout_sec <= 0) {
        return;
    }
    /* Duyệt ngược từ cuối về đầu để an toàn khi net_remove_client hoán đổi phần tử cuối */
    for (size_t i = srv->nfds; i > 1; --i) {
        size_t idx = i - 1;
        ClientConn *c = srv->clients[idx];
        if (!c) {
            continue;
        }
        if (difftime(now, c->last_active) > (double)timeout_sec) {
            net_send_line(srv, c, "EVT TIMEOUT Session expired due to inactivity");
            if (c->send_len == 0) {
                net_remove_client(srv, idx, "Idle timeout (300s)", on_disc, ctx);
            } else {
                c->close_after_send = true;
            }
        }
    }
}
