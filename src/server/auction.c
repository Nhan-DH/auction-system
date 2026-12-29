/* Chu file: Nguyen Khac Thanh Liem (20235764) — xem plans/plan-liem.md
 * Module dau gia thoi gian thuc: broadcast TCP, JOIN/LEAVE/BID/BUYNOW,
 * hau kiem giai thuong (CONFIRM/REJECT -> khoa 24h), dong phien va tick_auction().
 * (Ban rut gon: khong hoan tac gia, 2 hang Thuong/VIP, khong tru diem/ha hang.)
 *
 * Tai su dung HW cua Liem (KHONG dung HW7/HW8, KHONG UDP/SIGIO/fork/pthread):
 * - bai9/server.c & bai11/server.c: send_line()/send_all() (MSG_NOSIGNAL + EINTR),
 *   co lap loi tung ket noi khi gui that bai, ClientState.
 * - bai4/server.c & bai12/server.c: mau vong lap broadcast toi thanh vien trong phong.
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

/* Trợ giúp cô lập lỗi gửi trên từng socket: gửi 1 dòng TCP, nếu lỗi thì ngắt riêng
 * kết nối đó (`send_failed`) để 1 client rớt mạng không làm treo hay sập cả phòng. */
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

/* Đóng gói snapshot trạng thái phòng gửi về client để hiển thị giá/leader và tự đếm ngược:
 * EVT\tROOM\t<sid>\t<price>\t<leader_or_->\t<end_ms>\t<server_time_ms>\t<extensions> */
static void format_room_state(const Session *s, long long now_epoch,
                              char *buf, size_t sz) {
    long long price = 0;
    const char *leader = "-";
    if (s->leader_id >= 0) {
        User *lu = find_user(s->leader_id);
        price = s->price;
        if (lu) leader = lu->username;
    }
    snprintf(buf, sz, "EVT\tROOM\t%d\t%lld\t%s\t%lld\t%lld\t%d",
             s->id, price, leader, s->end_ms, now_epoch, s->extensions);
}

/* ===================== 1. Phát sự kiện thời gian thực TCP ===================== */

/* Gửi đích danh (unicast) 1 dòng TCP cho user đang online (OUTBID, REFUND, FORFEIT,
 * PENALTY, TIER); nếu gửi lỗi thì tự cô lập ngắt riêng kết nối đó. */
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

/* Broadcast tầng ứng dụng (TCP fan-out) tới mọi user đang ở cùng phòng và online
 * (trừ except_user_id nếu >= 0); trả về số client nhận thành công để ghi log bcast=. */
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

/* Broadcast 1 sự kiện diễn biến công khai (EVT\tFEED) tới toàn phòng (BID, EXTEND,
 * BUYNOW_OFF, WARN, BUYNOW, ENDED) để cập nhật cột Diễn biến trực tiếp. */
static void broadcast_feed(int sid, long long ts_ms, const char *ev,
                           const char *uname, const char *detail) {
    char clean_det[256];
    snprintf(clean_det, sizeof(clean_det), "%s", detail ? detail : "");
    sanitize_field(clean_det);

    char line[512];
    snprintf(line, sizeof(line), "EVT\tFEED\t%d\t%lld\t%s\t%s\t%s",
             sid, ts_ms, ev ? ev : "-", (uname && uname[0]) ? uname : "-",
             clean_det);
    broadcast_room(sid, -1, line);
}

/* Gửi riêng (unicast) snapshot EVT\tROOM cho 1 client (dùng khi mới JOIN hoặc reconnect). */
void send_room_state(int session_id, int target_fd, long long now_epoch) {
    Session *s = find_session(session_id);
    if (!s || target_fd < 0) return;
    char line[256];
    format_room_state(s, now_epoch, line, sizeof(line));
    send_line_fd(target_fd, line);
}

