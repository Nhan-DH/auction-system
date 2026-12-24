# Đặc tả kỹ thuật, Hướng dẫn triển khai & Phân công công việc: Hệ thống Đấu giá Trực tuyến (Nhóm 11)

*Tài liệu hợp nhất Đặc tả kiến trúc tối giản (lưu trữ **SQLite 3**, **kết nối mạng LAN nhiều máy / nhiều client tùy tải**, **log riêng theo từng lần chạy** và **kiểm chứng bằng Wireshark**), Đặc tả giao thức ứng dụng chi tiết (đã vá đủ các điểm biên nghiệp vụ & kỹ thuật), Bản đồ tái sử dụng tối đa mã nguồn thực tế của cả 3 thành viên (**Nhân, Trung, Liêm**) — **không sử dụng `HW7`, `HW8`** — khớp Slide `Lec01`–`Lec07`, và Phân công công việc chính thức Nhóm 11. Đặc tả nghiệp vụ giữ nguyên, không sửa đổi.*

---

## 1. Kiến trúc hệ thống tổng thể

### 1.1. Sơ đồ và luồng dữ liệu

```text
  [N máy cá nhân / Nhiều Client đồng thời — cùng mạng LAN]
  (Tối thiểu 2 máy vật lý khi demo, mở rộng nhiều kết nối tùy tải)
+---------------------------------------------------------+
|          GUI (Python Tkinter / PyQt6 — chốt 1)          |  Nhập <SERVER_LAN_IP> <PORT>, đếm ngược đồng bộ,
|    [Cầu nối Pipe: hàng đợi FIFO, đồng bộ offset]        |  xác nhận nhảy >= 3 bước, lọc/tìm, nhắc sớm 1h & 30p,
+---------------------------+-----------------------------+  hiển thị ảnh (assets/ hoặc URL), màn hình Admin
                            |  Pipe cục bộ (stdin / stdout, line-buffered)
                            |  CHỈ truyền dòng giao thức (PONG bị nuốt)
                            v
+---------------------------------------------------------+
|               auction_client (C)                        |  ./auction_client <host_or_ip> <port> [-v]
|  inet_pton/getaddrinfo + connect() blocking (alarm(5))  |  TCP_NODELAY, select() trên {STDIN_FILENO, sockfd}
|  Ghép dòng TCP, tự gửi PING 10s, chặn nuốt PONG         |  Log riêng mỗi lần chạy: stderr +
+---------------------------+-----------------------------+  logs/client_YYYYMMDD_HHMMSS_pid<PID>.log
                            |
                            |  TCP thuần IPv4 (SOCK_STREAM, plaintext UTF-8) qua LAN
                            |  [Kiểm chứng trực tiếp bằng Wireshark: tcp.port == <port>]
                            v
  [Máy Server — cùng mạng LAN, lắng nghe 0.0.0.0:<port>, backlog 256]
+---------------------------------------------------------+
|               auction_server (C)                        |  ./auction_server <port> [db_path] [-v]
|  1 tiến trình, 1 luồng, select() timeout 200ms          |  Nguồn sự thật duy nhất: luật, đồng hồ, dữ liệu
|  tick(now_epoch_ms, now_mono_ms) + sigaction dừng sạch  |  MAX_CLIENTS = 1000 & conn_fd < FD_SETSIZE (1024)
|  In IPv4 LAN lúc khởi động (getifaddrs)                 |  Log riêng mỗi lần chạy: stdout (_IOLBF) +
+---------------------------+-----------------------------+  logs/server_YYYYMMDD_HHMMSS.log
                            |
                            |  Write-Through (RAM cache + SQLite 3)
                            |  Prepared statements + Transaction (BEGIN IMMEDIATE / COMMIT)
                            v
+---------------------------------------------------------+
|           data/auction.db  (SQLite 3, WAL)              |  users, items, sessions, participants, auction_logs
+---------------------------------------------------------+  (+ tệp phụ tạm thời -wal / -shm do SQLite quản lý)
```

### 1.2. Các quyết định kỹ thuật chốt (tối giản tối đa, khớp Slide `Lec01`–`Lec07` & mã nguồn HW)

| Hạng mục | Quyết định triển khai | Cơ sở Slide / Mã nguồn HW |
| --- | --- | --- |
| Mô hình server | **1 tiến trình, 1 luồng** dùng `select()` timeout **200 ms**; không dùng `fork`, `pthread`, `mutex`, `SIGIO`, `epoll`, `timerfd` | `Lec06` (`select()`); đơn luồng tự tuần tự hóa lệnh `BID`/`BUYNOW` theo thứ tự nhận được, không cần khóa |
| Giới hạn số người dùng | Chốt cứng `MAX_CLIENTS = 1000` **và** kiểm tra bắt buộc `conn_fd < FD_SETSIZE` (1024), chừa FD cho `stdin`/`stdout`/`stderr`/`listenfd`, tệp log và ~3–5 FD do SQLite WAL mở (`data/auction.db`, `-wal`, `-shm`); vượt ngưỡng đóng ngay trong `accept_client()`. Nếu cần vượt 1024 FD khi mở rộng tải, chuyển vòng lặp sang `poll()`. | `Lec06` (`FD_SETSIZE`, `poll()`), Nhân/Trung/Liêm `HW11` (`conn_fd >= FD_SETSIZE`), `HW10` *(dự phòng `poll()`)* |
| Chế độ Socket & Tương thích Linux / macOS | `listenfd` bật `SO_REUSEADDR`, `ioctl(listenfd, FIONBIO, &on)`, gọi `listen(listenfd, LISTEN_BACKLOG)` (`256`), lặp `while(1) accept()` đến `EWOULDBLOCK`/`EAGAIN`. Ngay sau `accept()`, gọi rõ `int off = 0; ioctl(conn_fd, FIONBIO, &off);` (tránh bẫy macOS/BSD kế thừa `O_NONBLOCK` từ `listenfd`). Mọi `conn_fd` giữ **blocking** + `SO_SNDTIMEO = 300 ms` + `TCP_NODELAY` và `send_all()` có `MSG_NOSIGNAL` (kèm guard `#ifndef MSG_NOSIGNAL` + `signal(SIGPIPE, SIG_IGN)`). | `Lec04` (`SO_REUSEADDR`, `SO_SNDTIMEO`, `MSG_NOSIGNAL`), `Lec07` (`ioctl FIONBIO`), Nhân `HW6/code/common.c` & `HW11/server.c`, Trung `HW11/server.c`, Liêm `HW11/server.c` |
| Dừng server sạch | Bắt `SIGINT`/`SIGTERM` bằng `sigaction()` cập nhật cờ `volatile sig_atomic_t server_running = 0` để thoát vòng `select()` bình thường, đóng hết socket, gọi `db_close()` (`sqlite3_close`) và `log_close()` trước khi thoát — tránh hỏng tệp SQLite WAL. | Nhân `HW4/server.c` & `HW5/server.c` (`stop_server`, `sigaction`, `volatile sig_atomic_t`) |
| Kết nối mạng LAN nhiều client | Server bind `INADDR_ANY` (`0.0.0.0`) và in địa chỉ IPv4 LAN (`getifaddrs()`). Client nhận `<host_or_ip> <port>` (không hardcode `127.0.0.1`), ưu tiên `inet_pton(AF_INET, ...)` và dự phòng `getaddrinfo(AF_INET, SOCK_STREAM)`. Dùng **`connect()` TCP blocking chuẩn** như bài HW của cả 3 người (tùy chọn bọc 5 dòng `alarm(5)` theo Slide `Lec07` trang 19 để giới hạn chờ trên LAN), bật `TCP_NODELAY`. Hỗ trợ nhiều máy / nhiều client kết nối đồng thời tùy tải. | `Lec02` (IPv4 private LAN), `Lec03` (`inet_pton`, `getaddrinfo`), `Lec07` (`connect_timeo` bằng `alarm(5)`), Nhân `HW2/resolver.c` & `HW6/code/client.c`, Trung `HW6/client.c` & `HW11/client.c`, Liêm `2/resolver.c` & `11/client.c` |
| Đóng khung & Giao thức | Văn bản UTF-8 **plaintext** theo dòng (`\n`), phân tách cột bằng tab (`\t`), tách bằng `strsep()`. Bỏ mã yêu cầu (server trả lời đúng thứ tự FIFO); không escape, chỉ đổi `\t`, `\r`, `\n` trong dữ liệu nhập thành dấu cách ở cả client và server. **Cả server và client** đều dùng bộ đệm ghép dòng `memchr()` + `memmove()` để xử lý cắt/dính gói qua LAN (MTU 1500B). Dễ đọc trực tiếp bằng **Wireshark**. | `Lec04` (*Byte stream problem* – delimiter, *Application Protocol Design*), Trung & Liêm `HW11/server.c`, Nhân `HW11/server.c` |
| Heartbeat & 2 đồng hồ tách biệt | Client C tự gửi `PING` mỗi 10s, server trả `PONG` (client C nuốt `PONG`, không đẩy lên GUI). Server tự ngắt client im lặng $> 30$s. Tách 2 đồng hồ chuẩn POSIX `<time.h>`:<br>• `now_epoch_ms()` (`CLOCK_REALTIME`): lịch phiên, lưu SQLite, gửi `server_time_ms` / `end_ms` để đồng bộ đếm ngược giữa nhiều máy LAN.<br>• `now_mono_ms()` (`CLOCK_MONOTONIC`): `last_seen_ms`, chu kỳ `PING` 10s, `IDLE_TIMEOUT_MS` 30s (không bị lỗi khi NTP nhảy giờ). | `Lec06` (`timeval`), chuẩn POSIX `<time.h>` (`clock_gettime`) |
| Lưu trữ bền (SQLite 3) | Dùng `libsqlite3` (`-lsqlite3`), mô hình **Write-Through**: nạp 4 bảng (`users`, `items`, `sessions`, `participants`) vào RAM khi khởi động; mọi thay đổi ghi ngay bằng **prepared statements** (`sqlite3_prepare_v2` / `sqlite3_bind_*`) trong transaction `BEGIN IMMEDIATE ... COMMIT`. Bật `PRAGMA journal_mode=WAL`, `PRAGMA synchronous=NORMAL`, `PRAGMA foreign_keys=ON`, `PRAGMA busy_timeout=3000`. Nhật ký phiên ghi vào bảng `auction_logs` và truy vấn trực tiếp gửi xuống socket qua `db_send_logs()`. Mật khẩu băm **SHA-256 kèm salt** qua OpenSSL 3.0 `EVP_Digest(..., EVP_sha256(), NULL)` (`-lcrypto`). | `Lec01` (cấu trúc RAM), Trung `HW5/server.c` & Liêm `5/server.c` (`EVP_Digest` SHA-256), Nhân `HW6/code/common.c` (`EVP_DigestInit_ex`), `libsqlite3` |
| Log riêng mỗi lần chạy & Wireshark | Module `src/logger.h` / `src/logger.c` (~60 dòng, 3 hàm `log_init`/`log_msg`/`log_close`), **mỗi lần khởi chạy tạo 1 tệp log mới**: `logs/server_YYYYMMDD_HHMMSS.log` (kèm `stdout` `_IOLBF`) và `logs/client_YYYYMMDD_HHMMSS_pid<PID>.log` (kèm **`stderr`**, không ghi `stdout` pipe GUI). Mở `"w"`, `fflush()` sau mỗi dòng, che mật khẩu (`pass=***`). Kết hợp bắt gói **Wireshark** (`Follow → TCP Stream`). | Trung `HW6/server.c` (`setvbuf _IOLBF`), Nhân `HW11/server.c` (`setvbuf`, tag `[IP:port]`), Liêm `11/server.c` (tag `[IP:port]`) |
| Build Linux & macOS | Gom toàn bộ hằng số + struct vào **`src/common.h`** và hợp đồng hàm gọi chéo vào **`src/server.h`**. `Makefile` dùng `-Wall -Wextra -Werror -O2 -D_DEFAULT_SOURCE` (để `strsep`, `getifaddrs`, `clock_gettime` không lỗi trên Ubuntu 22.04 glibc) và tự dò OpenSSL Homebrew trên macOS. | Trung `HW6`, Nhân `HW2/resolver.c` (`_DEFAULT_SOURCE`) |

