/* Chu file: Nguyen Khac Thanh Liem (20235764) — xem plans/plan-liem.md
 * Module dau gia thoi gian thuc: broadcast TCP, JOIN/LEAVE/BID/UNDO/BUYNOW,
 * hau kiem giai thuong (CONFIRM/REJECT), dong phien va tick_auction().
 *
 * Tai su dung logic mang tu HW/HW_LIEM (bo HW7/HW8, bo UDP/SIGIO/fork/pthread):
 * - bai9/server.c & bai11/server.c: gui dong TCP tin cay qua send_line()/send_all()
 *   (MSG_NOSIGNAL + EINTR trong src/net.c), co lap loi tung ket noi khi gui that bai,
 *   va kiem tra idle timeout theo vong lap select().
 * - bai4/server.c & bai12/server.c: mau vong lap broadcast toi cac thanh vien trong
 *   phong (loc bo nguoi gui/ngoai le), chuyen tu UDP sendto() sang TCP send_to_user().
 */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#define MAX_ARGS 4

static int split_args(char *args, char *out[], int max) {
    int n = 0;
    if (!args) return 0;
    char *p = args, *tok;
    while ((tok = strsep(&p, "\t")) != NULL) {
        if (n >= max) return max + 1;
        out[n++] = tok;
    }
    return n;
}

static void fail(Conn *c, const char *cmd, int code, const char *msg) {
    if (reply_err(c->fd, cmd, code, msg) != 0)
        disconnect_conn(c, "send_failed");
}

static User *require_login(Conn *c, const char *cmd) {
    User *u = (c->user_id > 0) ? find_user(c->user_id) : NULL;
    if (!u) fail(c, cmd, 403, "Chua dang nhap");
    return u;
}

/* Parse sid (>= 1), tim Session (404) va kiem tra trang thai (409). */
static Session *require_session(Conn *c, const char *cmd, const char *sid_str,
                                SessionStatus want_status, const char *st_err) {
    int sid = 0;
    if (parse_int_range(sid_str, 1, INT_MAX, &sid) != 0) {
        fail(c, cmd, 400, "Ma phien khong hop le");
        return NULL;
    }
    Session *s = find_session(sid);
    if (!s) {
        fail(c, cmd, 404, "Khong tim thay phien");
        return NULL;
    }
    if (s->status != want_status) {
        fail(c, cmd, 409, st_err);
        return NULL;
    }
    return s;
}

/* Kiem tra nguoi dung dang trong phong sid (409) va con quyen dau gia (403). */
static int require_bidder(Conn *c, const char *cmd, const User *u,
                          int sid, long long now_epoch) {
    if (u->room_id != sid) {
        fail(c, cmd, 409, "Ban chua vao phong nay");
        return 0;
    }
    const char *reason = NULL;
    if (!can_bid(u->id, sid, now_epoch, &reason)) {
        fail(c, cmd, 403, reason ? reason : "Khong co quyen dau gia");
        return 0;
    }
    return 1;
}

/* Gui 1 dong TCP qua fd; neu that bai thi co lap ngat dung ket noi loi (bai11). */
static int send_line_fd(int fd, const char *line) {
    if (fd < 0 || !line) return -1;
    if (send_line(fd, line) == 0) return 0;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_conns[i].fd == fd) {
            disconnect_conn(&g_conns[i], "send_failed");
            break;
        }
    }
    return -1;
}

static void format_room_state(const Session *s, long long now_epoch,
                              char *buf, size_t sz) {
    long long price = 0;
    const char *leader = "-";
    if (s->leader_id >= 0) {
        User *lu = find_user(s->leader_id);
        price = s->price;
        if (lu) leader = lu->username;
    }
    snprintf(buf, sz, "EVT\tROOM\t%d\t%lld\t%s\t%lld\t%lld\t%lld\t%d",
             s->id, price, leader, s->bid_time_ms, s->end_ms,
             now_epoch, s->extensions);
}

/* ===================== 1. Phat su kien thoi gian thuc ===================== */

