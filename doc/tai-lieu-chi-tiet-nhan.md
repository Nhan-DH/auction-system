# Tài liệu chi tiết phần phụ trách — Đỗ Hồng Nhân (20235797)

> **Tài liệu liên quan:**
> - Luồng chung toàn hệ thống: [tai-lieu-luong-he-thong-chung.md](tai-lieu-luong-he-thong-chung.md)
> - Ánh xạ HW của Nhân: [mapping-hw-nhan.md](mapping-hw-nhan.md) *(chỉ HW của Nhân, KHÔNG dùng `HW7`/`HW8`)*

## Phạm vi file sở hữu
- Tầng dùng chung: `src/common/common.h`, `src/common/server.h`, `src/common/state.c`, `src/common/net.c`, `src/common/logger.h`, `src/common/logger.c`
- Tầng máy chủ: `src/server/server_main.c`, `src/server/auth.c`
- Build: `Makefile`
- GUI & Cầu nối pipe: `gui/bridge.py`, `gui/app.py`, `gui/static/views-auth.js`, `gui/static/main.js`

---

## Phần A — Khung dữ liệu dùng chung, RAM cache & Bảo mật mật khẩu

### 1. Luồng nghiệp vụ
- Cả hệ thống dùng chung 4 thực thể dữ liệu (tài khoản, phiên đấu giá tích hợp thông tin sản phẩm, trạng thái tiền cọc người tham gia, kết nối TCP).
- Mật khẩu tuyệt đối không lưu plaintext và không so sánh chuỗi thường (chống timing attack).
- Mã sản phẩm được phép đăng lại khi phiên cũ đã hủy hoặc kết thúc không có người thắng.

### 2. Luồng hệ thống
- `g_users[]`, `g_sessions[]`, `g_parts[]` là cache RAM (mô hình Write-Through với SQLite 3).
- Chỉ số mảng RAM là `0..n-1`, trong khi `id` SQLite `AUTOINCREMENT` bắt đầu từ `1` → mọi module bắt buộc tra cứu qua helper `find_*()`, cấm index trực tiếp bằng `id`.

### 3. Luồng trong code (`src/common/common.h`, `server.h`, `state.c`)
- **4 struct (`common.h:52-106`):** `Conn` (`fd`, `ip`, `port`, `in[4096]`, `in_len`, `user_id`, `last_seen_ms`), `User`, `Session` (24 trường nghiệp vụ, nhúng thông tin SP), `Part` (3 trường: `session_id`, `user_id`, `deposit_status`).
- **Tra cứu RAM (`src/common/state.c`):**
  - `find_user(id)` (`state.c:23`), `find_user_by_name(username)` (`state.c:31`), `find_session(id)` (`state.c:54`), `find_part(sid, uid)` (`state.c:62`): duyệt tuyến tính an toàn, trả `NULL` nếu không khớp.
  - `code_in_use(code)` (`state.c:40`): trả `1` nếu có phiên cùng `code` đang ở `ST_UPCOMING`, `ST_ACTIVE`, `ST_PENDING` hoặc `ST_ENDED && RES_WON`.
  - `get_or_create_part(sid, uid)` (`state.c:71`): tìm trước, chưa có thì cấp slot mới trong `g_parts[]` (trả `NULL` khi `g_part_count >= MAX_PARTS`).
- **Băm & xác thực mật khẩu OpenSSL EVP (`state.c:84-148`):**
  - `sha256_hex()` (`state.c:84`): gọi `EVP_Digest(..., EVP_sha256(), NULL)` + kiểm tra biên `digest_len > 32` (an toàn trên OpenSSL 3.x và GCC 11 `-O2`).
  - `hash_password()` (`state.c:103`): sinh 8 byte ngẫu nhiên (`RAND_bytes`) → hex 16 ký tự → băm `"<salt16>$<plain>"` → xuất `"<salt16>$<sha256_64hex>"` vào `out_hash[96]`.
  - `verify_password()` (`state.c:128`): tách muối trước `$`, băm lại chuỗi đầu vào, kiểm tra độ dài 64 và so sánh constant-time bằng `CRYPTO_memcmp()`.

