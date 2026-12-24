# Kế hoạch triển khai song song Nhóm 11 (Không xung đột)

> **Lưu ý quan trọng:** Toàn bộ tài liệu và kế hoạch này bám sát đặc tả [c_t_h_th_ng_ph_n_c_ng_c_ng_vi_c_nh_m_11.md](../doc/c_t_h_th_ng_ph_n_c_ng_c_ng_vi_c_nh_m_11.md) và mã nguồn HW thực tế của từng thành viên. **Tuyệt đối không sử dụng `HW7` và `HW8`.**

---

## 1. Ma trận sở hữu file (Zero Conflict)

| File / Thư mục | Chủ sở hữu | Trạng thái hiện tại | Quy tắc sửa đổi |
| --- | --- | --- | --- |
| `src/common.h` | **Khóa chung** | ✅ Đã xong | Không tự sửa; nếu cần thêm hằng/trường phải thống nhất cả 3 người qua PR nhỏ riêng |
| `src/server.h` | **Khóa chung** | ✅ Đã xong | Hợp đồng hàm gọi chéo; chỉ thêm prototype mới khi cả 3 đồng ý |
| `src/net.c` | **Khóa chung** *(Nhân quản)* | ✅ Đã xong | Dùng chung cho `auction_server`, `auction_client`, `test_db` |
| `src/logger.h`, `src/logger.c` | **Khóa chung** *(Nhân quản)* | ✅ Đã xong | Ghi log riêng mỗi lần chạy (`logs/server_*.log`, `logs/client_*_pid*.log`) |
| `src/state.c` | **Khóa chung** | ✅ Đã xong | RAM arrays, 4 helper `find_*()`, `sha256_hex()`, `hash_password()`, `verify_password()` |
| `src/db.h`, `src/db.c` | **Liêm** *(bảo trì)* | ✅ Đã xong | SQLite 3 WAL, 5 bảng, seed Admin, khôi phục gián đoạn, `db_send_logs()` |
| `tests/test_db.c` | **Khóa chung** *(Liêm bảo trì)* | ✅ Đã xong | Chạy bằng `make test-db` |
| `Makefile` | **Nhân** | ✅ Đã xong | Đã hỗ trợ Ubuntu GCC & macOS Clang/Homebrew OpenSSL, `demo`, `asan`, `test-db` |
| `src/server_main.c` | **Nhân** | 🟡 Stub | Chỉ Nhân sửa — xem [plan-nhan.md](plan-nhan.md) |
| `src/auth.c` | **Nhân** | 🟡 Stub | Chỉ Nhân sửa — xem [plan-nhan.md](plan-nhan.md) |
| `src/client.c` | **Trung** | 🟡 Stub | Chỉ Trung sửa — xem [plan-trung.md](plan-trung.md) |
| `src/lobby.c` | **Trung** | 🟡 Stub *(đã có 5 helper)* | Chỉ Trung sửa — xem [plan-trung.md](plan-trung.md) |
| `src/auction.c` | **Liêm** | 🟡 Stub | Chỉ Liêm sửa — xem [plan-liem.md](plan-liem.md) |

---

## 2. Quy ước nhánh Git & Thứ tự Merge

Mỗi thành viên tạo nhánh riêng từ commit khung dùng chung:

1. **Nhân:** `git checkout -b feat/nhan-server-auth` (chỉ sửa `src/server_main.c`, `src/auth.c`, `Makefile` nếu cần)
2. **Trung:** `git checkout -b feat/trung-client-lobby-lan` (chỉ sửa `src/client.c`, `src/lobby.c`, tài liệu test LAN/Wireshark)
3. **Liêm:** `git checkout -b feat/liem-auction-db` (chỉ sửa `src/auction.c`, và `src/db.c` nếu phát hiện bug khi tích hợp)