/* Gui 1 dong TCP toi user dang online (theo send_line/send_all trong bai9/bai11). */
int send_to_user(int user_id, const char *line) {
    User *u = find_user(user_id);
    if (!u || u->conn_idx < 0 || u->conn_idx >= MAX_CLIENTS) return -1;
    Conn *c = &g_conns[u->conn_idx];
    if (c->fd < 0) return -1;
    if (send_line(c->fd, line) != 0) {
        disconnect_conn(c, "send_failed");
        return -1;
    }
    return 0;
}

/* Broadcast TCP toi moi thanh vien online trong phong (mau vong lap bai4/bai12). */
int broadcast_room(int session_id, int except_user_id, const char *line) {
    int sent = 0;
    for (int i = 0; i < g_user_count; i++) {
        User *u = &g_users[i];
        if (u->room_id == session_id &&
            u->id != except_user_id &&
            u->conn_idx >= 0) {
            if (send_to_user(u->id, line) == 0) sent++;
        }
    }
    return sent;
}

void send_room_state(int session_id, int target_fd, long long now_epoch) {
    Session *s = find_session(session_id);
    if (!s || target_fd < 0) return;
    char line[256];
    format_room_state(s, now_epoch, line, sizeof(line));
    send_line_fd(target_fd, line);
}

void send_win_notice(const Session *s, int target_fd, long long now_epoch) {
    if (!s || target_fd < 0) return;
    long long remain = s->price - s->deposit_amount;
    char line[256];
    snprintf(line, sizeof(line), "EVT\tWIN\t%d\t%lld\t%lld\t%lld\t%lld\t%lld",
             s->id, s->price, s->deposit_amount, remain,
             s->confirm_deadline_ms, now_epoch);
    send_line_fd(target_fd, line);
}

/* ===================== 2. Dong phien & Tu choi giai ===================== */

static int close_auction(Session *s, long long now_epoch,
                         const char *reason, Conn *buynow_conn) {
    static int refunded_idx[MAX_PARTS];
    Session s_bak = *s;
    int rcnt = 0;

    if (db_begin() != 0) return -1;

    int has_winner = (s->leader_id >= 0);
    s->bid_time_ms = 0;
    if (!has_winner) {
        s->status = ST_ENDED;
        s->result = RES_NO_BID;
        s->winner_id = -1;
        s->price = 0;
        s->confirm_deadline_ms = 0;
    } else {
        s->status = ST_PENDING;
        s->result = RES_WON;
        s->winner_id = s->leader_id;
        s->confirm_deadline_ms = now_epoch + CONFIRM_WIN_MS;
    }

    /* Hoan coc moi nguoi khong thang (khi winner_id == -1 thi hoan tat ca). */
    char dep_str[32];
    snprintf(dep_str, sizeof(dep_str), "%lld", s->deposit_amount);
    for (int i = 0; i < g_part_count; i++) {
        Part *p = &g_parts[i];
        if (p->session_id != s->id ||
            p->user_id == s->winner_id ||
            p->deposit_status != DEP_PAID) {
            continue;
        }
        p->deposit_status = DEP_REFUNDED;
        refunded_idx[rcnt++] = i;
        User *pu = find_user(p->user_id);
        if (db_save_part(p) != 0 ||
            db_log(s->id, now_epoch, "REFUND", p->user_id,
                   pu ? pu->username : "-", dep_str) != 0) {
            goto rollback;
        }
    }

    User *wu = has_winner ? find_user(s->winner_id) : NULL;
    const char *wname = wu ? wu->username : "-";
    char detail[32];
    if (has_winner) snprintf(detail, sizeof(detail), "%lld", s->price);
    else            snprintf(detail, sizeof(detail), "NO_BID");

    if (has_winner && reason && strcmp(reason, "BUYNOW") == 0) {
        if (db_log(s->id, now_epoch, "BUYNOW", s->winner_id, wname, detail) != 0)
            goto rollback;
    }
    if (db_save_session(s) != 0 ||
        db_log(s->id, now_epoch, "ENDED", s->winner_id, wname, detail) != 0 ||
        db_commit() != 0) {
        goto rollback;
    }

    /* Tra OK BUYNOW (neu do lenh BUYNOW) truoc khi phat cac su kien dong phien. */
    if (buynow_conn &&
        reply_ok(buynow_conn->fd, "BUYNOW", "%d\t%lld", s->id, s->buy_price) != 0) {
        disconnect_conn(buynow_conn, "send_failed");
    }

    long long final_price = has_winner ? s->price : 0;
    char line[160];
    snprintf(line, sizeof(line), "EVT\tENDED\t%d\t%d\t%s\t%lld",
             s->id, (int)s->result, wname, final_price);
    int bcast = broadcast_room(s->id, -1, line);

    snprintf(line, sizeof(line), "EVT\tREFUND\t%d\t%lld",
             s->id, s->deposit_amount);
    for (int i = 0; i < rcnt; i++) {
        send_to_user(g_parts[refunded_idx[i]].user_id, line);
    }

    if (wu && wu->conn_idx >= 0 && wu->conn_idx < MAX_CLIENTS &&
        g_conns[wu->conn_idx].fd >= 0) {
        send_win_notice(s, g_conns[wu->conn_idx].fd, now_epoch);
    }

    /* Don room_id cho MOI user (ke ca offline) khi phien ket thuc. */
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].room_id == s->id) g_users[i].room_id = -1;
    }

    log_msg("ROOM", "sid=%d ENDED reason=%s result=%d winner=%s price=%lld refund=%d bcast=%d",
            s->id, reason ? reason : "-", (int)s->result, wname,
            final_price, rcnt, bcast);
    return 0;

