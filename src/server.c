#include "account.h"
#include "friend.h"
#include "logger.h"
#include "net.h"
#include "place.h"
#include "protocol.h"
#include "session.h"
#include "share.h"
#include "storage.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    NetServer *srv;
    Storage storage;
    AccountStore accounts;
    PlaceStore places;
    FriendStore friends;
    ShareStore shares;
} AppContext;

static volatile sig_atomic_t g_running = 1;

static void handle_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static void send_err(AppContext *ctx, ClientConn *c, int code, const char *msg, const char *cmd_name) {
    net_send_line(ctx->srv, c, "ERR %d %s", code, msg);
    char res[160];
    snprintf(res, sizeof(res), "ERR %d %s", code, msg);
    logger_log_client("WARN", c->ip, c->port, c->username, cmd_name, res);
}

static void on_accept(NetServer *srv, ClientConn *c, void *vctx) {
    (void)srv;
    (void)vctx;
    logger_log_client("INFO", c->ip, c->port, NULL, "CONNECT", "OK");
}

static void on_disconnect(NetServer *srv, ClientConn *c, const char *reason, void *vctx) {
    (void)srv;
    (void)vctx;
    logger_log_client("INFO", c->ip, c->port, c->username, "DISCONNECT", reason);
    session_detach(c);
}

static void handle_register(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = account_register(&ctx->accounts, cmd->username, cmd->password, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "REGISTER");
        return;
    }
    if (storage_save_users(&ctx->storage, &ctx->accounts) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist user data", "REGISTER");
        return;
    }
    net_send_line(ctx->srv, c, "OK Registered %s", cmd->username);
    logger_log_client("INFO", c->ip, c->port, cmd->username, "REGISTER", "OK");
}

static void handle_login(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    if (c->logged_in) {
        send_err(ctx, c, ERR_CONFLICT, "Already logged in on this connection", "LOGIN");
        return;
    }
    if (account_authenticate(&ctx->accounts, cmd->username, cmd->password) != 0) {
        send_err(ctx, c, ERR_UNAUTHORIZED, "Invalid username or password", "LOGIN");
        return;
    }
    /* Đảm bảo mỗi tài khoản chỉ có 1 phiên đăng nhập tại một thời điểm */
    if (session_find_by_username(ctx->srv, cmd->username) != NULL) {
        send_err(ctx, c, ERR_CONFLICT, "Account already logged in elsewhere", "LOGIN");
        return;
    }

    session_attach(c, cmd->username);
    net_send_line(ctx->srv, c, "OK Logged in as %s", c->username);
    logger_log_client("INFO", c->ip, c->port, c->username, "LOGIN", "OK");

    /* Khi đăng nhập thành công, đẩy thông báo nếu có địa điểm bạn bè chia sẻ đang chờ */
    size_t pending = share_count_pending(&ctx->shares, c->username);
    if (pending > 0) {
        net_send_line(ctx->srv, c, "EVT SHARE_PENDING %zu", pending);
    }
}

static void handle_logout(AppContext *ctx, ClientConn *c) {
    char user_copy[PROTO_USER_CAP];
    snprintf(user_copy, sizeof(user_copy), "%s", c->username);
    session_detach(c);
    net_send_line(ctx->srv, c, "OK Logged out");
    logger_log_client("INFO", c->ip, c->port, user_copy, "LOGOUT", "OK");
}

static void handle_change_pass(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = account_change_password(&ctx->accounts, c->username,
                                     cmd->password, cmd->new_password, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "CHANGE_PASS");
        return;
    }
    if (storage_save_users(&ctx->storage, &ctx->accounts) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist password change", "CHANGE_PASS");
        return;
    }
    net_send_line(ctx->srv, c, "OK Password updated");
    logger_log_client("INFO", c->ip, c->port, c->username, "CHANGE_PASS", "OK");
}

static void handle_categories(AppContext *ctx, ClientConn *c) {
    net_send_line(ctx->srv, c, "OK %zu", PLACE_SUGGESTED_COUNT);
    for (size_t i = 0; i < PLACE_SUGGESTED_COUNT; ++i) {
        net_send_line(ctx->srv, c, "%s", PLACE_SUGGESTED_CATEGORIES[i]);
    }
    logger_log_client("INFO", c->ip, c->port, c->username, "CATEGORIES", "OK");
}

