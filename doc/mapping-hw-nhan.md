# Ánh xạ mã nguồn -> HW của Đỗ Hồng Nhân (20235797)

> **Nguyên tắc bắt buộc:** Tài liệu này CHỈ ánh xạ mã nguồn thuộc phạm vi của Nhân (`src/common/`, `src/server/server_main.c`, `src/server/auth.c`, `Makefile`) tới **bài tập của chính Nhân** (`Mã nguồn HW từng người/Có ghi chú  - Nhân/`), Slide `Lec01`–`Lec07`, POSIX và OpenSSL EVP. **Không** ánh xạ chéo HW của thành viên khác. **Không** sử dụng `HW7`, `HW8`.

## 1. Phạm vi sở hữu file (kiến trúc 3 thư mục)

| File hiện tại | Vai trò |
|---|---|
| `src/common/common.h` (120 dòng) | Hằng số, enum (`TIER_THUONG`/`TIER_VIP`, `SessionStatus`, `Role`), 4 struct dùng chung (`Conn`, `User`, `Session` tích hợp thông tin sản phẩm, `Part` 3 trường) |
| `src/common/server.h` (57 dòng) | Hợp đồng biến toàn cục (`g_users`, `g_sessions`, `g_parts`) và prototype hàm gọi chéo giữa các module server |
| `src/common/state.c` (149 dòng) | Kho RAM dùng chung, tra cứu (`find_user`, `find_user_by_name`, `code_in_use`, `find_session`, `find_part`, `get_or_create_part`) và băm mật khẩu OpenSSL EVP |
| `src/common/net.c` (129 dòng) | Gửi dòng TCP (`send_all`, `send_line`), thời gian (`now_epoch_ms`, `now_mono_ms`), kiểm tra chuỗi/số (`trim_line`, `sanitize_field`, `parse_ll`, `parse_int_range`), liệt kê IP LAN (`print_lan_ips`) |
| `src/common/logger.h` (19 dòng), `src/common/logger.c` (107 dòng) | Ghi log riêng theo từng lần chạy (`logs/server_<ts>.log`, `logs/client_<ts>_pid<pid>.log`), `_IOLBF` và `fflush()` |
| `src/server/server_main.c` (407 dòng) | Khởi tạo TCP socket, vòng lặp `select()` + `timeval`, `tick_idle()`, ghép dòng `\n`, định tuyến lệnh |
| `src/server/auth.c` (370 dòng) | `REGISTER`, `LOGIN`, `LOGOUT`, `USERS` (Admin), `PROFILE`, `UPDATE`, `PASSWD` |
| `Makefile` (47 dòng) | Build 3 thư mục (`-Isrc/common -Isrc/server`), dò OpenSSL `@3` trên macOS, target `all`/`demo`/`test-db`/`asan`/`clean` |

## 2. Bảng ánh xạ chi tiết từng hàm

### 2.1 `src/common/state.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Nhân / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `find_user()` | `state.c:23` | `HW1/user.c` (`searchUser:383`), `HW5/server.c` (`find_account:133`) | Duyệt tuyến tính mảng `g_users[]` theo `id` |
| `find_user_by_name()` | `state.c:31` | `HW1/user.c` (`searchUser:383`), `HW5/server.c` (`find_account:133`) | Tra cứu `username` trên RAM thay cho file text |
| `code_in_use()` | `state.c:40` | `HW1/user.c` (`searchUser:383`) + đặc tả 4 bảng | Kiểm tra mã sản phẩm `code` trùng trong phiên `ST_UPCOMING`/`ST_ACTIVE`/`ST_PENDING`/`ST_ENDED` |
| `find_session()` | `state.c:54` | Slide `Lec01` (quản lý danh sách bản ghi trên RAM) | Duyệt `g_sessions[]` theo `id` |
| `find_part()` | `state.c:62` | Slide `Lec01` | Duyệt `g_parts[]` theo `(session_id, user_id)` |
| `get_or_create_part()` | `state.c:71` | `HW1/user.c` (`addUser:35`) | Tìm bản ghi `Part` 3 trường, nếu chưa có thì cấp slot mới |
| `sha256_hex()` | `state.c:84` | `HW6/code/common.c` (`md5_hex:130`, `EVP_DigestInit_ex:136`, `EVP_DigestUpdate:137`, `EVP_DigestFinal_ex:138`) | Nâng thuật toán từ `EVP_md5()` lên `EVP_sha256()`; **không** chép hàm `SHA256()` deprecated ở `HW5/server.c:206` |
| `hash_password()` | `state.c:102` | `HW6/code/common.c` (OpenSSL EVP) + `RAND_bytes` | Sinh muối ngẫu nhiên + SHA-256 hex dạng `salt:hash` |
| `verify_password()` | `state.c:127` | `HW6/code/common.c` (OpenSSL EVP) + `CRYPTO_memcmp` | So sánh constant-time chống timing attack |

