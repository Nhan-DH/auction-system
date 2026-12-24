# Kế hoạch triển khai chi tiết — Đỗ Hồng Nhân (20235797)

> **Nhánh Git:** `feat/nhan-server-auth`
> **File ĐƯỢC sửa:** `src/server_main.c`, `src/auth.c`, `Makefile` *(chỉ khi cần chỉnh cờ build)*
> **File ĐÃ có sẵn (chỉ đọc/gọi):** `src/common.h`, `src/server.h`, `src/net.c`, `src/logger.h`, `src/logger.c`, `src/state.c`, `src/db.h`, `src/db.c`
> **File KHÔNG được sửa:** `src/client.c`, `src/lobby.c`, `src/auction.c`
> **Ràng buộc:** **Không dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`, `SIGIO`, `SHA256()` deprecated.

---

## 1. Bản đồ tái sử dụng mã nguồn HW của Nhân

| Nguồn HW thực tế | Hàm / mẫu tái sử dụng trực tiếp | Áp dụng vào |
| --- | --- | --- |
| `HW1/user.h`, `user.c` | `createUser`, `addUser`, `findUser`, `registerUser`, `signIn` (tư duy tách module user, kiểm tra trùng) | `src/auth.c` |
| `HW4/server.c` | `stop_server` (`sigaction` + `volatile sig_atomic_t`) | `src/server_main.c` |
| `HW5/server.c`, `protocol.c` | `stop_server`, `find_account`, `SessionState`, `parse_port`, `is_alphanumeric_string` *(bỏ `SHA256()` deprecated)* | `src/server_main.c`, `src/auth.c` |
| `HW6/code/common.c` | `send_all` (`MSG_NOSIGNAL`+`EINTR`), `send_line`, `valid_port`, `valid_alnum`, `EVP_DigestInit_ex` | Đã đưa vào `src/net.c` & `src/state.c`; dùng `valid_alnum` cho username |
| `HW11/server.c` | `select()`, `nonblock` (`ioctl FIONBIO`), `SO_REUSEADDR`, `SIGPIPE`, `listen(..., 256)`, check `FD_SETSIZE`, `while(1) accept()`, `setvbuf`, log `[%s:%d] Client connected./disconnected.` | `src/server_main.c` |

---

## 2. Đợt 1 — Hoàn thiện `src/server_main.c`

### 2.1. Khởi tạo tham số & listening socket
1. Đọc dòng lệnh `./auction_server <port> [db_path] [-v]`:
   * Kiểm tra `port` bằng `parse_int_range(argv[1], 1, 65535, &port)` — sai thì in `Usage:` ra `stderr` và thoát `1`.
   * Nhận tùy chọn `db_path` (mặc định `DEFAULT_DB_PATH`) và cờ `-v` (`verbose = 1`).
2. Đăng ký `signal(SIGPIPE, SIG_IGN)` và `sigaction(SIGINT/SIGTERM, stop_server)` (đã có sẵn trong stub).
3. Khởi tạo `log_init("server", 0, verbose)` và `db_init(db_path, now_epoch_ms())`.
4. Tạo listening socket IPv4 TCP:
   * `socket(AF_INET, SOCK_STREAM, 0)`
   * `setsockopt(listenfd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on))`
   * `bind()` địa chỉ `INADDR_ANY` (`0.0.0.0`), `htons((uint16_t)port)`
   * `ioctl(listenfd, FIONBIO, &on)` (non-blocking chỉ cho `listenfd`)
   * `listen(listenfd, LISTEN_BACKLOG)` (`256`)
   * Kiểm tra `listenfd >= FD_SETSIZE` → báo lỗi và thoát sạch.
5. Gọi `print_lan_ips()` và ghi log `[BOOT]`:
   ```text
   server 0.0.0.0:<port> lan=<ips> mode=<DEMO|PROD> db=<db_path> log=<log_file_path()>
   ```

### 2.2. Hàm `accept_client(long long now_mono)`
* Lặp `while (1)` vì `listenfd` non-blocking:
  * `accept()` trả `< 0`: nếu `EINTR` → `continue`; nếu `EWOULDBLOCK || EAGAIN` → `break`; lỗi khác → `log_msg("NET", "ERR: accept() ...")` rồi `break`.
  * `inet_ntop(AF_INET, ...)` lấy `ip`, `ntohs()` lấy `port`.
  * Nếu `cfd >= FD_SETSIZE || g_active_clients >= MAX_CLIENTS` → log `[NET] [ip:port] ERR: tu choi ket noi (fd=... active=...)`, `close(cfd)`, `continue`.
  * **Bắt buộc** tắt non-blocking trên `cfd` (tránh bẫy macOS/BSD kế thừa `O_NONBLOCK` từ `listenfd`):
    ```c
    int off = 0, on = 1;
    ioctl(cfd, FIONBIO, &off);
    struct timeval snd_tv = {0, SEND_TIMEOUT_MS * 1000};
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &snd_tv, sizeof(snd_tv));
    setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    ```
  * Tìm slot trống `g_conns[i].fd == -1`: gán `fd`, `ip`, `port`, `in_len = 0`, `user_id = -1`, `last_seen_ms = now_mono`, tăng `g_active_clients`.
  * Ghi log `[NET] [%s:%d] Client connected (fd=%d active=%d)`.

### 2.3. Vòng lặp `select()` chính
* Trong `while (g_server_running)`:
  * `FD_ZERO(&rfds)`, thêm `listenfd` và mọi `g_conns[i].fd >= 0`, cập nhật `maxfd`.
  * **Nạp lại** `struct timeval tv = {0, SELECT_TIMEOUT_US};` (200 ms) trước mỗi lời gọi `select()`.
  * Nếu `select()` trả `< 0`: `errno == EINTR` → `continue` (kiểm tra lại `g_server_running`); ngược lại log `[NET] ERR:` và `break`.
  * Lấy 2 đồng hồ tách biệt: `now_epoch = now_epoch_ms()`, `now_mono = now_mono_ms()`.
  * Gọi `tick_lobby(now_epoch);` rồi `tick_auction(now_epoch, now_mono);` (deadline trước, lệnh sau).
  * Nếu `n == 0` → `continue`.
  * Duyệt `i = 0..MAX_CLIENTS-1`: nếu `g_conns[i].fd >= 0 && FD_ISSET(g_conns[i].fd, &rfds)` → gọi `on_readable(&g_conns[i], now_epoch, now_mono)`.
  * Nếu `FD_ISSET(listenfd, &rfds)` → gọi `accept_client(now_mono)` **sau cùng**.
* Khi thoát vòng lặp: gọi `disconnect_conn(&g_conns[i], "server_shutdown")` cho mọi slot đang mở, `close(listenfd)`, `db_close()`, `log_close()`.

### 2.3b. Giới hạn hệ thống (số người dùng được phép)
| Giới hạn | Giá trị | Cơ chế |
| --- | --- | --- |
| Kết nối TCP đồng thời | `MAX_CLIENTS = 1000` | Vượt → gửi `ERR\tCONNECT\t503\tServer da day` rồi đóng |
| Giới hạn `select()` | `fd < FD_SETSIZE` (1024 trên Linux) | `fd` vượt → `503` như trên |
| Số tài khoản | `MAX_USERS = 512` | `REGISTER` vượt → `ERR\tREGISTER\t500` |
| Phiên / tài khoản | 1 | `LOGIN` mới → phiên cũ nhận `EVT\tKICKED` và bị ngắt |
| Độ dài 1 dòng | 4095 byte | Vượt → log `line overflow`, ngắt kết nối |
| Idle | `IDLE_TIMEOUT_MS = 30s` | Liêm xử lý trong `tick_auction()` |

Các giới hạn được in ra lúc khởi động: `[BOOT] limits max_clients=1000 fd_setsize=1024 max_users=512 session_per_user=1`.

### 2.4. Ghép dòng `on_readable(Conn *c, long long now_epoch, long long now_mono)`
* Đọc `recv(c->fd, c->in + c->in_len, (size_t)(IN_BUF_SIZE - c->in_len), 0)`:
  * `n == 0` → `disconnect_conn(c, "eof"); return;`
  * `n < 0`: nếu `errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK` → `return`; ngược lại `disconnect_conn(c, strerror(errno)); return;`
* Cập nhật `c->last_seen_ms = now_mono;` và `c->in_len += (int)n;`.
* Lặp `while (1)` tìm `\n` bằng `memchr(c->in, '\n', (size_t)c->in_len)`:
  * Nếu không thấy `\n`: nếu `c->in_len == IN_BUF_SIZE` → log `[NET] [%s:%d] ERR: line overflow`, gọi `disconnect_conn(c, "line_overflow")`; rồi `break`.
  * Thay `\n` bằng `\0`, gọi `trim_line(c->in)` (cắt `\r`), chép dòng ra buffer tạm `line[IN_BUF_SIZE]`, dùng `memmove()` dồn phần dư về đầu `c->in`, giảm `c->in_len`.
  * Nếu dòng không rỗng: gọi `dispatch_line(c, line, now_epoch)`.
  * **Bắt buộc kiểm tra `if (c->fd < 0) break;`** ngay sau `dispatch_line()` (tránh đọc/ghi vào slot đã đóng).

### 2.5. Bộ định tuyến `dispatch_line(Conn *c, char *line, long long now_epoch)`
* Tách lệnh đầu tiên bằng `strsep(&p, "\t")`:
  * Nếu `strcmp(cmd, "PING") == 0`: nếu `log_is_verbose()` thì log `[NET] [%s:%d] PING->PONG`; gửi `send_line(c->fd, "PONG")`; lỗi → `disconnect_conn(c, "send_failed")`; return.
  * Gọi tuần tự:
    1. `if (handle_auth_cmd(c, cmd, p, now_epoch)) return;`
    2. `if (handle_lobby_cmd(c, cmd, p, now_epoch)) return;`
    3. `if (handle_auction_cmd(c, cmd, p, now_epoch)) return;`
  * Nếu không khớp lệnh nào: `reply_err(c->fd, cmd, 400, "Lenh khong hop le");`.
* **Lưu ý:** trong `disconnect_conn()`, nhớ kiểm tra `c->user_id > 0` và `u->conn_idx == (int)(c - g_conns)` trước khi đặt `u->conn_idx = -1` (giữ nguyên `u->room_id` để khôi phục khi reconnect!).

---

## 3. Đợt 1 — Hoàn thiện `src/auth.c`

| Lệnh | Cú pháp | Kiểm tra & Xử lý | Mã lỗi |
| --- | --- | --- | --- |
| `REGISTER` | `REGISTER\t<user>\t<pass>\t<phone>\t<email>` | • Phải chưa đăng nhập (`c->user_id < 0`) → `409`<br>• Đủ 4 tham số, không thừa cột → `400`<br>• `username`: `3..31` ký tự chữ/số/`_` (từ `valid_alnum`), `pass`: `>= 6` ký tự, `phone`/`email` không rỗng & có `@` → `400`<br>• Kiểm tra trùng `username`, `phone`, `email` trên `g_users[]` → `409`<br>• Kiểm tra `g_user_count < MAX_USERS` → `500`<br>• Gọi `hash_password(pass, u.pass_hash)`, `u.role = ROLE_USER`, `u.conn_idx = -1`, `u.room_id = -1`, `db_save_user(&u, now_epoch)` → đẩy vào `g_users[g_user_count++]`<br>• Trả `OK\tREGISTER\t<user_id>`<br>• Log `[AUTH] [%s:%d] REGISTER user=%s pass=*** ok id=%d` | `400`, `409`, `500` |
| `LOGIN` | `LOGIN\t<user>\t<pass>` | • Phải chưa đăng nhập (`c->user_id < 0`) → `409`<br>• Đủ 2 tham số → `400`<br>• `User *u = find_user_by_name(user)` & `verify_password(pass, u->pass_hash)` — sai trả `401` & log `pass=*** fail`<br>• **Đá phiên cũ (1 phiên duy nhất):** nếu `u->conn_idx >= 0 && g_conns[u->conn_idx].fd >= 0`: gửi `EVT\tKICKED\tTai khoan dang nhap tu thiet bi khac`, rồi gọi `disconnect_conn(&g_conns[u->conn_idx], "kicked")`<br>• Gán `c->user_id = u->id`, `u->conn_idx = (int)(c - g_conns)`<br>• Tính `tier = (int)tier_from_points(u->points)`<br>• Trả `OK\tLOGIN\t<user_id>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>\t<room_id>`<br>• Nếu `u->room_id > 0`: kiểm tra `Session *rs = find_session(u->room_id)`. Nếu `rs && rs->status == ST_ACTIVE` → gọi `send_room_state(rs->id, c->fd, now_epoch)`; ngược lại đặt `u->room_id = -1`<br>• Với mọi phiên `ST_PENDING` có `winner_id == u->id` → gọi `send_win_notice(&g_sessions[i], c->fd, now_epoch)`<br>• Log `[AUTH] [%s:%d] LOGIN user=%s pass=*** ok (kicked=%d)` | `400`, `401`, `409` |
| `LOGOUT` | `LOGOUT` | • Phải đã đăng nhập → `403`<br>• Đặt `u->room_id = -1`, `u->conn_idx = -1`, `c->user_id = -1` *(giữ nguyên giá dẫn đầu nếu có)*<br>• Trả `OK\tLOGOUT` + log `[AUTH]` | `403` |
| `USERS` | `USERS` | • Phải đăng nhập & `u->role == ROLE_ADMIN` → `403`<br>• Duyệt `g_users[0..g_user_count-1]`, gửi từng dòng:<br>`ITEM\tUSERS\t<uid>\t<username>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>\t<online>`<br>• Kết thúc `OK\tUSERS\t<count>` | `403` |
| `PROFILE` | `PROFILE` | • Phải đăng nhập → `403`; có tham số thừa → `400`<br>• Trả `OK\tPROFILE\t<uid>\t<username>\t<phone>\t<email>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>` | `400`, `403` |
| `UPDATE` | `UPDATE\t<phone>\t<email>` | • Phải đăng nhập → `403`; đủ 2 tham số, đúng định dạng → `400`<br>• Trùng phone/email với tài khoản **khác** → `409`<br>• `db_save_user()`; lỗi DB thì khôi phục RAM và trả `500`<br>• Trả `OK\tUPDATE` + log `[AUTH]` | `400`, `403`, `409`, `500` |
| `PASSWD` | `PASSWD\t<old>\t<new>` | • Phải đăng nhập → `403`; đủ 2 tham số → `400`<br>• `verify_password(old)` sai → `401`; `new` < 6 ký tự → `400`<br>• `hash_password(new)` (salt mới) + `db_save_user()`; lỗi thì giữ hash cũ, trả `500`<br>• Trả `OK\tPASSWD` + log `pass=***` | `400`, `401`, `403`, `500` |

> **Lưu ý kiểm tra `room_id`:** trong `OK LOGIN`, trả đúng `u->room_id` **trước khi** reset nếu phiên đã kết thúc thì nên kiểm tra phiên `ST_ACTIVE` trước khi gửi `OK LOGIN` để GUI không gửi `JOIN` thừa vào phiên đã đóng!

---

## 4. Đợt 2 — Phần GUI riêng của Nhân

* Cầu nối chạy `./auction_client <host> <port> [-v]` qua `subprocess.Popen` (stdin/stdout pipe, UTF-8, `line-buffered`, luồng đọc nền đẩy sang hàng đợi `queue.Queue` cho Tkinter/PyQt6).
* Hàng đợi gửi lệnh FIFO, phân phối dòng `EVT` sang callback màn hình đang mở, hỗ trợ tự động kết nối lại.
* Màn hình **Đăng nhập**, **Đăng ký**, và **Danh sách tài khoản (Admin)** (`USERS`).
* Quy tắc sạch: đổi `\t`, `\r`, `\n` trong ô nhập liệu sang dấu cách `' '` trước khi gửi xuống pipe.

---

## 5. Kịch bản tự kiểm thử độc lập (không cần đợi Trung/Liêm)

1. Biên dịch & chạy server:
   ```bash
   make clean && make demo && ./auction_server 5500 -v
   ```
   Kiểm tra log `[BOOT]` in đúng IPv4 LAN, `mode=DEMO`, đường dẫn `logs/server_YYYYMMDD_HHMMSS.log`, và `[DB]` seed Admin.
2. Mở terminal khác dùng `printf` + `nc 127.0.0.1 5500`:
   * `PING` → `PONG`
   * `REGISTER\tan\t123456\t0911111111\tan@test.com` → `OK\tREGISTER\t2`
   * Gửi lại `REGISTER` trùng username/phone/email → `ERR\tREGISTER\t409\t...`
   * `LOGIN\tan\tsai` → `ERR\tLOGIN\t401\t...` (xem file log phải là `pass=***`, tuyệt đối không lộ `123456`!)
   * Mở 2 cửa sổ `nc`: cùng `LOGIN\tan\t123456` → cửa sổ 1 nhận `EVT\tKICKED\t...` và bị ngắt kết nối.
   * `LOGIN\tadmin\tadmin123` → `USERS` → thấy `admin` và `an` + `OK\tUSERS\t2`.
   * Gửi dòng rác không có `\n` dài > 4096 byte → server log `line overflow` và tự ngắt kết nối.
   * Bấm `Ctrl+C` trên server → thoát sạch, đóng SQLite WAL, kiểm tra `sqlite3 data/auction.db "SELECT id, username, role FROM users;"`.
3. Kiểm tra an toàn bộ nhớ:
   ```bash
   make asan && ./auction_server 5500 -v
   ```
   Lặp lại vài lệnh + `Ctrl+C` → 0 leak, 0 UB.
