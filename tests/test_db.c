/* Chu file: Nguyen Khac Thanh Liem (20235764) — kiem thu tang CSDL SQLite 3 (4 bang) */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define TEST_DB_PATH "data/test_auction.db"

static void cleanup_db_files(void) {
    remove(TEST_DB_PATH);
    remove(TEST_DB_PATH "-wal");
    remove(TEST_DB_PATH "-shm");
    remove(TEST_DB_PATH "-journal");
}

static void test_init_and_seed(long long now) {
    cleanup_db_files();
    assert(db_init(TEST_DB_PATH, now) == 0);
    assert(g_user_count == 1);

    User *admin = find_user_by_name(DEFAULT_ADMIN_USER);
    assert(admin != NULL);
    assert(admin->id >= 1);
    assert(admin->role == ROLE_ADMIN);
    assert(verify_password(DEFAULT_ADMIN_PASS, admin->pass_hash) == 1);
    assert(verify_password("wrongpass", admin->pass_hash) == 0);
    printf("[PASS] db_init + seed Admin + verify_password\n");
}

static void test_crud_and_logs(long long now, int *active_sid, int *pending_sid,
                               int *bidder_uid) {
    /* 1. User INSERT + UPDATE */
    User u;
    memset(&u, 0, sizeof(u));
    snprintf(u.username, sizeof(u.username), "an");
    assert(hash_password("secret123", u.pass_hash) == 0);
    snprintf(u.phone, sizeof(u.phone), "0912345678");
    snprintf(u.email, sizeof(u.email), "an@example.com");
    u.role = ROLE_USER;
    u.conn_idx = -1;
    u.room_id = -1;
    assert(db_save_user(&u, now) == 0);
    assert(u.id >= 2);
    u.points = VIP_POINTS;
    assert(db_save_user(&u, now) == 0);
    g_users[g_user_count++] = u;
    *bidder_uid = u.id;

    /* 2. Session ST_ACTIVE (code=SP01) + Part DEP_PAID */
    Session s1;
    memset(&s1, 0, sizeof(s1));
    snprintf(s1.code, sizeof(s1.code), "SP01");
    snprintf(s1.name, sizeof(s1.name), "Dong ho co");
    snprintf(s1.condition, sizeof(s1.condition), "Tot");
    snprintf(s1.origin, sizeof(s1.origin), "Nhat");
    s1.min_tier = TIER_THUONG;
    s1.status = ST_ACTIVE;
    s1.result = RES_NONE;
    s1.start_ms = now - 10000;
    s1.end_ms = now + SESSION_DUR_MS;
    s1.start_price = 1000000;
    s1.step = 100000;
    s1.buy_price = 6000000;
    s1.deposit_rate = 25;
    s1.deposit_amount = (s1.start_price * s1.deposit_rate + 50) / 100;
    s1.leader_id = u.id;
    s1.price = 1100000;
    s1.winner_id = -1;
    assert(db_save_session(&s1) == 0);
    assert(s1.id >= 1);
    g_sessions[g_session_count++] = s1;
    assert(code_in_use("SP01") == 1);
    *active_sid = s1.id;

    Part p1 = { s1.id, u.id, DEP_PAID };
    assert(db_save_part(&p1) == 0);
    g_parts[g_part_count++] = p1;

    /* 3. Session ST_PENDING (code=SP02 — khong bi recovery dong vao) */
    Session s2 = s1;
    s2.id = 0;
    snprintf(s2.code, sizeof(s2.code), "SP02");
    snprintf(s2.name, sizeof(s2.name), "May anh film");
    s2.min_tier = TIER_VIP;
    s2.status = ST_PENDING;
    s2.winner_id = u.id;
    s2.confirm_deadline_ms = now + CONFIRM_WIN_MS;
    assert(db_save_session(&s2) == 0);
    assert(s2.id != s1.id);
    g_sessions[g_session_count++] = s2;
    assert(code_in_use("SP02") == 1);
    *pending_sid = s2.id;

    /* 4. Transaction rollback test */
    assert(db_begin() == 0);
    assert(db_log(s1.id, now, "TEMP", u.id, u.username, "will_rollback") == 0);
    assert(db_rollback() == 0);

    /* 5. db_log + db_send_logs qua socketpair */
    assert(db_begin() == 0);
    assert(db_log(s1.id, now, "BID", u.id, u.username, "1100000") == 0);
    assert(db_commit() == 0);

    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    assert(db_send_logs(s1.id, sv[0]) == 0);
    close(sv[0]);

    char buf[2048];
    ssize_t n = read(sv[1], buf, sizeof(buf) - 1);
    close(sv[1]);
    assert(n > 0);
    buf[n] = '\0';
    assert(strstr(buf, "will_rollback") == NULL);
    assert(strstr(buf, "ITEM\tLOG\t") != NULL);
    assert(strstr(buf, "\tBID\tan\t1100000\n") != NULL);
    assert(strstr(buf, "OK\tLOG\t1\n") != NULL);

    /* 5b. db_send_room_feed chi gui dien bien cong khai */
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    assert(db_send_room_feed(s1.id, sv[0]) == 0);
    close(sv[0]);
    n = read(sv[1], buf, sizeof(buf) - 1);
    close(sv[1]);
    assert(n > 0);
    buf[n] = '\0';
    assert(strstr(buf, "EVT\tFEED\t") != NULL);
    assert(strstr(buf, "\tBID\tan\t1100000\n") != NULL);
    assert(strstr(buf, "will_rollback") == NULL);
    printf("[PASS] CRUD (4 tables) + code_in_use + rollback + db_send_logs + db_send_room_feed\n");
}