---

## 2. Thiết kế dữ liệu dùng chung (`src/common.h`) & Lược đồ SQLite (`src/db.h`)

Toàn bộ mốc thời gian dùng **`long long` theo mili-giây** (hậu tố `_ms`); toàn bộ tiền tệ và điểm tích lũy dùng **`long long`**.

### 2.1. Hằng số cấu hình & 5 cấu trúc cốt lõi (`src/common.h`)

*Quy ước đồng hồ:* `Conn.last_seen_ms` dùng **`now_mono_ms()`** (`CLOCK_MONOTONIC`). Các trường thời gian nghiệp vụ (`start_ms`, `end_ms`, `bid_time_ms`, `confirm_deadline_ms`, `lock_until_ms`) dùng **`now_epoch_ms()`** (`CLOCK_REALTIME`, Unix epoch ms) để lưu bền vào SQLite và đồng bộ giữa nhiều máy LAN.

```c
#ifndef COMMON_H
#define COMMON_H

#include <stddef.h>

#define MAX_CLIENTS          1000        /* Và luôn kiểm tra conn_fd < FD_SETSIZE */
#define LISTEN_BACKLOG       256         /* Theo Nhân HW11/server.c: chịu burst kết nối LAN */
#define MAX_USERS            512
#define MAX_ITEMS            512
#define MAX_SESSIONS         512
#define MAX_PARTS            4096
#define MAX_PRICE            1000000000000LL /* 1.000 tỷ VND: chặn tràn khi nhân 10 cho buy_price */
#define IN_BUF_SIZE          4096
#define SELECT_TIMEOUT_US    200000      /* 200 ms */
#define SEND_TIMEOUT_MS      300         /* SO_SNDTIMEO = 300 ms */
#define CONNECT_TIMEOUT_SEC  5           /* Timeout connect() phía client bằng alarm(5) (Lec07) */
#define PING_INTERVAL_MS     10000LL     /* Client gửi PING mỗi 10s (monotonic) */
#define IDLE_TIMEOUT_MS      30000LL     /* Server ngắt sau 30s im lặng (monotonic) */
#define VIOLATION_LIMIT      2           /* Đủ 2 điểm vi phạm -> phạt */
#define MAX_EXTENSIONS       5           /* Tối đa 5 lần chống bắn tỉa */

#define DEFAULT_DB_PATH      "data/auction.db"
#define DEFAULT_LOG_DIR      "logs"      /* Server: server_YYYYMMDD_HHMMSS.log
                                            Client: client_YYYYMMDD_HHMMSS_pid<PID>.log */
#define DEFAULT_ADMIN_USER   "admin"
#define DEFAULT_ADMIN_PASS   "admin123"  /* Chỉ seed khi DB chưa có Admin */

#ifdef DEMO_MODE
  #define SESSION_DUR_MS     (120LL * 1000)        /* 2 phút */
  #define REMIND_BEFORE_MS   (30LL  * 1000)        /* Nhắc trước 30s */
  #define CONFIRM_WIN_MS     (60LL  * 1000)        /* Hạn xác nhận 60s */
  #define LOCK_DUR_MS        (60LL  * 1000)        /* Khóa 60s */
#else
  #define SESSION_DUR_MS     (60LL  * 60 * 1000)   /* 60 phút */
  #define REMIND_BEFORE_MS   (5LL   * 60 * 1000)   /* 5 phút */
  #define CONFIRM_WIN_MS     (120LL * 60 * 1000)   /* 120 phút */
  #define LOCK_DUR_MS        (24LL  * 3600 * 1000) /* 24 giờ */
#endif

#define UNDO_WIN_MS          5000LL      /* Cửa sổ Hoàn tác 5s */
#define UNDO_HIDE_MS         30000LL     /* Ẩn Hoàn tác 30s cuối */
#define WARN_BEFORE_MS       15000LL     /* Cảnh báo 15s cuối */
#define EXTEND_STEP_MS       15000LL     /* Gia hạn +15s/lần */

typedef enum { ROLE_USER = 0, ROLE_ADMIN = 1 } Role;
typedef enum { TIER_THUONG = 0, TIER_VANG = 1, TIER_BACH_KIM = 2, TIER_KIM_CUONG = 3 } Tier;
typedef enum { ST_UPCOMING = 0, ST_ACTIVE = 1, ST_PENDING = 2, ST_ENDED = 3, ST_CANCELLED = 4 } SessionStatus;
typedef enum { RES_NONE = 0, RES_WON = 1, RES_NO_BID = 2, RES_REJECTED = 3, RES_INTERRUPTED = 4 } SessionResult;
typedef enum { DEP_NONE = 0, DEP_PAID = 1, DEP_REFUNDED = 2, DEP_DEDUCTED = 3, DEP_FORFEITED = 4 } DepositStatus;

typedef struct {
    int fd;                       /* -1 nếu slot trống */
    char ip[46];
    int port;
    char in[IN_BUF_SIZE];
    int in_len;
    int user_id;                  /* -1 nếu chưa đăng nhập */
    long long last_seen_ms;       /* dùng now_mono_ms() (CLOCK_MONOTONIC) */
} Conn;

typedef struct {
    int id;                       /* SQLite AUTOINCREMENT (>= 1); 0 nếu chưa INSERT */
    char username[32];
    char pass_hash[96];           /* "<salt16>$<sha256_64hex>" */
    char phone[24];
    char email[64];
    Role role;
    long long points;             /* 1 VND = 1 điểm; không âm */
    int violations;               /* 0 hoặc 1; đủ 2 thì phạt và reset 0 */
    long long lock_until_ms;      /* epoch ms; 0 nếu không bị khóa */
    int conn_idx;                 /* -1 nếu ngoại tuyến (chỉ trên RAM) */
    int room_id;                  /* -1 nếu không ở phòng nào (chỉ trên RAM) */
} User;

typedef struct {
    int id;                       /* SQLite AUTOINCREMENT (>= 1); 0 nếu chưa INSERT */
    char code[32];                /* Mã sản phẩm duy nhất */
    char name[128];
    char image[256];              /* Đường dẫn assets/ hoặc URL */
    char condition[256];          /* Mô tả tình trạng */
    char origin[128];             /* Xuất xứ */
    char rules[256];              /* Quy định riêng (có thể rỗng) */
    Tier min_tier;
} Item;

typedef struct {
    int id;                       /* SQLite AUTOINCREMENT (>= 1); 0 nếu chưa INSERT */
    int item_id;
    SessionStatus status;
    SessionResult result;
    long long start_ms;           /* epoch ms */
    long long end_ms;             /* epoch ms; = start_ms + SESSION_DUR_MS khi mở, dời khi gia hạn */
    long long start_price;
    long long step;               /* step * 10 >= start_price */
    long long buy_price;          /* 0 nếu không bật; ngược lại 5x..10x start_price */
    int deposit_rate;             /* 20..30 (%) */
    long long deposit_amount;     /* (start_price * deposit_rate + 50) / 100 */
    long long price;              /* 0 nếu leader_id == -1 */
    int leader_id;                /* -1 = chưa có lượt trả giá */
    long long prev_price;
    int prev_leader_id;           /* -1 nếu lượt trước đó là chưa có giá */
    long long bid_time_ms;        /* epoch ms; 0 nếu không thể hoàn tác */
    int extensions;               /* 0..5 */
    int winner_id;                /* -1 nếu chưa có */
    long long confirm_deadline_ms;/* epoch ms */
    int reminded;                 /* 1 nếu đã gửi nhắc 5 phút (30s ở DEMO_MODE) */
    int warned;                   /* 1 nếu đã gửi cảnh báo 15 giây */
} Session;

typedef struct {
    int session_id;
    int user_id;
    int registered;               /* 0 hoặc 1 (đăng ký nhắc lịch) */
    DepositStatus deposit_status;
    int undo_used;                /* 0 hoặc 1 (tối đa 1 lần/phiên) */
} Part;

#endif
```

> **Quy tắc tra cứu bắt buộc (SQLite `AUTOINCREMENT` vs chỉ số mảng RAM):** Các mảng `users[]`, `items[]`, `sessions[]` đánh chỉ số `0..n-1`, trong khi `id` từ SQLite bắt đầu từ `1` (và có thể khuyết số). **Tuyệt đối không** viết `users[user_id]` hay `sessions[sid]`; luôn gọi 4 helper trong `src/server.h`: `find_user(id)`, `find_item(id)`, `find_session(id)`, `find_part(sid, uid)`.

### 2.2. 5 hàm tính trạng thái dẫn xuất (không lưu thừa)

* `Tier tier_from_points(long long pts)`: $< 10\text{M}$ $\rightarrow$ `THUONG`; $< 50\text{M}$ $\rightarrow$ `VANG`; $< 200\text{M}$ $\rightarrow$ `BACH_KIM`; $\ge 200\text{M}$ $\rightarrow$ `KIM_CUONG`.
* `int is_locked(const User *u, long long now_epoch_ms)`: `now_epoch_ms < u->lock_until_ms`.
* `int has_pending_confirm(int user_id)`: tồn tại phiên `status == ST_PENDING && winner_id == user_id`.
* `int buy_now_avail(const Session *s)`: `s->status == ST_ACTIVE && s->buy_price > 0 && (s->leader_id < 0 || s->price < s->buy_price)`.
* `int can_bid(int user_id, int session_id, long long now_epoch_ms)`: đồng thời thỏa `u->role == ROLE_USER`, `tier_from_points(u->points) >= item->min_tier`, `!is_locked(u, now_epoch_ms)`, `!has_pending_confirm(user_id)`, và có `Part` với `deposit_status == DEP_PAID`. **Gọi lại ở cả `JOIN`, `BID`, `UNDO` và `BUYNOW`**; nếu trả `0` ở `BID`/`UNDO`/`BUYNOW`, server trả `ERR <CMD> 403 <lý do cụ thể>` để GUI chuyển hiển thị về `SPECTATOR` ngay.

### 2.3. Lược đồ CSDL SQLite (`data/auction.db`) & API đơn giản (`src/db.h`)

**Cấu hình PRAGMA bắt buộc khi mở kết nối SQLite:**

```sql
PRAGMA journal_mode = WAL;        -- Đọc đồng thời khi ghi, giảm lỗi corrupt
PRAGMA synchronous  = NORMAL;     -- Cân bằng tốc độ và độ bền với WAL
PRAGMA foreign_keys = ON;         -- Bảo toàn ràng buộc khóa ngoại
PRAGMA busy_timeout = 3000;       -- Chờ tối đa 3s nếu DB đang bị xem bằng sqlite3 CLI
```

**5 bảng quan hệ và chỉ mục:**