rollback:
    db_rollback();
    *s = s_bak;
    for (int i = 0; i < rcnt; i++) {
        g_parts[refunded_idx[i]].deposit_status = DEP_PAID;
    }
    log_msg("ROOM", "ERR: sid=%d close_auction(%s) db failed",
            s->id, reason ? reason : "-");
    return -1;
}

static int reject_prize(Session *s, long long now_epoch,
                        const char *reason, Conn *reject_conn) {
    User *w = find_user(s->winner_id);
    Part *p = find_part(s->id, s->winner_id);
    if (!w || !p) {
        log_msg("ROOM", "ERR: sid=%d reject_prize missing winner=%d",
                s->id, s->winner_id);
        return -1;
    }

    Session s_bak = *s;
    User w_bak = *w;
    Part p_bak = *p;

    Tier old_tier = tier_from_points(w->points);
    long long deducted = 0;
    int penalized = 0;

    s->status = ST_ENDED;
    s->result = RES_REJECTED;
    s->confirm_deadline_ms = 0;
    p->deposit_status = DEP_FORFEITED;
    w->violations++;

    if (w->violations >= VIOLATION_LIMIT) {
        penalized = 1;
        w->violations = 0;
        w->lock_until_ms = now_epoch + LOCK_DUR_MS;
        deducted = s->deposit_amount;
        if (deducted > w->points) deducted = w->points;
        w->points -= deducted;
    }
    Tier new_tier = tier_from_points(w->points);

    char dep_str[32];
    snprintf(dep_str, sizeof(dep_str), "%lld", s->deposit_amount);

    if (db_begin() != 0) goto rollback;
    if (db_save_session(s) != 0 ||
        db_save_part(p) != 0 ||
        db_save_user(w, now_epoch) != 0 ||
        db_log(s->id, now_epoch, reason, w->id, w->username, "") != 0 ||
        db_log(s->id, now_epoch, "FORFEIT", w->id, w->username, dep_str) != 0) {
        goto rollback;
    }
    if (penalized) {
        char pen_det[96];
        snprintf(pen_det, sizeof(pen_det), "deducted=%lld lock_until=%lld",
                 deducted, w->lock_until_ms);
        if (db_log(s->id, now_epoch, "PENALTY", w->id, w->username, pen_det) != 0)
            goto rollback;
        if (new_tier != old_tier) {
            char tier_det[32];
            snprintf(tier_det, sizeof(tier_det), "%d->%d",
                     (int)old_tier, (int)new_tier);
            if (db_log(s->id, now_epoch, "TIER", w->id, w->username, tier_det) != 0)
                goto rollback;
        }
    }
    if (db_commit() != 0) goto rollback;

    if (reject_conn &&
        reply_ok(reject_conn->fd, "REJECT", "%d\t%d\t%lld\t%lld\t%d",
                 s->id, w->violations, w->lock_until_ms,
                 w->points, (int)new_tier) != 0) {
        disconnect_conn(reject_conn, "send_failed");
    }

    char line[160];
    snprintf(line, sizeof(line), "EVT\tFORFEIT\t%d\t%lld",
             s->id, s->deposit_amount);
    send_to_user(w->id, line);

    if (penalized) {
        snprintf(line, sizeof(line), "EVT\tPENALTY\t%lld\t%lld\t%d\t%lld",
                 deducted, w->points, (int)new_tier, w->lock_until_ms);
        send_to_user(w->id, line);
    }
    if (new_tier != old_tier) {
        snprintf(line, sizeof(line), "EVT\tTIER\t%d\t%d\t%lld",
                 (int)old_tier, (int)new_tier, w->points);
        send_to_user(w->id, line);
    }

    log_msg("ROOM", "sid=%d %s uid=%d forfeit=%lld viol=%d pen=%d ded=%lld pts=%lld tier=%d->%d",
            s->id, reason ? reason : "REJECT", w->id, s->deposit_amount,
            w->violations, penalized, deducted, w->points,
            (int)old_tier, (int)new_tier);
    return 0;

rollback:
    db_rollback();
    *s = s_bak;
    *w = w_bak;
    *p = p_bak;
    return -1;
}

