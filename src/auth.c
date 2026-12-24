/* Chủ file: Đỗ Hồng Nhân (20235797) — xem plans/plan-nhan.md
 * Module xác thực: REGISTER, LOGIN, LOGOUT, USERS (Admin).
 * Tái sử dụng tư duy từ HW1/user.c (registerUser/signIn: kiểm tra trùng, tìm user)
 * và HW6/common.c (valid_alnum: kiểm tra ký tự hợp lệ cho username).
 */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <stdio.h>
#include <string.h>

#define MAX_ARGS      8
#define PASS_MIN_LEN  6
#define PASS_MAX_LEN  128   /* Tránh tràn buffer combined[256] trong hash_password() */

/* Tách chuỗi tham số theo '\t' bằng strsep() (giữ cả trường rỗng).
 * Trả về số trường; trả về MAX_ARGS + 1 nếu thừa cột. */
static int split_args(char *args, char *out[], int max) {
    int n = 0;
    if (!args) return 0;
    char *p = args;
    char *tok;
    while ((tok = strsep(&p, "\t")) != NULL) {
        if (n >= max) return max + 1;
        out[n++] = tok;
    }
    return n;
}

/* Theo HW6 valid_alnum(): username 3..31 ký tự, chỉ gồm chữ, số và '_' */
static int valid_username(const char *s) {
    size_t len = strlen(s);
    if (len < 3 || len > 31) return 0;
    for (; *s; s++) {
        char ch = *s;
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
              (ch >= 'A' && ch <= 'Z') || ch == '_')) {
            return 0;
        }
    }
    return 1;
}

/* Người dùng online khi conn_idx trỏ vào một kết nối còn mở */
static int is_online(const User *u) {
    return u->conn_idx >= 0 && u->conn_idx < MAX_CLIENTS &&
           g_conns[u->conn_idx].fd >= 0;
}

