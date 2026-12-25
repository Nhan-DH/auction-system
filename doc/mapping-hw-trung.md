# Ánh xạ mã nguồn -> HW của Trịnh Đức Trung (20235854)

> **Nguyên tắc bắt buộc:** Tài liệu này CHỈ ánh xạ mã nguồn thuộc phạm vi của Trung (`src/client/client.c`, `src/server/lobby.c`, `scripts/lan-check.sh`, `tests/test_e2e.py`) tới **bài tập của chính Trung** (`Mã nguồn HW từng người/Có ghi chú- Trung/`), Slide `Lec01`–`Lec07` và POSIX. **Không** ánh xạ chéo HW của thành viên khác. **Không** sử dụng `HW7`, `HW8`.

## 1. Phạm vi sở hữu file (kiến trúc 3 thư mục)

| File hiện tại | Vai trò |
|---|---|
| `src/client/client.c` (358 dòng) | Lõi mạng TCP phía Client cho GUI qua pipe `stdin`/`stdout` (line-buffered), `alarm(5)` chống treo `connect()`, timeout `PONG`/rx 30s, che mật khẩu trong log |
| `src/server/lobby.c` (555 dòng) | Sảnh chờ & quản trị phiên: `CREATE`, `CANCEL`, `LIST`, `DETAIL`, `DEPOSIT`, `HISTORY`, `LOG` (Admin-only), quy tắc 2 hạng (`TIER_THUONG`/`TIER_VIP`), `code_in_use()`, `tick_lobby()` (`EVT REMIND` chỉ gửi `ROLE_USER` online) |
| `scripts/lan-check.sh` (72 dòng) | Tiện ích kiểm tra IPv4 LAN, hướng dẫn mở firewall, `ping` + `nc -vz` probe và in 4 filter Wireshark |
| `tests/test_e2e.py` (364 dòng) | Kiểm thử E2E giao thức 4 bảng / 2 hạng, sạch `stdout` client, `PROFILE`/`UPDATE`/`PASSWD`, `EVT REMIND` chỉ gửi User, không có `EVT OPENED`, `UNDO` trả `400`, `BUYNOW`+`CONFIRM` lên VIP, 2x `REJECT` khóa 24h không trừ điểm, `LOG` Admin-only |

> Các helper dùng chung (`send_all`, `send_line`, `trim_line`, `parse_ll`, `parse_int_range`, `log_msg`, `code_in_use`, `db_*`) được gọi từ tầng dùng chung `src/common/` và tầng CSDL `src/server/db.h` mà **không** trích dẫn HW của thành viên khác ở đây.

## 2. Bảng ánh xạ chi tiết từng hàm

### 2.1 `src/client/client.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Trung / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `on_stop_signal()` | `client.c:38` | `HW4/server.c` (`handle_sigint:25`), `HW5/server.c` (`handle_sigint:49`) | Nâng cấp từ `signal()` lên `sigaction()` + `volatile sig_atomic_t` |
| `on_alarm()` | `client.c:43` | Slide `Lec07` (`alarm(5)` với `sigaction` **không** đặt `SA_RESTART`) | Ngắt `connect()` bị treo sau 5 giây trên mạng LAN |
| `clean_cr()` | `client.c:49` | `HW1/main.c` (`trim_newline:20`), `HW6/client.c` (`trim_line:42`), `HW11/client.c` (`trim_line:42`) | Loại `\r` cuối dòng để tương thích đầu cuối/GUI |
| `log_tx_verbose()` | `client.c:56` | `HW6/server.c` (`setvbuf _IOLBF:537`) + `logger.h` | Che mật khẩu (`LOGIN`/`REGISTER`/`PASSWD`), ghi `stderr` + file log riêng, giữ sạch `stdout` |
| `connect_to_server()` | `client.c:70` | `HW2/resolver.c` (`main:31`, TCP probe dòng `35-53`: `inet_pton`, `inet_ntop`, `socket`, `connect`), `HW5/client.c` (`get_port:23`), Slide `Lec03` (`getaddrinfo`) | Thiết lập TCP IPv4 kèm `alarm(5)` chống treo |
| `handle_sock_readable()` | `client.c:142` | `HW11/server.c` (`process_client_data:699` dùng `memchr` + `memmove`) | Ghép dòng từ socket, đẩy nguyên bản phản hồi/`EVT` ra `stdout` |
| `handle_stdin_readable()` | `client.c:198` | `HW11/server.c` (`process_client_data:699`), `HW6/server.c` (`send_all:207`) | Đọc lệnh từ pipe GUI, tách `\n` và gửi TCP |
| `main()` | `client.c:251` | `HW5/client.c` (`main:92`, `get_port:23`), `HW6/server.c` (`SIGPIPE:548`, `setvbuf _IOLBF:537`), `HW11/server.c` (`parse_int_arg:243`, `FD_SETSIZE:934,1000`), Slide `Lec06` (`select()` trên `{STDIN_FILENO, sockfd}`) | Vòng lặp `select()`, timeout `PONG`/rx 30s thoát mã `2` |

> **Ghi chú trung thực về `select()` trong HW của Trung:**
> - `HW4/client.c` dùng `SO_RCVTIMEO`, **không** dùng `select()`.
> - `HW6/client.c` (`main:329`) và `HW11/client.c` (`main:329`) chỉ nhắc đến `select()` trong comment/header. Vì vậy kỹ thuật `select()` đa nguồn `{STDIN_FILENO, sockfd}` được ánh xạ đúng nguồn từ **`HW11/server.c`** và **Slide `Lec06`**.

