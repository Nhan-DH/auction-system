#include "db.h"
#include "logger.h"
#include "server.h"

#include <errno.h>
#include <sqlite3.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static sqlite3 *g_db = NULL;

static const char *SCHEMA_SQL =
    "PRAGMA journal_mode = WAL;"
    "PRAGMA synchronous  = NORMAL;"
    "PRAGMA foreign_keys = ON;"
    "PRAGMA busy_timeout = 3000;"
    "CREATE TABLE IF NOT EXISTS users ("
    "  id            INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  username      TEXT    NOT NULL UNIQUE,"
    "  pass_hash     TEXT    NOT NULL,"
    "  phone         TEXT    NOT NULL UNIQUE,"
    "  email         TEXT    NOT NULL UNIQUE,"
    "  role          INTEGER NOT NULL DEFAULT 0,"
    "  points        INTEGER NOT NULL DEFAULT 0 CHECK (points >= 0),"
    "  violations    INTEGER NOT NULL DEFAULT 0 CHECK (violations >= 0),"
    "  lock_until_ms INTEGER NOT NULL DEFAULT 0,"
    "  created_at_ms INTEGER NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS items ("
    "  id            INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  code          TEXT    NOT NULL UNIQUE,"
    "  name          TEXT    NOT NULL,"
    "  image         TEXT    NOT NULL DEFAULT '',"
    "  condition_txt TEXT    NOT NULL DEFAULT '',"
    "  origin        TEXT    NOT NULL DEFAULT '',"
    "  rules         TEXT    NOT NULL DEFAULT '',"
    "  min_tier      INTEGER NOT NULL DEFAULT 0"
    ");"
    "CREATE TABLE IF NOT EXISTS sessions ("
    "  id                  INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  item_id             INTEGER NOT NULL REFERENCES items(id),"
    "  status              INTEGER NOT NULL,"
    "  result              INTEGER NOT NULL DEFAULT 0,"
    "  start_ms            INTEGER NOT NULL,"
    "  end_ms              INTEGER NOT NULL,"
    "  start_price         INTEGER NOT NULL CHECK (start_price > 0),"
    "  step                INTEGER NOT NULL CHECK (step > 0),"
    "  buy_price           INTEGER NOT NULL DEFAULT 0,"
    "  deposit_rate        INTEGER NOT NULL CHECK (deposit_rate BETWEEN 20 AND 30),"
    "  deposit_amount      INTEGER NOT NULL CHECK (deposit_amount >= 0),"
    "  price               INTEGER NOT NULL DEFAULT 0,"
    "  leader_id           INTEGER NOT NULL DEFAULT -1,"
    "  prev_price          INTEGER NOT NULL DEFAULT 0,"
    "  prev_leader_id      INTEGER NOT NULL DEFAULT -1,"
    "  bid_time_ms         INTEGER NOT NULL DEFAULT 0,"
    "  extensions          INTEGER NOT NULL DEFAULT 0,"
    "  winner_id           INTEGER NOT NULL DEFAULT -1,"
    "  confirm_deadline_ms INTEGER NOT NULL DEFAULT 0,"
    "  reminded            INTEGER NOT NULL DEFAULT 0,"
    "  warned              INTEGER NOT NULL DEFAULT 0"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_sessions_status ON sessions(status);"
    "CREATE INDEX IF NOT EXISTS idx_sessions_item   ON sessions(item_id);"
    "CREATE TABLE IF NOT EXISTS participants ("
    "  session_id     INTEGER NOT NULL REFERENCES sessions(id),"
    "  user_id        INTEGER NOT NULL REFERENCES users(id),"
    "  registered     INTEGER NOT NULL DEFAULT 0,"
    "  deposit_status INTEGER NOT NULL DEFAULT 0,"
    "  undo_used      INTEGER NOT NULL DEFAULT 0,"
    "  PRIMARY KEY (session_id, user_id)"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_parts_user ON participants(user_id);"
    "CREATE TABLE IF NOT EXISTS auction_logs ("
    "  id         INTEGER PRIMARY KEY AUTOINCREMENT,"
    "  session_id INTEGER NOT NULL REFERENCES sessions(id),"
    "  ts_ms      INTEGER NOT NULL,"
    "  event_type TEXT    NOT NULL,"
    "  user_id    INTEGER NOT NULL DEFAULT -1,"
    "  username   TEXT    NOT NULL DEFAULT '-',"
    "  detail     TEXT    NOT NULL DEFAULT ''"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_logs_session ON auction_logs(session_id, id);";

