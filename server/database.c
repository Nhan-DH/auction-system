#include "database.h"
static void verify(sqlite3 *db, int rc) {
    if (rc != SQLITE_OK && rc != SQLITE_DONE) {
        fprintf(stderr, "SQLite: %s\n", sqlite3_errmsg(db));
        exit(1);
    }
}
static void sql(sqlite3 *db, Str q) { verify(db, sqlite3_exec(db, q, NULL, NULL, NULL)); }
static Str names[] = {"users", "rooms", "images"};
sqlite3 *load_db(Engine *e, Str path) {
    sqlite3 *db = NULL;
    int rc = sqlite3_open(path, &db);
    verify(db, rc);
    sqlite3_busy_timeout(db, 3000);
    sql(db, "PRAGMA journal_mode=WAL");
    J *tables[] = {e->users, e->rooms, e->images};
    for (int i = 0; i < 3; i++) {
        char q[256];
        snprintf(q, sizeof q, "CREATE TABLE IF NOT EXISTS %s(id TEXT PRIMARY KEY,data TEXT NOT NULL)",
                 names[i]);
        sql(db, q);
        snprintf(q, sizeof q, "SELECT id,data FROM %s ORDER BY rowid", names[i]);
        sqlite3_stmt *s;
        verify(db, sqlite3_prepare_v2(db, q, -1, &s, NULL));
        while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
            Str id = (Str)sqlite3_column_text(s, 0), data = (Str)sqlite3_column_text(s, 1);
            J *v = i == 2 ? json_string(data) : json_loads(data, 0, NULL);
            if (!v || (i < 2 && !json_is_object(v))) {
                fprintf(stderr, "Invalid record %s\n", id);
                exit(1);
            }
            put(tables[i], id, v);
        }
        verify(db, rc);
        sqlite3_finalize(s);
    }
    return db;
}
void save_db(sqlite3 *db, Engine *e) {
    J *tables[] = {e->users, e->rooms, e->images};
    sql(db, "BEGIN IMMEDIATE");
    for (int i = 0; i < 3; i++) {
        char q[256];
        snprintf(q, sizeof q,
                 "INSERT INTO %s(id,data) VALUES(?,?) ON CONFLICT(id) DO UPDATE SET data=excluded.data "
                 "WHERE data<>excluded.data",
                 names[i]);
        sqlite3_stmt *s;
        verify(db, sqlite3_prepare_v2(db, q, -1, &s, NULL));
        Str k;
        J *v;
        json_object_foreach(tables[i], k, v) {
            char *body = i == 2 ? NULL : json_dumps(v, JSON_COMPACT);
            verify(db, sqlite3_bind_text(s, 1, k, -1, SQLITE_TRANSIENT));
            verify(db,
                   sqlite3_bind_text(s, 2, i == 2 ? json_string_value(v) : body, -1, SQLITE_TRANSIENT));
            free(body);
            verify(db, sqlite3_step(s));
            verify(db, sqlite3_reset(s));
        }
        sqlite3_finalize(s);
    }
    sql(db, "COMMIT");
}