---

## Phần B — Truyền dòng TCP, 2 đồng hồ POSIX & Tiện ích (`src/common/net.c`)

### 1. Luồng nghiệp vụ
- Bảo đảm mọi bản tin giao thức kết thúc `\n` được gửi đủ byte qua mạng LAN mà không sập server khi client đột ngột rút dây.
- Cung cấp nguồn thời gian thống nhất và liệt kê IP LAN để máy khác kết nối.

### 2. Luồng hệ thống
- `send_all()` dùng cờ `MSG_NOSIGNAL` (macOS guard `#define MSG_NOSIGNAL 0` kết hợp `signal(SIGPIPE, SIG_IGN)`), lặp lại nếu gặp `EINTR`.
- Tách `CLOCK_REALTIME` (`now_epoch_ms`) và `CLOCK_MONOTONIC` (`now_mono_ms`) để tránh lỗi timeout khi hệ điều hành chỉnh giờ.

### 3. Luồng trong code (`src/common/net.c`)
- `send_all(fd, s, len)` (`net.c:26`): vòng `while (sent < len)`, trả `-1` khi `n <= 0` (trừ `EINTR`).
- `send_line(fd, line)` (`net.c:41`): gửi `line` và tự nối `\n` nếu chưa có.
- `now_epoch_ms()` (`net.c:52`) & `now_mono_ms()` (`net.c:59`): `clock_gettime()` đổi sang `long long` ms.
- `trim_line()` (`net.c:65`): cắt `\r`/`\n` cuối dòng.
- `sanitize_field()` (`net.c:73`): đổi `\t`, `\r`, `\n` trong chuỗi dữ liệu thành `' '` chống vỡ cột giao thức.
- `parse_ll()` (`net.c:82`) & `parse_int_range()` (`net.c:92`): `strtoll` cơ số 10, bắt buộc `*end == '\0'` và `errno == 0`.
- `print_lan_ips()` (`net.c:101`): duyệt `getifaddrs()`, lọc `AF_INET && IFF_UP && !IFF_LOOPBACK`, fallback `127.0.0.1` nếu không có card LAN.

---

## Phần C — Hệ thống Log phân thư mục & Tách Heartbeat (`src/common/logger.h`, `logger.c`)

### 1. Luồng nghiệp vụ
- Mỗi lần bật server tạo **1 thư mục riêng**, gom log nghiệp vụ server (`01_server_events.log`), log heartbeat (`02_server_heartbeat.log`) và log của các client cùng máy (`clients/`) để không lẫn lộn giữa nhiều lần chạy và không bị spam `PING->PONG`.

### 2. Luồng hệ thống
- Server tạo `logs/run_YYYYMMDD_HHMMSS_port<port>/` + `clients/`, ghi đường dẫn vào `logs/.current_run_port<port>` và cập nhật symlink `logs/latest`.
- Client đọc `logs/.current_run_port<port>`: nếu tồn tại `<run_dir>/clients` thì ghi vào đó; nếu chạy trên máy LAN khác thì tự tạo `logs/clients_lan/`.
- Mọi dòng log giữ định dạng `[HH:MM:SS.mmm] [TAG] <msg>\n` và `fflush()` ngay sau mỗi dòng.

### 3. Luồng trong code (`src/common/logger.c`)
- `ensure_dir()` (`logger.c:24`), `sanitize_token()` (`logger.c:32`), `format_log_header()` (`logger.c:50`), `open_main_log()` (`logger.c:61`).
- `log_init()` (`logger.c:72`): giữ tương thích ngược cho `tests/test_db.c`.
- `log_init_server(port, verbose)` (`logger.c:104`): bật `setvbuf(stdout, NULL, _IOLBF, 0)`, tạo cấu trúc thư mục, cập nhật marker + `symlink()` có kiểm tra giá trị trả về (an toàn GCC 11 `-Werror=unused-result`).
- `log_init_client(host, port, verbose)` (`logger.c:153`): chỉ gán `g_console_fp = stderr` (giữ sạch `stdout` pipe GUI), đặt `g_log_path` và `g_hb_path` riêng.
- `log_msg()` (`logger.c:210`): in ra console + `g_log_fp`.
- `log_heartbeat()` (`logger.c:234`): mở lười `g_hb_fp` ở lần gọi đầu, chỉ ghi `PING`/`PONG` vào tệp heartbeat (không ghi ra console hay log chính).
- `log_close()` (`logger.c:264`): flush và đóng cả `g_log_fp` và `g_hb_fp`.

