/* Chu file: Trinh Duc Trung (20235854) — xem plans/plan-trung.md
 * Module sanh cho, quan tri phien, tien coc mo phong, quyen phong & lich su/nhat ky.
 * (Ban rut gon: 4 bang SQLite, 2 hang Thuong/VIP, nhac 5p/30s cho ROLE_USER, LOG chi Admin.)
 *
 * Tai su dung HW cua Trung (KHONG dung HW7/HW8, KHONG fork/pthread):
 * - HW1/main.c: tu duy tra cuu RAM, kiem tra trang thai tai khoan/khoa (find_acc, login, search_acc).
 * - HW4/server.c & HW5/server.c: tu duy kiem tra chuoi dau vao (is_valid_string).
 * - HW11/server.c: parse_int_arg(), trim_line(), vong select()+timeval.
 */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#define MAX_ARGS 16

/* ===================== 1. 5 ham dan xuat dung chung ===================== */

Tier tier_from_points(long long pts) {
    return (pts >= VIP_POINTS) ? TIER_VIP : TIER_THUONG;
}

int is_locked(const User *u, long long now_epoch) {
    return (u && now_epoch < u->lock_until_ms) ? 1 : 0;
}

int has_pending_confirm(int user_id) {
    for (int i = 0; i < g_session_count; i++) {
        if (g_sessions[i].status == ST_PENDING &&
            g_sessions[i].winner_id == user_id) {
            return 1;
        }
    }
    return 0;
}

int buy_now_avail(const Session *s) {
    if (!s) return 0;
    return (s->status == ST_ACTIVE && s->buy_price > 0 &&
            (s->leader_id < 0 || s->price < s->buy_price)) ? 1 : 0;
}

int can_bid(int user_id, int session_id, long long now_epoch,
            const char **reason_out) {
    const char *reason = NULL;
    User *u = find_user(user_id);
    Session *s = find_session(session_id);
    Part *p = find_part(session_id, user_id);

    if (!u || !s)                                      reason = "Khong tim thay du lieu";
    else if (u->role != ROLE_USER)                     reason = "Admin khong duoc dau gia";
    else if (tier_from_points(u->points) < s->min_tier) reason = "Chua du hang VIP";
    else if (is_locked(u, now_epoch))                  reason = "Tai khoan dang bi khoa";
    else if (has_pending_confirm(user_id))             reason = "Dang co phien cho xac nhan giai";
    else if (!p || p->deposit_status != DEP_PAID)      reason = "Chua nop tien coc";

    if (reason_out) *reason_out = reason;
    return reason == NULL ? 1 : 0;
}

/* ===================== 2. Helper noi bo ===================== */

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

static User *require_admin(Conn *c, const char *cmd) {
    User *u = require_login(c, cmd);
    if (!u) return NULL;
    if (u->role != ROLE_ADMIN) {
        fail(c, cmd, 403, "Chi Admin duoc thuc hien");
        return NULL;
    }
    return u;
}

static User *require_user_role(Conn *c, const char *cmd) {
    User *u = require_login(c, cmd);
    if (!u) return NULL;
    if (u->role != ROLE_USER) {
        fail(c, cmd, 403, "Admin khong duoc thuc hien thao tac nay");
        return NULL;
    }
    return u;
}

static Session *find_sid_or_fail(Conn *c, const char *cmd, const char *sid_str) {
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
    return s;
}

static int copy_clean_checked(char *dst, size_t dst_sz, const char *src,
                              int required) {
    if (!src) return -1;
    size_t len = strlen(src);
    if (required && len == 0) return -1;
    if (len >= dst_sz) return -1;
    memcpy(dst, src, len + 1);
    sanitize_field(dst);
    return 0;
}

static const char *session_winner_name(const Session *s) {
    if (!s || s->result != RES_WON || s->winner_id <= 0) return "-";
    User *wu = find_user(s->winner_id);
    return wu ? wu->username : "-";
}