/* ===================== 3. Cac lenh phong & dau gia ===================== */

/* JOIN\t<sid> */
static void cmd_join(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "JOIN";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = require_session(c, cmd, a[0], ST_ACTIVE, "Phien khong dang dien ra");
    if (!s) return;

    if (u->room_id != -1 && u->room_id != s->id) {
        fail(c, cmd, 409, "Hay roi phong hien tai truoc");
        return;
    }

    const char *role_str = can_bid(u->id, s->id, now_epoch, NULL)
                               ? "BIDDER" : "SPECTATOR";
    Part *p = find_part(s->id, u->id);
    int undo_used = p ? p->undo_used : 0;

    u->room_id = s->id;
    log_msg("ROOM", "sid=%d JOIN uid=%d user=%s role=%s",
            s->id, u->id, u->username, role_str);

    if (reply_ok(c->fd, cmd, "%d\t%s\t%lld\t%lld\t%lld\t%d",
                 s->id, role_str, s->start_price, s->step,
                 s->buy_price, undo_used) != 0) {
        disconnect_conn(c, "send_failed");
        return;
    }
    send_room_state(s->id, c->fd, now_epoch);
}

/* LEAVE */
static void cmd_leave(Conn *c) {
    const char *cmd = "LEAVE";
    User *u = require_login(c, cmd);
    if (!u) return;

    if (u->room_id <= 0) {
        fail(c, cmd, 409, "Khong o trong phong nao");
        return;
    }
    int old_sid = u->room_id;
    u->room_id = -1;
    log_msg("ROOM", "sid=%d LEAVE uid=%d user=%s", old_sid, u->id, u->username);

    if (reply_ok(c->fd, cmd, "%d", old_sid) != 0)
        disconnect_conn(c, "send_failed");
}