---

## Phần D — Lõi Socket Server `select()`, Heartbeat & Dừng sạch (`src/server/server_main.c`)

### 1. Luồng nghiệp vụ
- Phục vụ đồng thời nhiều máy / nhiều client trong cùng 1 tiến trình đơn luồng, tự tuần tự hóa lệnh đấu giá, tự ngắt client im lặng > 30s, dừng bằng `Ctrl+C` không làm hỏng SQLite WAL.

### 2. Luồng hệ thống (Mermaid)

```mermaid
sequenceDiagram
    participant C as "auction_client"
    participant S as "server_main.c (select 200ms)"
    participant T as "tick_idle / lobby / auction"
    participant M as "auth / lobby / auction"

    S->>T: Chạy deadline trước khi đọc lệnh
    C->>S: TCP bytes ("LOGIN\t...\n")
    S->>S: on_readable() + memchr/memmove
    S->>S: dispatch_line() tách lệnh bằng strsep
    alt "PING"
        S->>S: log_heartbeat() + send_line("PONG")
    else Lệnh nghiệp vụ
        S->>M: handle_auth_cmd -> handle_lobby_cmd -> handle_auction_cmd
        M-->>C: reply_ok / reply_err / EVT
    end
    S->>S: accept_client() cuối vòng (tắt FIONBIO, SO_SNDTIMEO=300ms)
```

### 3. Luồng trong code (`src/server/server_main.c`)
- `stop_server()` (`server_main.c:37`): handler `SIGINT`/`SIGTERM` chỉ gán `g_server_running = 0`.
- `reply_ok()` (`server_main.c:43`) & `reply_err()` (`server_main.c:63`): đóng gói chuẩn `OK\t<cmd>[\t<payload>]` và `ERR\t<cmd>\t<code>\t<msg>` (làm sạch `msg` bằng `sanitize_field`).
- `disconnect_conn()` (`server_main.c:74`): ghi log `[IP:port]`, gỡ `u->conn_idx = -1` nếu còn trỏ đúng slot, **giữ nguyên `u->room_id`** để hỗ trợ reconnect, đóng `fd`, giảm `g_active_clients`.
- `tick_idle(now_mono)` (`server_main.c:92`): ngắt mọi slot có `now_mono - last_seen_ms > IDLE_TIMEOUT_MS (30000ms)`.
- `dispatch_line()` (`server_main.c:102`): tách lệnh đầu tiên bằng `strsep(&p, "\t")`, xử lý `PING` → `log_heartbeat()` + `PONG`, sau đó thử lần lượt `handle_auth_cmd`, `handle_lobby_cmd`, `handle_auction_cmd`, không khớp trả `ERR 400`.
- `on_readable()` (`server_main.c:128`): `recv()`, cập nhật `last_seen_ms = now_mono`, vòng `while` tách từng dòng `\n`; nếu `in_len == IN_BUF_SIZE` chưa thấy `\n` thì ngắt `line_overflow`; kiểm tra `if (c->fd < 0) break;` sau mỗi lệnh (chống use-after-disconnect).
- `configure_conn_socket()` (`server_main.c:176`): **tắt `FIONBIO`** (tránh bẫy macOS kế thừa non-blocking từ `listenfd`), đặt `SO_SNDTIMEO = 300ms` và `TCP_NODELAY`.
- `accept_client()` (`server_main.c:185`): lặp `accept()` đến `EAGAIN`/`EWOULDBLOCK`, gọi `configure_conn_socket(cfd)` trước khi gửi `ERR CONNECT 503` nếu `cfd >= FD_SETSIZE` hoặc đầy `MAX_CLIENTS`.
- `main()` (`server_main.c:247`): khởi tạo, vòng `select()` 200ms (`tick_idle` → `tick_lobby` → `tick_auction` → `on_readable` → `accept_client`), dọn sạch toàn bộ khi thoát.