/* Gửi phản hồi lỗi; nếu gửi thất bại thì ngắt kết nối luôn */
static void fail(Conn *c, const char *cmd, int code, const char *msg) {
    if (reply_err(c->fd, cmd, code, msg) != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* REGISTER\t<user>\t<pass>\t<phone>\t<email> */
static void cmd_register(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "REGISTER";
    if (c->user_id > 0) {
        fail(c, cmd, 409, "Da dang nhap, hay LOGOUT truoc");
        return;
    }

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 4) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    const char *user = a[0], *pass = a[1], *phone = a[2], *email = a[3];

    /* Kiểm tra định dạng từng trường (và độ dài vừa với struct User) */
    size_t plen = strlen(pass);
    if (!valid_username(user)) {
        fail(c, cmd, 400, "Username 3..31 ky tu chu/so/_");
        return;
    }
    if (plen < PASS_MIN_LEN || plen > PASS_MAX_LEN) {
        fail(c, cmd, 400, "Mat khau toi thieu 6 ky tu");
        return;
    }
    if (phone[0] == '\0' || strlen(phone) >= sizeof(((User *)0)->phone)) {
        fail(c, cmd, 400, "So dien thoai khong hop le");
        return;
    }
    if (email[0] == '\0' || !strchr(email, '@') ||
        strlen(email) >= sizeof(((User *)0)->email)) {
        fail(c, cmd, 400, "Email khong hop le");
        return;
    }

    /* Kiểm tra trùng username / phone / email (giống findUser trong HW1) */
    for (int i = 0; i < g_user_count; i++) {
        if (strcmp(g_users[i].username, user) == 0) {
            fail(c, cmd, 409, "Username da ton tai");
            return;
        }
        if (strcmp(g_users[i].phone, phone) == 0) {
            fail(c, cmd, 409, "So dien thoai da ton tai");
            return;
        }
        if (strcmp(g_users[i].email, email) == 0) {
            fail(c, cmd, 409, "Email da ton tai");
            return;
        }
    }

    if (g_user_count >= MAX_USERS) {
        fail(c, cmd, 500, "He thong da day tai khoan");
        return;
    }

    /* Tạo User mới: băm mật khẩu có salt, ghi SQLite trước rồi mới đẩy vào RAM */
    User u;
    memset(&u, 0, sizeof(u));
    snprintf(u.username, sizeof(u.username), "%s", user);
    snprintf(u.phone, sizeof(u.phone), "%s", phone);
    snprintf(u.email, sizeof(u.email), "%s", email);
    u.role = ROLE_USER;
    u.conn_idx = -1;
    u.room_id = -1;
    if (hash_password(pass, u.pass_hash) != 0 || db_save_user(&u, now_epoch) != 0) {
        fail(c, cmd, 500, "Loi luu tai khoan");
        return;
    }
    g_users[g_user_count++] = u;

    log_msg("AUTH", "[%s:%d] REGISTER user=%s pass=*** ok id=%d",
            c->ip, c->port, u.username, u.id);
    if (reply_ok(c->fd, cmd, "%d", u.id) != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* LOGIN\t<user>\t<pass> */
static void cmd_login(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "LOGIN";
    if (c->user_id > 0) {
        fail(c, cmd, 409, "Da dang nhap");
        return;
    }

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 2) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }

    /* Xác thực: không phân biệt "sai user" hay "sai mật khẩu" để tránh dò tài khoản */
    User *u = find_user_by_name(a[0]);
    if (!u || !verify_password(a[1], u->pass_hash)) {
        log_msg("AUTH", "[%s:%d] LOGIN user=%s pass=*** fail",
                c->ip, c->port, a[0]);
        fail(c, cmd, 401, "Sai ten dang nhap hoac mat khau");
        return;
    }

    /* Mỗi tài khoản chỉ 1 phiên: đá kết nối cũ (EVT KICKED) */
    int kicked = 0;
    if (is_online(u)) {
        Conn *old = &g_conns[u->conn_idx];
        send_line(old->fd, "EVT\tKICKED\tTai khoan dang nhap tu thiet bi khac");
        disconnect_conn(old, "kicked");
        kicked = 1;
    }

    c->user_id = u->id;
    u->conn_idx = (int)(c - g_conns);

    /* Kiểm tra phòng cũ TRƯỚC khi gửi OK LOGIN để GUI không JOIN vào phiên đã đóng */
    Session *rs = NULL;
    if (u->room_id > 0) {
        rs = find_session(u->room_id);
        if (!rs || rs->status != ST_ACTIVE) {
            u->room_id = -1;
            rs = NULL;
        }
    }

    int tier = (int)tier_from_points(u->points);
    log_msg("AUTH", "[%s:%d] LOGIN user=%s pass=*** ok (kicked=%d)",
            c->ip, c->port, u->username, kicked);
    if (reply_ok(c->fd, cmd, "%d\t%d\t%d\t%lld\t%d\t%lld\t%d",
                 u->id, (int)u->role, tier, u->points, u->violations,
                 u->lock_until_ms, u->room_id) != 0) {
        disconnect_conn(c, "send_failed");
        return;
    }

    /* Khôi phục trạng thái phòng đang tham gia (reconnect) */
    if (rs) send_room_state(rs->id, c->fd, now_epoch);

    /* Nhắc lại các phiên đang chờ người này xác nhận giải */
    for (int i = 0; i < g_session_count && c->fd >= 0; i++) {
        if (g_sessions[i].status == ST_PENDING && g_sessions[i].winner_id == u->id) {
            send_win_notice(&g_sessions[i], c->fd, now_epoch);
        }
    }
}

/* LOGOUT */
static void cmd_logout(Conn *c) {
    const char *cmd = "LOGOUT";
    if (c->user_id <= 0) {
        fail(c, cmd, 403, "Chua dang nhap");
        return;
    }

    /* Rời phòng và gỡ liên kết kết nối; giữ nguyên giá dẫn đầu (nếu có) trong phiên */
    User *u = find_user(c->user_id);
    if (u) {
        u->room_id = -1;
        u->conn_idx = -1;
    }
    log_msg("AUTH", "[%s:%d] LOGOUT user=%s", c->ip, c->port,
            u ? u->username : "?");
    c->user_id = -1;

    if (reply_ok(c->fd, cmd, NULL) != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* USERS (chỉ Admin): ITEM\tUSERS\t... từng dòng, kết thúc OK\tUSERS\t<count> */
static void cmd_users(Conn *c) {
    const char *cmd = "USERS";
    User *me = find_user(c->user_id);
    if (!me || me->role != ROLE_ADMIN) {
        fail(c, cmd, 403, "Chi Admin duoc xem danh sach");
        return;
    }

    char line[256];
    for (int i = 0; i < g_user_count; i++) {
        const User *u = &g_users[i];
        snprintf(line, sizeof(line), "ITEM\tUSERS\t%d\t%s\t%d\t%d\t%lld\t%d\t%lld\t%d",
                 u->id, u->username, (int)u->role, (int)tier_from_points(u->points),
                 u->points, u->violations, u->lock_until_ms, is_online(u));
        if (send_line(c->fd, line) != 0) {
            disconnect_conn(c, "send_failed");
            return;
        }
    }
    if (reply_ok(c->fd, cmd, "%d", g_user_count) != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* Bộ định tuyến lệnh auth: trả 1 nếu đã xử lý, 0 nếu không phải lệnh của auth.c */
int handle_auth_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    if (strcmp(cmd, "REGISTER") == 0) {
        cmd_register(c, args, now_epoch);
    } else if (strcmp(cmd, "LOGIN") == 0) {
        cmd_login(c, args, now_epoch);
    } else if (strcmp(cmd, "LOGOUT") == 0) {
        cmd_logout(c);
    } else if (strcmp(cmd, "USERS") == 0) {
        cmd_users(c);
    } else {
        return 0;
    }
    return 1;
}
