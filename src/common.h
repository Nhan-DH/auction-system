#ifndef COMMON_H
#define COMMON_H

#include <stddef.h>

/* Gioi han he thong & mang LAN */
#define MAX_CLIENTS          1000        /* Luon kiem tra them conn_fd < FD_SETSIZE */
#define LISTEN_BACKLOG       256         /* Theo Nhan HW11/server.c */
#define MAX_USERS            512
#define MAX_ITEMS            512
#define MAX_SESSIONS         512
#define MAX_PARTS            4096
#define MAX_PRICE            1000000000000LL /* 1.000 ty VND: chan tran khi nhan 10 */
#define IN_BUF_SIZE          4096
#define SELECT_TIMEOUT_US    200000      /* 200 ms */
#define SEND_TIMEOUT_MS      300         /* SO_SNDTIMEO = 300 ms */
#define CONNECT_TIMEOUT_SEC  5           /* Timeout connect() phia client (Lec07) */
#define PING_INTERVAL_MS     10000LL     /* Client gui PING moi 10s (monotonic) */
#define IDLE_TIMEOUT_MS      30000LL     /* Server ngat sau 30s im lang (monotonic) */
#define VIOLATION_LIMIT      2           /* Du 2 diem vi pham -> phat */
#define MAX_EXTENSIONS       5           /* Toi da 5 lan chong ban tia */

#define DEFAULT_DB_PATH      "data/auction.db"
#define DEFAULT_LOG_DIR      "logs"
#define DEFAULT_ADMIN_USER   "admin"
#define DEFAULT_ADMIN_PASS   "admin123"  /* Chi seed khi DB chua co ROLE_ADMIN */

#ifdef DEMO_MODE
  #define SESSION_DUR_MS     (120LL * 1000)        /* 2 phut */
  #define REMIND_BEFORE_MS   (30LL  * 1000)        /* 30 giay */
  #define CONFIRM_WIN_MS     (60LL  * 1000)        /* 60 giay */
  #define LOCK_DUR_MS        (60LL  * 1000)        /* 60 giay */
#else
  #define SESSION_DUR_MS     (60LL  * 60 * 1000)   /* 60 phut */
  #define REMIND_BEFORE_MS   (5LL   * 60 * 1000)   /* 5 phut */
  #define CONFIRM_WIN_MS     (120LL * 60 * 1000)   /* 120 phut */
  #define LOCK_DUR_MS        (24LL  * 3600 * 1000) /* 24 gio */
#endif

#define UNDO_WIN_MS          5000LL      /* Cua so Hoan tac 5s */
#define UNDO_HIDE_MS         30000LL     /* An Hoan tac 30s cuoi */
#define WARN_BEFORE_MS       15000LL     /* Canh bao 15s cuoi */
#define EXTEND_STEP_MS       15000LL     /* Gia han +15s/lan */

/* 5 enum nghiep vu dung chung (gia tri luu truc tiep vao SQLite) */
typedef enum { ROLE_USER = 0, ROLE_ADMIN = 1 } Role;
typedef enum { TIER_THUONG = 0, TIER_VANG = 1, TIER_BACH_KIM = 2, TIER_KIM_CUONG = 3 } Tier;
typedef enum { ST_UPCOMING = 0, ST_ACTIVE = 1, ST_PENDING = 2, ST_ENDED = 3, ST_CANCELLED = 4 } SessionStatus;
typedef enum { RES_NONE = 0, RES_WON = 1, RES_NO_BID = 2, RES_REJECTED = 3, RES_INTERRUPTED = 4 } SessionResult;
typedef enum { DEP_NONE = 0, DEP_PAID = 1, DEP_REFUNDED = 2, DEP_DEDUCTED = 3, DEP_FORFEITED = 4 } DepositStatus;

/* 5 struct cot loi (thoi gian deu la long long ms) */
typedef struct {
    int fd;                       /* -1 neu slot trong */
    char ip[46];
    int port;
    char in[IN_BUF_SIZE];
    int in_len;
    int user_id;                  /* -1 neu chua dang nhap */
    long long last_seen_ms;       /* now_mono_ms() (CLOCK_MONOTONIC) */
} Conn;

typedef struct {
    int id;                       /* SQLite AUTOINCREMENT (>= 1); 0 neu chua INSERT */
    char username[32];
    char pass_hash[96];           /* "<salt16>$<sha256_64hex>" */
    char phone[24];
    char email[64];
    Role role;
    long long points;             /* 1 VND = 1 diem; khong am */
    int violations;               /* 0 hoac 1; du 2 -> phat va reset 0 */
    long long lock_until_ms;      /* epoch ms; 0 neu khong bi khoa */
    int conn_idx;                 /* -1 neu ngoai tuyen (chi RAM) */
    int room_id;                  /* -1 neu khong o phong nao (chi RAM) */
} User;

typedef struct {
    int id;                       /* SQLite AUTOINCREMENT (>= 1); 0 neu chua INSERT */
    char code[32];                /* Ma san pham duy nhat */
    char name[128];
    char image[256];              /* Duong dan assets/ hoac URL */
    char condition[256];          /* Tinh trang */
    char origin[128];             /* Xuat xu */
    char rules[256];              /* Quy dinh rieng (co the rong) */
    Tier min_tier;
} Item;

typedef struct {
    int id;                       /* SQLite AUTOINCREMENT (>= 1); 0 neu chua INSERT */
    int item_id;
    SessionStatus status;
    SessionResult result;
    long long start_ms;           /* epoch ms */
    long long end_ms;             /* epoch ms */
    long long start_price;
    long long step;               /* step * 10 >= start_price */
    long long buy_price;          /* 0 neu khong bat; nguoc lai 5x..10x start_price */
    int deposit_rate;             /* 20..30 (%) */
    long long deposit_amount;     /* (start_price * deposit_rate + 50) / 100 */
    long long price;              /* 0 neu leader_id == -1 */
    int leader_id;                /* -1 = chua co luot tra gia */
    long long prev_price;
    int prev_leader_id;           /* -1 neu luot truoc chua co gia */
    long long bid_time_ms;        /* epoch ms; 0 neu khong the hoan tac */
    int extensions;               /* 0..5 */
    int winner_id;                /* -1 neu chua co */
    long long confirm_deadline_ms;/* epoch ms */
    int reminded;                 /* 1 neu da gui EVT REMIND */
    int warned;                   /* 1 neu da gui EVT WARN */
} Session;

typedef struct {
    int session_id;
    int user_id;
    int registered;               /* 0 hoac 1 */
    DepositStatus deposit_status;
    int undo_used;                /* 0 hoac 1 (toi da 1 lan/phien) */
} Part;

/* Ham mang & tien ich chung (src/net.c) */
int send_all(int fd, const char *s, size_t len);
int send_line(int fd, const char *line);
long long now_epoch_ms(void);
long long now_mono_ms(void);
void trim_line(char *s);
void sanitize_field(char *s);
int parse_ll(const char *s, long long *out);
int parse_int_range(const char *s, int min_v, int max_v, int *out);
void print_lan_ips(char *out, size_t out_sz);

#endif