---

## Phần E — Nghiệp vụ Tài khoản & Xác thực 1 phiên (`src/server/auth.c`)

### 1. Luồng nghiệp vụ
- User tự đăng ký không cần OTP (username, SĐT, email duy nhất).
- Mỗi tài khoản (kể cả Admin) chỉ có **1 phiên online**: đăng nhập mới sẽ đá phiên cũ kèm thông báo lý do.
- Hỗ trợ xem/cập nhật hồ sơ (`PROFILE`, `UPDATE`, `PASSWD`) và danh sách tài khoản cho Admin (`USERS`).

### 2. Luồng hệ thống
- Mọi log `REGISTER`/`LOGIN`/`PASSWD` đều che mật khẩu (`pass=***`).
- Khi `LOGIN` đá phiên cũ: server đẩy `EVT KICKED` rồi ngắt `old->fd` ngay; `c` mới nhận `u->conn_idx` rồi nhận lại `EVT ROOM` (nếu còn phiên `ST_ACTIVE`) và `EVT WIN` (mọi phiên `ST_PENDING` đang thắng).

### 3. Luồng trong code (`src/server/auth.c`)
- Helper: `split_args()` (`auth.c:21`), `valid_username()` (`auth.c:34`), `is_online()` (`auth.c:47`), `fail()` (`auth.c:52`), `valid_phone()` (`auth.c:58`), `valid_email()` (`auth.c:62`), `require_login()` (`auth.c:66`).
- `cmd_register()` (`auth.c:73`): kiểm tra chưa login, 4 cột, validate username/pass (`6..128`)/phone/email, quét trùng trong `g_users[]` (`409`), băm EVP + `db_save_user()`, thêm vào `g_users[]`, trả `OK REGISTER <id>`.
- `cmd_login()` (`auth.c:147`): kiểm tra chưa login, 2 cột, `find_user_by_name` + `verify_password` (`401`), đá phiên cũ nếu `is_online(u)`, kiểm tra `u->room_id` còn `ST_ACTIVE` không trước khi trả `OK LOGIN <id> <role> <tier> <points> <violations> <lock_until_ms> <room_id>`, sau đó gửi `send_room_state()` và `send_win_notice()` nếu có.
- `cmd_logout()` (`auth.c:210`): chặn tham số dư (`400`), xóa `u->room_id`, `u->conn_idx`, `c->user_id`.
- `cmd_users()` (`auth.c:230`): chỉ `ROLE_ADMIN` (`403`), chặn tham số dư (`400`), gửi `ITEM USERS` + `OK USERS <count>`.
- `cmd_profile()` (`auth.c:259`): chặn tham số dư (`400`), trả 9 cột hồ sơ cá nhân.
- `cmd_update()` (`auth.c:276`): kiểm tra 2 cột, validate SĐT/email, quét trùng trừ `u->id`, backup struct + `db_save_user()` (rollback nếu lỗi).
- `cmd_passwd()` (`auth.c:324`): xác minh mật khẩu cũ (`401`), kiểm tra độ dài `6..128` (`400`), backup `old_hash`, băm salt mới + `db_save_user()`.
- `handle_auth_cmd()` (`auth.c:360`): định tuyến 7 lệnh xác thực.

---

## Phần F — Build đa nền tảng (`Makefile`) & Cầu nối GUI / Auth