/* ===================== 3. Quan tri phien: CREATE, CANCEL ===================== */

/* CREATE\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<start_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate> */
static void cmd_create(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "CREATE";
    User *admin = require_admin(c, cmd);
    if (!admin) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 12) {
        fail(c, cmd, 400, "Sai so tham so CREATE (can 12 cot)");
        return;
    }

    int min_tier = 0, deposit_rate = 0;
    long long start_ms = 0, start_price = 0, step = 0, buy_price = 0;

    if (parse_int_range(a[6], (int)TIER_THUONG, (int)TIER_VIP, &min_tier) != 0 ||
        parse_ll(a[7], &start_ms) != 0 ||
        parse_ll(a[8], &start_price) != 0 ||
        parse_ll(a[9], &step) != 0 ||
        parse_ll(a[10], &buy_price) != 0 ||
        parse_int_range(a[11], 20, 30, &deposit_rate) != 0) {
        fail(c, cmd, 400, "Gia tri so khong hop le");
        return;
    }

    if (start_ms <= now_epoch) {
        fail(c, cmd, 400, "Gio bat dau phai o tuong lai");
        return;
    }
    if (start_price <= 0 || start_price > MAX_PRICE) {
        fail(c, cmd, 400, "Gia khoi diem phai trong (0, MAX_PRICE]");
        return;
    }
    if (step <= 0 || step > MAX_PRICE || step * 10 < start_price) {
        fail(c, cmd, 400, "Buoc gia phai >= 1/10 gia khoi diem");
        return;
    }
    if (buy_price != 0 &&
        (buy_price < 5 * start_price || buy_price > 10 * start_price)) {
        fail(c, cmd, 400, "Gia mua ngay phai bang 0 hoac trong [5x, 10x] gia khoi diem");
        return;
    }

    Session tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (copy_clean_checked(tmp.code, sizeof(tmp.code), a[0], 1) != 0 ||
        copy_clean_checked(tmp.name, sizeof(tmp.name), a[1], 1) != 0 ||
        copy_clean_checked(tmp.image, sizeof(tmp.image), a[2], 0) != 0 ||
        copy_clean_checked(tmp.condition, sizeof(tmp.condition), a[3], 1) != 0 ||
        copy_clean_checked(tmp.origin, sizeof(tmp.origin), a[4], 1) != 0 ||
        copy_clean_checked(tmp.rules, sizeof(tmp.rules), a[5], 0) != 0) {
        fail(c, cmd, 400, "Chuoi thong tin san pham rong hoac qua dai");
        return;
    }

    /* Tai dau gia: chi chan 409 neu ma SP dang o phien mo hoac da ban (RES_WON) */
    if (code_in_use(tmp.code)) {
        fail(c, cmd, 409, "Ma san pham dang co phien hoat dong hoac da ban");
        return;
    }
    if (g_session_count >= MAX_SESSIONS) {
        fail(c, cmd, 500, "He thong da day phien");
        return;
    }

    long long deposit_amount = (start_price * deposit_rate + 50) / 100;
    tmp.min_tier = (Tier)min_tier;
    tmp.status = ST_UPCOMING;
    tmp.result = RES_NONE;
    tmp.start_ms = start_ms;
    tmp.end_ms = 0; /* Gan now_epoch + SESSION_DUR_MS khi phien thuc su mo */
    tmp.start_price = start_price;
    tmp.step = step;
    tmp.buy_price = buy_price;
    tmp.deposit_rate = deposit_rate;
    tmp.deposit_amount = deposit_amount;
    tmp.price = 0;
    tmp.leader_id = -1;
    tmp.extensions = 0;
    tmp.winner_id = -1;
    tmp.confirm_deadline_ms = 0;
    tmp.reminded = 0;
    tmp.warned = 0;

    int old_sess_count = g_session_count;
    Session *s = &g_sessions[g_session_count++];
    *s = tmp;

    if (db_begin() != 0 || db_save_session(s) != 0) goto rollback;

    char detail[160];
    snprintf(detail, sizeof(detail), "code=%s start=%lld dep=%lld",
             s->code, start_price, deposit_amount);
    if (db_log(s->id, now_epoch, "CREATE", admin->id, admin->username, detail) != 0 ||
        db_commit() != 0) {
        goto rollback;
    }

    log_msg("LOBBY", "CREATE sid=%d code=%s tier=%d start=%lld step=%lld buy=%lld deposit=%lld",
            s->id, s->code, (int)s->min_tier, start_price, step, buy_price, deposit_amount);
    if (reply_ok(c->fd, cmd, "%d", s->id) != 0)
        disconnect_conn(c, "send_failed");
    return;