/* BID\t<sid>\t<amount> */
static void cmd_bid(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "BID";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    long long amount = 0;
    if (split_args(args, a, MAX_ARGS) != 2 || parse_ll(a[1], &amount) != 0) {
        fail(c, cmd, 400, "Sai tham so BID");
        return;
    }
    Session *s = require_session(c, cmd, a[0], ST_ACTIVE, "Phien khong dang dien ra");
    if (!s || !require_bidder(c, cmd, u, s->id, now_epoch)) return;

    if (s->leader_id == u->id) {
        fail(c, cmd, 409, "Khong duoc tu to gia");
        return;
    }
    if (s->step <= 0) {
        fail(c, cmd, 500, "Du lieu buoc gia khong hop le");
        return;
    }

    long long min_bid = (s->leader_id < 0) ? s->start_price : (s->price + s->step);
    long long max_bid = (s->leader_id < 0) ? (s->start_price + 5 * s->step)
                                           : (s->price + 5 * s->step);
    if (amount < min_bid) {
        char msg[128];
        snprintf(msg, sizeof(msg), "Gia toi thieu hien tai la %lld", min_bid);
        fail(c, cmd, 422, msg);
        return;
    }
    if (amount > max_bid) {
        fail(c, cmd, 422, "Vuot tran 5 buoc gia");
        return;
    }
    if ((amount - min_bid) % s->step != 0) {
        fail(c, cmd, 422, "Gia phai theo boi so buoc gia");
        return;
    }

    Session s_bak = *s;
    int was_buynow = buy_now_avail(s);
    int old_leader_id = s->leader_id;
    long long old_price = s->price;

    s->prev_price = s->price;
    s->prev_leader_id = s->leader_id;
    s->price = amount;
    s->leader_id = u->id;
    s->bid_time_ms = now_epoch;

    /* Chong ban tia: gia han +15s toi da 5 lan khi con <= 15s cuoi. */
    int extended = 0;
    if (s->end_ms - now_epoch <= WARN_BEFORE_MS && s->extensions < MAX_EXTENSIONS) {
        s->end_ms += EXTEND_STEP_MS;
        s->extensions++;
        s->warned = 0;
        extended = 1;
    }
    int buynow_off = (was_buynow && !buy_now_avail(s));

    char detail[64];
    snprintf(detail, sizeof(detail), "%lld", amount);
    if (db_begin() != 0) {
        *s = s_bak;
        fail(c, cmd, 500, "Loi CSDL");
        return;
    }
    int ok = (db_save_session(s) == 0 &&
              db_log(s->id, now_epoch, "BID", u->id, u->username, detail) == 0);
    if (ok && extended) {
        char ext_det[64];
        snprintf(ext_det, sizeof(ext_det), "ext=%d end_ms=%lld",
                 s->extensions, s->end_ms);
        ok = (db_log(s->id, now_epoch, "EXTEND", u->id, u->username, ext_det) == 0);
    }
    if (ok && buynow_off)
        ok = (db_log(s->id, now_epoch, "BUYNOW_OFF", u->id, u->username, detail) == 0);
    if (!ok || db_commit() != 0) {
        db_rollback();
        *s = s_bak;
        fail(c, cmd, 500, "Loi luu luot tra gia");
        return;
    }

    if (reply_ok(c->fd, cmd, "%d\t%lld", s->id, amount) != 0)
        disconnect_conn(c, "send_failed");

    char room_line[256];
    format_room_state(s, now_epoch, room_line, sizeof(room_line));
    int bcast = broadcast_room(s->id, -1, room_line);

    if (old_leader_id > 0 && old_leader_id != u->id) {
        char outbid_line[160];
        snprintf(outbid_line, sizeof(outbid_line), "EVT\tOUTBID\t%d\t%lld\t%s",
                 s->id, amount, u->username);
        send_to_user(old_leader_id, outbid_line);
    }

    if (extended)
        log_msg("ROOM", "sid=%d EXTEND ext=%d/%d end_ms=%lld",
                s->id, s->extensions, MAX_EXTENSIONS, s->end_ms);
    if (buynow_off)
        log_msg("ROOM", "sid=%d BUYNOW_OFF price=%lld buy_price=%lld",
                s->id, s->price, s->buy_price);
    log_msg("ROOM", "sid=%d BID uid=%d %lld (prev=%lld ext=%d) bcast=%d",
            s->id, u->id, amount, old_price, s->extensions, bcast);
}