static const char *col_str(sqlite3_stmt *st, int col) {
    const unsigned char *txt = sqlite3_column_text(st, col);
    return txt ? (const char *)txt : "";
}

static void copy_col(sqlite3_stmt *st, int col, char *dst, size_t dst_sz) {
    snprintf(dst, dst_sz, "%s", col_str(st, col));
}

static int ensure_parent_dir(const char *path) {
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", path);
    char *slash = strrchr(buf, '/');
    if (!slash) return 0;
    *slash = '\0';
    if (buf[0] == '\0') return 0;

    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static int exec_sql(const char *sql) {
    char *err = NULL;
    int rc = sqlite3_exec(g_db, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        log_msg("DB", "ERR: SQL '%s': %s", sql, err ? err : sqlite3_errmsg(g_db));
        sqlite3_free(err);
        return -1;
    }
    return 0;
}

int db_begin(void)    { return g_db ? exec_sql("BEGIN IMMEDIATE;") : -1; }
int db_commit(void)   { return g_db ? exec_sql("COMMIT;") : -1; }
int db_rollback(void) { return g_db ? exec_sql("ROLLBACK;") : -1; }

int db_save_user(User *u, long long now_epoch_ms) {
    if (!g_db || !u) return -1;
    sqlite3_stmt *st = NULL;
    int rc;

    if (u->id == 0) {
        const char *sql =
            "INSERT INTO users(username,pass_hash,phone,email,role,points,"
            "violations,lock_until_ms,created_at_ms) VALUES(?,?,?,?,?,?,?,?,?);";
        rc = sqlite3_prepare_v2(g_db, sql, -1, &st, NULL);
        if (rc != SQLITE_OK) goto fail;
        sqlite3_bind_text(st, 1, u->username, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, u->pass_hash, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, u->phone, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 4, u->email, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 5, (int)u->role);
        sqlite3_bind_int64(st, 6, u->points);
        sqlite3_bind_int(st, 7, u->violations);
        sqlite3_bind_int64(st, 8, u->lock_until_ms);
        sqlite3_bind_int64(st, 9, now_epoch_ms);
        rc = sqlite3_step(st);
        if (rc != SQLITE_DONE) goto fail;
        u->id = (int)sqlite3_last_insert_rowid(g_db);
    } else {
        const char *sql =
            "UPDATE users SET username=?,pass_hash=?,phone=?,email=?,role=?,"
            "points=?,violations=?,lock_until_ms=? WHERE id=?;";
        rc = sqlite3_prepare_v2(g_db, sql, -1, &st, NULL);
        if (rc != SQLITE_OK) goto fail;
        sqlite3_bind_text(st, 1, u->username, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, u->pass_hash, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, u->phone, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 4, u->email, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 5, (int)u->role);
        sqlite3_bind_int64(st, 6, u->points);
        sqlite3_bind_int(st, 7, u->violations);
        sqlite3_bind_int64(st, 8, u->lock_until_ms);
        sqlite3_bind_int(st, 9, u->id);
        rc = sqlite3_step(st);
        if (rc != SQLITE_DONE) goto fail;
    }

    sqlite3_finalize(st);
    return 0;

fail:
    log_msg("DB", "ERR: db_save_user(%s): %s", u->username, sqlite3_errmsg(g_db));
    sqlite3_finalize(st);
    return -1;
}

int db_save_item(Item *it) {
    if (!g_db || !it) return -1;
    sqlite3_stmt *st = NULL;
    int rc;

    if (it->id == 0) {
        const char *sql =
            "INSERT INTO items(code,name,image,condition_txt,origin,rules,min_tier)"
            " VALUES(?,?,?,?,?,?,?);";
        rc = sqlite3_prepare_v2(g_db, sql, -1, &st, NULL);
        if (rc != SQLITE_OK) goto fail;
        sqlite3_bind_text(st, 1, it->code, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, it->name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, it->image, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 4, it->condition, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 5, it->origin, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 6, it->rules, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 7, (int)it->min_tier);
        rc = sqlite3_step(st);
        if (rc != SQLITE_DONE) goto fail;
        it->id = (int)sqlite3_last_insert_rowid(g_db);
    } else {
        const char *sql =
            "UPDATE items SET code=?,name=?,image=?,condition_txt=?,origin=?,"
            "rules=?,min_tier=? WHERE id=?;";
        rc = sqlite3_prepare_v2(g_db, sql, -1, &st, NULL);
        if (rc != SQLITE_OK) goto fail;
        sqlite3_bind_text(st, 1, it->code, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, it->name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, it->image, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 4, it->condition, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 5, it->origin, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 6, it->rules, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 7, (int)it->min_tier);
        sqlite3_bind_int(st, 8, it->id);
        rc = sqlite3_step(st);
        if (rc != SQLITE_DONE) goto fail;
    }

    sqlite3_finalize(st);
    return 0;

fail:
    log_msg("DB", "ERR: db_save_item(%s): %s", it->code, sqlite3_errmsg(g_db));
    sqlite3_finalize(st);
    return -1;
}

static void bind_session_fields(sqlite3_stmt *st, const Session *s) {
    sqlite3_bind_int(st, 1, s->item_id);
    sqlite3_bind_int(st, 2, (int)s->status);
    sqlite3_bind_int(st, 3, (int)s->result);
    sqlite3_bind_int64(st, 4, s->start_ms);
    sqlite3_bind_int64(st, 5, s->end_ms);
    sqlite3_bind_int64(st, 6, s->start_price);
    sqlite3_bind_int64(st, 7, s->step);
    sqlite3_bind_int64(st, 8, s->buy_price);
    sqlite3_bind_int(st, 9, s->deposit_rate);
    sqlite3_bind_int64(st, 10, s->deposit_amount);
    sqlite3_bind_int64(st, 11, s->price);
    sqlite3_bind_int(st, 12, s->leader_id);
    sqlite3_bind_int64(st, 13, s->prev_price);
    sqlite3_bind_int(st, 14, s->prev_leader_id);
    sqlite3_bind_int64(st, 15, s->bid_time_ms);
    sqlite3_bind_int(st, 16, s->extensions);
    sqlite3_bind_int(st, 17, s->winner_id);
    sqlite3_bind_int64(st, 18, s->confirm_deadline_ms);
    sqlite3_bind_int(st, 19, s->reminded);
    sqlite3_bind_int(st, 20, s->warned);
}

int db_save_session(Session *s) {
    if (!g_db || !s) return -1;
    sqlite3_stmt *st = NULL;
    int rc;

    if (s->id == 0) {
        const char *sql =
            "INSERT INTO sessions(item_id,status,result,start_ms,end_ms,"
            "start_price,step,buy_price,deposit_rate,deposit_amount,price,"
            "leader_id,prev_price,prev_leader_id,bid_time_ms,extensions,"
            "winner_id,confirm_deadline_ms,reminded,warned)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
        rc = sqlite3_prepare_v2(g_db, sql, -1, &st, NULL);
        if (rc != SQLITE_OK) goto fail;
        bind_session_fields(st, s);
        rc = sqlite3_step(st);
        if (rc != SQLITE_DONE) goto fail;
        s->id = (int)sqlite3_last_insert_rowid(g_db);
    } else {
        const char *sql =
            "UPDATE sessions SET item_id=?,status=?,result=?,start_ms=?,"
            "end_ms=?,start_price=?,step=?,buy_price=?,deposit_rate=?,"
            "deposit_amount=?,price=?,leader_id=?,prev_price=?,"
            "prev_leader_id=?,bid_time_ms=?,extensions=?,winner_id=?,"
            "confirm_deadline_ms=?,reminded=?,warned=? WHERE id=?;";
        rc = sqlite3_prepare_v2(g_db, sql, -1, &st, NULL);
        if (rc != SQLITE_OK) goto fail;
        bind_session_fields(st, s);
        sqlite3_bind_int(st, 21, s->id);
        rc = sqlite3_step(st);
        if (rc != SQLITE_DONE) goto fail;
    }

    sqlite3_finalize(st);
    return 0;

fail:
    log_msg("DB", "ERR: db_save_session(id=%d): %s", s->id, sqlite3_errmsg(g_db));
    sqlite3_finalize(st);
    return -1;
}

int db_save_part(const Part *p) {
    if (!g_db || !p) return -1;
    const char *sql =
        "INSERT OR REPLACE INTO participants"
        "(session_id,user_id,registered,deposit_status,undo_used)"
        " VALUES(?,?,?,?,?);";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(g_db, sql, -1, &st, NULL) != SQLITE_OK) goto fail;
    sqlite3_bind_int(st, 1, p->session_id);
    sqlite3_bind_int(st, 2, p->user_id);
    sqlite3_bind_int(st, 3, p->registered);
    sqlite3_bind_int(st, 4, (int)p->deposit_status);
    sqlite3_bind_int(st, 5, p->undo_used);
    if (sqlite3_step(st) != SQLITE_DONE) goto fail;
    sqlite3_finalize(st);
    return 0;

fail:
    log_msg("DB", "ERR: db_save_part(sid=%d uid=%d): %s",
            p->session_id, p->user_id, sqlite3_errmsg(g_db));
    sqlite3_finalize(st);
    return -1;
}

