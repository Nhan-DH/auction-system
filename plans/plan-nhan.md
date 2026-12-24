# Kế hoạch triển khai chi tiết — Đỗ Hồng Nhân (20235797)

> **Nhánh Git:** `feat/nhan-server-auth`
> **File ĐƯỢC sửa:** `src/server_main.c`, `src/auth.c`, `Makefile` *(chỉ khi cần chỉnh cờ build)*
> **File nền của Nhân ĐÃ xong (dùng chung toàn nhóm):** `src/state.c`, `src/net.c`, `src/logger.h`, `src/logger.c`
> **File ĐÃ có sẵn (chỉ đọc/gọi):** `src/common.h`, `src/server.h`, `src/db.h`, `src/db.c`
> **File KHÔNG được sửa:** `src/client.c`, `src/lobby.c`, `src/auction.c`
> **Ràng buộc:** **Không dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`, `SIGIO`, `SHA256()` deprecated; **không chép `wset`/`queue`/`write_client` từ `HW11/server.c`**.

---

## 1. Bản đồ ánh xạ mã nguồn HW thực tế của Nhân

*(Đã đọc trực tiếp từng file nguồn trong `Mã nguồn HW từng người/Có ghi chú  - Nhân/`)*

| Nguồn HW thực tế | Hàm / API thực có & tái sử dụng | Áp dụng vào |
| --- | --- | --- |
| `HW1/user.h`, `HW1/user.c` | `createUser` *(khai báo trong `user.h`)*, `addUser`, `registerUser`, `signIn`, `searchUser` *(lưu ý: KHÔNG có hàm `findUser`)* | Tư duy tách module user, kiểm tra trùng & đăng nhập trong `src/auth.c` |
| `HW2/resolver.c` | `resolve_ipv4` (`getaddrinfo`, `inet_ntop`), `has_dns_connection` | *(Trung tham khảo khi viết `getaddrinfo` trong `src/client.c`)* |
| `HW4/server.c` | `stop_server` (`sigaction` + `volatile sig_atomic_t`), `find_client`, `register_client` | `stop_server` trong `src/server_main.c` |
| `HW5/protocol.c` | `is_alphanumeric_string`, `parse_port` | Kiểm tra username & cổng trong `src/auth.c`, `src/server_main.c` |
| `HW5/server.c` | `stop_server` (`sigaction`), `find_account`, `reset_session` (`SessionState`) — **tránh `sha256_to_hex` vì dùng `SHA256()` deprecated** | `src/server_main.c`, `src/auth.c` |
| `HW6/code/common.c` | `send_all` (`MSG_NOSIGNAL`+`EINTR`), `send_line`, `valid_alnum`, `valid_port`, `EVP_DigestInit_ex` (`SIGPIPE`) | Đã đưa vào `src/net.c` & `src/state.c`; dùng `valid_alnum` cho username |
| `HW10/DoHongNhan_20235797_HW10 (1)/server.c` | `poll()`, `disconnect_client`, `accept_pending_connections`, `memmove` | *(Chỉ dự phòng nếu tương lai cần mở rộng vượt `FD_SETSIZE = 1024`)* |
| `HW11/server.c` | `select()`, `nonblock` (`ioctl FIONBIO`), `SO_REUSEADDR`, `SIGPIPE`, `listen(..., 256)`, check `FD_SETSIZE`, `while(1) accept()`, `close_client`, `consume`, `parse_header`, `setvbuf`, log `[%s:%d] Client connected./disconnected.` | `src/server_main.c` *(bỏ `wset`/`queue`/`write_client` vì dùng socket blocking + `SO_SNDTIMEO=300ms`)* |

---

## 2. Đợt 1 — Hoàn thiện `src/server_main.c`

### 2.1. Khởi tạo tham số & listening socket
1. Đọc dòng lệnh `./auction_server <port> [db_path] [-v]`:
   * Kiểm tra `port` bằng `parse_int_range(argv[1], 1, 65535, &port)` — sai thì in `Usage:` ra `stderr` và thoát `1`.
   * Nhận tùy chọn `db_path` (mặc định `DEFAULT_DB_PATH`) và cờ `-v` (`verbose = 1`).
2. Đăng ký `signal(SIGPIPE, SIG_IGN)` và `sigaction(SIGINT/SIGTERM, stop_server)` (đã có trong stub).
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
  * `accept()` trả `< 0`: `EINTR` → `continue`; `EWOULDBLOCK || EAGAIN` → `break`; lỗi khác → `log_msg("NET", "ERR: accept() ...")` rồi `break`.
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

### 2.3. Hàm `tick_idle(long long now_mono)` *(đã chuyển về `server_main.c`)*
* Duyệt `i = 0..MAX_CLIENTS-1`:
  * Nếu `g_conns[i].fd >= 0 && now_mono - g_conns[i].last_seen_ms > IDLE_TIMEOUT_MS` (30s):
    * Gọi `disconnect_conn(&g_conns[i], "idle_timeout")` *(giữ nguyên `User.room_id` và `Session.leader_id` để khôi phục khi reconnect)*.

### 2.4. Vòng lặp `select()` chính
* Trong `while (g_server_running)`:
  * `FD_ZERO(&rfds)`, thêm `listenfd` và mọi `g_conns[i].fd >= 0`, cập nhật `maxfd`.
  * **Nạp lại** `struct timeval tv = {0, SELECT_TIMEOUT_US};` (200 ms) trước mỗi lời gọi `select()`.
  * Nếu `select()` trả `< 0`: `errno == EINTR` → `continue` (kiểm tra lại `g_server_running`); ngược lại log `[NET] ERR:` và `break`.
  * Lấy 2 đồng hồ tách biệt: `now_epoch = now_epoch_ms()`, `now_mono = now_mono_ms()`.
  * Gọi đúng thứ tự (deadline trước, lệnh sau):
    ```c
    tick_idle(now_mono);
    tick_lobby(now_epoch);
    tick_auction(now_epoch);
    ```
  * Nếu `n == 0` → `continue`.
  * Duyệt `i = 0..MAX_CLIENTS-1`: nếu `g_conns[i].fd >= 0 && FD_ISSET(g_conns[i].fd, &rfds)` → gọi `on_readable(&g_conns[i], now_epoch, now_mono)`.
  * Nếu `FD_ISSET(listenfd, &rfds)` → gọi `accept_client(now_mono)` **sau cùng**.
* Khi thoát vòng lặp: gọi `disconnect_conn(&g_conns[i], "server_shutdown")` cho mọi slot đang mở, `close(listenfd)`, `db_close()`, `log_close()`.

### 2.5. Ghép dòng `on_readable(Conn *c, long long now_epoch, long long now_mono)`
* Đọc `recv(c->fd, c->in + c->in_len, (size_t)(IN_BUF_SIZE - c->in_len), 0)`:
  * `n == 0` → `disconnect_conn(c, "eof"); return;`
  * `n < 0`: `errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK` → `return`; ngược lại `disconnect_conn(c, strerror(errno)); return;`
* Cập nhật `c->last_seen_ms = now_mono;` và `c->in_len += (int)n;`.
* Lặp `while (1)` tìm `\n` bằng `memchr(c->in, '\n', (size_t)c->in_len)`:
  * Nếu không thấy `\n`: nếu `c->in_len == IN_BUF_SIZE` → log `[NET] [%s:%d] ERR: line overflow`, `disconnect_conn(c, "line_overflow")`; rồi `break`.
  * Thay `\n` bằng `\0`, gọi `trim_line(c->in)` (cắt `\r`), chép dòng ra buffer tạm `line[IN_BUF_SIZE]`, dùng `memmove()` dồn phần dư về đầu `c->in`, giảm `c->in_len`.
  * Nếu dòng không rỗng: gọi `dispatch_line(c, line, now_epoch)`.
  * **Bắt buộc kiểm tra `if (c->fd < 0) break;`** ngay sau `dispatch_line()` (tránh đọc/ghi vào slot đã đóng).

### 2.6. Bộ định tuyến `dispatch_line(Conn *c, char *line, long long now_epoch)`
* Tách lệnh đầu tiên bằng `strsep(&p, "\t")`:
  * Nếu `strcmp(cmd, "PING") == 0`: nếu `log_is_verbose()` thì log `[NET] [%s:%d] PING->PONG`; gửi `send_line(c->fd, "PONG")`; lỗi → `disconnect_conn(c, "send_failed")`; return.
  * Gọi tuần tự:
    1. `if (handle_auth_cmd(c, cmd, p, now_epoch)) return;`
    2. `if (handle_lobby_cmd(c, cmd, p, now_epoch)) return;`
    3. `if (handle_auction_cmd(c, cmd, p, now_epoch)) return;`
  * Không khớp lệnh nào → `reply_err(c->fd, cmd, 400, "Lenh khong hop le");`.
* `disconnect_conn()` đã kiểm tra `u->conn_idx >= 0 && &g_conns[u->conn_idx] == c` trước khi đặt `u->conn_idx = -1` (giữ nguyên `u->room_id`).

---

## 3. Đợt 1 — Hoàn thiện `src/auth.c`

| Lệnh | Cú pháp | Kiểm tra & Xử lý | Mã lỗi |
| --- | --- | --- | --- |
| `REGISTER` | `REGISTER\t<user>\t<pass>\t<phone>\t<email>` | • Phải chưa đăng nhập (`c->user_id < 0`) → `409`<br>• Đủ 4 tham số, không thừa cột → `400`<br>• `username`: `3..31` ký tự chữ/số/`_` (`is_alphanumeric_string` / `valid_alnum`), `pass`: `>= 6` ký tự, `phone`/`email` không rỗng & có `@` → `400`<br>• Kiểm tra trùng `username`, `phone`, `email` trên `g_users[]` → `409`<br>• Kiểm tra `g_user_count < MAX_USERS` (1024) → `500`<br>• Gọi `hash_password(pass, u.pass_hash)`, `u.role = ROLE_USER`, `u.conn_idx = -1`, `u.room_id = -1`, `db_save_user(&u, now_epoch)` → đẩy vào `g_users[g_user_count++]`<br>• Trả `OK\tREGISTER\t<user_id>`<br>• Log `[AUTH] [%s:%d] REGISTER user=%s pass=*** ok id=%d` | `400`, `409`, `500` |
| `LOGIN` | `LOGIN\t<user>\t<pass>` | • Phải chưa đăng nhập (`c->user_id < 0`) → `409`<br>• Đủ 2 tham số → `400`<br>• `User *u = find_user_by_name(user)` & `verify_password(pass, u->pass_hash)` — sai trả `401` & log `pass=*** fail`<br>• **Đá phiên cũ (1 phiên duy nhất):** nếu `u->conn_idx >= 0 && g_conns[u->conn_idx].fd >= 0`: gửi `EVT\tKICKED\tTai khoan dang nhap tu thiet bi khac`, rồi gọi `disconnect_conn(&g_conns[u->conn_idx], "kicked")`<br>• Gán `c->user_id = u->id`, `u->conn_idx = (int)(c - g_conns)`<br>• Kiểm tra trước `u->room_id`: nếu `u->room_id > 0`, tìm `Session *rs = find_session(u->room_id)`; nếu `!rs || rs->status != ST_ACTIVE` thì đặt `u->room_id = -1`<br>• Tính `tier = (int)tier_from_points(u->points)` (`0`=Thường, `1`=VIP)<br>• Trả `OK\tLOGIN\t<user_id>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>\t<room_id>`<br>• Nếu `u->room_id > 0` → gọi `send_room_state(u->room_id, c->fd, now_epoch)`<br>• Với mọi phiên `ST_PENDING` có `winner_id == u->id` → gọi `send_win_notice(&g_sessions[i], c->fd, now_epoch)`<br>• Log `[AUTH] [%s:%d] LOGIN user=%s pass=*** ok (kicked=%d)` | `400`, `401`, `409` |
| `LOGOUT` | `LOGOUT` | • Phải đã đăng nhập → `403`<br>• Đặt `u->room_id = -1`, `u->conn_idx = -1`, `c->user_id = -1` *(giữ nguyên giá dẫn đầu nếu có)*<br>• Trả `OK\tLOGOUT` + log `[AUTH]` | `403` |
| `USERS` | `USERS` | • Phải đăng nhập & `u->role == ROLE_ADMIN` → `403`<br>• Duyệt `g_users[0..g_user_count-1]`, gửi từng dòng:<br>`ITEM\tUSERS\t<uid>\t<username>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>\t<online>`<br>• Kết thúc `OK\tUSERS\t<count>` | `403` |

---

## 4. Đợt 2 — Phần GUI riêng của Nhân

* Cầu nối chạy `./auction_client <host> <port> [-v]` qua `subprocess.Popen` (stdin/stdout pipe, UTF-8, `line-buffered`, luồng đọc nền đẩy sang `queue.Queue` cho Tkinter/PyQt6).
* Hàng đợi gửi lệnh FIFO, phân phối dòng `EVT` sang callback màn hình đang mở, hỗ trợ tự động kết nối lại — **nhưng khi nhận `EVT KICKED`, TUYỆT ĐỐI KHÔNG tự động đăng nhập lại**.
* Màn hình **Đăng nhập**, **Đăng ký**, và **Danh sách tài khoản (Admin)** (`USERS`).
* Quy tắc sạch: đổi `\t`, `\r`, `\n` trong ô nhập liệu sang dấu cách `' '` trước khi gửi xuống pipe.

---

## 5. Kịch bản tự kiểm thử độc lập

1. `make clean && make demo && ./auction_server 5500 -v` → kiểm tra `[BOOT]` in IPv4 LAN, `mode=DEMO`, `logs/server_YYYYMMDD_HHMMSS.log`, và `[DB]` `users=1 sessions=0 parts=0 interrupted=0`.
2. Test qua `nc 127.0.0.1 5500`:
   * `PING` → `PONG`; để im lặng > 30s → `tick_idle()` ngắt kết nối và log `[NET] ... reason=idle_timeout`.
   * `REGISTER\tan\t123456\t0911111111\tan@test.com` → `OK\tREGISTER\t2`; gửi trùng username/phone/email → `409`.
   * `LOGIN\tan\tsai` → `401` (kiểm tra file log phải là `pass=***`).
   * Mở 2 cửa sổ `nc`: cùng `LOGIN\tan\t123456` → cửa sổ 1 nhận `EVT\tKICKED\t...` và bị ngắt kết nối.
   * `LOGIN\tadmin\tadmin123` → `USERS` → thấy `admin` & `an` + `OK\tUSERS\t2`.
   * Gửi dòng rác không có `\n` dài > 4096 byte → log `line overflow` và tự ngắt kết nối.
   * `Ctrl+C` → thoát sạch, đóng SQLite WAL; `sqlite3 data/auction.db "SELECT id, username, role FROM users;"`.
3. `make asan && ./auction_server 5500 -v` → 0 leak, 0 UB.