```sql
CREATE TABLE IF NOT EXISTS users (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    username      TEXT    NOT NULL UNIQUE,
    pass_hash     TEXT    NOT NULL,
    phone         TEXT    NOT NULL UNIQUE,
    email         TEXT    NOT NULL UNIQUE,
    role          INTEGER NOT NULL DEFAULT 0,          -- 0=USER, 1=ADMIN
    points        INTEGER NOT NULL DEFAULT 0 CHECK (points >= 0),
    violations    INTEGER NOT NULL DEFAULT 0 CHECK (violations >= 0),
    lock_until_ms INTEGER NOT NULL DEFAULT 0,
    created_at_ms INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS items (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    code          TEXT    NOT NULL UNIQUE,
    name          TEXT    NOT NULL,
    image         TEXT    NOT NULL DEFAULT '',
    condition_txt TEXT    NOT NULL DEFAULT '',
    origin        TEXT    NOT NULL DEFAULT '',
    rules         TEXT    NOT NULL DEFAULT '',
    min_tier      INTEGER NOT NULL DEFAULT 0           -- 0..3
);

CREATE TABLE IF NOT EXISTS sessions (
    id                  INTEGER PRIMARY KEY AUTOINCREMENT,
    item_id             INTEGER NOT NULL REFERENCES items(id),
    status              INTEGER NOT NULL,              -- 0..4
    result              INTEGER NOT NULL DEFAULT 0,    -- 0..4
    start_ms            INTEGER NOT NULL,
    end_ms              INTEGER NOT NULL,
    start_price         INTEGER NOT NULL CHECK (start_price > 0),
    step                INTEGER NOT NULL CHECK (step > 0),
    buy_price           INTEGER NOT NULL DEFAULT 0,
    deposit_rate        INTEGER NOT NULL CHECK (deposit_rate BETWEEN 20 AND 30),
    deposit_amount      INTEGER NOT NULL CHECK (deposit_amount >= 0),
    price               INTEGER NOT NULL DEFAULT 0,
    leader_id           INTEGER NOT NULL DEFAULT -1,
    prev_price          INTEGER NOT NULL DEFAULT 0,
    prev_leader_id      INTEGER NOT NULL DEFAULT -1,
    bid_time_ms         INTEGER NOT NULL DEFAULT 0,
    extensions          INTEGER NOT NULL DEFAULT 0,
    winner_id           INTEGER NOT NULL DEFAULT -1,
    confirm_deadline_ms INTEGER NOT NULL DEFAULT 0,
    reminded            INTEGER NOT NULL DEFAULT 0,
    warned              INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_sessions_status ON sessions(status);
CREATE INDEX IF NOT EXISTS idx_sessions_item   ON sessions(item_id);

CREATE TABLE IF NOT EXISTS participants (
    session_id     INTEGER NOT NULL REFERENCES sessions(id),
    user_id        INTEGER NOT NULL REFERENCES users(id),
    registered     INTEGER NOT NULL DEFAULT 0,
    deposit_status INTEGER NOT NULL DEFAULT 0,         -- 0..4
    undo_used      INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (session_id, user_id)
);
CREATE INDEX IF NOT EXISTS idx_parts_user ON participants(user_id);

CREATE TABLE IF NOT EXISTS auction_logs (
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    session_id INTEGER NOT NULL REFERENCES sessions(id),
    ts_ms      INTEGER NOT NULL,                       -- epoch ms
    event_type TEXT    NOT NULL,                       -- CREATE/CANCEL/OPENED/SUB/UNSUB/DEPOSIT/BID/UNDO/BUYNOW/BUYNOW_OFF/BUYNOW_ON/EXTEND/ENDED/CONFIRM/REJECT/TIMEOUT/REFUND/FORFEIT/PENALTY/TIER/INTERRUPTED
    user_id    INTEGER NOT NULL DEFAULT -1,
    username   TEXT    NOT NULL DEFAULT '-',
    detail     TEXT    NOT NULL DEFAULT ''
);
CREATE INDEX IF NOT EXISTS idx_logs_session ON auction_logs(session_id, id);
```

**API `src/db.h` tối giản (8 hàm chính + transaction, không dùng callback, chỉ dùng prepared statements):**

| Hàm | Vai trò |
| --- | --- |
| `int db_init(const char *path, long long now_epoch_ms)` | Tạo `data/` nếu chưa có, mở DB, bật PRAGMA, tạo 5 bảng/index, seed Admin mặc định (`admin`/`admin123` nếu chưa có `ROLE_ADMIN`), nạp 4 bảng vào RAM và chạy khôi phục gián đoạn. |
| `void db_close(void)` | Đóng kết nối SQLite sạch khi server thoát (`SIGINT`/`SIGTERM`). |
| `int db_begin(void)` / `db_commit(void)` / `db_rollback(void)` | Bọc các thao tác liên bảng bằng `BEGIN IMMEDIATE` ... `COMMIT` (hoặc `ROLLBACK` khi lỗi). |
| `int db_save_user(User *u, long long now_epoch_ms)` | Nếu `u->id == 0` thì `INSERT` rồi gán `u->id = (int)sqlite3_last_insert_rowid()`; ngược lại `UPDATE`. |
| `int db_save_item(Item *it)` | `INSERT` hoặc `UPDATE` (hỗ trợ luôn tái đấu giá cập nhật metadata theo `code` cũ). |
| `int db_save_session(Session *s)` | `INSERT` (gán `s->id`) hoặc `UPDATE`. |
| `int db_save_part(const Part *p)` | `INSERT OR REPLACE INTO participants ...`. |
| `int db_log(int sid, long long ts_ms, const char *ev, int uid, const char *uname, const char *detail)` | Ghi nối 1 bản ghi nghiệp vụ vào `auction_logs`. |
| `int db_send_logs(int sid, int fd)` | `SELECT ... FROM auction_logs WHERE session_id=? ORDER BY id ASC`, gửi thẳng các dòng `ITEM<TAB>LOG<TAB>...` và `OK<TAB>LOG<TAB><count>` qua `send_line(fd, ...)`. |

**Quy trình khôi phục gián đoạn khi khởi động lại server (`db_init`):**
1. Mọi phiên đang `ST_ACTIVE` (bị ngắt giữa chừng): trong 1 transaction chuyển sang `ST_ENDED`, `result = RES_INTERRUPTED`, hoàn cọc mọi `Part` có `deposit_status == DEP_PAID` sang `DEP_REFUNDED`, ghi `INTERRUPTED` + các dòng `REFUND` vào `auction_logs`, **không tính vi phạm** cho ai.
2. Mọi phiên đang `ST_PENDING`: giữ nguyên trạng thái và `confirm_deadline_ms`; nếu đã quá hạn so với `now_epoch_ms` thì ngay vòng `tick()` đầu tiên server tự gọi `reject_prize()`.
3. Ghi log `[DB]` tổng kết số bản ghi đã nạp và số phiên gián đoạn đã hoàn cọc.

---

## 3. Đặc tả Giao thức ứng dụng chi tiết

### 3.1. Quy ước đóng khung và 4 loại dòng bản tin

* **Mã hóa:** UTF-8 plaintext, mỗi bản tin đúng 1 dòng kết thúc bằng `\n`, dài tối đa **4095 byte** (vượt quá chưa thấy `\n` $\rightarrow$ server ngắt kết nối và ghi log `[NET] ERR: line overflow`).
* **Phân tách trường:** ký tự tab `\t` (viết `<TAB>`). Tách bằng `strsep()` để giữ trường rỗng.
* **Làm sạch dữ liệu:** GUI đổi `\t`, `\r`, `\n` trong ô nhập liệu sang dấu cách `' '`; server tự cắt `\r` cuối dòng và kiểm tra đúng số cột trước khi xử lý/ghi SQLite.
* **4 loại dòng:**
  1. **Lệnh (`C -> S`):** `<CMD><TAB><arg1><TAB><arg2>...\n`
  2. **Heartbeat (`C <-> S`):** `PING\n` $\rightarrow$ `PONG\n` (`auction_client` tự nuốt `PONG`, không đẩy lên GUI).
  3. **Phản hồi (`S -> C`):**
     * Đơn: `OK<TAB><CMD><TAB><payload...>\n`
     * Danh sách: `0..N` dòng `ITEM<TAB><CMD><TAB><fields...>\n`, kết thúc bằng `OK<TAB><CMD><TAB><count>\n`
     * Lỗi: `ERR<TAB><CMD><TAB><CODE><TAB><message>\n`
  4. **Sự kiện đẩy bất đồng bộ (`S -> C`):** `EVT<TAB><TYPE><TAB><payload...>\n`

### 3.2. Bảng lệnh (`CMD`)

| Nhóm | Cú pháp lệnh (`C -> S`) | Quyền | Phản hồi `OK` / `ITEM` (`S -> C`) |
| --- | --- | --- | --- |
| **Hệ thống** | `PING` | Mọi kết nối | `PONG` *(dòng riêng, không dùng `OK`)* |
| **Tài khoản** | `REGISTER<TAB><user><TAB><pass><TAB><phone><TAB><email>` | Chưa đăng nhập | `OK<TAB>REGISTER<TAB><user_id>` |
| | `LOGIN<TAB><user><TAB><pass>` | Chưa đăng nhập | `OK<TAB>LOGIN<TAB><user_id><TAB><role><TAB><tier><TAB><points><TAB><violations><TAB><lock_until_ms><TAB><room_id>` *(tự gửi thêm `EVT ROOM` nếu đang ở phòng `ST_ACTIVE` và `EVT WIN` nếu đang chờ xác nhận giải; nếu `room_id > 0`, GUI tự gửi lại `JOIN <room_id>` để lấy đủ cấu hình phòng)* |
| | `LOGOUT` | Đã đăng nhập | `OK<TAB>LOGOUT` *(đặt `room_id = -1`, giữ nguyên giá đang dẫn đầu)* |
| **Sảnh chờ** | `LIST` | Đã đăng nhập | Nhiều dòng `ITEM<TAB>LIST<TAB><sid><TAB><code><TAB><name><TAB><min_tier><TAB><status><TAB><result><TAB><start_ms><TAB><end_ms><TAB><start_price><TAB><price><TAB><deposit><TAB><winner_name><TAB><server_time_ms>` + `OK<TAB>LIST<TAB><count>` |
| | `DETAIL<TAB><sid>` | Đã đăng nhập | `OK<TAB>DETAIL<TAB><sid><TAB><code><TAB><name><TAB><image><TAB><condition><TAB><origin><TAB><rules><TAB><min_tier><TAB><status><TAB><start_ms><TAB><end_ms><TAB><start_price><TAB><step><TAB><buy_price><TAB><deposit_rate><TAB><deposit><TAB><registered><TAB><deposit_status><TAB><server_time_ms>` |
| | `SUB<TAB><sid>` | User | `OK<TAB>SUB<TAB><sid>` |
| | `UNSUB<TAB><sid>` | User | `OK<TAB>UNSUB<TAB><sid>` |
| **Cọc & Phòng** | `DEPOSIT<TAB><sid>` | User | `OK<TAB>DEPOSIT<TAB><sid><TAB><deposit_amount>` |
| | `JOIN<TAB><sid>` | User / Admin | `OK<TAB>JOIN<TAB><sid><TAB><BIDDER\|SPECTATOR><TAB><start_price><TAB><step><TAB><buy_price><TAB><undo_used>` + đẩy 1 dòng `EVT ROOM` *(idempotent khi `u->room_id == sid`)* |
| | `LEAVE` | Đã đăng nhập | `OK<TAB>LEAVE<TAB><sid>` *(đặt `room_id = -1`, giữ nguyên giá dẫn đầu)* |
| **Đấu giá** | `BID<TAB><sid><TAB><amount>` | User (Bidder) | `OK<TAB>BID<TAB><sid><TAB><amount>` + đẩy `EVT ROOM` cho cả phòng & `EVT OUTBID` cho người cũ |
| | `UNDO<TAB><sid>` | User (Bidder) | `OK<TAB>UNDO<TAB><sid>` + đẩy `EVT ROOM` cho cả phòng |
| | `BUYNOW<TAB><sid>` | User (Bidder) | `OK<TAB>BUYNOW<TAB><sid><TAB><buy_price>` + chốt phiên sang `ST_PENDING`, hoàn cọc người thua, đẩy `EVT ENDED` & `EVT WIN` |
| **Hậu kiểm & Log** | `CONFIRM<TAB><sid>` | User (Winner) | `OK<TAB>CONFIRM<TAB><sid><TAB><pay_remain><TAB><new_points><TAB><new_tier>` |
| | `REJECT<TAB><sid>` | User (Winner) | `OK<TAB>REJECT<TAB><sid><TAB><violations><TAB><lock_until_ms><TAB><new_points><TAB><new_tier>` |
| | `HISTORY` | User | Nhiều dòng `ITEM<TAB>HISTORY<TAB><sid><TAB><item_name><TAB><status><TAB><result><TAB><final_price><TAB><winner_name><TAB><deposit_status>` + `OK<TAB>HISTORY<TAB><count>` |
| | `LOG<TAB><sid>` | Admin (mọi phiên); User (phiên `ST_ENDED` có `Part`) | Nhiều dòng `ITEM<TAB>LOG<TAB><ts_ms><TAB><event_type><TAB><username><TAB><amount_or_detail>` + `OK<TAB>LOG<TAB><count>` |
| **Admin** | `CREATE<TAB><code><TAB><name><TAB><image><TAB><cond><TAB><origin><TAB><rules><TAB><min_tier><TAB><start_ms><TAB><start_price><TAB><step><TAB><buy_price><TAB><deposit_rate>` | Admin | `OK<TAB>CREATE<TAB><sid>` |
| | `CANCEL<TAB><sid>` | Admin | `OK<TAB>CANCEL<TAB><sid>` *(chỉ khi `ST_UPCOMING`; hoàn cọc & đẩy `EVT CANCELLED`, `EVT REFUND`)* |
| | `USERS` | Admin | Nhiều dòng `ITEM<TAB>USERS<TAB><uid><TAB><username><TAB><role><TAB><tier><TAB><points><TAB><violations><TAB><lock_until_ms><TAB><online>` + `OK<TAB>USERS<TAB><count>` |