/* UNDO\t<sid> */
static void cmd_undo(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "UNDO";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = require_session(c, cmd, a[0], ST_ACTIVE, "Phien khong dang dien ra");
    if (!s || !require_bidder(c, cmd, u, s->id, now_epoch)) return;

    /* 4 dieu kien hoan tac */
    Part *p = find_part(s->id, u->id);
    if (s->leader_id != u->id) {
        fail(c, cmd, 409, "Ban khong phai nguoi dan dau");
        return;
    }
    if (!p || p->undo_used != 0) {
        fail(c, cmd, 409, "Ban da dung luot hoan tac");
        return;
    }
    if (s->bid_time_ms <= 0 || now_epoch - s->bid_time_ms > UNDO_WIN_MS) {
        fail(c, cmd, 422, "Da qua cua so 5 giay hoan tac");
        return;
    }
    if (s->end_ms - now_epoch <= UNDO_HIDE_MS) {
        fail(c, cmd, 422, "Khong the hoan tac trong 30 giay cuoi");
        return;
    }

    Session s_bak = *s;
    Part p_bak = *p;
    int was_buynow = buy_now_avail(s);
    long long undone_price = s->price;

    /* Khoi phuc trang thai lien truoc va chan hoan tac day chuyen */
    s->price = s->prev_price;
    s->leader_id = s->prev_leader_id;
    s->bid_time_ms = 0;
    s->prev_price = 0;
    s->prev_leader_id = -1;
    p->undo_used = 1;

    int buynow_on = (!was_buynow && buy_now_avail(s));
    char detail[64];
    snprintf(detail, sizeof(detail), "%lld->%lld", undone_price, s->price);

    if (db_begin() != 0) {
        *s = s_bak;
        *p = p_bak;
        fail(c, cmd, 500, "Loi CSDL");
        return;
    }
    int ok = (db_save_session(s) == 0 &&
              db_save_part(p) == 0 &&
              db_log(s->id, now_epoch, "UNDO", u->id, u->username, detail) == 0);
    if (ok && buynow_on)
        ok = (db_log(s->id, now_epoch, "BUYNOW_ON", u->id, u->username, detail) == 0);
    if (!ok || db_commit() != 0) {
        db_rollback();
        *s = s_bak;
        *p = p_bak;
        fail(c, cmd, 500, "Loi luu hoan tac");
        return;
    }

    if (reply_ok(c->fd, cmd, "%d", s->id) != 0)
        disconnect_conn(c, "send_failed");

    char room_line[256];
    format_room_state(s, now_epoch, room_line, sizeof(room_line));
    int bcast = broadcast_room(s->id, -1, room_line);

    if (buynow_on)
        log_msg("ROOM", "sid=%d BUYNOW_ON price=%lld buy_price=%lld",
                s->id, s->price, s->buy_price);
    log_msg("ROOM", "sid=%d UNDO uid=%d %lld->%lld bcast=%d",
            s->id, u->id, undone_price, s->price, bcast);
}

/* BUYNOW\t<sid> */
static void cmd_buynow(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "BUYNOW";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = require_session(c, cmd, a[0], ST_ACTIVE, "Phien khong dang dien ra");
    if (!s || !require_bidder(c, cmd, u, s->id, now_epoch)) return;

    if (!buy_now_avail(s)) {
        fail(c, cmd, 422, "Mua ngay khong kha dung");
        return;
    }

    Session s_bak = *s;
    s->price = s->buy_price;
    s->leader_id = u->id;
    s->bid_time_ms = 0;

    if (close_auction(s, now_epoch, "BUYNOW", c) != 0) {
        *s = s_bak;
        fail(c, cmd, 500, "Loi chot phien mua ngay");
    }
}

/* CONFIRM\t<sid> */
static void cmd_confirm(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "CONFIRM";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = require_session(c, cmd, a[0], ST_PENDING,
                                 "Phien khong o trang thai cho xac nhan");
    if (!s) return;

    if (s->winner_id != u->id) {
        fail(c, cmd, 403, "Ban khong phai nguoi thang phien nay");
        return;
    }
    Part *p = find_part(s->id, u->id);
    if (!p) {
        fail(c, cmd, 500, "Thieu thong tin tien coc");
        return;
    }

    Session s_bak = *s;
    Part p_bak = *p;
    User u_bak = *u;

    Tier old_tier = tier_from_points(u->points);
    long long pay_remain = s->price - s->deposit_amount;

    s->status = ST_ENDED;
    s->result = RES_WON;
    s->confirm_deadline_ms = 0;
    p->deposit_status = DEP_DEDUCTED;
    u->points += s->price;
    Tier new_tier = tier_from_points(u->points);

    char detail[64];
    snprintf(detail, sizeof(detail), "remain=%lld", pay_remain);

    if (db_begin() != 0) goto rollback;
    if (db_save_session(s) != 0 ||
        db_save_part(p) != 0 ||
        db_save_user(u, now_epoch) != 0 ||
        db_log(s->id, now_epoch, "CONFIRM", u->id, u->username, detail) != 0) {
        goto rollback;
    }
    if (new_tier != old_tier) {
        char tier_det[32];
        snprintf(tier_det, sizeof(tier_det), "%d->%d",
                 (int)old_tier, (int)new_tier);
        if (db_log(s->id, now_epoch, "TIER", u->id, u->username, tier_det) != 0)
            goto rollback;
    }
    if (db_commit() != 0) goto rollback;

    if (reply_ok(c->fd, cmd, "%d\t%lld\t%lld\t%d",
                 s->id, pay_remain, u->points, (int)new_tier) != 0) {
        disconnect_conn(c, "send_failed");
    }
    if (new_tier != old_tier) {
        char line[128];
        snprintf(line, sizeof(line), "EVT\tTIER\t%d\t%d\t%lld",
                 (int)old_tier, (int)new_tier, u->points);
        send_to_user(u->id, line);
    }
    log_msg("ROOM", "sid=%d CONFIRM uid=%d remain=%lld pts=%lld tier=%d->%d",
            s->id, u->id, pay_remain, u->points, (int)old_tier, (int)new_tier);
    return;

rollback:
    db_rollback();
    *s = s_bak;
    *p = p_bak;
    *u = u_bak;
    fail(c, cmd, 500, "Loi luu xac nhan giai");
}