### 1. `Makefile`
- Build `-Wall -Wextra -Werror -O2 -D_DEFAULT_SOURCE -Isrc/common -Isrc/server`.
- Trên macOS tự dò OpenSSL Homebrew có `include/openssl/evp.h`; trên Linux liên kết thẳng `-lcrypto -lsqlite3`.
- Target: `all`, `demo` (`-DDEMO_MODE`), `test-db`, `asan`, `deps-ubuntu`, `gui`, `clean`.

### 2. Cầu nối pipe & SSE (`gui/bridge.py`, `gui/app.py`)
- **`ClientSession` (`gui/bridge.py:33`):** mỗi tab trình duyệt spawn **1 tiến trình `./auction_client`** riêng qua `subprocess.Popen(stdin=PIPE, stdout=PIPE, stderr=PIPE)`.
  - `_read_stderr()`: bắt dòng `connected ` (trích `log=...`) hoặc lỗi để `wait_ready()` báo đúng kết quả `POST /api/connect`.
  - `_read_stdout()`: nuốt `PONG`; phân loại `EVT` (đẩy vào SSE kèm `seq` tăng dần và lưu backlog), `ITEM` (gom vào lệnh chờ hiện tại), `OK`/`ERR` (mở khóa `pend.done`).
  - `send_cmd()`: khóa `_cmd_lock` đảm bảo FIFO tuyệt đối giữa lệnh gửi đi và phản hồi nhận về; làm sạch `\t/\r/\n`.
- **`AuctionHandler` (`gui/app.py:73`):** phục vụ static/assets (chống path traversal bằng `_safe_join`), API `/api/defaults`, `/api/connect`, `/api/disconnect`, `/api/cmd`, và luồng SSE `/api/events` hỗ trợ header `Last-Event-ID` chống phát lặp backlog.

### 3. Màn hình Auth & Controller SPA (`gui/static/views-auth.js`, `main.js`)
- `views-auth.js`: bố cục split 2 cột (Light mặc định + Dark override), bảng cấu hình IP LAN thu gọn/mở rộng, **tự động kết nối** khi bấm Đăng nhập/Đăng ký nếu chưa kết nối, `minlength="6"`, nút hiện/ẩn mật khẩu, hồ sơ `PROFILE`/`UPDATE`/`PASSWD` kèm thanh tiến trình lên VIP.
- `main.js`: giữ `state.roomSnapshots[sid]` để không mất `EVT ROOM` đến trước khi vào phòng; quản lý `applyTheme()`, xử lý đủ **12 sự kiện `EVT`** (nhận `KICKED` không tự đăng nhập lại), tự gọi lại `LIST` 1 lần khi phiên `ST_UPCOMING` về `00:00`, bỏ gửi `LEAVE` khi `room.ended === true`, `beforeunload` gọi `sendBeacon("/api/disconnect")`.

---

## Phần G — Checklist câu hỏi bảo vệ thường gặp (Nhân)
1. *Vì sao server chỉ cần 1 luồng `select()` mà không bị race condition?* → Mọi lệnh `BID`/`BUYNOW` đi qua `on_readable()` tuần tự trong cùng 1 luồng.
2. *Tại sao tắt `FIONBIO` trên `conn_fd` sau `accept()`?* → Trên macOS/BSD, socket accept có thể kế thừa cờ non-blocking từ `listenfd`; kết hợp `SO_SNDTIMEO = 300ms` và `MSG_NOSIGNAL` giúp `send_all()` an toàn cả Linux lẫn macOS.
3. *Vì sao tách `CLOCK_REALTIME` và `CLOCK_MONOTONIC`?* → Để khi NTP/VM nhảy giờ hệ thống, heartbeat 10s và idle timeout 30s không bị ngắt oan.
4. *Vì sao `disconnect_conn()` không xóa `u->room_id`?* → Để khi user mất mạng rồi đăng nhập lại trước khi phiên kết thúc, GUI tự vào lại đúng phòng.
5. *Vì sao mật khẩu không dùng `SHA256()` cũ?* → API đó deprecated trên OpenSSL 3; `state.c` dùng `EVP_Digest(..., EVP_sha256(), NULL)` + muối ngẫu nhiên + `CRYPTO_memcmp()`.