int db_log(int sid, long long ts_ms, const char *ev,
           int uid, const char *uname, const char *detail) {
    if (!g_db || !ev) return -1;
    const char *sql =
        "INSERT INTO auction_logs(session_id,ts_ms,event_type,user_id,username,detail)"
        " VALUES(?,?,?,?,?,?);";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(g_db, sql, -1, &st, NULL) != SQLITE_OK) goto fail;
    sqlite3_bind_int(st, 1, sid);
    sqlite3_bind_int64(st, 2, ts_ms);
    sqlite3_bind_text(st, 3, ev, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 4, uid);
    sqlite3_bind_text(st, 5, (uname && uname[0]) ? uname : "-", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, detail ? detail : "", -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) != SQLITE_DONE) goto fail;
    sqlite3_finalize(st);
    return 0;

fail:
    log_msg("DB", "ERR: db_log(sid=%d ev=%s): %s", sid, ev, sqlite3_errmsg(g_db));
    sqlite3_finalize(st);
    return -1;
}

int db_send_logs(int sid, int fd) {
    if (!g_db || fd < 0) return -1;
    const char *sql =
        "SELECT ts_ms,event_type,username,detail FROM auction_logs"
        " WHERE session_id=? ORDER BY id ASC;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(g_db, sql, -1, &st, NULL) != SQLITE_OK) {
        log_msg("DB", "ERR: db_send_logs(sid=%d): %s", sid, sqlite3_errmsg(g_db));
        return -1;
    }
    sqlite3_bind_int(st, 1, sid);

    int count = 0;
    char line[1024];
    int rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        long long ts_ms = sqlite3_column_int64(st, 0);
        char ev[32], uname[32], detail[512];
        copy_col(st, 1, ev, sizeof(ev));
        copy_col(st, 2, uname, sizeof(uname));
        copy_col(st, 3, detail, sizeof(detail));
        sanitize_field(ev);
        sanitize_field(uname);
        sanitize_field(detail);

        snprintf(line, sizeof(line), "ITEM\tLOG\t%lld\t%s\t%s\t%s",
                 ts_ms, ev, uname[0] ? uname : "-", detail);
        if (send_line(fd, line) != 0) {
            sqlite3_finalize(st);
            return -1;
        }
        count++;
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        log_msg("DB", "ERR: db_send_logs step(sid=%d): %s", sid, sqlite3_errmsg(g_db));
        return -1;
    }

    snprintf(line, sizeof(line), "OK\tLOG\t%d", count);
    return send_line(fd, line);
}