rollback:
    db_rollback();
    g_session_count = old_sess_count;
    fail(c, cmd, 500, "Loi luu phien dau gia");
}

/* CANCEL\t<sid> */
static void cmd_cancel(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "CANCEL";
    User *admin = require_admin(c, cmd);
    if (!admin) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;
    if (s->status != ST_UPCOMING) {
        fail(c, cmd, 409, "Chi duoc huy phien sap dien ra");
        return;
    }

    static int refund_idx[MAX_PARTS];
    int rcnt = 0;

    Session s_bak = *s;
    s->status = ST_CANCELLED;

    if (db_begin() != 0) goto rollback;
    if (db_save_session(s) != 0 ||
        db_log(s->id, now_epoch, "CANCEL", admin->id, admin->username, "") != 0) {
        goto rollback;
    }

    char dep_str[32];
    snprintf(dep_str, sizeof(dep_str), "%lld", s->deposit_amount);
    for (int i = 0; i < g_part_count; i++) {
        Part *p = &g_parts[i];
        if (p->session_id != s->id || p->deposit_status != DEP_PAID) continue;

        p->deposit_status = DEP_REFUNDED;
        refund_idx[rcnt++] = i;
        User *pu = find_user(p->user_id);
        if (db_save_part(p) != 0 ||
            db_log(s->id, now_epoch, "REFUND", p->user_id,
                   pu ? pu->username : "-", dep_str) != 0) {
            goto rollback;
        }
    }

    if (db_commit() != 0) goto rollback;

    if (reply_ok(c->fd, cmd, "%d", s->id) != 0)
        disconnect_conn(c, "send_failed");

    char cancel_line[128], refund_line[128];
    snprintf(cancel_line, sizeof(cancel_line), "EVT\tCANCELLED\t%d", s->id);
    snprintf(refund_line, sizeof(refund_line), "EVT\tREFUND\t%d\t%lld",
             s->id, s->deposit_amount);
    for (int i = 0; i < rcnt; i++) {
        int uid = g_parts[refund_idx[i]].user_id;
        send_to_user(uid, cancel_line);
        send_to_user(uid, refund_line);
    }

    log_msg("LOBBY", "CANCEL sid=%d by=%s refund=%d", s->id, admin->username, rcnt);
    return;

rollback:
    db_rollback();
    *s = s_bak;
    for (int i = 0; i < rcnt; i++) {
        g_parts[refund_idx[i]].deposit_status = DEP_PAID;
    }
    fail(c, cmd, 500, "Loi huy phien dau gia");
}

/* ===================== 4. Sanh cho, Coc, Lich su & Nhat ky Admin ===================== */