### 2.2 `src/common/net.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Nhân / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `send_all()` | `net.c:26` | `HW6/code/common.c` (`send_all:22`, `MSG_NOSIGNAL:31`) | Xử lý gửi đủ byte, bỏ qua `EINTR`, chống `SIGPIPE` |
| `send_line()` | `net.c:41` | `HW6/code/common.c` (`send_line:109`) | Ghép `\n` và gọi `send_all()` |
| `now_epoch_ms()` | `net.c:52` | POSIX `clock_gettime(CLOCK_REALTIME)` (Slide `Lec02`/`Lec06`) | Thời gian thực (ms) lưu SQLite & phát sự kiện |
| `now_mono_ms()` | `net.c:59` | POSIX `clock_gettime(CLOCK_MONOTONIC)` (Slide `Lec06`) | Đếm idle timeout không bị ảnh hưởng đổi giờ hệ thống |
| `trim_line()` | `net.c:65` | `HW6/code/common.c` (xử lý dòng văn bản) | Loại `\r`/`\n` cuối dòng |
| `sanitize_field()` | `net.c:73` | `HW6/code/common.c` (`valid_alnum:231`) | Làm sạch ký tự phân tách (`|`, xuống dòng) cho giao thức text |
| `parse_ll()` | `net.c:82` | `HW5/protocol.c` (`parse_port:72`), `HW10/DoHongNhan_20235797_HW10 (1)/server.c` (`parse_unsigned_number:81`) | Phân tích số nguyên 64-bit chặt chẽ bằng `strtoll` |
| `parse_int_range()` | `net.c:92` | `HW5/protocol.c` (`parse_port:72`), `HW6/code/common.c` (`valid_port:252`) | Kiểm tra biên `[min_v, max_v]` |
| `print_lan_ips()` | `net.c:101` | `HW2/resolver.c` (`print_ip_list:131`) + POSIX `getifaddrs()` (Slide `Lec02`/`Lec04`) | Liệt kê IPv4 LAN lúc server khởi động để tiện kết nối nhiều máy |

### 2.3 `src/common/logger.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Nhân / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `log_init()` | `logger.c:21` | `HW11/server.c` (`setvbuf` `_IOLBF`) | Mở tệp log riêng theo timestamp trong `logs/`; client ghi `stderr` (giữ sạch `stdout` GUI) |
| `log_msg()` | `logger.c:62` | `HW11/server.c` (định dạng log `[%s:%d]`) | In `[HH:MM:SS.mmm] [TAG] ...` + `fflush()` ngay để debug mạng LAN |
| `log_is_verbose()` | `logger.c:93` | Thiết kế mới (hỗ trợ cờ `-v`) | Kiểm tra mức log chi tiết |
| `log_file_path()` | `logger.c:97` | Thiết kế mới | Trả về đường dẫn tệp log hiện tại |
| `log_close()` | `logger.c:101` | POSIX `fclose()` | Đóng tệp log an toàn khi thoát |

### 2.4 `src/server/server_main.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Nhân / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `stop_server()` | `server_main.c:37` | `HW4/server.c` (`stop_server:22`), `HW5/server.c` (`stop_server:50`) | Dùng `sigaction` + `volatile sig_atomic_t` dừng vòng lặp gọn |
| `reply_ok()`, `reply_err()` | `server_main.c:43`, `63` | `HW6/code/common.c` (`send_line:109`) | Định dạng thống nhất `OK <CMD> ...` / `ERR <CMD> <code> <msg>` |
| `disconnect_conn()` | `server_main.c:74` | `HW11/server.c` (`close_client:125`), `HW10/DoHongNhan_20235797_HW10 (1)/server.c` (`disconnect_client:140`) | Đóng socket, cập nhật slot `users`, ghi log `[IP:port]` |
| `tick_idle()` | `server_main.c:92` | Slide `Lec06` (timer theo `timeval` trong `select()`) | Ngắt kết nối client nhàn rỗi quá ngưỡng dựa trên `now_mono_ms()` |
| `dispatch_line()` | `server_main.c:102` | `HW5/server.c` (`handle_message:259`), `HW11/server.c` (`parse_header:214`) | Tách token lệnh -> định tuyến sang `auth.c` / `lobby.c` / `auction.c` |
| `on_readable()` | `server_main.c:128` | `HW11/server.c` (`read_client:361`, `consume:298`), `HW10/.../server.c` (`consume_received_bytes:472`) | Đọc TCP non-blocking, ghép theo `\n`, chống dòng quá dài |
| `configure_conn_socket()` | `server_main.c:176` | `HW11/server.c` (`nonblock:53`, `ioctl(FIONBIO):56`) | Cấu hình non-blocking **trước** khi gửi `ERR CONNECT 503` nếu đầy |
| `accept_client()` | `server_main.c:185` | `HW11/server.c` (`accept` lặp non-blocking, kiểm tra `FD_SETSIZE:49`), `HW10/.../server.c` (`accept_pending_connections:611`) | Chấp nhận nhiều client LAN, từ chối vượt `FD_SETSIZE`/`MAX_CLIENTS` |
| `print_usage()` | `server_main.c:243` | Thiết kế CLI mới | Hướng dẫn cờ port / `-v` / `--db` |
| `main()` | `server_main.c:247` | `HW11/server.c` (`main:423`: `select()`, `SO_REUSEADDR`, `SIGPIPE`, `listen(256)`), `HW4/server.c` (`main:90`), `HW5/server.c` (`main:341`) | Vòng lặp đơn luồng `select()` gọi `tick_idle()` -> `tick_lobby()` -> `tick_auction()` |