/* Gửi riêng (unicast) thông báo thắng giải EVT\tWIN kèm giá chốt, tiền cọc, số tiền
 * còn phải thanh toán (pay_remain) và hạn chót xác nhận cho người thắng. */
void send_win_notice(const Session *s, int target_fd, long long now_epoch) {
    if (!s || target_fd < 0) return;
    long long remain = s->price - s->deposit_amount;
    char line[256];
    snprintf(line, sizeof(line), "EVT\tWIN\t%d\t%lld\t%lld\t%lld\t%lld\t%lld",
             s->id, s->price, s->deposit_amount, remain,
             s->confirm_deadline_ms, now_epoch);
    send_line_fd(target_fd, line);
}

/* ===================== 2. Đóng phiên & Hậu kiểm từ chối giải ===================== */

/* Hàm dùng chung đóng phiên đấu giá khi hết giờ (TIMEUP) hoặc Mua ngay (BUYNOW) — STT 13, 14, 16.
 * Luồng xử lý:
 * 1. Sao lưu s_bak và mở transaction SQLite (lỗi bất kỳ bước nào sẽ rollback cả DB lẫn RAM).
 * 2. Không có người đặt giá -> chuyển thẳng ST_ENDED (RES_NO_BID);
 *    có người thắng -> chuyển ST_PENDING (RES_WON) và đặt hạn xác nhận confirm_deadline_ms.
 * 3. Lặp qua g_parts[] hoàn cọc (DEP_REFUNDED + log REFUND) cho toàn bộ người thua có cọc.
 * 4. Ghi log BUYNOW (nếu có) + ENDED, lưu session và commit transaction.
 * 5. Trả OK BUYNOW (nếu có), broadcast EVT ENDED + EVT FEED cho cả phòng, gửi riêng EVT REFUND
 *    cho từng người thua, gửi riêng EVT WIN cho người thắng (nếu online) và dọn room_id = -1
 *    cho mọi user (kể cả offline). */
static int close_auction(Session *s, long long now_epoch,
                         const char *reason, Conn *buynow_conn) {
    static int refunded_idx[MAX_PARTS];
    Session s_bak = *s;
    int rcnt = 0;

    /* Bước 1: Mở transaction để cập nhật session + hoàn cọc + log nguyên tử (ACID) */
    if (db_begin() != 0) return -1;

    /* Bước 2: Chốt trạng thái phiên (ST_ENDED nếu không ai đấu, ST_PENDING nếu có người thắng) */
    int has_winner = (s->leader_id >= 0);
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

    /* Bước 3: Hoàn tiền cọc cho tất cả người đã nộp cọc nhưng không phải người thắng */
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

    /* Bước 4: Ghi nhật ký BUYNOW (nếu có), ENDED, lưu session và commit SQLite */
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

    /* Bước 5: Chỉ phát mạng sau khi commit DB thành công (OK BUYNOW, broadcast ENDED/FEED,
     * unicast REFUND cho người thua, unicast WIN cho người thắng) */
    if (buynow_conn &&
        reply_ok(buynow_conn->fd, "BUYNOW", "%d\t%lld", s->id, s->buy_price) != 0) {
        disconnect_conn(buynow_conn, "send_failed");
    }

    long long final_price = has_winner ? s->price : 0;
    char line[160];
    snprintf(line, sizeof(line), "EVT\tENDED\t%d\t%d\t%s\t%lld",
             s->id, (int)s->result, wname, final_price);
    int bcast = broadcast_room(s->id, -1, line);
    if (has_winner && reason && strcmp(reason, "BUYNOW") == 0) {
        broadcast_feed(s->id, now_epoch, "BUYNOW", wname, detail);
    }
    broadcast_feed(s->id, now_epoch, "ENDED", wname, detail);

    snprintf(line, sizeof(line), "EVT\tREFUND\t%d\t%lld",
             s->id, s->deposit_amount);
    const char *refund_reason = has_winner ? (reason ? reason : "ENDED") : "NO_BID";
    for (int i = 0; i < rcnt; i++) {
        int uid = g_parts[refunded_idx[i]].user_id;
        int sent = (send_to_user(uid, line) == 0) ? 1 : 0;
        User *pu = find_user(uid);
        log_msg("ROOM", "REFUND sid=%d uid=%d user=%s amount=%lld reason=%s sent=%d",
                s->id, uid, pu ? pu->username : "-", s->deposit_amount,
                refund_reason, sent);
    }

    if (wu && wu->conn_idx >= 0 && wu->conn_idx < MAX_CLIENTS &&
        g_conns[wu->conn_idx].fd >= 0) {
        send_win_notice(s, g_conns[wu->conn_idx].fd, now_epoch);
    }

    /* Dọn room_id = -1 cho MỌI user (kể cả offline) để không bị kẹt phòng cũ khi phiên đã đóng */
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].room_id == s->id) g_users[i].room_id = -1;
    }

    log_msg("ROOM", "sid=%d ENDED reason=%s result=%d winner=%s price=%lld refund=%d bcast=%d",
            s->id, reason ? reason : "-", (int)s->result, wname,
            final_price, rcnt, bcast);
    return 0;