static void handle_add_place(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    int new_id = 0;
    int rc = place_add(&ctx->places, c->username, cmd->name, cmd->category,
                       cmd->address, cmd->note, "OWN", &new_id);
    if (rc != 0) {
        send_err(ctx, c, rc, "Failed to add place", "ADD_PLACE");
        return;
    }
    if (storage_save_places(&ctx->storage, &ctx->places) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist places", "ADD_PLACE");
        return;
    }
    net_send_line(ctx->srv, c, "OK %d", new_id);
    logger_log_client("INFO", c->ip, c->port, c->username, "ADD_PLACE", "OK");
}

static void handle_list_places(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    bool filter_cat = (cmd->category[0] != '\0');
    size_t count = 0;
    for (size_t i = 0; i < ctx->places.count; ++i) {
        const Place *p = &ctx->places.items[i];
        if (strcmp(p->owner, c->username) != 0) {
            continue;
        }
        if (filter_cat && strcmp(p->category, cmd->category) != 0) {
            continue;
        }
        count++;
    }

    net_send_line(ctx->srv, c, "OK %zu", count);
    for (size_t i = 0; i < ctx->places.count; ++i) {
        const Place *p = &ctx->places.items[i];
        if (strcmp(p->owner, c->username) != 0) {
            continue;
        }
        if (filter_cat && strcmp(p->category, cmd->category) != 0) {
            continue;
        }
        net_send_line(ctx->srv, c, "%d|%s|%s|%s|%s|%s",
                      p->id, p->name, p->category, p->address, p->note, p->source);
    }
    logger_log_client("INFO", c->ip, c->port, c->username, "LIST_PLACES", "OK");
}

static void handle_edit_place(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    int rc = place_edit(&ctx->places, cmd->id, c->username,
                        cmd->name, cmd->category, cmd->address, cmd->note);
    if (rc == ERR_NOT_FOUND) {
        send_err(ctx, c, ERR_NOT_FOUND, "Place not found", "EDIT_PLACE");
        return;
    }
    if (rc == ERR_FORBIDDEN) {
        send_err(ctx, c, ERR_FORBIDDEN, "You can only edit your own places", "EDIT_PLACE");
        return;
    }
    if (storage_save_places(&ctx->storage, &ctx->places) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist places", "EDIT_PLACE");
        return;
    }
    net_send_line(ctx->srv, c, "OK Updated place %d", cmd->id);
    logger_log_client("INFO", c->ip, c->port, c->username, "EDIT_PLACE", "OK");
}

static void handle_delete_place(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    int rc = place_delete(&ctx->places, cmd->id, c->username);
    if (rc == ERR_NOT_FOUND) {
        send_err(ctx, c, ERR_NOT_FOUND, "Place not found", "DELETE_PLACE");
        return;
    }
    if (rc == ERR_FORBIDDEN) {
        send_err(ctx, c, ERR_FORBIDDEN, "You can only delete your own places", "DELETE_PLACE");
        return;
    }
    if (storage_save_places(&ctx->storage, &ctx->places) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist places", "DELETE_PLACE");
        return;
    }
    net_send_line(ctx->srv, c, "OK Deleted place %d", cmd->id);
    logger_log_client("INFO", c->ip, c->port, c->username, "DELETE_PLACE", "OK");
}

static void handle_friend_add(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = friend_send_request(&ctx->friends, &ctx->accounts, c->username,
                                 cmd->username, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "FRIEND_ADD");
        return;
    }
    if (storage_save_friends(&ctx->storage, &ctx->friends) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist friends", "FRIEND_ADD");
        return;
    }
    net_send_line(ctx->srv, c, "OK Friend request sent to %s", cmd->username);
    logger_log_client("INFO", c->ip, c->port, c->username, "FRIEND_ADD", "OK");
}

static void handle_friend_requests(AppContext *ctx, ClientConn *c) {
    size_t count = 0;
    for (size_t i = 0; i < ctx->friends.count; ++i) {
        const FriendRecord *r = &ctx->friends.items[i];
        if (r->status == FRIEND_PENDING && strcmp(r->addressee, c->username) == 0) {
            count++;
        }
    }
    net_send_line(ctx->srv, c, "OK %zu", count);
    for (size_t i = 0; i < ctx->friends.count; ++i) {
        const FriendRecord *r = &ctx->friends.items[i];
        if (r->status == FRIEND_PENDING && strcmp(r->addressee, c->username) == 0) {
            net_send_line(ctx->srv, c, "%s", r->requester);
        }
    }
    logger_log_client("INFO", c->ip, c->port, c->username, "FRIEND_REQUESTS", "OK");
}