static int load_all_tables(void) {
    sqlite3_stmt *st = NULL;

    g_user_count = g_item_count = g_session_count = g_part_count = 0;

    if (sqlite3_prepare_v2(g_db,
            "SELECT id,username,pass_hash,phone,email,role,points,violations,"
            "lock_until_ms FROM users ORDER BY id ASC;", -1, &st, NULL) != SQLITE_OK)
        return -1;
    while (sqlite3_step(st) == SQLITE_ROW && g_user_count < MAX_USERS) {
        User *u = &g_users[g_user_count++];
        memset(u, 0, sizeof(*u));
        u->id = sqlite3_column_int(st, 0);
        copy_col(st, 1, u->username, sizeof(u->username));
        copy_col(st, 2, u->pass_hash, sizeof(u->pass_hash));
        copy_col(st, 3, u->phone, sizeof(u->phone));
        copy_col(st, 4, u->email, sizeof(u->email));
        u->role = (Role)sqlite3_column_int(st, 5);
        u->points = sqlite3_column_int64(st, 6);
        u->violations = sqlite3_column_int(st, 7);
        u->lock_until_ms = sqlite3_column_int64(st, 8);
        u->conn_idx = -1;
        u->room_id = -1;
    }
    sqlite3_finalize(st);

    if (sqlite3_prepare_v2(g_db,
            "SELECT id,code,name,image,condition_txt,origin,rules,min_tier"
            " FROM items ORDER BY id ASC;", -1, &st, NULL) != SQLITE_OK)
        return -1;
    while (sqlite3_step(st) == SQLITE_ROW && g_item_count < MAX_ITEMS) {
        Item *it = &g_items[g_item_count++];
        memset(it, 0, sizeof(*it));
        it->id = sqlite3_column_int(st, 0);
        copy_col(st, 1, it->code, sizeof(it->code));
        copy_col(st, 2, it->name, sizeof(it->name));
        copy_col(st, 3, it->image, sizeof(it->image));
        copy_col(st, 4, it->condition, sizeof(it->condition));
        copy_col(st, 5, it->origin, sizeof(it->origin));
        copy_col(st, 6, it->rules, sizeof(it->rules));
        it->min_tier = (Tier)sqlite3_column_int(st, 7);
    }
    sqlite3_finalize(st);

    if (sqlite3_prepare_v2(g_db,
            "SELECT id,item_id,status,result,start_ms,end_ms,start_price,step,"
            "buy_price,deposit_rate,deposit_amount,price,leader_id,prev_price,"
            "prev_leader_id,bid_time_ms,extensions,winner_id,"
            "confirm_deadline_ms,reminded,warned FROM sessions ORDER BY id ASC;",
            -1, &st, NULL) != SQLITE_OK)
        return -1;
    while (sqlite3_step(st) == SQLITE_ROW && g_session_count < MAX_SESSIONS) {
        Session *s = &g_sessions[g_session_count++];
        memset(s, 0, sizeof(*s));
        s->id = sqlite3_column_int(st, 0);
        s->item_id = sqlite3_column_int(st, 1);
        s->status = (SessionStatus)sqlite3_column_int(st, 2);
        s->result = (SessionResult)sqlite3_column_int(st, 3);
        s->start_ms = sqlite3_column_int64(st, 4);
        s->end_ms = sqlite3_column_int64(st, 5);
        s->start_price = sqlite3_column_int64(st, 6);
        s->step = sqlite3_column_int64(st, 7);
        s->buy_price = sqlite3_column_int64(st, 8);
        s->deposit_rate = sqlite3_column_int(st, 9);
        s->deposit_amount = sqlite3_column_int64(st, 10);
        s->price = sqlite3_column_int64(st, 11);
        s->leader_id = sqlite3_column_int(st, 12);
        s->prev_price = sqlite3_column_int64(st, 13);
        s->prev_leader_id = sqlite3_column_int(st, 14);
        s->bid_time_ms = sqlite3_column_int64(st, 15);
        s->extensions = sqlite3_column_int(st, 16);
        s->winner_id = sqlite3_column_int(st, 17);
        s->confirm_deadline_ms = sqlite3_column_int64(st, 18);
        s->reminded = sqlite3_column_int(st, 19);
        s->warned = sqlite3_column_int(st, 20);
    }
    sqlite3_finalize(st);

    if (sqlite3_prepare_v2(g_db,
            "SELECT session_id,user_id,registered,deposit_status,undo_used"
            " FROM participants;", -1, &st, NULL) != SQLITE_OK)
        return -1;
    while (sqlite3_step(st) == SQLITE_ROW && g_part_count < MAX_PARTS) {
        Part *p = &g_parts[g_part_count++];
        p->session_id = sqlite3_column_int(st, 0);
        p->user_id = sqlite3_column_int(st, 1);
        p->registered = sqlite3_column_int(st, 2);
        p->deposit_status = (DepositStatus)sqlite3_column_int(st, 3);
        p->undo_used = sqlite3_column_int(st, 4);
    }
    sqlite3_finalize(st);
    return 0;
}