### 2.5 `src/server/auth.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Nhân / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `split_args()` | `auth.c:21` | `HW5/server.c` (`handle_message:259`), `HW11/server.c` (`parse_header:214`) | Tách tham số theo `|` |
| `valid_username()` | `auth.c:34` | `HW5/protocol.c` (`is_alphanumeric_string:22`), `HW6/code/common.c` (`valid_alnum:231`) | Chỉ cho phép chữ/số/gạch dưới hợp lệ |
| `is_online()`, `fail()`, `require_login()` | `auth.c:47`, `52`, `66` | `HW4/server.c` (`find_client:43`), `HW5/server.c` (`find_account:133`) | Kiểm tra trạng thái online/phiên đăng nhập |
| `valid_phone()`, `valid_email()` | `auth.c:58`, `62` | `HW6/code/common.c` (mẫu kiểm tra chuỗi hợp lệ) | Kiểm tra trường `UPDATE`/`REGISTER` |
| `cmd_register()` | `auth.c:73` | `HW1/user.c` (`registerUser:257`, `addUser:35`) + `db_save_user()` | Tạo tài khoản mới, băm mật khẩu EVP, gán 0 điểm ban đầu |
| `cmd_login()` | `auth.c:147` | `HW1/user.c` (`signIn:311`), `HW5/server.c` (`find_account:133`, `handle_message:259`) | Xác thực `verify_password()`, chặn đăng nhập trùng |
| `cmd_logout()` | `auth.c:210` | `HW5/server.c` (`reset_session:187`) | Từ chối tham số dư (`400`), xóa trạng thái phiên |
| `cmd_users()` | `auth.c:230` | `HW1/user.c` (`searchUser:383`) | Admin-only, từ chối tham số dư (`400`), liệt kê user + trạng thái online |
| `cmd_profile()` | `auth.c:259` | `HW1/user.c` (`searchUser:383`) | Xem thông tin cá nhân (giữ theo đặc tả mục 3.2) |
| `cmd_update()` | `auth.c:276` | `HW1/user.c` (`saveUsers:226`) + `db_save_user()` | Cập nhật hồ sơ cá nhân (giữ theo đặc tả mục 3.2) |
| `cmd_passwd()` | `auth.c:324` | `HW6/code/common.c` (OpenSSL EVP) + `db_save_user()` | Đổi mật khẩu sau khi xác minh mật khẩu cũ (giữ theo đặc tả mục 3.2) |
| `handle_auth_cmd()` | `auth.c:360` | `HW5/server.c` (`handle_message:259`) | Định tuyến 7 lệnh auth |

## 3. Danh sách **KHÔNG** mang vào từ HW của Nhân

- **Không dùng `HW7` và `HW8`** (tránh `fork`/`pthread`/cơ chế phức tạp ngoài phạm vi bản rút gon).
- **Không dùng `HW5/server.c:sha256_to_hex:206`** vì dùng API `SHA256()` deprecated trên OpenSSL 3; thay bằng OpenSSL EVP từ `HW6/code/common.c:130`.
- **Không dùng `HW11/server.c` `wset`, `queue:71`, `write_client:397`** để giữ đơn giản vòng lặp `select()` chỉ theo dõi `rset` (gửi ngay qua `send_line()` với `MSG_NOSIGNAL`).
- **Không dùng `HW1/user.c` `swapUserData:71`, `bubbleSortByScoreDesc:95`, `sortAndSearchUsers:412`** (không cần sắp xếp điểm bảng xếp hạng trong phạm vi nhóm).
- **Không dùng `HW2/resolver.c` `query_dns:166`, `is_domain_blocked:249`** và **`HW6/code/common.c` `md5_file:160`, `split_md5:209`** (hệ thống không truyền tệp).
- **Không dùng `HW10` `poll()`** làm cơ chế chính (chỉ tham khảo mẫu `consume_received_bytes` / `accept_pending_connections`).
- **Không** giữ lại `items`, `MAX_ITEMS`, `UNDO`, `SUB`/`UNSUB`, `EVT OPENED` hay 4 hạng điểm.
