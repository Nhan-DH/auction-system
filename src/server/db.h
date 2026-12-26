/* Chu file: Nguyen Khac Thanh Liem (20235764) — API SQLite 3 (4 bang, 7 ham chinh + 3 ham transaction) */
#ifndef DB_H
#define DB_H

#include "common.h"

/* Khoi tao CSDL SQLite 3 (WAL, 4 bang, seed Admin, nap 3 bang RAM, khoi phuc gian doan). */
int  db_init(const char *path, long long now_epoch_ms);
void db_close(void);

/* Transaction (BEGIN IMMEDIATE ... COMMIT / ROLLBACK) */
int  db_begin(void);
int  db_commit(void);
int  db_rollback(void);

/* Write-Through: neu id == 0 thi INSERT va gan id moi; nguoc lai UPDATE. */
int  db_save_user(User *u, long long now_epoch_ms);
int  db_save_session(Session *s);
int  db_save_part(const Part *p);

/* Nhat ky phien (bang auction_logs) */
int  db_log(int sid, long long ts_ms, const char *ev,
            int uid, const char *uname, const char *detail);
int  db_send_logs(int sid, int fd);
int  db_send_room_feed(int sid, int fd);

#endif