static void handle_friend_accept(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = friend_accept(&ctx->friends, c->username, cmd->username, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "FRIEND_ACCEPT");
        return;
    }
    if (storage_save_friends(&ctx->storage, &ctx->friends) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist friends", "FRIEND_ACCEPT");
        return;
    }
    net_send_line(ctx->srv, c, "OK Accepted friend request from %s", cmd->username);
    logger_log_client("INFO", c->ip, c->port, c->username, "FRIEND_ACCEPT", "OK");
}

static void handle_friend_reject(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = friend_reject(&ctx->friends, c->username, cmd->username, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "FRIEND_REJECT");
        return;
    }
    if (storage_save_friends(&ctx->storage, &ctx->friends) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist friends", "FRIEND_REJECT");
        return;
    }
    net_send_line(ctx->srv, c, "OK Rejected friend request from %s", cmd->username);
    logger_log_client("INFO", c->ip, c->port, c->username, "FRIEND_REJECT", "OK");
}

static void handle_friend_remove(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = friend_remove(&ctx->friends, c->username, cmd->username, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "FRIEND_REMOVE");
        return;
    }
    if (storage_save_friends(&ctx->storage, &ctx->friends) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist friends", "FRIEND_REMOVE");
        return;
    }
    net_send_line(ctx->srv, c, "OK Removed friend %s", cmd->username);
    logger_log_client("INFO", c->ip, c->port, c->username, "FRIEND_REMOVE", "OK");
}

static void handle_friend_list(AppContext *ctx, ClientConn *c) {
    size_t count = 0;
    for (size_t i = 0; i < ctx->friends.count; ++i) {
        const FriendRecord *r = &ctx->friends.items[i];
        if (r->status == FRIEND_ACCEPTED &&
            (strcmp(r->requester, c->username) == 0 || strcmp(r->addressee, c->username) == 0)) {
            count++;
        }
    }

    net_send_line(ctx->srv, c, "OK %zu", count);
    for (size_t i = 0; i < ctx->friends.count; ++i) {
        const FriendRecord *r = &ctx->friends.items[i];
        if (r->status != FRIEND_ACCEPTED) {
            continue;
        }
        const char *other = NULL;
        if (strcmp(r->requester, c->username) == 0) {
            other = r->addressee;
        } else if (strcmp(r->addressee, c->username) == 0) {
            other = r->requester;
        }
        if (other) {
            const char *online_str = session_is_online(ctx->srv, other) ? "ONLINE" : "OFFLINE";
            net_send_line(ctx->srv, c, "%s|%s", other, online_str);
        }
    }
    logger_log_client("INFO", c->ip, c->port, c->username, "FRIEND_LIST", "OK");
}

static void handle_share(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = share_create_batch(&ctx->shares, &ctx->places, &ctx->accounts, &ctx->friends,
                                c->username, cmd->id, cmd->targets, cmd->target_count,
                                err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "SHARE");
        return;
    }
    if (storage_save_shares(&ctx->storage, &ctx->shares) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist shares", "SHARE");
        return;
    }

    net_send_line(ctx->srv, c, "OK Shared place %d with %d friend(s)", cmd->id, cmd->target_count);
    logger_log_client("INFO", c->ip, c->port, c->username, "SHARE", "OK");

    /* Nếu bạn bè được tag đang online thì chủ động đẩy EVT SHARE_PENDING ngay */
    for (int i = 0; i < cmd->target_count; ++i) {
        ClientConn *target_conn = session_find_by_username(ctx->srv, cmd->targets[i]);
        if (target_conn) {
            size_t pending = share_count_pending(&ctx->shares, cmd->targets[i]);
            net_send_line(ctx->srv, target_conn, "EVT SHARE_PENDING %zu", pending);
        }
    }
}

static void handle_shared_inbox(AppContext *ctx, ClientConn *c) {
    size_t count = share_count_pending(&ctx->shares, c->username);
    net_send_line(ctx->srv, c, "OK %zu", count);
    for (size_t i = 0; i < ctx->shares.count; ++i) {
        const ShareRecord *r = &ctx->shares.items[i];
        if (r->status == SHARE_PENDING && strcmp(r->to_user, c->username) == 0) {
            net_send_line(ctx->srv, c, "%d|%s|%s|%s|%s|%s",
                          r->id, r->from_user, r->place_name, r->category, r->address, r->note);
        }
    }
    logger_log_client("INFO", c->ip, c->port, c->username, "SHARED_INBOX", "OK");
}