**Thứ tự merge vào nhánh chính:**
1. Merge `feat/nhan-server-auth` trước → để có vòng lặp `select()` + `REGISTER`/`LOGIN` chạy thật.
2. Merge `feat/trung-client-lobby-lan` → kiểm tra `./auction_client` kết nối `./auction_server`, `CREATE` → `LIST` → `DETAIL` → `DEPOSIT`.
3. Merge `feat/liem-auction-db` → kiểm tra trọn luồng đấu giá `JOIN` → `BID` → `UNDO` → `BUYNOW` → `ENDED`/`WIN` → `CONFIRM`/`REJECT`.
4. Chạy `make clean && make demo && make test-db` và `make asan` sau mỗi lần merge.
5. Cuối cùng chạy kịch bản test **6 bước mạng LAN nhiều client + Wireshark** (Trung điều phối) rồi làm GUI thống nhất 1 framework (khuyến nghị **Python Tkinter** hoặc **PyQt6**).

---

## 3. Hợp đồng gọi chéo nhanh (`src/server.h`)

* **Tra cứu RAM (bắt buộc — tuyệt đối không viết `g_users[id]`/`g_sessions[id]`):**
  * `find_user(id)`, `find_user_by_name(uname)`, `find_item(id)`, `find_item_by_code(code)`, `find_session(id)`, `find_part(sid, uid)`, `get_or_create_part(sid, uid)`.
* **Mật khẩu (`src/state.c`, OpenSSL EVP SHA-256):**
  * `hash_password(plain, out_hash[96])`, `verify_password(plain, stored_hash)`.
* **Phản hồi & ngắt kết nối (Nhân — `src/server_main.c`):**
  * `reply_ok(fd, cmd, fmt, ...)`, `reply_err(fd, cmd, code, msg)`, `disconnect_conn(c, reason)`.
* **Quyền & trạng thái dẫn xuất (Trung — `src/lobby.c`, đã cài đặt sẵn):**
  * `tier_from_points(pts)`, `is_locked(u, now_epoch)`, `has_pending_confirm(uid)`, `buy_now_avail(s)`, `can_bid(uid, sid, now_epoch, &reason)`.
* **Broadcast & đấu giá (Liêm — `src/auction.c`):**
  * `send_to_user(uid, line)`, `broadcast_room(sid, except_uid, line)`, `send_room_state(sid, target_fd, now_epoch)`, `send_win_notice(s, target_fd, now_epoch)`.
* **SQLite Write-Through (`src/db.h`, đã cài đặt sẵn):**
  * `db_init`, `db_close`, `db_begin`, `db_commit`, `db_rollback`, `db_save_user`, `db_save_item`, `db_save_session`, `db_save_part`, `db_log`, `db_send_logs(sid, fd)`.

---

## 4. Liên kết kế hoạch chi tiết từng thành viên

* [plan-nhan.md](plan-nhan.md) — **Đỗ Hồng Nhân (20235797):** `server_main.c`, `auth.c`, `Makefile`, cầu nối GUI + Auth/Users
* [plan-trung.md](plan-trung.md) — **Trịnh Đức Trung (20235854):** `client.c`, `lobby.c`, kết nối mạng LAN nhiều client, kiểm thử Wireshark, GUI Lobby/Admin/History/Log
* [plan-liem.md](plan-liem.md) — **Nguyễn Khắc Thanh Liêm (20235764):** `auction.c`, bảo trì `db.c`, GUI Phòng đấu giá & Hậu kiểm

---

## 5. Checklist kiểm tra chung trước khi mở Pull Request

- [ ] Chỉ chạm đúng file thuộc quyền sở hữu của mình (xem Bảng Mục 1).
- [ ] `make clean && make && make demo && make test-db` đạt 0 warning, 0 error (`-Wall -Wextra -Werror`).
- [ ] Không hardcode `127.0.0.1` trong code server/client (server bind `0.0.0.0`, client nhận `<host_or_ip>`).
- [ ] Không dùng `HW7`, `HW8`, `fork()`, `pthread`, `SHA256()` deprecated.
- [ ] Mọi log `REGISTER`/`LOGIN` che mật khẩu (`pass=***`); client không bao giờ ghi log ra `stdout`.
- [ ] Mọi thay đổi liên bảng SQLite đều bọc `db_begin()` ... `db_commit()` (và `db_rollback()` khi lỗi).
- [ ] Mọi mốc thời gian lịch/DB dùng `now_epoch_ms()`; heartbeat/idle dùng `now_mono_ms()`.
