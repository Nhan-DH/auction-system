# Kế hoạch triển khai chi tiết — Trịnh Đức Trung (20235854)

> **File phụ trách:** `src/client/client.c`, `src/server/lobby.c`, `scripts/lan-check.sh`, `tests/test_e2e.py`
> **Tài liệu ánh xạ HW (CHỈ dùng HW của Trung):** [mapping-hw-trung.md](../doc/mapping-hw-trung.md)
> **Ràng buộc:** **KHÔNG dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`; không chép `queue_send`/`all_wset`/`wset` từ `HW11/server.c`; **`src/client/client.c` tuyệt đối KHÔNG ghi log ra `stdout`**.

---

## 1. Phạm vi kỹ thuật Đợt 1 (đã đồng bộ đặc tả rút gọn)

1. **Lõi Client C (`src/client/client.c`):**
   * `./auction_client <host_or_ip> <port> [-v]`, kiểm tra cổng `1..65535`, `signal(SIGPIPE, SIG_IGN)`, `setvbuf(stdout, _IOLBF)`, log chỉ ra `stderr` + `logs/client_<ts>_pid<pid>.log`.
   * Phân giải `inet_pton()` + dự phòng `getaddrinfo(AF_INET, SOCK_STREAM)`, `connect()` blocking bọc `alarm(5)` với `sigaction()` **không** `SA_RESTART`, bật `TCP_NODELAY` & `SO_SNDTIMEO=300ms`.
   * Vòng `select()` trên `{STDIN_FILENO, sockfd}` 200ms, ghép dòng `memchr()` + `memmove()`, tự gửi `PING` 10s, nuốt `PONG`, tự thoát mã `2` nếu server im lặng `> 30s`, thoát mã `0` khi stdin EOF, che mật khẩu `pass=***` khi `-v`.
2. **Sảnh chờ, Quản trị phiên, Cọc & Lịch sử (`src/server/lobby.c`):**
   * 5 hàm dẫn xuất: `tier_from_points` (2 hạng `TIER_THUONG`/`TIER_VIP`), `is_locked`, `has_pending_confirm`, `buy_now_avail`, `can_bid` (dùng trực tiếp `s->min_tier`).
   * `CREATE` (Admin, 12 cột, `min_tier` `0..1`, `start_price <= MAX_PRICE`, `step * 10 >= start_price`, `buy_price` `0` hoặc `[5x, 10x]`, `deposit_rate` `20..30`, cọc làm tròn `(start_price * deposit_rate + 50) / 100`, kiểm tra `code_in_use()`, `end_ms = 0` khi `ST_UPCOMING`, transaction SQLite + rollback RAM).
   * `CANCEL` (Admin, chỉ `ST_UPCOMING`, hoàn cọc trong transaction, gửi `EVT CANCELLED` & `EVT REFUND` cho người đã nộp cọc online).
   * `LIST`, `DETAIL` (không còn `<registered>`), `DEPOSIT` (`ST_UPCOMING`, đủ hạng, không khóa, 1 lần/phiên), `HISTORY` (User, 1 dòng/phiên đã nộp cọc), `LOG` (**chỉ Admin**, gọi `db_send_logs()`).
   * `tick_lobby(now_epoch)`: phát `EVT REMIND` 1 lần trước 5 phút (30s `DEMO_MODE`) cho mọi **`ROLE_USER` online** (không gửi Admin, không gửi bù); đến `start_ms` tự mở `ST_ACTIVE`, đặt `end_ms = now_epoch + SESSION_DUR_MS`, ghi `db_log("OPENED")` (không phát `EVT OPENED`).
3. **Kết nối mạng LAN nhiều client & Wireshark (`scripts/lan-check.sh`, `tests/test_e2e.py`):**
   * Script `server [port]` in IP LAN, hướng dẫn firewall, 4 Display Filter Wireshark (`tcp.port == 5500`, `tcp.len > 0`, `ip.addr == ...`, `syn/fin/reset`) và SQL đối chiếu. Script `client <ip> [port]` chạy `ping` + `nc -vz`.
   * Bộ kiểm thử tự động `tests/test_e2e.py` phủ đủ luồng 4 bảng / 2 hạng, `PROFILE`/`UPDATE`/`PASSWD`, `REMIND` chỉ `ROLE_USER`, `JOIN` auto-switch, `BUYNOW`/nâng VIP, 2x `REJECT` → khóa 24h không trừ điểm, `LOG` chỉ Admin.

---

## 2. Ánh xạ HW tóm tắt (CHỈ HW của Trung)

* `HW1/TrinhDucTrung_20235854_HW1/main.c`: `trim_newline`, `find_acc`, `login`, `search_acc` → `src/server/lobby.c`, `src/client/client.c`
* `HW2/TrinhDucTrung_20235854_HW2/resolver.c`, `HW3/resolver.c`: `inet_pton`, `inet_ntop`, TCP probe → `src/client/client.c`, `scripts/lan-check.sh`
* `HW4/server.c`, `HW5/server.c`: `handle_sigint`, `is_valid_string` → `src/client/client.c`, `src/server/lobby.c`
* `HW5/client.c`, `HW6/server.c`, `HW6/client.c`: `get_port`, `send_all`, `trim_line`, `setvbuf _IOLBF`, `SIGPIPE`, kết nối TCP → `src/client/client.c`
* `HW11/server.c`, `HW11/client.c`: `parse_int_arg`, `trim_line`, `memchr` + `memmove`, `FD_SETSIZE`, `select()` + `timeval` → `src/client/client.c`, `src/server/lobby.c`
* *Slide:* `Lec03` (`getaddrinfo`), `Lec06` (`select({STDIN_FILENO, sockfd})`), `Lec07` (`alarm(5)` với `sigaction` không `SA_RESTART`)

---

## 3. Đợt 2 — Phần GUI riêng của Trung & Nghiệm thu LAN

* Chạy thực tế **6 bước mạng LAN ≥ 2 máy vật lý + Wireshark** đối chiếu `logs/*.log` ↔ `Follow → TCP Stream` ↔ SQLite `auction_logs`.
* GUI: ô nhập `<SERVER_LAN_IP>`/`<PORT>`, tính `clock_offset_ms = server_time_ms - local_now_ms`, màn hình Sảnh chờ (nhóm trạng thái, lọc Thường/VIP, tìm theo tên/mã SP), Chi tiết SP (ảnh `assets/` hoặc URL), Admin tạo/hủy phiên, Lịch sử của tôi, Nhật ký Admin.