static int seed_default_admin(long long now_epoch_ms) {
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].role == ROLE_ADMIN) return 0;
    }
    if (g_user_count >= MAX_USERS) return -1;

    User admin;
    memset(&admin, 0, sizeof(admin));
    snprintf(admin.username, sizeof(admin.username), "%s", DEFAULT_ADMIN_USER);
    if (hash_password(DEFAULT_ADMIN_PASS, admin.pass_hash) != 0) {
        log_msg("DB", "ERR: hash_password mac dinh that bai");
        return -1;
    }
    snprintf(admin.phone, sizeof(admin.phone), "0000000000");
    snprintf(admin.email, sizeof(admin.email), "admin@auction.local");
    admin.role = ROLE_ADMIN;
    admin.conn_idx = -1;
    admin.room_id = -1;

    if (db_save_user(&admin, now_epoch_ms) != 0) return -1;
    g_users[g_user_count++] = admin;
    log_msg("DB", "seed Admin mac dinh user=%s id=%d", admin.username, admin.id);
    return 0;
}

/* Khoi phuc gian doan: ST_ACTIVE -> ST_ENDED/RES_INTERRUPTED + hoan coc, giu ST_PENDING */
static int recover_interrupted(long long now_epoch_ms) {
    int has_active = 0;
    for (int i = 0; i < g_session_count; i++) {
        if (g_sessions[i].status == ST_ACTIVE) { has_active = 1; break; }
    }
    if (!has_active) return 0;

    if (db_begin() != 0) return -1;
    int recovered = 0;
    for (int i = 0; i < g_session_count; i++) {
        Session *s = &g_sessions[i];
        if (s->status != ST_ACTIVE) continue;

        s->status = ST_ENDED;
        s->result = RES_INTERRUPTED;
        s->bid_time_ms = 0;
        s->winner_id = -1;
        s->confirm_deadline_ms = 0;
        if (db_save_session(s) != 0) goto rollback;
        if (db_log(s->id, now_epoch_ms, "INTERRUPTED", -1, "-",
                   "server_restart") != 0)
            goto rollback;

        for (int j = 0; j < g_part_count; j++) {
            Part *p = &g_parts[j];
            if (p->session_id != s->id || p->deposit_status != DEP_PAID) continue;
            p->deposit_status = DEP_REFUNDED;
            if (db_save_part(p) != 0) goto rollback;

            User *u = find_user(p->user_id);
            char detail[64];
            snprintf(detail, sizeof(detail), "%lld", s->deposit_amount);
            if (db_log(s->id, now_epoch_ms, "REFUND", p->user_id,
                       u ? u->username : "-", detail) != 0)
                goto rollback;
        }
        recovered++;
    }
    if (db_commit() != 0) return -1;
    return recovered;

rollback:
    db_rollback();
    return -1;
}

