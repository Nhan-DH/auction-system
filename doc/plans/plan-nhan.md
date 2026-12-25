# Kế hoạch triển khai chi tiết — Đỗ Hồng Nhân (20235797)

> **File phụ trách:** `src/common/{common.h,server.h,state.c,net.c,logger.h,logger.c}`, `src/server/{server_main.c,auth.c}`, `Makefile`
> **Tài liệu ánh xạ HW (CHỈ dùng HW của Nhân):** [mapping-hw-nhan.md](../doc/mapping-hw-nhan.md)
> **Ràng buộc:** **KHÔNG dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`, `SIGIO`, `SHA256()` deprecated; không chép `wset`/`queue`/`write_client` từ `HW11/server.c`.

---

## 1. Phạm vi kỹ thuật Đợt 1 (đã đồng bộ đặc tả rút gọn)

1. **Tầng dùng chung (`src/common/`):**
   * `common.h`: `MAX_CLIENTS=1000`, `LISTEN_BACKLOG=256`, `MAX_USERS=1024`, `VIP_POINTS=50000000LL`, 2 hạng (`TIER_THUONG`, `TIER_VIP`), 4 struct (`Conn`, `User`, `Session`, `Part`).
   * `server.h`: hợp đồng hàm gọi chéo (`code_in_use()`, `tick_auction(now_epoch)` 1 tham số).
   * `state.c`: `g_users`, `g_sessions`, `g_parts`, `find_user`, `find_user_by_name`, `code_in_use`, `find_session`, `find_part`, `get_or_create_part`, `sha256_hex`, `hash_password`, `verify_password` (OpenSSL EVP SHA-256 + `RAND_bytes` + `CRYPTO_memcmp`).
   * `net.c`: `send_all` (`#ifndef MSG_NOSIGNAL` + `EINTR`), `send_line`, `now_epoch_ms`, `now_mono_ms`, `trim_line`, `sanitize_field`, `parse_ll`, `parse_int_range`, `print_lan_ips`.
   * `logger.h` / `logger.c`: tạo tệp log riêng mỗi lần chạy (`logs/server_<ts>.log` + `stdout _IOLBF`; `logs/client_<ts>_pid<pid>.log` + `stderr`).
2. **Server chính (`src/server/server_main.c`):**
   * Socket TCP `INADDR_ANY`, `SO_REUSEADDR`, `ioctl(FIONBIO)` chỉ cho `listenfd`, `listen(256)`, kiểm tra `FD_SETSIZE` & `MAX_CLIENTS`.
   * `configure_conn_socket(cfd)` tắt `FIONBIO`, đặt `SO_SNDTIMEO=300ms` & `TCP_NODELAY` **trước khi gửi bất kỳ phản hồi nào** (kể cả `ERR CONNECT 503`).
   * `tick_idle(now_mono)` ngắt client im lặng `> 30s` (giữ `User.room_id` & `Session.leader_id`).
   * Thứ tự vòng lặp `select()` 200ms: `tick_idle(now_mono)` → `tick_lobby(now_epoch)` → `tick_auction(now_epoch)` → `on_readable()` (`memchr`+`memmove`, chặn > 4095B) → `accept_client()` sau cùng.
   * `stop_server` (`sigaction` `SIGINT`/`SIGTERM`) đóng sạch socket, `db_close()`, `log_close()`.
3. **Tài khoản (`src/server/auth.c`):**
   * `REGISTER`, `LOGIN` (1 phiên, đá kết nối cũ bằng `EVT KICKED`, kiểm tra phòng `ST_ACTIVE` trước khi gửi `OK LOGIN`, đẩy `EVT ROOM`/`EVT WIN`), `LOGOUT` (kiểm tra `args != NULL -> 400`), `USERS` (Admin, kiểm tra `args != NULL -> 400`), `PROFILE`, `UPDATE`, `PASSWD`.
   * Mọi log `REGISTER`/`LOGIN`/`PASSWD` bắt buộc che mật khẩu (`pass=***`).
4. **Build (`Makefile`):**
   * `-Wall -Wextra -Werror -O2 -D_DEFAULT_SOURCE -Isrc/common -Isrc/server`, dò trực tiếp `include/openssl/evp.h` trên macOS, `all`/`demo`/`test-db`/`asan`/`clean`.

---

## 2. Ánh xạ HW tóm tắt (CHỈ HW của Nhân)

* `HW1/user.h`, `HW1/user.c`: `createUser`, `addUser`, `registerUser`, `signIn`, `searchUser` → `src/server/auth.c`
* `HW4/server.c`, `HW5/server.c`: `stop_server` (`sigaction` + `volatile sig_atomic_t`), `find_account`, `reset_session` → `src/server/server_main.c`, `src/server/auth.c` *(bỏ `sha256_to_hex` deprecated)*
* `HW5/protocol.c`: `parse_port`, `is_alphanumeric_string` → `src/common/net.c`, `src/server/auth.c`
* `HW6/code/common.c`: `send_all`, `send_line`, `valid_alnum`, `valid_port`, OpenSSL EVP → `src/common/net.c`, `src/common/state.c`, `src/server/auth.c`
* `HW10/.../server.c`: `poll()` *(chỉ dự phòng khi vượt `FD_SETSIZE`)*
* `HW11/server.c`: `select()`, `nonblock`, `SO_REUSEADDR`, `SIGPIPE`, `listen(256)`, `FD_SETSIZE`, `consume`, `parse_header`, `setvbuf`, log `[%s:%d]` → `src/server/server_main.c`, `src/common/logger.c`

---

## 3. Đợt 2 — Phần GUI riêng của Nhân

* Cầu nối tiến trình con `./auction_client <host> <port> [-v]` qua pipe (UTF-8, line-buffered, hàng đợi FIFO, phân phối `EVT`).
* **Không** tự động đăng nhập lại khi nhận `EVT KICKED`.
* Màn hình Đăng nhập, Đăng ký, Hồ sơ cá nhân (`PROFILE`/`UPDATE`/`PASSWD`), Danh sách tài khoản Admin (`USERS`).