rollback:
    /* Khôi phục toàn bộ thay đổi trên RAM khớp với DB vừa rollback */
    db_rollback();
    *s = s_bak;
    for (int i = 0; i < rcnt; i++) {
        g_parts[refunded_idx[i]].deposit_status = DEP_PAID;
    }
    log_msg("ROOM", "ERR: sid=%d close_auction(%s) db failed",
            s->id, reason ? reason : "-");
    return -1;
}

/* Hàm dùng chung xử lý khi người thắng từ chối nhận giải (REJECT) hoặc quá hạn (TIMEOUT) — STT 16, 17.
 * Luồng xử lý:
 * 1. Tra cứu user thắng (w) và bản ghi tiền cọc (p), sao lưu s_bak/w_bak/p_bak.
 * 2. Chuyển phiên sang ST_ENDED (RES_REJECTED), tịch thu cọc (DEP_FORFEITED), cộng +1 vi phạm.
 * 3. Nếu đủ VIOLATION_LIMIT (2) -> khóa quyền đấu giá 24h (60s DEMO_MODE), đặt lại vi phạm = 0,
 *    KHÔNG trừ điểm tích lũy và KHÔNG hạ hạng.
 * 4. Ghi session, part, user và log (REJECT/TIMEOUT + FORFEIT + LOCK nếu khóa) trong 1 transaction.
 * 5. Trả OK REJECT (nếu chủ động từ chối), gửi riêng EVT FORFEIT và EVT PENALTY (nếu bị khóa). */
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
    int locked = 0;

    /* Bước 2: Hủy giao dịch, tịch thu toàn bộ tiền cọc và cộng +1 điểm vi phạm */
    s->status = ST_ENDED;
    s->result = RES_REJECTED;
    s->confirm_deadline_ms = 0;
    p->deposit_status = DEP_FORFEITED;
    w->violations++;

    /* Bước 3 (STT 17): Đủ 2 vi phạm -> khóa 24h (60s DEMO_MODE), reset vi phạm về 0, không trừ điểm */
    if (w->violations >= VIOLATION_LIMIT) {
        locked = 1;
        w->violations = 0;
        w->lock_until_ms = now_epoch + LOCK_DUR_MS;
    }

    char dep_str[32];
    snprintf(dep_str, sizeof(dep_str), "%lld", s->deposit_amount);

    /* Bước 4: Lưu toàn bộ thay đổi và nhật ký vào SQLite trong 1 transaction */
    if (db_begin() != 0) goto rollback;
    if (db_save_session(s) != 0 ||
        db_save_part(p) != 0 ||
        db_save_user(w, now_epoch) != 0 ||
        db_log(s->id, now_epoch, reason, w->id, w->username, "") != 0 ||
        db_log(s->id, now_epoch, "FORFEIT", w->id, w->username, dep_str) != 0) {
        goto rollback;
    }
    if (locked) {
        char lock_det[64];
        snprintf(lock_det, sizeof(lock_det), "lock_until=%lld", w->lock_until_ms);
        if (db_log(s->id, now_epoch, "LOCK", w->id, w->username, lock_det) != 0)
            goto rollback;
    }
    if (db_commit() != 0) goto rollback;

    /* Bước 5: Gửi phản hồi OK REJECT (nếu có) và sự kiện cá nhân EVT FORFEIT / EVT PENALTY */
    if (reject_conn &&
        reply_ok(reject_conn->fd, "REJECT", "%d\t%d\t%lld",
                 s->id, w->violations, w->lock_until_ms) != 0) {
        disconnect_conn(reject_conn, "send_failed");
    }

    char line[160];
    snprintf(line, sizeof(line), "EVT\tFORFEIT\t%d\t%lld",
             s->id, s->deposit_amount);
    send_to_user(w->id, line);

    if (locked) {
        snprintf(line, sizeof(line), "EVT\tPENALTY\t%lld", w->lock_until_ms);
        send_to_user(w->id, line);
    }

    log_msg("ROOM", "sid=%d %s uid=%d forfeit=%lld viol=%d locked=%d lock_until=%lld",
            s->id, reason ? reason : "REJECT", w->id, s->deposit_amount,
            w->violations, locked, w->lock_until_ms);
    return 0;