static void test_recovery(long long now, int active_sid, int pending_sid,
                          int bidder_uid) {
    db_close();
    assert(db_init(TEST_DB_PATH, now + 5000) == 0);

    User *u = find_user(bidder_uid);
    assert(u != NULL && u->points == VIP_POINTS);
    assert(u->conn_idx == -1 && u->room_id == -1);

    Session *s1 = find_session(active_sid);
    assert(s1 != NULL);
    assert(strcmp(s1->code, "SP01") == 0);
    assert(strcmp(s1->name, "Dong ho co") == 0);
    assert(s1->status == ST_ENDED);
    assert(s1->result == RES_INTERRUPTED);
    assert(code_in_use("SP01") == 0);

    Part *p1 = find_part(active_sid, bidder_uid);
    assert(p1 != NULL && p1->deposit_status == DEP_REFUNDED);

    Session *s2 = find_session(pending_sid);
    assert(s2 != NULL);
    assert(s2->status == ST_PENDING);
    assert(s2->min_tier == TIER_VIP);
    assert(s2->winner_id == bidder_uid);
    assert(code_in_use("SP02") == 1);

    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    assert(db_send_logs(active_sid, sv[0]) == 0);
    close(sv[0]);

    char buf[2048];
    ssize_t n = read(sv[1], buf, sizeof(buf) - 1);
    close(sv[1]);
    assert(n > 0);
    buf[n] = '\0';
    assert(strstr(buf, "\tBID\tan\t1100000\n") != NULL);
    assert(strstr(buf, "\tINTERRUPTED\t-\tserver_restart\n") != NULL);
    assert(strstr(buf, "\tREFUND\tan\t250000\n") != NULL);
    assert(strstr(buf, "OK\tLOG\t3\n") != NULL);

    db_close();
    cleanup_db_files();
    printf("[PASS] crash recovery (ST_ACTIVE->RES_INTERRUPTED, DEP_REFUNDED, ST_PENDING preserved)\n");
}

int main(void) {
    long long now = now_epoch_ms();
    int active_sid = 0, pending_sid = 0, bidder_uid = 0;

    log_init("test_db", 1, 0);
    test_init_and_seed(now);
    test_crud_and_logs(now, &active_sid, &pending_sid, &bidder_uid);
    test_recovery(now, active_sid, pending_sid, bidder_uid);
    log_close();

    printf("=== ALL test_db CHECKS PASSED ===\n");
    return 0;
}
