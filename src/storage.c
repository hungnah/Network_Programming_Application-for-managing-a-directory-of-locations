#include "storage.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void strip_eol(char *line) {
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
}

/* Tách đúng expected trường theo ký tự '|' (giữ nguyên trường rỗng như ||) */
static int split_pipe_exact(char *line, char *fields[], int expected) {
    int count = 0;
    char *p = line;
    while (1) {
        if (count >= expected) {
            return -1;
        }
        fields[count++] = p;
        char *bar = strchr(p, '|');
        if (!bar) {
            break;
        }
        *bar = '\0';
        p = bar + 1;
    }
    return count == expected ? 0 : -1;
}

int storage_init(Storage *st, const char *data_dir) {
    if (!st || !data_dir) {
        return -1;
    }
    snprintf(st->data_dir, sizeof(st->data_dir), "%s", data_dir);
    if (mkdir(st->data_dir, 0755) < 0 && errno != EEXIST) {
        perror("mkdir data");
        return -1;
    }
    return 0;
}

static int load_users(const Storage *st, AccountStore *accounts) {
    char path[512];
    snprintf(path, sizeof(path), "%s/users.txt", st->data_dir);
    FILE *fp = fopen(path, "r");
    if (!fp) {
        if (errno == ENOENT) {
            return 0; /* Lần chạy đầu chưa có file */
        }
        perror("fopen users.txt");
        return -1;
    }

    char line[1024];
    while (fgets(line, sizeof(line), fp) != NULL) {
        strip_eol(line);
        if (line[0] == '\0') {
            continue;
        }
        char *f[2];
        if (split_pipe_exact(line, f, 2) == 0) {
            if (account_add_raw(accounts, f[0], f[1]) < 0) {
                fclose(fp);
                return -1;
            }
        }
    }
    fclose(fp);
    return 0;
}

static int load_places(const Storage *st, PlaceStore *places) {
    char path[512];
    snprintf(path, sizeof(path), "%s/places.txt", st->data_dir);
    FILE *fp = fopen(path, "r");
    if (!fp) {
        if (errno == ENOENT) {
            return 0;
        }
        perror("fopen places.txt");
        return -1;
    }

    char line[2048];
    while (fgets(line, sizeof(line), fp) != NULL) {
        strip_eol(line);
        if (line[0] == '\0') {
            continue;
        }
        char *f[7];
        if (split_pipe_exact(line, f, 7) == 0) {
            int id = 0;
            if (proto_parse_positive_int(f[0], &id)) {
                if (place_add_raw(places, id, f[1], f[2], f[3], f[4], f[5], f[6]) < 0) {
                    fclose(fp);
                    return -1;
                }
            }
        }
    }
    fclose(fp);
    return 0;
}

static int load_friends(const Storage *st, FriendStore *friends) {
    char path[512];
    snprintf(path, sizeof(path), "%s/friends.txt", st->data_dir);
    FILE *fp = fopen(path, "r");
    if (!fp) {
        if (errno == ENOENT) {
            return 0;
        }
        perror("fopen friends.txt");
        return -1;
    }

    char line[512];
    while (fgets(line, sizeof(line), fp) != NULL) {
        strip_eol(line);
        if (line[0] == '\0') {
            continue;
        }
        char *f[3];
        if (split_pipe_exact(line, f, 3) == 0) {
            FriendStatus status = FRIEND_PENDING;
            if (strcmp(f[2], "ACCEPTED") == 0) {
                status = FRIEND_ACCEPTED;
            } else if (strcmp(f[2], "PENDING") != 0) {
                continue;
            }
            if (friend_add_raw(friends, f[0], f[1], status) < 0) {
                fclose(fp);
                return -1;
            }
        }
    }
    fclose(fp);
    return 0;
}

static int load_shares(const Storage *st, ShareStore *shares) {
    char path[512];
    snprintf(path, sizeof(path), "%s/shares.txt", st->data_dir);
    FILE *fp = fopen(path, "r");
    if (!fp) {
        if (errno == ENOENT) {
            return 0;
        }
        perror("fopen shares.txt");
        return -1;
    }

    char line[2048];
    while (fgets(line, sizeof(line), fp) != NULL) {
        strip_eol(line);
        if (line[0] == '\0') {
            continue;
        }
        char *f[9];
        if (split_pipe_exact(line, f, 9) == 0) {
            int id = 0;
            int place_id = 0;
            ShareStatus status = SHARE_PENDING;
            if (proto_parse_positive_int(f[0], &id) &&
                proto_parse_positive_int(f[1], &place_id) &&
                share_status_from_str(f[4], &status)) {
                if (share_add_raw(shares, id, place_id, f[2], f[3], status,
                                  f[5], f[6], f[7], f[8]) < 0) {
                    fclose(fp);
                    return -1;
                }
            }
        }
    }
    fclose(fp);
    return 0;
}