### 3.3. 13 sự kiện đẩy (`EVT`) và Bảng mã lỗi

| Sự kiện (`S -> C`) | Người nhận | Cú pháp |
| --- | --- | --- |
| `KICKED` | Kết nối cũ cùng tài khoản | `EVT<TAB>KICKED<TAB>Tai khoan dang nhap tu thiet bi khac` |
| `REMIND` | Người đã `SUB` đang online | `EVT<TAB>REMIND<TAB><sid><TAB><start_ms><TAB><server_time_ms>` |
| `OPENED` | Người đã `SUB` đang online | `EVT<TAB>OPENED<TAB><sid><TAB><end_ms><TAB><server_time_ms>` |
| `CANCELLED` | Người đã `SUB` / nộp cọc đang online | `EVT<TAB>CANCELLED<TAB><sid>` |
| `ROOM` | Toàn bộ người đang ở trong phòng | `EVT<TAB>ROOM<TAB><sid><TAB><price><TAB><leader_or_->` `<TAB><bid_time_ms><TAB><end_ms><TAB><server_time_ms><TAB><extensions>` |
| `OUTBID` | Người vừa bị vượt giá (online) | `EVT<TAB>OUTBID<TAB><sid><TAB><new_price><TAB><new_leader>` |
| `WARN` | Toàn bộ người đang ở trong phòng | `EVT<TAB>WARN<TAB><sid><TAB><end_ms><TAB><server_time_ms>` |
| `ENDED` | Toàn bộ người đang ở trong phòng | `EVT<TAB>ENDED<TAB><sid><TAB><result><TAB><winner_or_->` `<TAB><final_price>` |
| `WIN` | Người thắng (online / sau `LOGIN`) | `EVT<TAB>WIN<TAB><sid><TAB><final_price><TAB><deposit><TAB><pay_remain><TAB><confirm_deadline_ms><TAB><server_time_ms>` |
| `REFUND` | Người không thắng / phiên hủy | `EVT<TAB>REFUND<TAB><sid><TAB><deposit_amount>` |
| `FORFEIT` | Người thắng từ chối / quá hạn | `EVT<TAB>FORFEIT<TAB><sid><TAB><deposit_amount>` |
| `PENALTY` | Người đủ 2 điểm vi phạm | `EVT<TAB>PENALTY<TAB><deducted_points><TAB><new_points><TAB><new_tier><TAB><lock_until_ms>` |
| `TIER` | Người đổi hạng (tăng hoặc giảm) | `EVT<TAB>TIER<TAB><old_tier><TAB><new_tier><TAB><points>` |

**Bảng mã lỗi chuẩn:**
* `400`: Sai cú pháp, thiếu/thừa cột, giá trị số ngoài miền hợp lệ (`start_price <= 0`, `start_price > MAX_PRICE`, `step * 10 < start_price`, `buy_price` ngoài $[5\times, 10\times]$, `deposit_rate` ngoài $20\text{–}30$, `start_ms <= now_epoch_ms`).
* `401`: Sai tên đăng nhập hoặc mật khẩu.
* `403`: Chưa đăng nhập, sai quyền Admin/User, chưa đủ hạng, đang bị khóa 24h, chưa nộp cọc, hoặc đang vướng phiên chờ xác nhận (`has_pending_confirm`).
* `404`: Không tìm thấy phiên/sản phẩm.
* `409`: Trùng username/phone/email/mã SP đang hoạt động hoặc đã bán, vi phạm 1 người/1 phòng, đã nộp cọc, đã dùng `UNDO`, tự tố giá, hoặc trạng thái phiên không hợp lệ.
* `422`: Vi phạm luật đấu giá (giá nhỏ hơn tối thiểu — **kèm mức giá mới nhất trong `<message>`**, vượt trần 5 bước, quá cửa sổ 5s Hoàn tác, còn $\le 30$s cuối không được Hoàn tác, Mua ngay đã bị vô hiệu).
* `500`: Lỗi hệ thống / đầy mảng / lỗi ghi hoặc truy vấn SQLite.

### 3.4. Quy tắc điểm biên bắt buộc (đã vá đủ)

1. **`LOGIN` khôi phục phòng & `JOIN` idempotent (nghiệp vụ 1.4, 7.2):** cho phép `JOIN <sid>` chạy **idempotent** khi `u->room_id == sid` (trả lại đầy đủ `OK<TAB>JOIN<TAB><sid><TAB><BIDDER|SPECTATOR><TAB><start_price><TAB><step><TAB><buy_price><TAB><undo_used>` + `EVT ROOM`). Phía GUI hễ nhận `OK LOGIN` có `room_id > 0` thì tự gửi ngay `JOIN <room_id>`.
2. **Công thức số nguyên & trạng thái chưa có lượt giá (nghiệp vụ 3.1, 3.5, 5.1):**
   * Bước giá: kiểm tra **`step * 10 >= start_price`** (không dùng `start_price / 10`).
   * Tiền cọc làm tròn đến đồng: **`deposit_amount = (start_price * deposit_rate + 50) / 100`** (không dùng `double`).
   * Chặn tràn số 64-bit: kiểm tra `start_price > 0 && start_price <= MAX_PRICE` trước khi kiểm tra `buy_price` trong $[5\times, 10\times]$.
   * Khi `leader_id == -1`: chốt cứng `price = 0`, `<leader_or_->` = `-` trong `EVT ROOM`; giá tối thiểu lượt đầu = `start_price`, trần = `start_price + 5 * step`.
   * Khi từ chối `BID` (`ERR BID 422`): đính kèm mức giá/tối thiểu mới nhất trong `<message>` (vd: `ERR<TAB>BID<TAB>422<TAB>Gia toi thieu hien tai la 1200000`).
3. **Tái đấu giá sản phẩm (`CREATE`, nghiệp vụ 3.3):** nếu `code` đã tồn tại trong `items`, chỉ trả `409` khi sản phẩm đang gắn với phiên `ST_UPCOMING` / `ST_ACTIVE` / `ST_PENDING` hoặc `ST_ENDED` (`RES_WON`). Nếu mọi phiên cũ đều `ST_CANCELLED` hoặc `ST_ENDED` không có người thắng (`RES_NO_BID` / `RES_REJECTED` / `RES_INTERRUPTED`) thì gọi `db_save_item()` cập nhật metadata và tạo `session` mới gắn cùng `item_id`.
4. **Điều kiện `SUB` và `DEPOSIT` (nghiệp vụ 2.3, 3.4, 3.5):** cả hai lệnh bắt buộc kiểm tra `role == ROLE_USER`, phiên ở `ST_UPCOMING`, `tier_from_points(u->points) >= item->min_tier`, và `!is_locked(u, now_epoch_ms)`.
5. **Điều kiện `JOIN` và dọn `room_id` (nghiệp vụ 4, 1.4):** chỉ cho `JOIN` khi phiên ở `ST_ACTIVE` (ngược lại `409`). Nếu user đang ở phòng khác (`u->room_id != -1 && u->room_id != sid`), trả `409` yêu cầu `LEAVE` trước. Khi `close_auction()` kết thúc phiên, duyệt đặt lại `u->room_id = -1` cho **mọi** user có `room_id == sid` (kể cả user đang ngoại tuyến).
6. **Chống hoàn tác dây chuyền (`UNDO`, nghiệp vụ 5.2):** sau khi khôi phục `s->price = s->prev_price` và `s->leader_id = s->prev_leader_id`, đặt ngay `s->bid_time_ms = 0` và `s->prev_leader_id = -1`. Kiểm tra `buy_now_avail()` trước/sau để ghi đủ `BUYNOW_ON` vào `auction_logs`.
7. **Phân quyền `LOG <sid>` (nghiệp vụ 1.3, 8.3):** gọi `db_send_logs(sid, fd)`. Admin xem được mọi phiên; User chỉ xem được phiên `ST_ENDED` mà mình có `Part` với `deposit_status != DEP_NONE`.
8. **Ảnh sản phẩm khi demo nhiều máy LAN:** trường `image` dùng URL `http(s)://...` hoặc đường dẫn tương đối `assets/...` đồng bộ sẵn trên các máy client; GUI tự hiển thị ảnh dự phòng nếu không mở được.

---

## 4. Hướng dẫn triển khai kỹ thuật cốt lõi

### 4.1. Vòng lặp `select()`, dừng sạch, `accept_client()`, `send_all()` và `Makefile`

```c
/* Nhân HW4/server.c & HW5/server.c: dừng sạch để đóng SQLite WAL & file log */
static volatile sig_atomic_t server_running = 1;
static void stop_server(int sig) { (void)sig; server_running = 0; }

/* trong main(): đăng ký sigaction(SIGINT/SIGTERM, stop_server), listen(listenfd, LISTEN_BACKLOG) */
while (server_running) {
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(listenfd, &rfds);
    int maxfd = listenfd;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (conn[i].fd >= 0) {
            FD_SET(conn[i].fd, &rfds);
            if (conn[i].fd > maxfd) maxfd = conn[i].fd;
        }
    }
    struct timeval tv = {0, SELECT_TIMEOUT_US}; /* nạp lại mỗi vòng (Lec06) */
    int n = select(maxfd + 1, &rfds, NULL, NULL, &tv);
    if (n < 0) {
        if (errno == EINTR) continue;           /* kiểm tra lại server_running */
        log_msg("NET", "ERR: select() %s", strerror(errno));
        break;
    }

    long long now_epoch = now_epoch_ms();       /* CLOCK_REALTIME: lịch phiên, DB */
    long long now_mono  = now_mono_ms();        /* CLOCK_MONOTONIC: heartbeat, idle */
    tick_lobby(now_epoch);
    tick_auction(now_epoch, now_mono);          /* deadline trước, lệnh sau */
    if (n == 0) continue;

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (conn[i].fd >= 0 && FD_ISSET(conn[i].fd, &rfds))
            on_readable(&conn[i], now_epoch, now_mono);
    }
    if (FD_ISSET(listenfd, &rfds))
        accept_client(now_mono);                /* accept SAU CÙNG */
}
close_all_clients();
close(listenfd);
db_close();
log_close();
```

