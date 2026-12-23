/* Chu file: Trinh Duc Trung (20235854) — xem plans/plan-trung.md */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <string.h>

Tier tier_from_points(long long pts) {
    if (pts >= 200000000LL) return TIER_KIM_CUONG;
    if (pts >= 50000000LL)  return TIER_BACH_KIM;
    if (pts >= 10000000LL)  return TIER_VANG;
    return TIER_THUONG;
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
    Item *it = s ? find_item(s->item_id) : NULL;
    Part *p = find_part(session_id, user_id);

    if (!u || !s || !it)                          reason = "Khong tim thay du lieu";
    else if (u->role != ROLE_USER)                reason = "Admin khong duoc dau gia";
    else if (tier_from_points(u->points) < it->min_tier) reason = "Chua du hang";
    else if (is_locked(u, now_epoch))             reason = "Tai khoan dang bi khoa";
    else if (has_pending_confirm(user_id))        reason = "Dang co phien cho xac nhan giai";
    else if (!p || p->deposit_status != DEP_PAID) reason = "Chua nop tien coc";

    if (reason_out) *reason_out = reason;
    return reason == NULL ? 1 : 0;
}

int handle_lobby_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    /* TODO (Trung — xem plans/plan-trung.md):
     * LIST, DETAIL, SUB, UNSUB, DEPOSIT, HISTORY, LOG (goi db_send_logs),
     * CREATE (tinh so nguyen + tai dau gia SP cu), CANCEL (hoan coc trong DB transaction).
     * Tra 1 neu da xu ly cmd, 0 neu khong phai lenh cua lobby.c.
     */
    (void)args;
    (void)now_epoch;
    if (strcmp(cmd, "LIST") == 0   || strcmp(cmd, "DETAIL") == 0  ||
        strcmp(cmd, "SUB") == 0    || strcmp(cmd, "UNSUB") == 0   ||
        strcmp(cmd, "DEPOSIT") == 0 || strcmp(cmd, "HISTORY") == 0 ||
        strcmp(cmd, "LOG") == 0    || strcmp(cmd, "CREATE") == 0  ||
        strcmp(cmd, "CANCEL") == 0) {
        reply_err(c->fd, cmd, 500, "Chua cai dat (xem plans/plan-trung.md)");
        return 1;
    }
    return 0;
}

void tick_lobby(long long now_epoch) {
    /* TODO (Trung — xem plans/plan-trung.md):
     * 1. Phien ST_UPCOMING chua reminded va start_ms - now_epoch <= REMIND_BEFORE_MS -> EVT REMIND.
     * 2. Phien ST_UPCOMING den gio (now_epoch >= start_ms) -> ST_ACTIVE, end_ms = start_ms + SESSION_DUR_MS,
     *    ghi DB transaction + db_log("OPENED"), gui EVT OPENED.
     */
    (void)now_epoch;
}
