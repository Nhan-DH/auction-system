/* Chu file: Do Hong Nhan (20235797) — hop dong ham goi cheo giua cac module server */
#ifndef SERVER_H
#define SERVER_H

#include "common.h"

/* Trang thai RAM toan cuc (dinh nghia trong src/common/state.c) */
extern User    g_users[MAX_USERS];
extern int     g_user_count;
extern Session g_sessions[MAX_SESSIONS];
extern int     g_session_count;
extern Part    g_parts[MAX_PARTS];
extern int     g_part_count;

/* Mang ket noi TCP (dinh nghia trong src/server/server_main.c) */
extern Conn    g_conns[MAX_CLIENTS];
extern int     g_active_clients;

/* Helper tra cuu RAM (src/common/state.c) — KHONG bao gio index truc tiep bang SQLite id */
User    *find_user(int id);
User    *find_user_by_name(const char *username);
int      code_in_use(const char *code);
Session *find_session(int id);
Part    *find_part(int session_id, int user_id);
Part    *get_or_create_part(int session_id, int user_id);

/* Bam va xac thuc mat khau bang OpenSSL EVP SHA-256 (src/common/state.c) */
int sha256_hex(const char *input, char out_hex[65]);
int hash_password(const char *plain, char out_hash[96]);
int verify_password(const char *plain, const char *stored_hash);

/* Nhan (src/server/server_main.c & src/server/auth.c) */
int  reply_ok(int fd, const char *cmd, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
int  reply_err(int fd, const char *cmd, int code, const char *msg);
void disconnect_conn(Conn *c, const char *reason);
int  handle_auth_cmd(Conn *c, const char *cmd, char *args, long long now_epoch);

/* Trung (src/server/lobby.c) */
Tier tier_from_points(long long pts);
int  is_locked(const User *u, long long now_epoch);
int  has_pending_confirm(int user_id);
int  buy_now_avail(const Session *s);
int  can_bid(int user_id, int session_id, long long now_epoch,
             const char **reason_out);
int  handle_lobby_cmd(Conn *c, const char *cmd, char *args, long long now_epoch);
void tick_lobby(long long now_epoch);

/* Liem (src/server/auction.c) */
int  send_to_user(int user_id, const char *line);
int  broadcast_room(int session_id, int except_user_id, const char *line);
void send_room_state(int session_id, int target_fd, long long now_epoch);
void send_win_notice(const Session *s, int target_fd, long long now_epoch);
int  handle_auction_cmd(Conn *c, const char *cmd, char *args, long long now_epoch);
void tick_auction(long long now_epoch);

#endif