/* REJECT\t<sid> */
static void cmd_reject(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "REJECT";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = require_session(c, cmd, a[0], ST_PENDING,
                                 "Phien khong o trang thai cho xac nhan");
    if (!s) return;

    if (s->winner_id != u->id) {
        fail(c, cmd, 403, "Ban khong phai nguoi thang phien nay");
        return;
    }
    if (reject_prize(s, now_epoch, "REJECT", c) != 0)
        fail(c, cmd, 500, "Loi luu tu choi giai");
}

/* ===================== 4. Bo dinh tuyen & Tick ===================== */

int handle_auction_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    if (strcmp(cmd, "JOIN") == 0)         cmd_join(c, args, now_epoch);
    else if (strcmp(cmd, "LEAVE") == 0)   cmd_leave(c);
    else if (strcmp(cmd, "BID") == 0)     cmd_bid(c, args, now_epoch);
    else if (strcmp(cmd, "UNDO") == 0)    cmd_undo(c, args, now_epoch);
    else if (strcmp(cmd, "BUYNOW") == 0)  cmd_buynow(c, args, now_epoch);
    else if (strcmp(cmd, "CONFIRM") == 0) cmd_confirm(c, args, now_epoch);
    else if (strcmp(cmd, "REJECT") == 0)  cmd_reject(c, args, now_epoch);
    else return 0;
    return 1;
}

void tick_auction(long long now_epoch, long long now_mono) {
    /* 1. Idle timeout tung client (dong ho don dieu; mo rong tu bai11/server.c) */
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_conns[i].fd >= 0 &&
            now_mono - g_conns[i].last_seen_ms > IDLE_TIMEOUT_MS) {
            disconnect_conn(&g_conns[i], "idle_timeout");
        }
    }

    /* 2. Kiem tra phien ST_ACTIVE (canh bao 15s cuoi + het gio) va ST_PENDING */
    for (int i = 0; i < g_session_count; i++) {
        Session *s = &g_sessions[i];
        if (s->status == ST_ACTIVE) {
            if (!s->warned &&
                s->end_ms - now_epoch <= WARN_BEFORE_MS &&
                now_epoch < s->end_ms) {
                s->warned = 1;
                if (db_save_session(s) != 0) {
                    s->warned = 0;
                } else {
                    char line[128];
                    snprintf(line, sizeof(line), "EVT\tWARN\t%d\t%lld\t%lld",
                             s->id, s->end_ms, now_epoch);
                    int bcast = broadcast_room(s->id, -1, line);
                    log_msg("ROOM", "sid=%d WARN end_ms=%lld bcast=%d",
                            s->id, s->end_ms, bcast);
                }
            }
            if (now_epoch >= s->end_ms) {
                close_auction(s, now_epoch, "TIMEUP", NULL);
            }
        } else if (s->status == ST_PENDING) {
            if (now_epoch >= s->confirm_deadline_ms) {
                reject_prize(s, now_epoch, "TIMEOUT", NULL);
            }
        }
    }
}