```c
static void accept_client(long long now_mono) {
    int on = 1, off = 0;
    while (1) { /* lặp vì listenfd non-blocking (Nhân/Trung/Liêm HW11) */
        struct sockaddr_in addr;
        socklen_t len = sizeof(addr);
        int cfd = accept(listenfd, (struct sockaddr *)&addr, &len);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            if (errno == EWOULDBLOCK || errno == EAGAIN) break;
            log_msg("NET", "ERR: accept() %s", strerror(errno));
            break;
        }
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
        int port = ntohs(addr.sin_port);

        if (cfd >= FD_SETSIZE || active_clients >= MAX_CLIENTS) {
            log_msg("NET", "[%s:%d] ERR: tu choi ket noi (fd=%d active=%d)", ip, port, cfd, active_clients);
            close(cfd);
            continue;
        }
        /* BẮT BUỘC tắt non-blocking trên conn_fd (macOS/BSD kế thừa O_NONBLOCK từ listenfd) */
        ioctl(cfd, FIONBIO, &off);
        struct timeval snd_tv = {0, SEND_TIMEOUT_MS * 1000};
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));

        int slot = alloc_conn_slot(cfd, ip, port, now_mono);
        if (slot < 0) { close(cfd); continue; }
        log_msg("NET", "[%s:%d] Client connected (fd=%d active=%d)", ip, port, cfd, active_clients);
    }
}
```

```c
/* Tương thích Linux/macOS; theo mẫu send_all() của Nhân HW6/code/common.c & Liêm 11/server.c */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0   /* macOS: kết hợp signal(SIGPIPE, SIG_IGN) */
#endif

int send_all(int fd, const char *s, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, s + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}
```

**`Makefile` chuẩn cho cả Ubuntu 22.04 và macOS:**

```makefile
CC          = gcc
CFLAGS      = -Wall -Wextra -Werror -O2 -D_DEFAULT_SOURCE $(EXTRA_CFLAGS)
SERVER_LIBS = -lcrypto -lsqlite3
CLIENT_LIBS =
TEST_LIBS   = -lcrypto -lsqlite3

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
  OSSL := $(shell for d in /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3 /opt/homebrew/opt/openssl /usr/local/opt/openssl; do \
                    if [ -f "$$d/include/openssl/evp.h" ]; then echo "$$d"; break; fi; \
                  done)
  ifneq ($(OSSL),)
    CFLAGS  += -I$(OSSL)/include
    LDFLAGS += -L$(OSSL)/lib
  endif
endif

COMMON_HDR  = src/common.h src/logger.h
SERVER_HDR  = $(COMMON_HDR) src/server.h src/db.h

SERVER_SRC  = src/server_main.c src/net.c src/logger.c src/state.c \
              src/db.c src/auth.c src/lobby.c src/auction.c
CLIENT_SRC  = src/client.c src/net.c src/logger.c
TEST_DB_SRC = tests/test_db.c src/net.c src/logger.c src/state.c src/db.c

all: auction_server auction_client

demo:
	$(MAKE) clean && $(MAKE) all EXTRA_CFLAGS="-DDEMO_MODE"

auction_server: $(SERVER_SRC) $(SERVER_HDR)
	$(CC) $(CFLAGS) -o $@ $(SERVER_SRC) $(LDFLAGS) $(SERVER_LIBS)

auction_client: $(CLIENT_SRC) $(COMMON_HDR)
	$(CC) $(CFLAGS) -o $@ $(CLIENT_SRC) $(CLIENT_LIBS)

test-db: $(TEST_DB_SRC) $(SERVER_HDR)
	$(CC) $(CFLAGS) -Isrc -DDEMO_MODE -o test_db $(TEST_DB_SRC) $(LDFLAGS) $(TEST_LIBS)
	./test_db

asan:
	$(MAKE) clean && $(MAKE) all EXTRA_CFLAGS="-g -O1 -DDEMO_MODE -fsanitize=address,undefined"

clean:
	rm -f auction_server auction_client test_db test_db_asan

.PHONY: all demo test-db asan clean
```

* **Lưu ý bắt buộc khi cài đặt:**
  * Bật `SO_REUSEADDR` và `ioctl(listenfd, FIONBIO, &on)` cho riêng `listenfd`; gọi `signal(SIGPIPE, SIG_IGN)` ở cả server và client; gọi `listen(listenfd, LISTEN_BACKLOG)` (`256`).
  * Trong `on_readable()`: tách từng dòng `\n` bằng `memchr()`, dồn phần dư bằng `memmove()`, cắt `\r`. Nếu `c->in_len == IN_BUF_SIZE` chưa có `\n` $\rightarrow$ `log_msg("NET", ...)` và ngắt kết nối ngay. **Kiểm tra `if (c->fd < 0) break;` ngay sau mỗi lệnh**.
  * Trong `auction_client`: gọi `setvbuf(stdout, NULL, _IOLBF, 0)`; phân giải bằng `inet_pton()` + fallback `getaddrinfo(AF_INET, SOCK_STREAM)`; dùng **`connect()` blocking chuẩn** (tùy chọn bọc `alarm(CONNECT_TIMEOUT_SEC)` theo `Lec07` trang 19); bật `TCP_NODELAY`; `select()` theo dõi `{STDIN_FILENO, sockfd}`; tự gửi `PING` mỗi 10s theo `now_mono_ms()`, nuốt dòng `PONG`; **mọi log debug ghi ra `stderr` + tệp log riêng của tiến trình**.

### 4.2. Thứ tự kiểm tra trong `tick_lobby()` & `tick_auction()`

| Thứ tự | Hàm | Đối tượng | Đồng hồ & Điều kiện | Hành động |
| --- | --- | --- | --- | --- |
| 1 | `tick_auction` | Kết nối | `now_mono_ms - conn.last_seen_ms > IDLE_TIMEOUT_MS` | `log_msg("NET", ...)`, ngắt kết nối (giữ nguyên `User.room_id` và `Session.leader_id`) |
| 2 | `tick_lobby` | Phiên `ST_UPCOMING` | `!reminded && start_ms - now_epoch_ms <= REMIND_BEFORE_MS` | Gửi `EVT REMIND` cho người đăng ký online, `reminded = 1`, `db_save_session()` |
| 3 | `tick_lobby` | Phiên `ST_UPCOMING` | `now_epoch_ms >= start_ms` | Transaction SQLite: chuyển `ST_ACTIVE`, `end_ms = start_ms + SESSION_DUR_MS`, `db_log("OPENED")`, gửi `EVT OPENED` |
| 4 | `tick_auction` | Phiên `ST_ACTIVE` | `!warned && end_ms - now_epoch_ms <= WARN_BEFORE_MS` | Phát `EVT WARN` cả phòng, `warned = 1`, `db_save_session()` |
| 5 | `tick_auction` | Phiên `ST_ACTIVE` | `now_epoch_ms >= end_ms` | Gọi `close_auction()` (chốt thắng hoặc không người thắng, hoàn cọc, reset `room_id = -1` cả user offline, ghi SQLite trong 1 transaction) |
| 6 | `tick_auction` | Phiên `ST_PENDING` | `now_epoch_ms >= confirm_deadline_ms` | Gọi `reject_prize()` (mất cọc, $+1$ vi phạm, đủ 2 điểm thì khóa 24h + trừ điểm, ghi SQLite + `db_log()`) |

### 4.3. Hệ thống Log đơn giản theo từng lần chạy (`src/logger.h` / `src/logger.c`) & Kiểm chứng Wireshark

**API `src/logger.h` (~60 dòng C, 3 hàm duy nhất):**
* `int log_init(const char *prefix, int to_stderr, int verbose);` — tự `mkdir("logs", 0755)`, mở tệp mới chế độ `"w"`:
  * Server (`prefix = "server"`, `to_stderr = 0`): `logs/server_YYYYMMDD_HHMMSS.log`, in kèm **`stdout`** (`_IOLBF`).
  * Client (`prefix = "client"`, `to_stderr = 1`): `logs/client_YYYYMMDD_HHMMSS_pid<PID>.log`, in kèm **`stderr`** (không bao giờ ghi vào `stdout` pipe GUI).
* `void log_msg(const char *tag, const char *fmt, ...);` — in `[HH:MM:SS.mmm] [TAG] <msg>\n` và gọi `fflush(log_fp)` ngay sau mỗi dòng.
* `void log_close(void);`

**Quy tắc tối giản:**
* **Che mật khẩu:** mọi log lệnh `REGISTER` / `LOGIN` bắt buộc ghi `pass=***`.
* **Chế độ chi tiết:** mặc định ẩn `PING`/`PONG`; truyền cờ **`-v`** lúc chạy để in thêm `PING`/`PONG` và chi tiết gói nhận/gửi.
* **7 thẻ quy trình cốt lõi** (mọi lỗi thêm tiền tố `ERR:` trong `<msg>`):

| Thẻ | Sự kiện bắt buộc ghi log | Ví dụ dòng log |
| --- | --- | --- |
| `[BOOT]` | Khởi động, cổng, `DEMO_MODE`, danh sách IPv4 LAN, đường dẫn DB & **tệp log phiên chạy** | `[22:35:00.120] [BOOT] server 0.0.0.0:5500 lan=192.168.1.15 mode=DEMO db=data/auction.db log=logs/server_20261223_223500.log` |
| `[NET]` | `accept()`, từ chối do đầy/`FD_SETSIZE`, quá 4095B, lỗi `recv`/`send`, idle timeout >30s, ngắt kết nối | `[22:35:12.405] [NET] [192.168.1.22:51432] Client connected (fd=7 active=3)` |
| `[AUTH]` | `REGISTER`, `LOGIN` thành công/thất bại (`pass=***`), đá phiên cũ `KICKED`, `LOGOUT` | `[22:35:18.090] [AUTH] [192.168.1.22:51432] LOGIN user=an pass=*** ok (kicked fd=5)` |
| `[LOBBY]` | `CREATE` (kèm tái đấu giá), `CANCEL`, `SUB`/`UNSUB`, `DEPOSIT`, `REMIND`, `OPENED` | `[22:35:30.002] [LOBBY] CREATE sid=3 item=SP01 start=1000000 deposit=250000` |
| `[ROOM]` | `JOIN`, `LEAVE`, `BID`, `UNDO`, `BUYNOW`, `BUYNOW_OFF`/`ON`, `WARN`, `EXTEND`, `close_auction`, `CONFIRM`/`REJECT`/phạt, broadcast | `[22:36:10.312] [ROOM] sid=3 BID uid=2 1200000 (prev=1100000 buynow=ON) bcast=4/4` |
| `[DB]` | Mở DB/PRAGMA, nạp dữ liệu, seed Admin, khôi phục gián đoạn, `ERR:` SQLite | `[22:35:00.105] [DB] loaded users=5 items=2 sessions=2 parts=6 interrupted=0` |
| `[CLIENT]` | Kết nối/timeout LAN, gửi `PING` (khi `-v`), nhận `EVT`, mất kết nối *(ghi `stderr` + file client)* | `[22:35:12.410] [CLIENT] connected 192.168.1.15:5500 log=logs/client_20261223_223512_pid4821.log` |

**Kiểm chứng giao thức và luồng mạng bằng Wireshark:**
* **Chọn card mạng bắt gói:** chọn đúng giao diện LAN đang dùng (`en0` trên macOS, `wlan0`/`eth0` trên Ubuntu); **không** bắt trên `lo`/`Loopback` khi demo nhiều máy.
* **4 Display Filter chuẩn:**
  1. `tcp.port == 5500` — toàn bộ gói tin hệ thống.
  2. `tcp.port == 5500 && tcp.len > 0` — chỉ gói có payload giao thức (`LOGIN`, `BID`, `EVT ROOM`, `PING`/`PONG`).
  3. `ip.addr == <CLIENT_LAN_IP> && tcp.port == 5500` — lọc riêng 1 máy client khi nhiều máy cùng kết nối.
  4. `tcp.port == 5500 && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)` — kiểm tra bắt tay 3 bước, đóng kết nối sạch và ngắt mạng đột ngột.
