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
     * JOIN (idempotent khi u->room_id == sid; dang o phong khac: Bidder->409, Spectator/Admin tu chuyen),
     * LEAVE, BID (ERR 422 kem gia toi thieu moi nhat + chong ban tia + BUYNOW_OFF),
     * BUYNOW, CONFIRM (nang hang VIP), REJECT (2 vi pham -> khoa 24h, khong tru diem).
     * Tra 1 neu da xu ly cmd, 0 neu khong phai lenh cua auction.c.
     */
    (void)args;
    (void)now_epoch;
    if (strcmp(cmd, "JOIN") == 0   || strcmp(cmd, "LEAVE") == 0   ||
        strcmp(cmd, "BID") == 0    || strcmp(cmd, "BUYNOW") == 0  ||
        strcmp(cmd, "CONFIRM") == 0 || strcmp(cmd, "REJECT") == 0) {
        reply_err(c->fd, cmd, 500, "Chua cai dat (xem plans/plan-liem.md)");
        return 1;
    }
    return 0;
}

void tick_auction(long long now_epoch) {
    /* TODO (Liem — xem plans/plan-liem.md):
     * 1. ST_ACTIVE: canh bao 15s cuoi (EVT WARN), het gio -> close_auction() (reset room_id=-1 ca offline).
     * 2. ST_PENDING: qua confirm_deadline_ms -> reject_prize().
     * (Idle timeout da tach sang tick_idle() trong src/server_main.c.)
     */
    (void)now_epoch;
}
