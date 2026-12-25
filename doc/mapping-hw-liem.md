# Ánh xạ mã nguồn -> HW của Nguyễn Khắc Thành Liêm (20235764)

> **Nguyên tắc bắt buộc:** Tài liệu này CHỈ ánh xạ mã nguồn thuộc phạm vi của Liêm (`src/server/auction.c`, `src/server/db.h`, `src/server/db.c`, `tests/test_db.c`) tới **bài tập của chính Liêm** (`Mã nguồn HW từng người/Ko ghi chú - Liêm/`), Slide `Lec01`/`Lec04`/`Lec06`, POSIX và `libsqlite3`. **Không** ánh xạ chéo HW của thành viên khác. **Không** sử dụng `HW7`, `HW8`.

## 1. Phạm vi sở hữu file (kiến trúc 3 thư mục)

| File hiện tại | Vai trò |
|---|---|
| `src/server/auction.c` (666 dòng) | Đấu giá thời gian thực: `JOIN`, `LEAVE`, `BID`, `BUYNOW`, `CONFIRM`, `REJECT` (khóa 24h, **không** trừ điểm/hạ hạng), broadcast phòng TCP, `tick_auction(now_epoch)` |
| `src/server/db.h` (26 dòng), `src/server/db.c` (525 dòng) | Tầng CSDL SQLite 3 (WAL, **4 bảng**: `users`, `sessions`, `participants`, `auction_logs`), 7 hàm chính + 3 hàm transaction (`db_begin`/`db_commit`/`db_rollback`), nạp RAM & khôi phục phiên gián đoạn |
| `tests/test_db.c` (186 dòng) | Unit test tầng SQLite 4 bảng, `code_in_use()`, transaction, `auction_logs` và `recover_interrupted()` |

> Lưu ý: Hàm băm mật khẩu (`sha256_hex` / `hash_password` / `verify_password`) nằm ở tầng dùng chung `src/common/state.c`, **không** thuộc `db.c`.

## 2. Bảng ánh xạ chi tiết từng hàm

### 2.1 `src/server/auction.c`

| Hàm trong dự án | Vị trí | Nguồn HW của Liêm / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `split_args()`, `fail()`, `require_login()`, `require_session()`, `require_bidder()` | `auction.c:21`, `32`, `37`, `43`, `62` | `9/server.c` (`process_client:205`), `11/server.c` (`process_client:219`) | Kiểm tra tham số lệnh, trạng thái phiên và quyền Bidder (`can_bid`) |
| `send_line_fd()` | `auction.c:76` | `9/server.c` (`send_all:43`, `send_line:60`), `11/server.c` (`send_all:57`, `send_line:74`) | Gửi dòng TCP kèm `MSG_NOSIGNAL` + bỏ qua `EINTR`, cô lập lỗi từng kết nối (**không** gọi blocking loop trên `conn_fd` non-blocking) |
| `format_room_state()` | `auction.c:89` | Đặc tả bản rút gọn | Định dạng `EVT ROOM` (đã bỏ `bid_time_ms` và `prev_*`) |
| `send_to_user()` | `auction.c:104` | `4/server.c` (`reply:19`), `5/server.c` (`reply:69`) | Tìm socket online của `user_id` và gửi thông báo đích danh |
| `broadcast_room()` | `auction.c:116` | `4/server.c` (`main:25`), `12/server.c` (`main:89`, chỉ mẫu vòng lặp broadcast) | Lặp gửi tới mọi thành viên đang ở `session_id` trừ `except_user_id`; lỗi 1 client không làm sập phòng |
| `send_room_state()`, `send_win_notice()` | `auction.c:129`, `137` | `9/server.c` (`send_line:60`), `11/server.c` (`send_line:74`) | Gửi trạng thái phòng khi `JOIN` và thông báo trúng giải |
| `close_auction()` | `auction.c:149` | Slide `Lec01`/`Lec04` + transaction `db_begin()`/`db_commit()` | Đóng phiên -> `ST_PENDING` (chờ xác nhận) hoặc `ST_ENDED` (không có người đặt giá) |
| `reject_prize()` | `auction.c:249` | Đặc tả rút gọn + transaction `db_begin()`/`db_commit()` | Tăng `violations`, khóa 24h (`LOCK` log), phát `EVT PENALTY <lock_until_ms>`, **không** trừ điểm / **không** hạ hạng |
| `cmd_join()` | `auction.c:328` | `9/server.c` (`ClientState:29-41`), `11/server.c` (`ClientState:31-43`) | Spectator/Admin tự chuyển phòng; Bidder đang trong phòng khác trả `409`; `OK JOIN` không còn `undo_used` |
| `cmd_leave()` | `auction.c:365` | `11/server.c` (`ClientState:31-43`) | Từ chối tham số dư (`400`), xóa `active_session_id` |
| `cmd_bid()` | `auction.c:387` | `4/server.c` (`main:25`) + transaction SQLite | Kiểm tra bước giá, gia hạn chống bắn tỉa (anti-sniping), lưu DB rồi broadcast `EVT ROOM` |
| `cmd_buynow()` | `auction.c:494` | `4/server.c` (`main:25`) + transaction SQLite | Chốt ngay giá mua đứt, chuyển `ST_PENDING`, phát `EVT WIN` |
| `cmd_confirm()` | `auction.c:523` | `5/server.c` (`save:54`) + transaction SQLite | Cộng điểm thưởng cho người thắng, nâng lên `TIER_VIP` nếu đạt `VIP_POINTS` (phát `EVT TIER <new_tier> <points>`) |
| `cmd_reject()` | `auction.c:603` | Gọi `reject_prize()` | Trả `OK REJECT <sid> <violations> <lock_until_ms>`, không trừ điểm/hạ hạng |
| `handle_auction_cmd()` | `auction.c:627` | `9/server.c` (`process_client:205`), `11/server.c` (`process_client:219`) | Định tuyến 6 lệnh phòng đấu giá (đã bỏ `UNDO`) |
| `tick_auction()` | `auction.c:638` | Slide `Lec06` (timer 1 tham số `now_epoch`) | Đóng phiên hết giờ `ST_ACTIVE`, xử lý timeout `ST_PENDING` qua `reject_prize()` |