* **Đối chiếu nội dung:** chuột phải 1 gói dữ liệu → **Follow → TCP Stream** xem nguyên văn bản tin UTF-8 `\t`/`\n` hai chiều, đối chiếu trực tiếp timestamp và thứ tự sự kiện với `logs/server_*.log` và `logs/client_*_pid*.log`.
* **Lưu ý:** vì giao thức chạy TCP plaintext để đọc trực tiếp trên Wireshark, khi demo bắt gói chỉ dùng tài khoản test.

### 4.4. Cơ chế thiết lập kết nối mạng LAN nhiều client & Kịch bản kiểm thử

* **Phạm vi kết nối:** hệ thống phục vụ **nhiều máy cá nhân / nhiều client đồng thời trên cùng mạng LAN tùy mức độ tải** (tối thiểu 2 máy vật lý khi demo; trần cấu hình `MAX_CLIENTS = 1000` với `select()`, `LISTEN_BACKLOG = 256`; dự phòng chuyển sang `poll()` từ `HW10` nếu cần vượt 1024 FD).
* **Thiết lập phía Server:**
  * Biên dịch `make demo`. Chạy `./auction_server 5500 -v` (bind `INADDR_ANY` = `0.0.0.0`).
  * Server tự gọi `getifaddrs()` in IPv4 LAN (vd `192.168.1.15`). Kiểm tra thủ công: `hostname -I` / `ip -4 addr` (Ubuntu) hoặc `ipconfig getifaddr en0` (macOS).
  * Mở cổng TCP trên firewall: `sudo ufw allow 5500/tcp` (Ubuntu) hoặc cho phép `auction_server` nhận kết nối đến trong System Settings → Firewall (macOS).
* **Thiết lập phía Client (N máy / nhiều cửa sổ client):**
  * GUI có ô nhập **Server IP / Hostname** và **Port** (không hardcode `127.0.0.1`), truyền xuống `./auction_client <SERVER_LAN_IP> <PORT> -v`.
  * Client dùng `inet_pton()` + `getaddrinfo()`, `connect()` blocking (tùy chọn `alarm(5)`), bật `TCP_NODELAY`, hỗ trợ kết nối lại (reconnect) khi rớt mạng tạm thời.
  * Khi nhận `LIST`/`DETAIL`/`ROOM`/`WIN`/`WARN`, GUI tính `clock_offset_ms = server_time_ms - local_now_ms` để đếm ngược đồng bộ trên mọi máy LAN.
* **Lưu ý Wi-Fi:** nhiều Wi-Fi trường/quán bật *AP Isolation*. Khi demo nên dùng chung **Personal Hotspot điện thoại** hoặc **router / dây LAN riêng**.

**Kịch bản kiểm thử bắt buộc trên mạng LAN nhiều client (6 bước):**
1. **Thông mạng:** từ mỗi máy Client LAN chạy `ping -c 3 <SERVER_IP>` và `nc -vz <SERVER_IP> 5500` (phải báo `succeeded`).
2. **Bật Wireshark & Server:** mở Wireshark trên card mạng LAN (filter `tcp.port == 5500`); chạy `./auction_server 5500 -v`, kiểm tra `[BOOT]` in đúng IP LAN + tên tệp `logs/server_YYYYMMDD_HHMMSS.log` và `[DB]` nạp/seed Admin thành công.
3. **Đa client nhiều máy:** kết nối đồng thời nhiều tài khoản (vd: Admin ở Máy 1, User A & User B ở Máy 2, User C ở Máy 3 hoặc nhiều cửa sổ) chạy đủ luồng: `CREATE` → `SUB` → `DEPOSIT` → `REMIND`/`OPENED` → `JOIN` → `BID`/`OUTBID`/`UNDO`/gia hạn chống bắn tỉa → `ENDED`/`WIN` → `CONFIRM`/`REJECT`.
4. **Kiểm thử tải đồng thời:** cho nhiều client cùng gửi `JOIN` và `BID` liên tiếp trong 1 phòng; xác minh `select()` tuần tự hóa đúng (1 lệnh thắng giá, các lệnh giá cũ nhận `ERR 422` kèm giá tối thiểu mới), không rớt broadcast, không treo tiến trình.
5. **Ngắt mạng đột ngột:** khi 1 máy client đang dẫn đầu giá, tắt Wi-Fi máy đó $> 30$s → server log `[NET]` idle timeout ngắt kết nối nhưng giữ nguyên giá dẫn đầu; bật Wi-Fi và đăng nhập lại → GUI tự gửi `JOIN <room_id>` khôi phục phòng hoặc nhận `EVT WIN`.
6. **Đối chiếu 3 nguồn bằng chứng:** **Wireshark (`Follow → TCP Stream`)** ↔ **tệp log từng lần chạy (`logs/server_*.log`, `logs/client_*_pid*.log`)** ↔ **CSDL SQLite (`sqlite3 data/auction.db "SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;"`)**.

---

## 5. Bản đồ tận dụng tối đa mã nguồn từ các bài HW cũ và Slide

| Bài HW / Slide | Ánh xạ chi tiết mã nguồn của Nhân, Trung, Liêm (chép/chuyển thể trực tiếp) | Lưu ý & Phần KHÔNG mang vào |
| --- | --- | --- |
| **HW11** *(Nhân, Trung, Liêm)* | • **Nhân `HW11/server.c`, `client.c`:** `select()` đơn luồng (`allset`/`rset`/`wset` + `timeval`), `nonblock()` (`ioctl FIONBIO`), `SO_REUSEADDR`, `SIGPIPE`, `listen(..., 256)`, kiểm tra `listen_fd`/`conn_fd >= FD_SETSIZE`, `while(1) accept()`, `setvbuf`, `send_all()` (`MSG_NOSIGNAL`), log `[IP:port] Client connected/disconnected`.<br>• **Trung `HW11/server.c`, `client.c`:** `select()`, `set_nonblocking()` (`ioctl FIONBIO`), `parse_int_arg()`, `trim_line()`, ghép dòng `memchr()` + `memmove()`, kiểm tra `conn_fd >= FD_SETSIZE`, `while(1) accept()`, `queue_send`/`all_wset`, log `[IP:port]`.<br>• **Liêm `11/server.c`, `client.c`:** `select()`, `set_nonblocking()`, `send_all()` (`MSG_NOSIGNAL` + `EINTR`), `send_line()`, `memchr()` + `memmove()`, `ClientState`, kiểm tra `conn_fd >= FD_SETSIZE`, tag `[%s:%u]`. | **Tránh bẫy Liêm `11/server.c`:** không gọi `send_all()` đơn giản trên `conn_fd` non-blocking (gặp `EAGAIN` sẽ rớt client) → tắt `FIONBIO` trên `conn_fd` + `SO_SNDTIMEO = 300ms`. Không mang truyền file, MD5, `IdleSec` tắt toàn server. |
| **HW6** *(Nhân, Trung)* | • **Nhân `HW6/code/common.c`, `client.c`:** `send_all()` (`MSG_NOSIGNAL` + `EINTR`), `send_line()`, `valid_port()`, `valid_alnum()`, `EVP_DigestInit_ex`, `input_line()`, kết nối TCP client.<br>• **Trung `HW6/server.c`, `client.c`:** `send_all()`, `get_port()`, `setvbuf(stdout, NULL, _IOLBF, 0)`, khung kết nối TCP client (`socket`, `inet_pton`, `connect`). | Không mang `fork()`, `SIGCHLD`, chunk 8KB, MD5. |
| **HW5** *(Nhân, Trung, Liêm)* | • **Nhân `HW5/server.c`, `protocol.c`:** `stop_server()` (`sigaction(SIGINT/SIGTERM)` + `volatile sig_atomic_t server_running` thoát sạch để đóng SQLite), `find_account()`, `SessionState`, `parse_port()`, `is_alphanumeric_string()`.<br>• **Trung `HW5/server.c`, `client.c` & Liêm `5/server.c`:** `sha256_hex()` dùng **OpenSSL 3.0 `EVP_Digest(..., EVP_sha256(), NULL)`** (không bị warning deprecated như `SHA256()` ở Nhân `HW5/server.c`), `get_port()`, kiểm tra khóa tài khoản. | Không mang UDP, đăng nhập tách 2 gói, `account.txt` (thay bằng SQLite). |
| **HW4** *(Nhân, Trung, Liêm)* | • **Nhân `HW4/client.c` & Liêm `4/client.c`:** khung client dùng `select()` theo dõi song song `{STDIN_FILENO, sockfd}` (khớp `Lec06`).<br>• **Nhân `HW4/server.c`, Trung `HW4/server.c`, Liêm `4/server.c`:** vòng lặp chuyển tiếp/broadcast tin giữa các client, `is_valid_string()`/`chung_client()`. | Lưu ý **Trung `HW4/client.c`** dùng `SO_RCVTIMEO` chứ không dùng `select()`. Không mang UDP (`SOCK_DGRAM`), `sendto`/`recvfrom`. |
| **HW2 & HW3** *(Nhân, Trung, Liêm)* + **`Lec03`** | • **Nhân `HW2/resolver.c` (`resolve_ipv4()`) & Liêm `2/resolver.c` (`resolve_domain()`):** dùng `getaddrinfo(AF_INET, SOCK_STREAM)` + `inet_ntop()` + `freeaddrinfo()`.<br>• **Trung `HW2/resolver.c`, `HW3/resolver.c` & Liêm `2/network_utils.c`:** `inet_pton()` kiểm tra IPv4 và TCP probe (`socket` + `connect`) kiểm tra thông mạng LAN. | Không mang crawler, `libcurl`, `dig`, lọc Cloudflare, xuất CSV. |
| **HW1** *(Nhân, Trung, Liêm)* | • **Nhân `HW1/user.h`, `user.c`:** tách module user, kiểm tra trùng username & trạng thái khóa.<br>• **Trung `HW1/main.c` & Liêm `1/main.c`:** tư duy nạp bảng dữ liệu vào RAM lúc khởi động, kiểm tra trạng thái hoạt động/bị khóa. | Tầng `user.txt` được **thay thế hoàn toàn bởi SQLite 3** (`data/auction.db`). Không mang menu CLI, linked-list, bubble sort, binary search. |
| **HW9** *(Nhân, Trung, Liêm)* | Đã tích hợp đầy đủ trong `HW11`. | Không dùng riêng lẻ. |
| **HW10** *(Nhân, Trung, Liêm)* | *(Dự phòng)* Khung `poll()` nếu cần mở rộng tải vượt trần `FD_SETSIZE = 1024` (tham khảo thêm cách co gọn `nfds` theo `RLIMIT_NOFILE` trong Nhân `HW10/server.c`). | Truyền file, MD5. |
| **HW12** *(Nhân, Trung, Liêm)* | Chỉ tham khảo mẫu vòng lặp broadcast thành viên (`i != idx`). | **Không** dùng `SIGIO` + UDP cho lõi TCP/timer/SQLite. |
| **HW7, HW8** | **KHÔNG SỬ DỤNG.** | `HW7` là truyền file nhị phân cửa sổ trượt + CRC32; `HW8` là đa luồng `pthread`/`mutex` + mã hóa AES-256 + gửi ảnh nhị phân — đều không cần thiết cho nghiệp vụ đồ án, bỏ hẳn để hệ thống tối giản và đọc thẳng gói trên Wireshark. |

---

## 6. Phân công công việc Nhóm 11 (Song song, độc lập, tối giản)

### 6.0. Cây thư mục mã nguồn phẳng, hợp đồng gọi chéo (`src/server.h`) & Lộ trình 2 đợt