### 2.2 `src/server/lobby.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Trung / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `tier_from_points()` | `lobby.c:22` | `HW1/main.c` (`login:146`, phân loại theo trạng thái) + đặc tả 2 hạng | Chỉ còn 2 hạng: `TIER_THUONG` (`< 50.000.000`) và `TIER_VIP` (`>= 50.000.000`) |
| `is_locked()` | `lobby.c:26` | `HW1/main.c` (`find_acc:38`, `login:146`) | Kiểm tra `lock_until_ms > now_epoch` |
| `has_pending_confirm()` | `lobby.c:30` | `HW1/main.c` (`search_acc:176`) | Quét `g_sessions[]` xem user có phiên `ST_PENDING` đang chờ xác nhận |
| `buy_now_avail()` | `lobby.c:40` | Đặc tả nghiệp vụ rút gọn | Kiểm tra điều kiện mua ngay (`buy_now_price > 0` và `current_price < buy_now_price`) |
| `can_bid()` | `lobby.c:46` | `HW1/main.c` (`login:146`) + đặc tả 2 hạng | Kiểm tra khóa 24h, pending confirm, `s->min_tier`, và đã đặt cọc |
| `split_args()` | `lobby.c:66` | `HW11/server.c` (`trim_line:213`, `parse_int_arg:243`) | Tách tham số lệnh theo dấu `|` |
| `fail()`, `require_login()`, `require_admin()`, `require_user_role()` | `lobby.c:77`, `82`, `88`, `98` | `HW1/main.c` (`find_acc:38`) | Kiểm tra phân quyền `ROLE_ADMIN` / `ROLE_USER` |
| `find_sid_or_fail()`, `copy_clean_checked()`, `session_winner_name()` | `lobby.c:108`, `122`, `133` | `HW4/server.c` (`is_valid_string:41`), `HW5/server.c` (`is_valid_string:65`), `HW11/server.c` (`parse_int_arg:243`) | Kiểm tra ID phiên và chuỗi đầu vào an toàn |
| `cmd_create()` | `lobby.c:142` | `HW4/server.c` (`is_valid_string:41`), `HW11/server.c` (`parse_int_arg:243`) + `code_in_use()` | `min_tier` chỉ nhận `0..1`, tích hợp thông tin sản phẩm ngay trong `Session`, `end_ms = 0` khi `ST_UPCOMING` |
| `cmd_cancel()` | `lobby.c:252` | `HW1/main.c` (`find_acc:38`) + transaction `db_begin()`/`db_commit()` | Hoàn cọc mô phỏng và gửi thông báo cho các người đã đặt cọc |
| `cmd_list()` | `lobby.c:327` | `HW1/main.c` (`search_acc:176`) | Trả danh sách phiên (đã bỏ trường `<registered>`) |
| `cmd_detail()` | `lobby.c:357` | `HW1/main.c` (`search_acc:176`) | Trả chi tiết phiên kèm thông tin sản phẩm nhúng trong `Session` |
| `cmd_deposit()` | `lobby.c:384` | `HW1/main.c` (`login:146`) + transaction | Kiểm tra khóa 24h (`403`), đủ hạng `min_tier`, ghi `Part` (`deposited=1`) |
| `cmd_history()` | `lobby.c:445` | `HW1/main.c` (`search_acc:176`) | Lịch sử phiên đã kết thúc/hủy liên quan tới người gọi |
| `cmd_log()` | `lobby.c:477` | `HW1/main.c` (`find_acc:38`) + `db_send_logs()` | Chỉ `ROLE_ADMIN` được phép truy vấn `auction_logs` |
| `handle_lobby_cmd()` | `lobby.c:495` | `HW4/server.c` (`chung_client:69`) | Định tuyến 7 lệnh sảnh chờ (đã bỏ `SUB`/`UNSUB`) |
| `tick_lobby()` | `lobby.c:507` | `HW11/server.c` (vòng `select()` + `timeval`, `main:850`) | Nhắc 5p/30s (`EVT REMIND`) **chỉ gửi `ROLE_USER` online**; khi mở phiên đặt `end_ms = now_epoch + SESSION_DUR_MS` (**không** phát `EVT OPENED`) |

### 2.3 `scripts/lan-check.sh` và `tests/test_e2e.py`

| File / Hàm | Nguồn liên hệ | Ghi chú |
|---|---|---|
| `scripts/lan-check.sh` (`show_lan_ips`, `server`, `client`) | `HW2/resolver.c` (`main:31`, TCP probe), Slide `Lec02`/`Lec04` | Kiểm tra IPv4 LAN, hướng dẫn mở firewall, `ping` + `nc -vz` probe, 4 filter Wireshark |
| `tests/test_e2e.py` (`test_client_stdout_purity:127`, `test_full_flow:150`) | Kịch bản kiểm thử theo đặc tả 4 bảng / 2 hạng | Chạy trực tiếp trên `auction_server` + `auction_client`, bao gồm kiểm thử ASan |

## 3. Danh sách **KHÔNG** mang vào từ HW của Trung

- **Không dùng `HW7` và `HW8`** (không `fork`/`pthread`).
- **Không dùng `HW11/server.c` `queue_send`, `all_wset`, `wset`** (giữ đơn giản vòng lặp chỉ dùng `rset`).
- **Không dùng `HW3/resolver.c` các hàm crawl HTML** (`fetch_html:170`, `parse_html:314`, `crawl_website:414`).
- **Không dùng `HW4/client.c` `SO_RCVTIMEO`** (client dùng `select()` + `alarm(5)` cho kết nối LAN mượt hơn).
- **Không** giữ lại `SUB`/`UNSUB`, `EVT OPENED`, `items`/`Item`, trường `<registered>`, 4 hạng điểm hay `UNDO`.
