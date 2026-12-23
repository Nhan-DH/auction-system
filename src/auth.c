/* Chu file: Do Hong Nhan (20235797) — xem plans/plan-nhan.md */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <string.h>

int handle_auth_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    /* TODO (Nhan — xem plans/plan-nhan.md):
     * - REGISTER <user> <pass> <phone> <email>: kiem tra duy nhat, hash_password(), db_save_user().
     * - LOGIN <user> <pass>: verify_password(), da phien cu (EVT KICKED),
     *   gui OK LOGIN + EVT ROOM (neu ST_ACTIVE) + EVT WIN (neu ST_PENDING).
     *   Nho che mat khau pass=*** khi log [AUTH].
     * - LOGOUT: dat room_id = -1, conn_idx = -1, c->user_id = -1.
     * - USERS (Admin): tra ITEM USERS ... + OK USERS <count>.
     * Tra 1 neu da xu ly cmd, 0 neu khong phai lenh cua auth.c.
     */
    (void)args;
    (void)now_epoch;
    if (strcmp(cmd, "REGISTER") == 0 || strcmp(cmd, "LOGIN") == 0 ||
        strcmp(cmd, "LOGOUT") == 0   || strcmp(cmd, "USERS") == 0) {
        reply_err(c->fd, cmd, 500, "Chua cai dat (xem plans/plan-nhan.md)");
        return 1;
    }
    return 0;
}