static void handle_share_save(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int new_place_id = 0;
    int rc = share_save(&ctx->shares, &ctx->places, c->username, cmd->id,
                        &new_place_id, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "SHARE_SAVE");
        return;
    }
    if (storage_save_places(&ctx->storage, &ctx->places) < 0 ||
        storage_save_shares(&ctx->storage, &ctx->shares) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist saved place", "SHARE_SAVE");
        return;
    }
    net_send_line(ctx->srv, c, "OK Saved as place %d", new_place_id);
    logger_log_client("INFO", c->ip, c->port, c->username, "SHARE_SAVE", "OK");
}

static void handle_share_dismiss(AppContext *ctx, ClientConn *c, const ParsedCommand *cmd) {
    char err[128] = {0};
    int rc = share_dismiss(&ctx->shares, c->username, cmd->id, err, sizeof(err));
    if (rc != 0) {
        send_err(ctx, c, rc, err, "SHARE_DISMISS");
        return;
    }
    if (storage_save_shares(&ctx->storage, &ctx->shares) < 0) {
        send_err(ctx, c, ERR_SERVER, "Failed to persist share status", "SHARE_DISMISS");
        return;
    }
    net_send_line(ctx->srv, c, "OK Dismissed share %d", cmd->id);
    logger_log_client("INFO", c->ip, c->port, c->username, "SHARE_DISMISS", "OK");
}