rollback:
    db_rollback();
    *s = s_bak;
    *w = w_bak;
    *p = p_bak;
    return -1;
}

/* ===================== 3. Các lệnh phòng & đấu giá ===================== */

/* STT 11 — Lệnh JOIN\t<sid>: tham gia phòng đấu giá đang diễn ra (ST_ACTIVE).
 * - Kiểm tra luật 1 phòng cho Bidder (chặn 409 nếu đang giữ giá cao nhất hoặc là Bidder ở phòng khác);
 *   Spectator/Admin được tự chuyển phòng; gọi lại cùng sid chạy idempotent (hỗ trợ reconnect).
 * - Phân vai BIDDER/SPECTATOR qua can_bid(), chỉ gửi unicast cho người vừa vào: OK JOIN,
 *   snapshot EVT ROOM (send_room_state) và phát lại lịch sử EVT FEED (db_send_room_feed). */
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

    /* Luat 1 phong cho Bidder; khoa chuyen phong neu dang giu gia cao nhat */
    if (u->room_id != -1 && u->room_id != s->id) {
        Session *cur = find_session(u->room_id);
        if (cur && cur->status == ST_ACTIVE && cur->leader_id == u->id) {
            fail(c, cmd, 409, "Dang giu gia cao nhat, khong the sang phong khac");
            return;
        }
        if (can_bid(u->id, u->room_id, now_epoch, NULL)) {
            fail(c, cmd, 409, "Hay roi phong hien tai truoc");
            return;
        }
    }

    const char *role_str = can_bid(u->id, s->id, now_epoch, NULL)
                               ? "BIDDER" : "SPECTATOR";
    u->room_id = s->id;
    log_msg("ROOM", "sid=%d JOIN uid=%d user=%s role=%s",
            s->id, u->id, u->username, role_str);

    if (reply_ok(c->fd, cmd, "%d\t%s\t%lld\t%lld\t%lld",
                 s->id, role_str, s->start_price, s->step,
                 s->buy_price) != 0) {
        disconnect_conn(c, "send_failed");
        return;
    }
    send_room_state(s->id, c->fd, now_epoch);
    if (c->fd >= 0 && db_send_room_feed(s->id, c->fd) != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/* STT 11 — Lệnh LEAVE: rời phòng hiện tại.
 * Chặn 409 nếu người dùng đang giữ giá cao nhất ở phiên ST_ACTIVE; ngược lại đặt room_id = -1. */
static void cmd_leave(Conn *c, char *args) {
    const char *cmd = "LEAVE";
    User *u = require_login(c, cmd);
    if (!u) return;
    if (args) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }

    if (u->room_id <= 0) {
        fail(c, cmd, 409, "Khong o trong phong nao");
        return;
    }
    Session *cur = find_session(u->room_id);
    if (cur && cur->status == ST_ACTIVE && cur->leader_id == u->id) {
        fail(c, cmd, 409, "Dang giu gia cao nhat, khong the roi phong");
        return;
    }
    int old_sid = u->room_id;
    u->room_id = -1;
    log_msg("ROOM", "sid=%d LEAVE uid=%d user=%s", old_sid, u->id, u->username);

    if (reply_ok(c->fd, cmd, "%d", old_sid) != 0)
        disconnect_conn(c, "send_failed");
}