```text
auction-system/
├── Makefile                  # build auction_server, auction_client, test-db (Ubuntu & macOS, -D_DEFAULT_SOURCE)
├── data/auction.db           # tự tạo khi server chạy lần đầu (SQLite WAL)
├── logs/                     # tự tạo khi chạy: server_<ts>.log & client_<ts>_pid<pid>.log
├── assets/                   # ảnh sản phẩm mẫu đồng bộ giữa các máy LAN
├── plans/                    # kế hoạch triển khai chi tiết không xung đột cho từng người
│   ├── README.md             # ma trận sở hữu file, nhánh Git & hợp đồng gọi chéo
│   ├── plan-nhan.md          # kế hoạch Đỗ Hồng Nhân
│   ├── plan-trung.md         # kế hoạch Trịnh Đức Trung
│   └── plan-liem.md          # kế hoạch Nguyễn Khắc Thanh Liêm
├── tests/
│   └── test_db.c             # kiểm thử CRUD, rollback, db_send_logs & khôi phục gián đoạn SQLite
└── src/
    ├── common.h              # Dùng chung: hằng số, enum, 5 struct (Conn, User, Item, Session, Part)
    ├── server.h              # Dùng chung: mảng RAM + helper find_*() + chữ ký hàm gọi chéo
    ├── state.c               # Dùng chung: kho RAM, helper find_*(), sha256_hex(), hash/verify password
    ├── net.c                 # Nhân: send_all(), send_line(), now_epoch_ms(), now_mono_ms(), sanitize_field(), print_lan_ips()
    ├── logger.h              # Nhân: khai báo log_init(), log_msg(), log_close()
    ├── logger.c              # Nhân: ghi file riêng mỗi lần chạy + stdout/stderr
    ├── server_main.c         # Nhân: socket/select/accept_client/stop_server/HEARTBEAT/dispatch
    ├── auth.c                # Nhân: REGISTER, LOGIN (1 phiên), LOGOUT, USERS
    ├── client.c              # Trung: auction_client (LAN inet_pton/getaddrinfo, select, PING/PONG, log stderr)
    ├── lobby.c               # Trung: CREATE, CANCEL, LIST, DETAIL, SUB/UNSUB, DEPOSIT, LOG, HISTORY, can_bid(), tick_lobby()
    ├── auction.c             # Liêm: broadcast_room(), send_to_user(), JOIN, LEAVE, BID, UNDO, BUYNOW, CONFIRM, REJECT, tick_auction()
    ├── db.h                  # Liêm: khai báo API SQLite + transaction
    └── db.c                  # Liêm: SQLite 3 (WAL, 5 bảng, seed Admin, khôi phục gián đoạn, db_send_logs)
```

**Hợp đồng gọi chéo trong `src/server.h` (chốt trước để 3 người code song song không conflict):**
* **Dùng chung (`src/state.c`):** `g_users[MAX_USERS]`, `g_items[MAX_ITEMS]`, `g_sessions[MAX_SESSIONS]`, `g_parts[MAX_PARTS]`, các helper `find_user(id)`, `find_user_by_name(name)`, `find_item(id)`, `find_item_by_code(code)`, `find_session(id)`, `find_part(sid, uid)`, `get_or_create_part(sid, uid)`, và `sha256_hex()`, `hash_password()`, `verify_password()`.
* **Nhân cung cấp:** `g_conns[MAX_CLIENTS]`, `send_all()`, `send_line()`, `reply_ok()`, `reply_err()`, `disconnect_conn()`, `now_epoch_ms()`, `now_mono_ms()`, `sanitize_field()`, `print_lan_ips()`, `log_msg()`, `handle_auth_cmd()`.
* **Trung cung cấp:** `tier_from_points()`, `is_locked()`, `has_pending_confirm()`, `buy_now_avail()`, `can_bid()`, `handle_lobby_cmd()`, `tick_lobby()`.
* **Liêm cung cấp:** `db_*()` (`src/db.h`), `broadcast_room()`, `send_to_user()`, `send_room_state()`, `send_win_notice()`, `handle_auction_cmd()`, `tick_auction()`.

**Lộ trình triển khai 2 đợt (theo Mục 11 Đặc tả nghiệp vụ):**
* **Đợt 1 — Lõi bắt buộc + Mạng LAN + Wireshark:** Chốt `src/common.h` + `src/server.h` + `Makefile`; triển khai trọn luồng `REGISTER`/`LOGIN` (1 phiên)/`CREATE`/`CANCEL`/`LIST`/`DETAIL`/`DEPOSIT`/`JOIN` (idempotent)/`LEAVE`/`BID`/`BUYNOW`/`CONFIRM`/`REJECT`/`LOG`, chống bắn tỉa, mất kết nối 30s giữ giá, SQLite, log riêng mỗi lần chạy; chạy test **6 bước trên mạng LAN nhiều client** + **Wireshark**.
* **Đợt 2 — Nên có + GUI:** Bật tiếp `UNDO` 4 điều kiện, phạt 2 vi phạm / hạ hạng / khóa 24h, `SUB`/`UNSUB`/`REMIND`/`OPENED`; làm GUI thống nhất **1 framework duy nhất** (khuyến nghị **Python Tkinter** hoặc **PyQt6**, gọi `auction_client` qua `subprocess.Popen` pipe).

---

### 6.1. Đỗ Hồng Nhân (20235797) — Giao thức, Socket Server `select()`, Log theo lần chạy & Tài khoản

| STT | Công việc phụ trách | Nội dung thực hiện cụ thể | Ánh xạ HW & hàm của chính thành viên (+ Slide) |
| --- | --- | --- | --- |
| 1 | **Giao thức ứng dụng, Truyền dòng TCP & 2 đồng hồ POSIX** (`src/common.h`, `src/server.h`, `src/net.c`) | Chốt `common.h` + `server.h` (cả 4 helper `find_*()`); cài đặt `send_all()` có guard `#ifndef MSG_NOSIGNAL` + `EINTR`, `send_line()`, `sanitize_line()`, ghép dòng TCP (`memchr` + `memmove`), tách trường `strsep()`; cài đặt `now_epoch_ms()` (`CLOCK_REALTIME`) và `now_mono_ms()` (`CLOCK_MONOTONIC`) | • **Nhân `HW6/code/common.c`:** `send_all`, `send_line`, `valid_port`, `valid_alnum`<br>• **Nhân `HW11/server.c`:** `consume`, `parse_header`<br>• **Nhân `HW5/protocol.c`:** `parse_port`, `is_alphanumeric_string`<br>• `Lec04`, POSIX `<time.h>` |
| 2 | **Socket Server `select()`, Dừng sạch & Heartbeat** (`src/server_main.c`, `Makefile`) | Socket TCP `INADDR_ANY` (`SO_REUSEADDR`, `ioctl FIONBIO`, `listen(256)`, lặp `while(1) accept()`); `select()` timeout 200 ms; `MAX_CLIENTS = 1000` & `conn_fd < FD_SETSIZE`; tắt `FIONBIO` trên `conn_fd`, đặt `SO_SNDTIMEO = 300ms` + `TCP_NODELAY`; dừng sạch `sigaction(SIGINT/SIGTERM)` + `volatile sig_atomic_t server_running` gọi `db_close()`; xử lý `PING` $\rightarrow$ `PONG` và ngắt client im lặng $> 30$s; dựng `Makefile` có `-D_DEFAULT_SOURCE`, `-lcrypto -lsqlite3`, dò OpenSSL macOS, `demo`, `asan` | • **Nhân `HW11/server.c`:** `select`, `nonblock` (`ioctl FIONBIO`), `SO_REUSEADDR`, `SIGPIPE`, `listen(256)`, `FD_SETSIZE`, `while(1) accept`<br>• **Nhân `HW5/server.c` & `HW4/server.c`:** `stop_server` (`sigaction`, `volatile sig_atomic_t`)<br>• **Nhân `HW10/server.c`:** *(dự phòng `poll()`)*<br>• `Lec04`, `Lec06`, `Lec07` |
| 3 | **Hệ thống Log đơn giản sinh tệp riêng mỗi lần chạy** (`src/logger.h`, `src/logger.c`) | Viết ~60 dòng C gồm 3 hàm `log_init`/`log_msg`/`log_close`: tự tạo `logs/`, mỗi lần chạy tạo `logs/server_YYYYMMDD_HHMMSS.log` (kèm `stdout` `_IOLBF`) hoặc `logs/client_YYYYMMDD_HHMMSS_pid<PID>.log` (kèm **`stderr`**, không ghi `stdout`); 7 thẻ quy trình, che mật khẩu (`pass=***`), cờ `-v`, `fflush` mỗi dòng. Gắn log `[BOOT]`, `[NET]`, `[AUTH]` | • **Nhân `HW11/server.c`:** định dạng `[%s:%d] Client connected./disconnected.`, `setvbuf`<br>• `Lec01` *(tham khảo thêm Trung `HW6/server.c`: `setvbuf _IOLBF`)* |
| 4 | **Đăng ký, Đăng nhập 1 phiên & Quản lý tài khoản** (`src/auth.c`) | Cài đặt `REGISTER` (kiểm tra duy nhất username/SĐT/email, băm SHA-256 kèm salt bằng `sha256_hex()`, gọi `db_save_user()`); `LOGIN` 1 phiên (đá phiên cũ bằng `EVT KICKED`, đẩy lại `EVT ROOM`/`EVT WIN`); `LOGOUT` và `USERS` (Admin) | • **Nhân `HW5/server.c`:** `find_account`, `SessionState`<br>• **Nhân `HW1/user.h`, `user.c`:** tách module user, kiểm tra trùng & trạng thái khóa<br>• **Nhân `HW6/code/common.c`:** `EVP_DigestInit_ex` *(dùng `sha256_hex()` theo Trung/Liêm `HW5/server.c`)*<br>• `Lec04` |

* **Phần GUI riêng (làm cuối cùng):** Cầu nối chạy tiến trình con `auction_client` qua pipe (hàng đợi FIFO, phân phối `EVT`, reconnect) + màn hình Đăng nhập, Đăng ký và Danh sách tài khoản Admin.

---

### 6.2. Trịnh Đức Trung (20235854) — Kết nối mạng LAN nhiều client & Wireshark, Lõi Client C, Quản trị phiên, Sảnh chờ, Quyền phòng & Nhật ký

