/* Chu file: Nguyen Khac Thanh Liem (20235764) — xem plans/plan-liem.md */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <string.h>

int send_to_user(int user_id, const char *line) {
    /* TODO (Liem — xem plans/plan-liem.md): tim User online va goi send_line(). */
    (void)user_id;
    (void)line;
    return -1;
}

int broadcast_room(int session_id, int except_user_id, const char *line) {
    /* TODO (Liem — xem plans/plan-liem.md): gui cho moi User online co room_id == session_id. */
    (void)session_id;
    (void)except_user_id;
    (void)line;
    return 0;
}

void send_room_state(int session_id, int target_fd, long long now_epoch) {
    /* TODO (Liem — xem plans/plan-liem.md): gui EVT ROOM (leader_id==-1 => price=0, leader="-"). */
    (void)session_id;
    (void)target_fd;
    (void)now_epoch;
}

void send_win_notice(const Session *s, int target_fd, long long now_epoch) {
    /* TODO (Liem — xem plans/plan-liem.md): gui EVT WIN. */
    (void)s;
    (void)target_fd;
    (void)now_epoch;
}

int handle_auction_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    /* TODO (Liem — xem plans/plan-liem.md):
     * JOIN (idempotent khi u->room_id == sid), LEAVE, BID (ERR 422 kem gia toi thieu moi nhat),
     * UNDO (4 dieu kien + reset bid_time_ms=0), BUYNOW, CONFIRM, REJECT.
     * Tra 1 neu da xu ly cmd, 0 neu khong phai lenh cua auction.c.
     */
    (void)args;
    (void)now_epoch;
    if (strcmp(cmd, "JOIN") == 0   || strcmp(cmd, "LEAVE") == 0   ||
        strcmp(cmd, "BID") == 0    || strcmp(cmd, "UNDO") == 0    ||
        strcmp(cmd, "BUYNOW") == 0 || strcmp(cmd, "CONFIRM") == 0 ||
        strcmp(cmd, "REJECT") == 0) {
        reply_err(c->fd, cmd, 500, "Chua cai dat (xem plans/plan-liem.md)");
        return 1;
    }
    return 0;
}

void tick_auction(long long now_epoch, long long now_mono) {
    /* TODO (Liem — xem plans/plan-liem.md):
     * 1. Idle timeout: now_mono - conn.last_seen_ms > IDLE_TIMEOUT_MS -> disconnect_conn().
     * 2. ST_ACTIVE: canh bao 15s cuoi (EVT WARN), het gio -> close_auction() (reset room_id=-1 ca offline).
     * 3. ST_PENDING: qua confirm_deadline_ms -> reject_prize().
     */
    (void)now_epoch;
    (void)now_mono;
}