/* STT 12 (Tố giá) & STT 14 (gia hạn chống bắn tỉa +15s) — Lệnh BID\t<sid>\t<amount>.
 * - Kiểm tra phiên ST_ACTIVE, quyền BIDDER (require_bidder), cấm tự tố giá (409),
 *   giá tối thiểu, trần 5 bước giá và bội số bước giá (422 kèm giá tối thiểu mới nhất).
 * - Nếu đặt hợp lệ trong 15s cuối và extensions < 5 -> cộng +15s, tăng extensions, reset warned = 0.
 * - Lưu trong 1 transaction SQLite (lỗi thì rollback cả DB & RAM); commit xong mới trả OK BID,
 *   broadcast EVT ROOM + EVT FEED cho cả phòng và gửi riêng EVT OUTBID cho người bị vượt giá. */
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

    s->price = amount;
    s->leader_id = u->id;

    /* STT 14 — Chống bắn tỉa: có BID hợp lệ trong 15s cuối -> gia hạn +15s (tối đa 5 lần), reset cờ cảnh báo */
    int extended = 0;
    if (s->end_ms - now_epoch <= WARN_BEFORE_MS && s->extensions < MAX_EXTENSIONS) {
        s->end_ms += EXTEND_STEP_MS;
        s->extensions++;
        s->warned = 0;
        extended = 1;
    }
    int buynow_off = (was_buynow && !buy_now_avail(s));

    char detail[64];
    char ext_det[64] = "";
    snprintf(detail, sizeof(detail), "%lld", amount);
    if (db_begin() != 0) {
        *s = s_bak;
        fail(c, cmd, 500, "Loi CSDL");
        return;
    }
    int ok = (db_save_session(s) == 0 &&
              db_log(s->id, now_epoch, "BID", u->id, u->username, detail) == 0);
    if (ok && extended) {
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
    broadcast_feed(s->id, now_epoch, "BID", u->username, detail);
    if (extended)
        broadcast_feed(s->id, now_epoch, "EXTEND", u->username, ext_det);
    if (buynow_off)
        broadcast_feed(s->id, now_epoch, "BUYNOW_OFF", u->username, detail);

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
    log_msg("ROOM", "sid=%d BID uid=%d %lld (buynow=%s ext=%d) bcast=%d",
            s->id, u->id, amount, buy_now_avail(s) ? "ON" : "OFF",
            s->extensions, bcast);
}

/* STT 13 — Lệnh BUYNOW\t<sid>: mua trực tiếp với giá mua ngay (cho phép cả người đang dẫn đầu).
 * Kiểm tra quyền BIDDER và buy_now_avail(), gán giá = buy_price rồi gọi thẳng close_auction()
 * để chốt phiên ngay sang ST_PENDING (không gia hạn) và từ chối mọi lệnh đến sau. */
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

    if (close_auction(s, now_epoch, "BUYNOW", c) != 0) {
        *s = s_bak;
        fail(c, cmd, 500, "Loi chot phien mua ngay");
    }
}