int db_init(const char *path, long long now_epoch_ms) {
    if (!path || path[0] == '\0') path = DEFAULT_DB_PATH;
    db_close();

    if (ensure_parent_dir(path) != 0) {
        log_msg("DB", "ERR: khong tao duoc thu muc cha cho %s: %s",
                path, strerror(errno));
        return -1;
    }
    if (sqlite3_open(path, &g_db) != SQLITE_OK) {
        log_msg("DB", "ERR: sqlite3_open(%s): %s", path,
                g_db ? sqlite3_errmsg(g_db) : "out of memory");
        db_close();
        return -1;
    }
    if (exec_sql(SCHEMA_SQL) != 0) {
        db_close();
        return -1;
    }
    if (load_all_tables() != 0) {
        log_msg("DB", "ERR: load_all_tables that bai");
        db_close();
        return -1;
    }
    if (seed_default_admin(now_epoch_ms) != 0) {
        db_close();
        return -1;
    }
    int interrupted = recover_interrupted(now_epoch_ms);
    if (interrupted < 0) {
        db_close();
        return -1;
    }

    log_msg("DB", "loaded path=%s users=%d items=%d sessions=%d parts=%d interrupted=%d",
            path, g_user_count, g_item_count, g_session_count, g_part_count, interrupted);
    return 0;
}

void db_close(void) {
    if (g_db) {
        sqlite3_close(g_db);
        g_db = NULL;
    }
}