| STT | Công việc phụ trách | Nội dung thực hiện cụ thể | Ánh xạ HW & hàm của chính thành viên (+ Slide) |
| --- | --- | --- | --- |
| 1 | **Cơ chế thiết lập kết nối mạng LAN nhiều client & Kiểm thử Wireshark** | Server tự in IPv4 LAN qua `getifaddrs()`, script/hướng dẫn kiểm tra thông mạng (`ping`, `nc -vz`), mở firewall Ubuntu/macOS, tránh Wi-Fi *AP Isolation*; hỗ trợ nhiều máy / nhiều client đồng thời tùy tải, cơ chế reconnect, đồng bộ `clock_offset_ms`; chạy bộ **kiểm thử Wireshark** (`tcp.port == 5500`, `tcp.len > 0`, `ip.addr == ...`, `Follow → TCP Stream`) đối chiếu file log mỗi lần chạy (Mục 4.3, 4.4) | • **Trung `HW2/resolver.c`, `HW3/resolver.c`:** `inet_pton`, `inet_ntop`, TCP probe (`socket` + `connect`)<br>• **Trung `HW6/client.c`, `HW11/client.c`:** khung kết nối TCP IPv4<br>• `Lec02`, `Lec03` (`getaddrinfo` — *tham khảo Nhân `HW2/resolver.c` & Liêm `2/resolver.c`*), `Lec04`, `Lec07` |
| 2 | **Lõi mạng phía Client bằng C (`src/client.c`)** | Nhận `<host_or_ip>` và `<port>`; phân giải `inet_pton()` + fallback `getaddrinfo(AF_INET, SOCK_STREAM)`; `connect()` blocking (tùy chọn `alarm(5)` theo `Lec07` trang 19) + `TCP_NODELAY`; `select()` trên `{STDIN_FILENO, sockfd}`; ghép dòng TCP (`memchr` + `memmove`); `setvbuf(stdout, NULL, _IOLBF, 0)`; tự gửi `PING` 10s theo `now_mono_ms()` và nuốt `PONG`; **ghi log `[CLIENT]` ra `stderr` + `logs/client_<ts>_pid<pid>.log`** | • **Trung `HW6/client.c`, `HW11/client.c`:** `socket`, `inet_pton`, `connect`, `trim_line`<br>• **Trung `HW6/server.c`:** `send_all`, `get_port`, `setvbuf _IOLBF`<br>• **Trung `HW11/server.c`:** `memchr` + `memmove`, `parse_int_arg`<br>• `Lec04`, `Lec06` *(vòng `select()` trên `{STDIN_FILENO, sockfd}` tham khảo Nhân `HW4/client.c` & Liêm `4/client.c`)* |
| 3 | **Tạo sản phẩm, Lập lịch & Hủy phiên đấu giá** (`src/lobby.c`) | `CREATE` (kiểm tra `start_price <= MAX_PRICE`, `step * 10 >= start_price`, cọc `(start_price * deposit_rate + 50) / 100`, Mua ngay $5\times\text{–}10\times$, tái đấu giá SP đã hủy/không người thắng, gọi `db_save_item()`, `db_save_session()`, `db_log()`); `CANCEL` (chỉ `ST_UPCOMING`, hoàn cọc trong transaction SQLite, đẩy `EVT CANCELLED`/`REFUND`); log `[LOBBY]` | • **Trung `HW11/server.c`:** `parse_int_arg`, `trim_line`<br>• `Lec01`, `Lec04` |
| 4 | **Sảnh chờ đa dòng, Chi tiết phiên & Đăng ký nhắc lịch** (`src/lobby.c`) | `LIST` (`ITEM ... OK`), `DETAIL`, `SUB`/`UNSUB` (kiểm tra `ROLE_USER`, `ST_UPCOMING`, đủ hạng, `!is_locked`; gọi `db_save_part()`); `tick_lobby()` nhắc trước 5 phút / 30s (`EVT REMIND`, không gửi bù) và tự mở phiên đúng giờ (`EVT OPENED`) | • **Trung `HW11/server.c`:** vòng lặp `select()` + `timeval`<br>• `Lec04`, `Lec06` |
| 5 | **Tiền cọc mô phỏng, Quyền phòng & Tra cứu Nhật ký/Lịch sử** (`src/lobby.c`) | `DEPOSIT` (chỉ `ST_UPCOMING`, đủ hạng, `!is_locked`, 1 lần/phiên); cài đặt `tier_from_points()`, `is_locked()`, `has_pending_confirm()`, `can_bid()`; cài đặt `LOG <sid>` gọi `db_send_logs(sid, fd)` đúng phân quyền và `HISTORY` | • **Trung `HW1/main.c`:** kiểm tra trạng thái tài khoản & tìm kiếm trên RAM<br>• `Lec01`, gọi API `db_send_logs()` của Liêm |

* **Phần GUI riêng (làm cuối cùng):** Khung giao diện chính + ô nhập `<SERVER_LAN_IP>`/`<PORT>` & đồng bộ `clock_offset_ms` + màn hình Sảnh chờ, Chi tiết sản phẩm (ảnh `assets/` hoặc URL), Admin tạo/hủy phiên, Lịch sử & Nhật ký.

---

### 6.3. Nguyễn Khắc Thanh Liêm (20235764) — Broadcast Real-time TCP, Lõi Đấu giá, Hậu kiểm & SQLite

| STT | Công việc phụ trách | Nội dung thực hiện cụ thể | Ánh xạ HW & hàm của chính thành viên (+ Slide) |
| --- | --- | --- | --- |
| 1 | **Phát sự kiện thời gian thực TCP (Broadcast nhiều client & đích danh)** (`src/auction.c`) | Cài đặt `broadcast_room()` và `send_to_user()` cho 9 sự kiện (`ROOM`, `OUTBID`, `WARN`, `ENDED`, `WIN`, `REFUND`, `FORFEIT`, `PENALTY`, `TIER`); cô lập an toàn khi 1 kết nối lỗi giữa vòng broadcast; đính kèm `server_time_ms` và `end_ms`; ghi log `[ROOM]` | • **Liêm `11/server.c`, `9/server.c`:** `send_all` (`MSG_NOSIGNAL` + `EINTR`), `send_line`, `client[FD_SETSIZE]`<br>• **Liêm `4/server.c`, `12/server.c`:** vòng lặp broadcast tới các thành viên khác<br>• `Lec04`, `Lec06` |
| 2 | **Tham gia & Rời phòng đấu giá** (`src/auction.c`) | `JOIN` (kiểm tra `ST_ACTIVE` và luật 1 phòng, **idempotent khi `u->room_id == sid`**, gọi `can_bid()` của Trung để phân vai `BIDDER`/`SPECTATOR`, trả cấu hình phòng + đẩy `EVT ROOM`); `LEAVE` (rời tự do, bảo toàn giá dẫn đầu kể cả khi mất kết nối) | • **Liêm `11/server.c`:** quản lý `ClientState` & dọn kết nối<br>• `Lec04` |
| 3 | **Đặt giá thủ công, Hoàn tác giá & Mua ngay** (`src/auction.c`) | `BID` (kiểm tra lại `can_bid()`, bước giá, trần 5 bước, cấm tự tố giá; lỗi `422` kèm giá tối thiểu mới nhất; khi `leader_id == -1` thì `price = 0`; lưu `prev_price`/`prev_leader_id`, ghi `BUYNOW_OFF`); `UNDO` (đủ 4 điều kiện, reset `bid_time_ms = 0` & `prev_leader_id = -1`, ghi `BUYNOW_ON`); `BUYNOW` (cho phép cả người dẫn đầu, chốt ngay không gia hạn). Transaction SQLite + log `[ROOM]` | • `Lec01`, `Lec04`, POSIX `clock_gettime()` *(logic nghiệp vụ C thuần)* |
| 4 | **Cảnh báo 15 giây, Chống bắn tỉa & Hậu kiểm giải thưởng** (`src/auction.c`) | `tick_auction()`: idle timeout 30s (`now_mono_ms`), cảnh báo 15s cuối, gia hạn $+15$s tối đa 5 lần, hết giờ gọi `close_auction()` (chốt thắng hoặc không ai đấu, hoàn cọc người thua, **reset `room_id = -1` cả user offline**); `CONFIRM` (trừ cọc, cộng điểm 1 VNĐ = 1 điểm, nâng hạng) và `REJECT`/quá hạn 120 phút / 60s (mất cọc, $+1$ vi phạm; đủ 2 điểm khóa 24h, trừ điểm không âm, hạ hạng, reset vi phạm 0) | • **Liêm `11/server.c`:** vòng lặp sự kiện `select()` (mở rộng `timeval` 200 ms)<br>• `Lec04`, `Lec06` |
| 5 | **Tầng CSDL SQLite 3 (`src/db.h`, `src/db.c`) & Khôi phục gián đoạn** | Schema 5 bảng + chỉ mục + PRAGMA (`WAL`, `NORMAL`, `foreign_keys=ON`, `busy_timeout=3000`); cài đặt 8 hàm API đơn giản (`db_init`, `db_close`, `db_begin`/`commit`/`rollback`, `db_save_*`, `db_log`, `db_send_logs`); seed Admin mặc định; cung cấp `sha256_hex()` dùng OpenSSL 3.0 `EVP_Digest`; khôi phục gián đoạn khi khởi động lại (`ST_ACTIVE` → `RES_INTERRUPTED`, hoàn cọc, giữ nguyên hạn `ST_PENDING`); log `[DB]` | • **Liêm `1/main.c`:** tư duy nạp bảng dữ liệu vào RAM, kiểm tra khóa<br>• **Liêm `5/server.c`:** `sha256_hex` (`EVP_Digest` SHA-256), lưu bền trạng thái<br>• `libsqlite3` |

* **Phần GUI riêng (làm cuối cùng):** Màn hình Phòng đấu giá thời gian thực (đếm ngược theo `server_time_ms` + `clock_offset_ms`, hiển thị `BIDDER`/`SPECTATOR`, xác nhận nhảy $\ge 3$ bước, nút Hoàn tác 5s/ẩn 30s cuối, nút Mua ngay tự bật/tắt, cập nhật giá & cảnh báo) + hộp thoại Xác nhận/Từ chối nhận giải.

---

### 6.4. Bảng tóm tắt theo mẫu phiếu nộp giảng viên (Nhóm 11)

| STT | Tên tính năng / Công việc | Người thực hiện | HW & Slide áp dụng |
| --- | --- | --- | --- |
| 1 | Giao thức ứng dụng, Truyền dòng TCP, 2 đồng hồ POSIX (`common.h`, `server.h`, `net.c`) | **Đỗ Hồng Nhân** | Nhân HW5, HW6, HW11; Lec04 |
| 2 | Socket Server `select()` (tối đa 1000 client), dừng sạch, Heartbeat & `Makefile` | **Đỗ Hồng Nhân** | Nhân HW4, HW5, HW11 (HW10 dự phòng); Lec04, Lec06, Lec07 |
| 3 | Hệ thống Log đơn giản sinh tệp riêng mỗi lần chạy (`logger.h`, `logger.c`) | **Đỗ Hồng Nhân** | Nhân HW11; Lec01 |
| 4 | Đăng ký, Đăng nhập 1 phiên & Quản lý tài khoản (`auth.c`) | **Đỗ Hồng Nhân** | Nhân HW1, HW5, HW6; Lec04 |
| 5 | Cơ chế thiết lập kết nối mạng LAN nhiều client & Kiểm thử Wireshark | **Trịnh Đức Trung** | Trung HW2, HW3, HW6, HW11; Lec02, Lec03, Lec04, Lec07 |
| 6 | Lõi mạng phía Client bằng C (`client.c`: `select()`, `getaddrinfo`, log `stderr`) | **Trịnh Đức Trung** | Trung HW6, HW11 (tham khảo Nhân/Liêm HW4); Lec04, Lec06 |
| 7 | Tạo sản phẩm (tái đấu giá), Lập lịch & Hủy phiên đấu giá (`lobby.c`) | **Trịnh Đức Trung** | Trung HW11; Lec01, Lec04 |
| 8 | Sảnh chờ đa dòng, Chi tiết phiên & Đăng ký nhắc lịch (`lobby.c`) | **Trịnh Đức Trung** | Trung HW11; Lec04, Lec06 |
| 9 | Tiền cọc mô phỏng, Quyền phòng, Tra cứu Nhật ký (SQLite) & Lịch sử (`lobby.c`) | **Trịnh Đức Trung** | Trung HW1; Lec01 |
| 10 | Phát sự kiện thời gian thực TCP (Broadcast nhiều client & đích danh, `auction.c`) | **Nguyễn Khắc Thanh Liêm** | Liêm HW4, HW9, HW11, HW12; Lec04, Lec06 |
| 11 | Tham gia (idempotent) & Rời phòng đấu giá (`auction.c`) | **Nguyễn Khắc Thanh Liêm** | Liêm HW11; Lec04 |
| 12 | Đặt giá thủ công, Hoàn tác giá (Undo) & Mua ngay (`auction.c`) | **Nguyễn Khắc Thanh Liêm** | Lec01, Lec04 (logic C thuần) |
| 13 | Cảnh báo 15 giây, Chống bắn tỉa & Hậu kiểm giải/Phân hạng/Xử phạt (`auction.c`) | **Nguyễn Khắc Thanh Liêm** | Liêm HW11; Lec04, Lec06 |
| 14 | Tầng CSDL SQLite 3 (WAL, ACID, 5 bảng, `db.c`) & Khôi phục gián đoạn | **Nguyễn Khắc Thanh Liêm** | Liêm HW1, HW5; `libsqlite3` |
| 15 | Giao diện người dùng (GUI — làm cuối cùng, chốt 1 framework Python Tkinter hoặc PyQt6) | **Mỗi người tự phụ trách phần mình** | — |