/* STT 16 (Xác nhận nhận giải & trừ cọc) & STT 17 (Tích điểm lên VIP) — Lệnh CONFIRM\t<sid>.
 * - Kiểm tra phiên ST_PENDING và đúng người thắng; tính pay_remain = price - deposit_amount.
 * - Đổi ST_ENDED / RES_WON / DEP_DEDUCTED, cộng điểm 1 VNĐ = 1 điểm; nếu vượt mốc 50 triệu
 *   (new_tier > old_tier) thì ghi thêm log TIER và gửi riêng EVT TIER nâng lên hạng VIP. */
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

    /* Bước tính hậu kiểm (STT 16) + cộng điểm & kiểm tra nâng hạng VIP (STT 17) */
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
    if (new_tier > old_tier) {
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
    if (new_tier > old_tier) {
        char line[128];
        snprintf(line, sizeof(line), "EVT\tTIER\t%d\t%lld",
                 (int)new_tier, u->points);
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

/* STT 16 & STT 17 — Lệnh REJECT\t<sid>: người thắng chủ động từ chối nhận giải.
 * Kiểm tra ST_PENDING và đúng winner_id rồi gọi reject_prize() để tịch thu cọc & cộng vi phạm/khóa. */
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

/* ===================== 4. Bộ định tuyến 6 lệnh & Timer định kỳ ===================== */

/* Điểm vào từ server_main.c (dispatch_line): định tuyến 6 lệnh của module đấu giá. */
int handle_auction_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    if (strcmp(cmd, "JOIN") == 0)         cmd_join(c, args, now_epoch);
    else if (strcmp(cmd, "LEAVE") == 0)   cmd_leave(c, args);
    else if (strcmp(cmd, "BID") == 0)     cmd_bid(c, args, now_epoch);
    else if (strcmp(cmd, "BUYNOW") == 0)  cmd_buynow(c, args, now_epoch);
    else if (strcmp(cmd, "CONFIRM") == 0) cmd_confirm(c, args, now_epoch);
    else if (strcmp(cmd, "REJECT") == 0)  cmd_reject(c, args, now_epoch);
    else return 0;
    return 1;
}

/* Điểm vào từ server_main.c (vòng lặp select() mỗi 200ms) — STT 14, 16, 17.
 * Duyệt toàn bộ phiên trên RAM theo đồng hồ server (now_epoch):
 * 1. Phiên ST_ACTIVE còn <= 15s và chưa cảnh báo -> đặt warned = 1, lưu DB + broadcast EVT WARN/FEED.
 * 2. Phiên ST_ACTIVE đã đến giờ kết thúc (now_epoch >= end_ms) -> gọi close_auction(..., "TIMEUP").
 * 3. Phiên ST_PENDING quá hạn xác nhận (now_epoch >= confirm_deadline_ms) -> gọi reject_prize(..., "TIMEOUT"). */
void tick_auction(long long now_epoch) {
    for (int i = 0; i < g_session_count; i++) {
        Session *s = &g_sessions[i];
        if (s->status == ST_ACTIVE) {
            if (!s->warned &&
                s->end_ms - now_epoch <= WARN_BEFORE_MS &&
                now_epoch < s->end_ms) {
                s->warned = 1;
                if (db_begin() != 0 ||
                    db_save_session(s) != 0 ||
                    db_log(s->id, now_epoch, "WARN", -1, "-", "") != 0 ||
                    db_commit() != 0) {
                    db_rollback();
                    s->warned = 0;
                } else {
                    char line[128];
                    snprintf(line, sizeof(line), "EVT\tWARN\t%d\t%lld\t%lld",
                             s->id, s->end_ms, now_epoch);
                    int bcast = broadcast_room(s->id, -1, line);
                    broadcast_feed(s->id, now_epoch, "WARN", "-", "");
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