int storage_load_all(const Storage *st,
                     AccountStore *accounts,
                     PlaceStore *places,
                     FriendStore *friends,
                     ShareStore *shares) {
    if (!st || !accounts || !places || !friends || !shares) {
        return -1;
    }
    if (load_users(st, accounts) < 0) {
        return -1;
    }
    if (load_places(st, places) < 0) {
        return -1;
    }
    if (load_friends(st, friends) < 0) {
        return -1;
    }
    if (load_shares(st, shares) < 0) {
        return -1;
    }
    return 0;
}

int storage_save_users(const Storage *st, const AccountStore *accounts) {
    char tmp_path[512];
    char dst_path[512];
    snprintf(tmp_path, sizeof(tmp_path), "%s/users.txt.tmp", st->data_dir);
    snprintf(dst_path, sizeof(dst_path), "%s/users.txt", st->data_dir);

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        perror("fopen users.txt.tmp");
        return -1;
    }
    for (size_t i = 0; i < accounts->count; ++i) {
        if (fprintf(fp, "%s|%s\n", accounts->items[i].username, accounts->items[i].password) < 0) {
            fclose(fp);
            return -1;
        }
    }
    if (fflush(fp) != 0 || fclose(fp) != 0) {
        return -1;
    }
    if (rename(tmp_path, dst_path) < 0) {
        perror("rename users.txt");
        return -1;
    }
    return 0;
}

int storage_save_places(const Storage *st, const PlaceStore *places) {
    char tmp_path[512];
    char dst_path[512];
    snprintf(tmp_path, sizeof(tmp_path), "%s/places.txt.tmp", st->data_dir);
    snprintf(dst_path, sizeof(dst_path), "%s/places.txt", st->data_dir);

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        perror("fopen places.txt.tmp");
        return -1;
    }
    for (size_t i = 0; i < places->count; ++i) {
        const Place *p = &places->items[i];
        if (fprintf(fp, "%d|%s|%s|%s|%s|%s|%s\n",
                    p->id, p->owner, p->name, p->category, p->address, p->note, p->source) < 0) {
            fclose(fp);
            return -1;
        }
    }
    if (fflush(fp) != 0 || fclose(fp) != 0) {
        return -1;
    }
    if (rename(tmp_path, dst_path) < 0) {
        perror("rename places.txt");
        return -1;
    }
    return 0;
}

int storage_save_friends(const Storage *st, const FriendStore *friends) {
    char tmp_path[512];
    char dst_path[512];
    snprintf(tmp_path, sizeof(tmp_path), "%s/friends.txt.tmp", st->data_dir);
    snprintf(dst_path, sizeof(dst_path), "%s/friends.txt", st->data_dir);

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        perror("fopen friends.txt.tmp");
        return -1;
    }
    for (size_t i = 0; i < friends->count; ++i) {
        const FriendRecord *r = &friends->items[i];
        const char *st_str = (r->status == FRIEND_ACCEPTED) ? "ACCEPTED" : "PENDING";
        if (fprintf(fp, "%s|%s|%s\n", r->requester, r->addressee, st_str) < 0) {
            fclose(fp);
            return -1;
        }
    }
    if (fflush(fp) != 0 || fclose(fp) != 0) {
        return -1;
    }
    if (rename(tmp_path, dst_path) < 0) {
        perror("rename friends.txt");
        return -1;
    }
    return 0;
}

int storage_save_shares(const Storage *st, const ShareStore *shares) {
    char tmp_path[512];
    char dst_path[512];
    snprintf(tmp_path, sizeof(tmp_path), "%s/shares.txt.tmp", st->data_dir);
    snprintf(dst_path, sizeof(dst_path), "%s/shares.txt", st->data_dir);

    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        perror("fopen shares.txt.tmp");
        return -1;
    }
    for (size_t i = 0; i < shares->count; ++i) {
        const ShareRecord *r = &shares->items[i];
        if (fprintf(fp, "%d|%d|%s|%s|%s|%s|%s|%s|%s\n",
                    r->id, r->place_id, r->from_user, r->to_user,
                    share_status_to_str(r->status),
                    r->place_name, r->category, r->address, r->note) < 0) {
            fclose(fp);
            return -1;
        }
    }
    if (fflush(fp) != 0 || fclose(fp) != 0) {
        return -1;
    }
    if (rename(tmp_path, dst_path) < 0) {
        perror("rename shares.txt");
        return -1;
    }
    return 0;
}

int storage_save_all(const Storage *st,
                     const AccountStore *accounts,
                     const PlaceStore *places,
                     const FriendStore *friends,
                     const ShareStore *shares) {
    int rc = 0;
    if (storage_save_users(st, accounts) < 0) rc = -1;
    if (storage_save_places(st, places) < 0) rc = -1;
    if (storage_save_friends(st, friends) < 0) rc = -1;
    if (storage_save_shares(st, shares) < 0) rc = -1;
    return rc;
}