/* LIST */
static void cmd_list(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "LIST";
    if (!require_login(c, cmd)) return;
    if (args) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }

    char line[512];
    int count = 0;
    for (int i = 0; i < g_session_count; i++) {
        const Session *s = &g_sessions[i];
        long long cur_price = (s->leader_id >= 0) ? s->price : 0;
        snprintf(line, sizeof(line),
                 "ITEM\tLIST\t%d\t%s\t%s\t%d\t%d\t%d\t%lld\t%lld\t%lld\t%lld\t%lld\t%s\t%lld",
                 s->id, s->code, s->name, (int)s->min_tier,
                 (int)s->status, (int)s->result, s->start_ms, s->end_ms,
                 s->start_price, cur_price, s->deposit_amount,
                 session_winner_name(s), now_epoch);
        if (send_line(c->fd, line) != 0) {
            disconnect_conn(c, "send_failed");
            return;
        }
        count++;
    }
    if (reply_ok(c->fd, cmd, "%d", count) != 0)
        disconnect_conn(c, "send_failed");
}

/* DETAIL\t<sid> */
static void cmd_detail(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "DETAIL";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;

    Part *p = find_part(s->id, u->id);
    int dep_st = p ? (int)p->deposit_status : (int)DEP_NONE;

    if (reply_ok(c->fd, cmd,
                 "%d\t%s\t%s\t%s\t%s\t%s\t%s\t%d\t%d\t%lld\t%lld\t%lld\t%lld\t%lld\t%d\t%lld\t%d\t%lld",
                 s->id, s->code, s->name, s->image, s->condition,
                 s->origin, s->rules, (int)s->min_tier, (int)s->status,
                 s->start_ms, s->end_ms, s->start_price, s->step, s->buy_price,
                 s->deposit_rate, s->deposit_amount, dep_st, now_epoch) != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* DEPOSIT\t<sid> */
static void cmd_deposit(Conn *c, char *args, long long now_epoch) {
    const char *cmd = "DEPOSIT";
    User *u = require_user_role(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;
    if (s->status != ST_UPCOMING) {
        fail(c, cmd, 409, "Chi duoc nop coc khi phien sap dien ra");
        return;
    }
    if (tier_from_points(u->points) < s->min_tier) {
        fail(c, cmd, 403, "Chua du hang VIP de nop coc phien nay");
        return;
    }
    if (is_locked(u, now_epoch)) {
        fail(c, cmd, 403, "Tai khoan dang bi khoa");
        return;
    }

    int old_part_count = g_part_count;
    Part *existing = find_part(s->id, u->id);
    if (existing && existing->deposit_status == DEP_PAID) {
        fail(c, cmd, 409, "Ban da nop coc cho phien nay");
        return;
    }

    int is_new = (existing == NULL);
    Part *p = get_or_create_part(s->id, u->id);
    if (!p) {
        fail(c, cmd, 500, "Da day danh sach nguoi tham gia");
        return;
    }
    Part p_bak = *p;
    p->deposit_status = DEP_PAID;

    char dep_str[32];
    snprintf(dep_str, sizeof(dep_str), "%lld", s->deposit_amount);
    if (db_begin() != 0 ||
        db_save_part(p) != 0 ||
        db_log(s->id, now_epoch, "DEPOSIT", u->id, u->username, dep_str) != 0 ||
        db_commit() != 0) {
        db_rollback();
        if (is_new) g_part_count = old_part_count;
        else        *p = p_bak;
        fail(c, cmd, 500, "Loi luu tien coc");
        return;
    }

    log_msg("LOBBY", "DEPOSIT sid=%d uid=%d user=%s amount=%lld",
            s->id, u->id, u->username, s->deposit_amount);
    if (reply_ok(c->fd, cmd, "%d\t%lld", s->id, s->deposit_amount) != 0)
        disconnect_conn(c, "send_failed");
}

/* HISTORY (User): moi phien da nop coc 1 dong */
static void cmd_history(Conn *c, char *args) {
    const char *cmd = "HISTORY";
    User *u = require_user_role(c, cmd);
    if (!u) return;
    if (args) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }

    char line[384];
    int count = 0;
    for (int i = 0; i < g_part_count; i++) {
        const Part *p = &g_parts[i];
        if (p->user_id != u->id || p->deposit_status == DEP_NONE) continue;
        const Session *s = find_session(p->session_id);
        if (!s) continue;

        long long final_price = (s->result == RES_WON) ? s->price : 0;
        snprintf(line, sizeof(line), "ITEM\tHISTORY\t%d\t%s\t%d\t%d\t%lld\t%s\t%d",
                 s->id, s->name, (int)s->status, (int)s->result,
                 final_price, session_winner_name(s), (int)p->deposit_status);
        if (send_line(c->fd, line) != 0) {
            disconnect_conn(c, "send_failed");
            return;
        }
        count++;
    }
    if (reply_ok(c->fd, cmd, "%d", count) != 0)
        disconnect_conn(c, "send_failed");
}

/* LOG\t<sid> (chi Admin) */
static void cmd_log(Conn *c, char *args) {
    const char *cmd = "LOG";
    if (!require_admin(c, cmd)) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;

    if (db_send_logs(s->id, c->fd) != 0)
        disconnect_conn(c, "send_failed");
}

/* ===================== 5. Bo dinh tuyen & Tick ===================== */

int handle_lobby_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    if (strcmp(cmd, "CREATE") == 0)       cmd_create(c, args, now_epoch);
    else if (strcmp(cmd, "CANCEL") == 0)  cmd_cancel(c, args, now_epoch);
    else if (strcmp(cmd, "LIST") == 0)    cmd_list(c, args, now_epoch);
    else if (strcmp(cmd, "DETAIL") == 0)  cmd_detail(c, args, now_epoch);
    else if (strcmp(cmd, "DEPOSIT") == 0) cmd_deposit(c, args, now_epoch);
    else if (strcmp(cmd, "HISTORY") == 0) cmd_history(c, args);
    else if (strcmp(cmd, "LOG") == 0)     cmd_log(c, args);
    else return 0;
    return 1;
}

void tick_lobby(long long now_epoch) {
    for (int i = 0; i < g_session_count; i++) {
        Session *s = &g_sessions[i];
        if (s->status != ST_UPCOMING) continue;

        /* 1. Nhac lich truoc 5 phut (30s DEMO_MODE) cho moi ROLE_USER online (khong gui bu) */
        if (!s->reminded &&
            s->start_ms - now_epoch <= REMIND_BEFORE_MS &&
            now_epoch < s->start_ms) {
            s->reminded = 1;
            if (db_save_session(s) != 0) {
                s->reminded = 0;
            } else {
                char line[128];
                snprintf(line, sizeof(line), "EVT\tREMIND\t%d\t%lld\t%lld",
                         s->id, s->start_ms, now_epoch);
                int sent = 0;
                for (int j = 0; j < g_user_count; j++) {
                    if (g_users[j].role == ROLE_USER && g_users[j].conn_idx >= 0) {
                        if (send_to_user(g_users[j].id, line) == 0) sent++;
                    }
                }
                log_msg("LOBBY", "REMIND sid=%d sent=%d", s->id, sent);
            }
        }

        /* 2. Tu dong mo phien dung gio: end_ms = now_epoch + SESSION_DUR_MS */
        if (now_epoch >= s->start_ms) {
            Session s_bak = *s;
            s->status = ST_ACTIVE;
            s->end_ms = now_epoch + SESSION_DUR_MS;
            s->price = 0;
            s->leader_id = -1;
            s->winner_id = -1;
            s->confirm_deadline_ms = 0;

            if (db_begin() != 0 ||
                db_save_session(s) != 0 ||
                db_log(s->id, now_epoch, "OPENED", -1, "-", "") != 0 ||
                db_commit() != 0) {
                db_rollback();
                *s = s_bak;
                log_msg("LOBBY", "ERR: OPENED sid=%d db failed", s->id);
                continue;
            }
            log_msg("LOBBY", "OPENED sid=%d end_ms=%lld", s->id, s->end_ms);
        }
    }
}