### 2.2 `src/server/db.c` và `src/server/db.h`

| Hàm trong dự án | Vị trí | Nguồn HW của Liêm / Slide / Thư viện | Ghi chú chuyển đổi |
|---|---|---|---|
| `SCHEMA_SQL` | `db.c:19` | `libsqlite3` + đặc tả 4 bảng | 4 bảng: `users`, `sessions` (nhúng cột sản phẩm + `idx_sessions_code`), `participants` (3 cột), `auction_logs` |
| `col_str()`, `copy_col()`, `ensure_parent_dir()`, `exec_sql()` | `db.c:82`, `87`, `91`, `110` | `1/main.c` (`load:30`, `save:39`), `libsqlite3` | Hàm phụ đọc cột UTF-8, tạo thư mục `data/`, thực thi SQL |
| `db_begin()`, `db_commit()`, `db_rollback()` | `db.c:121-123` | `libsqlite3` (`BEGIN IMMEDIATE` / `COMMIT` / `ROLLBACK`) | 3 hàm transaction đảm bảo nguyên tử cho `CANCEL`/`BID`/`BUYNOW`/`CONFIRM`/`REJECT`/recovery |
| `db_save_user()` | `db.c:125` | `1/main.c` (`add:21`, `save:39`), `5/server.c` (`save:54`) | Upsert bảng `users` bằng prepared statement |
| `bind_session_fields()`, `db_save_session()` | `db.c:176`, `202` | `5/server.c` (`save:54`), `libsqlite3` | Upsert bảng `sessions` (bao gồm thông tin sản phẩm; đã bỏ `db_save_item()`) |
| `db_save_part()` | `db.c:245` | `5/server.c` (`save:54`), `libsqlite3` | Upsert bảng `participants` (3 cột: `session_id`, `user_id`, `deposited`) |
| `db_log()` | `db.c:266` | `libsqlite3` prepared statement | Ghi bản ghi bất biến vào `auction_logs` |
| `db_send_logs()` | `db.c:290` | `libsqlite3` + `send_line()` | Stream các dòng `auction_logs` cho lệnh `LOG` (chỉ Admin) |
| `load_all_tables()` | `db.c:333` | `1/main.c` (`load:30`), `5/server.c` (`load:39`) | Nạp 3 bảng (`users`, `sessions`, `participants`) lên RAM khi khởi động |
| `seed_default_admin()` | `db.c:410` | `1/main.c` (`add:21`, `reg:48`) | Tự tạo tài khoản `admin` mặc định nếu CSDL rỗng |
| `recover_interrupted()` | `db.c:436` | `libsqlite3` transaction | Hoàn cọc/chuyển trạng thái cho các phiên đang chạy dở khi server tắt đột ngột |
| `db_init()`, `db_close()` | `db.c:481`, `520` | `1/main.c` (`load:30`), `libsqlite3` (WAL mode) | Khởi tạo SQLite WAL, seed admin, nạp RAM, khôi phục phiên |

### 2.3 `tests/test_db.c`

| Hàm | Vị trí | Mục tiêu kiểm thử |
|---|---|---|
| `test_init_and_seed()` | `test_db.c:22` | Schema 4 bảng (không có `items`), WAL, seed tài khoản Admin |
| `test_crud_and_logs()` | `test_db.c:36` | CRUD `users`/`sessions`/`participants`, `code_in_use()`, `auction_logs`, `db_send_logs()` |
| `test_recovery()` | `test_db.c:127` | Đóng/mở lại DB và xác minh `recover_interrupted()` |

## 3. Danh sách **KHÔNG** mang vào từ HW của Liêm

- **Không dùng `HW7` và `HW8`** (không `fork`/`pthread`).
- **Không dùng phần `SIGIO`/UDP trong `12/server.c`** — chỉ lấy mẫu vòng lặp broadcast `main:89`.
- **Không dùng `5/server.c:sha256_hex:62`** (dùng `SHA256()` cũ trong tầng DB); băm mật khẩu được gom tập trung ở tầng dùng chung `src/common/state.c`.
- **Không gọi blocking-style `send_all()` nguyên xi của `11/server.c:57` trên `conn_fd` non-blocking** mà xử lý cô lập lỗi từng kết nối theo `send_line_fd()`.
- **Không dùng `1/main.c:sort:84`** (không cần bảng xếp hạng điểm).
- **Không** giữ lại `items`, `db_save_item()`, `UNDO`, `prev_*`, `bid_time_ms`, `undo_used`, `BUYNOW_ON`, trừ điểm/hạ hạng khi `REJECT`/timeout hay 4 hạng điểm.