static void on_line(NetServer *srv, ClientConn *c, const char *line, void *vctx) {
    (void)srv;
    AppContext *ctx = (AppContext *)vctx;
    ParsedCommand cmd;
    char err[128] = {0};

    if (!proto_parse_line(line, &cmd, err, sizeof(err))) {
        send_err(ctx, c, ERR_BAD_REQUEST, err, cmd.raw_cmd[0] ? cmd.raw_cmd : "PARSE");
        return;
    }
    if (cmd.type == CMD_EMPTY) {
        return;
    }

    /* Các lệnh ngoài REGISTER và LOGIN đều yêu cầu đã đăng nhập */
    if (cmd.type != CMD_REGISTER && cmd.type != CMD_LOGIN && !c->logged_in) {
        send_err(ctx, c, ERR_UNAUTHORIZED, "Please LOGIN first", cmd.raw_cmd);
        return;
    }

    switch (cmd.type) {
    case CMD_REGISTER:
        handle_register(ctx, c, &cmd);
        break;
    case CMD_LOGIN:
        handle_login(ctx, c, &cmd);
        break;
    case CMD_LOGOUT:
        handle_logout(ctx, c);
        break;
    case CMD_CHANGE_PASS:
        handle_change_pass(ctx, c, &cmd);
        break;
    case CMD_WHOAMI:
        net_send_line(ctx->srv, c, "OK %s", c->username);
        logger_log_client("INFO", c->ip, c->port, c->username, "WHOAMI", "OK");
        break;
    case CMD_CATEGORIES:
        handle_categories(ctx, c);
        break;
    case CMD_ADD_PLACE:
        handle_add_place(ctx, c, &cmd);
        break;
    case CMD_LIST_PLACES:
        handle_list_places(ctx, c, &cmd);
        break;
    case CMD_EDIT_PLACE:
        handle_edit_place(ctx, c, &cmd);
        break;
    case CMD_DELETE_PLACE:
        handle_delete_place(ctx, c, &cmd);
        break;
    case CMD_FRIEND_ADD:
        handle_friend_add(ctx, c, &cmd);
        break;
    case CMD_FRIEND_REQUESTS:
        handle_friend_requests(ctx, c);
        break;
    case CMD_FRIEND_ACCEPT:
        handle_friend_accept(ctx, c, &cmd);
        break;
    case CMD_FRIEND_REJECT:
        handle_friend_reject(ctx, c, &cmd);
        break;
    case CMD_FRIEND_REMOVE:
        handle_friend_remove(ctx, c, &cmd);
        break;
    case CMD_FRIEND_LIST:
        handle_friend_list(ctx, c);
        break;
    case CMD_SHARE:
        handle_share(ctx, c, &cmd);
        break;
    case CMD_SHARED_INBOX:
        handle_shared_inbox(ctx, c);
        break;
    case CMD_SHARE_SAVE:
        handle_share_save(ctx, c, &cmd);
        break;
    case CMD_SHARE_DISMISS:
        handle_share_dismiss(ctx, c, &cmd);
        break;
    default:
        send_err(ctx, c, ERR_BAD_REQUEST, "Unknown command", cmd.raw_cmd);
        break;
    }
}

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        return 1;
    }

    int port_int = 0;
    if (!proto_parse_positive_int(argv[1], &port_int) || port_int > 65535) {
        fprintf(stderr, "Invalid port: %s\n", argv[1]);
        return 1;
    }
    uint16_t port = (uint16_t)port_int;

    /* Bỏ qua SIGPIPE để tránh sập server khi client ngắt kết nối đột ngột lúc đang send() */
    signal(SIGPIPE, SIG_IGN);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    AppContext ctx;
    memset(&ctx, 0, sizeof(ctx));

    if (storage_init(&ctx.storage, "data") < 0) {
        return 1;
    }
    if (logger_init("data/server.log") < 0) {
        return 1;
    }
    if (account_store_init(&ctx.accounts) < 0 ||
        place_store_init(&ctx.places) < 0 ||
        friend_store_init(&ctx.friends) < 0 ||
        share_store_init(&ctx.shares) < 0) {
        fprintf(stderr, "Out of memory initializing stores\n");
        return 1;
    }

    if (storage_load_all(&ctx.storage, &ctx.accounts, &ctx.places,
                         &ctx.friends, &ctx.shares) < 0) {
        fprintf(stderr, "Failed to load data files\n");
        return 1;
    }

    NetServer srv;
    if (net_server_init(&srv, port) < 0) {
        logger_log_sys("ERROR", "Failed to bind/listen on port %u", (unsigned)port);
        return 1;
    }
    ctx.srv = &srv;

    printf("Server listening on port %u...\n", (unsigned)port);
    logger_log_sys("INFO", "Server started on port %u (users=%zu, places=%zu, friends=%zu, shares=%zu)",
                   (unsigned)port, ctx.accounts.count, ctx.places.count,
                   ctx.friends.count, ctx.shares.count);

    /*
     * Chương 7: Vòng lặp sự kiện chính dùng poll() theo dõi đồng thời
     * listen_fd và toàn bộ socket client (timeout = 1000ms để kiểm tra idle timeout định kỳ).
     */
    while (g_running) {
        int ready = poll(srv.pfds, (nfds_t)srv.nfds, 1000);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            logger_log_sys("ERROR", "poll() failed: %s", strerror(errno));
            break;
        }

        if (ready > 0) {
            size_t current_nfds = srv.nfds;
            /* Duyệt ngược các client hiện có để việc xóa/hoán đổi phần tử cuối không làm lệch chỉ số */
            for (size_t i = current_nfds; i > 1; --i) {
                size_t idx = i - 1;
                short rev = srv.pfds[idx].revents;
                if (rev == 0) {
                    continue;
                }
                ClientConn *c = srv.clients[idx];
                if (!c) {
                    continue;
                }

                if (rev & POLLIN) {
                    net_read_client(&srv, c, on_line, on_disconnect, &ctx);
                    /* Kiểm tra xem client vừa bị xóa trong net_read_client chưa */
                    if (idx >= srv.nfds || srv.clients[idx] != c) {
                        continue;
                    }
                }

                if (rev & POLLOUT) {
                    if (net_flush_send(&srv, c) < 0 || c->fatal_error ||
                        (c->close_after_send && c->send_len == 0)) {
                        const char *why = c->fatal_error ? "Socket write error" : "Closed after error";
                        net_remove_client(&srv, idx, why, on_disconnect, &ctx);
                        continue;
                    }
                }

                if (rev & (POLLERR | POLLHUP | POLLNVAL)) {
                    net_remove_client(&srv, idx, "Socket hangup/error", on_disconnect, &ctx);
                }
            }

            if (srv.pfds[0].revents & POLLIN) {
                net_accept_clients(&srv, on_accept, &ctx);
            }
        }

        /* Kiểm tra quá hạn không hoạt động 300 giây */
        session_check_idle_timeouts(&srv, time(NULL), SESSION_IDLE_TIMEOUT_SEC,
                                    on_disconnect, &ctx);
    }

    printf("\nShutting down server gracefully...\n");
    logger_log_sys("INFO", "Server shutting down, persisting all data...");
    if (storage_save_all(&ctx.storage, &ctx.accounts, &ctx.places,
                         &ctx.friends, &ctx.shares) < 0) {
        logger_log_sys("ERROR", "Failed to persist some data on shutdown");
    }

    net_server_free(&srv);
    account_store_free(&ctx.accounts);
    place_store_free(&ctx.places);
    friend_store_free(&ctx.friends);
    share_store_free(&ctx.shares);
    logger_close();

    return 0;
}
