# Kế hoạch triển khai chi tiết — Trịnh Đức Trung (20235854)

> **Nhánh Git:** `feat/trung-client-lobby-lan`
> **File ĐƯỢC sửa:** `src/client.c`, `src/lobby.c` *(đã cài đặt sẵn 5 hàm dẫn xuất ở đầu file)*
> **File ĐÃ có sẵn (chỉ đọc/gọi):** `src/common.h`, `src/server.h`, `src/net.c`, `src/logger.h`, `src/logger.c`, `src/state.c`, `src/db.h`, `src/db.c`
> **File KHÔNG được sửa:** `src/server_main.c`, `src/auth.c`, `src/auction.c`
> **Ràng buộc:** **Không dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`; **`src/client.c` tuyệt đối KHÔNG ghi log ra `stdout`** (pipe giao thức cho GUI).

---

## 1. Bản đồ tái sử dụng mã nguồn HW của Trung

| Nguồn HW thực tế | Hàm / mẫu tái sử dụng trực tiếp | Áp dụng vào |
| --- | --- | --- |
| `HW1/main.c` | Tư duy nạp/tra cứu RAM, kiểm tra trạng thái hoạt động/bị khóa | `src/lobby.c` (`tier_from_points`, `is_locked`, `can_bid`) |
| `HW2/resolver.c`, `HW3/resolver.c` | `inet_pton`, `inet_ntop`, TCP probe (`socket` + `connect`) | `src/client.c` + kịch bản kiểm tra LAN |
| `HW6/server.c`, `HW6/client.c` | `send_all`, `get_port`, `setvbuf(stdout, NULL, _IOLBF, 0)`, khung kết nối TCP client | `src/client.c` |
| `HW11/server.c`, `HW11/client.c` | `parse_int_arg`, `trim_line`, ghép dòng `memchr()` + `memmove()`, `select()` + `timeval` | `src/client.c`, `src/lobby.c` |
| *Tham khảo thêm* (`Lec03`, `Lec06`, `Lec07`) | `getaddrinfo(AF_INET, SOCK_STREAM)` (Nhân `HW2/resolver.c` & Liêm `2/resolver.c`); vòng `select()` trên `{STDIN_FILENO, sockfd}` (Nhân `HW4/client.c` & Liêm `4/client.c`); `alarm(5)` timeout `connect()` (`Lec07` trang 19) | `src/client.c` |

> **Lưu ý:** `HW4/client.c` của Trung dùng `SO_RCVTIMEO`, **không** dùng `select()` — khi viết `src/client.c` hãy dùng `select()` trên `{STDIN_FILENO, sockfd}` như `Lec06`.

---

## 2. Đợt 1 — Hoàn thiện `src/client.c` (`auction_client`)

1. **Tham số & khởi tạo:**
   * `./auction_client <host_or_ip> <port> [-v]`. Kiểm tra `port` bằng `parse_int_range(argv[2], 1, 65535, &port)`.
   * `signal(SIGPIPE, SIG_IGN);` và `setvbuf(stdout, NULL, _IOLBF, 0);`.
   * Gọi `log_init("client", 1, verbose);` (`to_stderr = 1` → log ra **`stderr`** + `logs/client_YYYYMMDD_HHMMSS_pid<PID>.log`).
2. **Phân giải địa chỉ & kết nối LAN:**
   * Ưu tiên `inet_pton(AF_INET, host, &addr.sin_addr)` (IPv4 trực tiếp).
   * Nếu không phải IPv4 chữ số → gọi `getaddrinfo(host, port_str, &hints, &res)` với `ai_family = AF_INET`, `ai_socktype = SOCK_STREAM`, nhớ `freeaddrinfo(res)`.
   * Dùng `connect()` TCP blocking chuẩn; tùy chọn bọc `alarm(CONNECT_TIMEOUT_SEC)` (5s theo `Lec07` trang 19, sau đó gọi `alarm(0)`).
   * Bật `TCP_NODELAY` bằng `setsockopt(sockfd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on))`.
   * Log `[CLIENT] connected %s:%d log=%s`. Nếu lỗi → log `[CLIENT] ERR: connect ...` và thoát `1`.
3. **Vòng lặp `select()` trên `{STDIN_FILENO, sockfd}`:**
   * `struct timeval tv = {0, SELECT_TIMEOUT_US};` (200 ms, nạp lại mỗi vòng).
   * Theo dõi `last_ping_ms = now_mono_ms()`.
   * Nếu `now_mono_ms() - last_ping_ms >= PING_INTERVAL_MS` (10s): gửi `send_line(sockfd, "PING")`, cập nhật `last_ping_ms`; nếu `log_is_verbose()` thì log `[CLIENT] TX PING`.
   * **Từ `STDIN_FILENO`:** đọc vào buffer `stdin_buf[IN_BUF_SIZE]`, tách dòng `\n` bằng `memchr()` + `memmove()`, `trim_line()`, `sanitize_field()` (giữ `\t` phân tách cột — chỉ đổi `\r`!), gửi xuống server bằng `send_line(sockfd, line)`. Nếu stdin đóng (EOF) → đóng sạch socket và thoát `0`.
   * **Từ `sockfd`:** đọc vào buffer `sock_buf[IN_BUF_SIZE]`, tách dòng `\n` bằng `memchr()` + `memmove()`, `trim_line()`.
     * Nếu `strcmp(line, "PONG") == 0`: **nuốt im lặng**, không `fputs` ra `stdout` (nếu `-v` thì log `[CLIENT] RX PONG`).
     * Các dòng khác (`OK`, `ITEM`, `ERR`, `EVT`): in nguyên văn ra `stdout` + `\n` (`fputs` + `fflush(stdout)`).
     * Nếu `line` bắt đầu bằng `EVT\t` → ghi thêm 1 dòng log tóm tắt `[CLIENT] RX %s` (không in `REGISTER`/`LOGIN` chứa mật khẩu).
     * Nếu `recv()` trả `0` hoặc lỗi thực → log `[CLIENT] disconnected`, thoát `2` (để GUI biết mất kết nối).

---

## 3. Đợt 1 — Hoàn thiện `src/lobby.c`

*(5 hàm dẫn xuất `tier_from_points`, `is_locked`, `has_pending_confirm`, `buy_now_avail`, `can_bid` đã được viết sẵn — không cần viết lại trừ khi phát hiện bug.)*

### 3.1. Quản trị phiên (`CREATE`, `CANCEL`)

| Lệnh | Cú pháp | Kiểm tra & Xử lý | Mã lỗi |
| --- | --- | --- | --- |
| `CREATE` | `CREATE\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<start_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate>` | • Phải đăng nhập & `u->role == ROLE_ADMIN` → `403`<br>• Đủ 12 cột (`rules`/`image` có thể rỗng), làm sạch `sanitize_field()` → `400`<br>• Kiểm tra số nguyên chống tràn 64-bit:<br>&nbsp;&nbsp;- `min_tier` trong `0..3`<br>&nbsp;&nbsp;- `start_ms > now_epoch`<br>&nbsp;&nbsp;- `start_price > 0 && start_price <= MAX_PRICE`<br>&nbsp;&nbsp;- `step > 0 && step * 10 >= start_price`<br>&nbsp;&nbsp;- `buy_price == 0 || (buy_price >= 5 * start_price && buy_price <= 10 * start_price)`<br>&nbsp;&nbsp;- `deposit_rate` trong `20..30`<br>&nbsp;&nbsp;- `deposit_amount = (start_price * deposit_rate + 50) / 100`<br>• **Tái đấu giá sản phẩm:** tìm `Item *it = find_item_by_code(code)`.<br>&nbsp;&nbsp;- Nếu tồn tại `it`: duyệt `g_sessions[]` — chỉ trả `409` nếu có phiên `item_id == it->id` đang `ST_UPCOMING`/`ST_ACTIVE`/`ST_PENDING` hoặc `ST_ENDED && result == RES_WON`.<br>&nbsp;&nbsp;- Nếu chỉ có `ST_CANCELLED` hoặc `ST_ENDED` (`RES_NO_BID`/`RES_REJECTED`/`RES_INTERRUPTED`): cập nhật metadata của `it` (giữ `it->id`).<br>• Kiểm tra dung lượng `g_item_count < MAX_ITEMS`, `g_session_count < MAX_SESSIONS` → `500`<br>• Transaction `db_begin()`: `db_save_item(it)`, tạo `Session` (`status=ST_UPCOMING`, `result=RES_NONE`, `end_ms = start_ms + SESSION_DUR_MS`, `price=0`, `leader_id=-1`, `prev_leader_id=-1`, `winner_id=-1`), `db_save_session(s)`, `db_log(s->id, now_epoch, "CREATE", u->id, u->username, detail)`, `db_commit()` (lỗi → `db_rollback()` & `500`)<br>• Trả `OK\tCREATE\t<sid>` + log `[LOBBY]` | `400`, `403`, `409`, `500` |
| `CANCEL` | `CANCEL\t<sid>` | • Phải Admin → `403`; tìm `Session *s = find_session(sid)` → `404`<br>• Chỉ cho hủy khi `s->status == ST_UPCOMING` → `409`<br>• Transaction `db_begin()`: đổi `s->status = ST_CANCELLED`, `db_save_session(s)`, `db_log("CANCEL")`; với mọi `Part` của `sid` có `deposit_status == DEP_PAID` đổi sang `DEP_REFUNDED`, `db_save_part()`, `db_log("REFUND")`; `db_commit()`<br>• Đẩy `EVT\tCANCELLED\t<sid>` cho mọi user online có `registered == 1` hoặc từng nộp cọc; đẩy `EVT\tREFUND\t<sid>\t<deposit_amount>` cho người được hoàn cọc<br>• Trả `OK\tCANCEL\t<sid>` + log `[LOBBY]` | `400`, `403`, `404`, `409`, `500` |

### 3.2. Sảnh chờ, Cọc & Tra cứu (`LIST`, `DETAIL`, `SUB`, `UNSUB`, `DEPOSIT`, `HISTORY`, `LOG`)

* **`LIST`**: yêu cầu đăng nhập (`403`). Duyệt `g_sessions[0..g_session_count-1]`, gửi từng dòng:
  `ITEM\tLIST\t<sid>\t<code>\t<name>\t<min_tier>\t<status>\t<result>\t<start_ms>\t<end_ms>\t<start_price>\t<price>\t<deposit>\t<winner_name_or_->\t<now_epoch>`
  rồi `OK\tLIST\t<count>`.
* **`DETAIL\t<sid>`**: yêu cầu đăng nhập (`403`), tìm `s` (`404`) & `it`. Tra `Part *p = find_part(sid, u->id)` (nếu NULL thì `registered=0, deposit_status=0`). Trả:
  `OK\tDETAIL\t<sid>\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<status>\t<start_ms>\t<end_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate>\t<deposit>\t<registered>\t<deposit_status>\t<now_epoch>`.
* **`SUB\t<sid>` / `UNSUB\t<sid>`**: kiểm tra đăng nhập & `u->role == ROLE_USER` (`403`), phiên `ST_UPCOMING` (`409`); riêng `SUB` bắt buộc kiểm tra `tier_from_points(u->points) >= it->min_tier` và `!is_locked(u, now_epoch)` (`403`). Gọi `get_or_create_part()`, cập nhật `registered = 1/0`, `db_save_part()`, `db_log("SUB"/"UNSUB")`, trả `OK\tSUB\t<sid>` / `OK\tUNSUB\t<sid>`.
* **`DEPOSIT\t<sid>`**: kiểm tra `u->role == ROLE_USER`, `tier >= it->min_tier`, `!is_locked` (`403`), phiên `ST_UPCOMING` (`409`). Nếu `p->deposit_status == DEP_PAID` → `409`. Gán `DEP_PAID`, `db_begin()` → `db_save_part()` + `db_log("DEPOSIT")` → `db_commit()`. Trả `OK\tDEPOSIT\t<sid>\t<deposit_amount>`.
* **`HISTORY`**: yêu cầu `u->role == ROLE_USER` (`403`). Duyệt `g_parts[]` có `user_id == u->id && deposit_status != DEP_NONE`, gửi:
  `ITEM\tHISTORY\t<sid>\t<item_name>\t<status>\t<result>\t<final_price>\t<winner_name_or_->\t<deposit_status>`
  (trong đó `final_price = s->price` khi `RES_WON`, ngược lại `0`) rồi `OK\tHISTORY\t<count>`.
* **`LOG\t<sid>`**: yêu cầu đăng nhập (`403`), tìm `s` (`404`).
  * Admin: được xem mọi phiên.
  * User: chỉ xem khi `s->status == ST_ENDED` và có `Part` với `deposit_status != DEP_NONE` (ngược lại `403`).
  * Gọi thẳng `db_send_logs(sid, c->fd)`!

### 3.3. `tick_lobby(long long now_epoch)`
* Duyệt `g_sessions[0..g_session_count-1]` có `s->status == ST_UPCOMING`:
  1. **Nhắc lịch sớm:** nếu `!s->reminded && s->start_ms - now_epoch <= REMIND_BEFORE_MS && now_epoch < s->start_ms`:
     * Đặt `s->reminded = 1`, `db_save_session(s)`.
     * Gửi `EVT\tREMIND\t<sid>\t<start_ms>\t<now_epoch>` cho mọi user online có `Part.registered == 1` qua `send_to_user()`.
     * Log `[LOBBY] REMIND sid=%d`.
  2. **Tự động mở phiên:** nếu `now_epoch >= s->start_ms`:
     * `db_begin()` → `s->status = ST_ACTIVE`, `s->end_ms = s->start_ms + SESSION_DUR_MS`, `s->price = 0`, `s->leader_id = -1`, `s->prev_leader_id = -1`, `s->bid_time_ms = 0`, `db_save_session(s)`, `db_log(s->id, now_epoch, "OPENED", -1, "-", "")`, `db_commit()`.
     * *(Lưu ý: nếu `now_epoch >= s->start_ms + SESSION_DUR_MS` do server tắt quá lâu thì vẫn đặt `ST_ACTIVE`, vòng `tick_auction()` kế tiếp sẽ đóng chuẩn bằng `close_auction()`.)*
     * Gửi `EVT\tOPENED\t<sid>\t<end_ms>\t<now_epoch>` cho mọi user online có `Part.registered == 1` hoặc `deposit_status == DEP_PAID`.
     * Log `[LOBBY] OPENED sid=%d end_ms=%lld`.

---

## 4. Cơ chế thiết lập kết nối mạng LAN nhiều client & Kiểm thử Wireshark

Đây là đầu việc chính thức do Trung phụ trách để đảm bảo demo mượt trên **nhiều máy vật lý / nhiều client đồng thời**:

### 4.1. Chuẩn bị mạng & firewall
* Tránh Wi-Fi trường/quán bật *AP Isolation* — dùng chung **Personal Hotspot điện thoại** hoặc router riêng.
* Lấy IPv4 LAN máy server từ dòng `[BOOT] ... lan=...` (hoặc `hostname -I` / `ipconfig getifaddr en0`).
* Mở cổng TCP `5500`:
  * Ubuntu: `sudo ufw allow 5500/tcp`
  * macOS: System Settings → Network → Firewall → cho phép `auction_server`.
* Từ từng máy client kiểm tra thông mạng trước khi demo:
  ```bash
  ping -c 3 <SERVER_LAN_IP>
  nc -vz <SERVER_LAN_IP> 5500
  ```

### 4.2. Kiểm thử Wireshark (4 filter bắt buộc)
* Chọn đúng card mạng LAN (`en0` trên macOS, `wlan0`/`eth0` trên Ubuntu — **không** chọn `lo`).
* 4 Display Filter:
  1. `tcp.port == 5500`
  2. `tcp.port == 5500 && tcp.len > 0`
  3. `ip.addr == <CLIENT_LAN_IP> && tcp.port == 5500`
  4. `tcp.port == 5500 && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)`
* Chuột phải 1 gói dữ liệu → **Follow → TCP Stream** để đối chiếu UTF-8 `\t`/`\n` với `logs/server_*.log`, `logs/client_*_pid*.log` và bảng `auction_logs` trong SQLite.

### 4.3. Kịch bản nghiệm thu 6 bước (sau khi ghép đủ 3 nhánh)
1. Thông mạng `ping` + `nc -vz` từ mọi máy client.
2. Bật Wireshark + `./auction_server 5500 -v` (xác nhận `[BOOT]` & `[DB]`).
3. Kết nối nhiều tài khoản từ ≥ 2 máy vật lý chạy trọn luồng `CREATE → SUB → DEPOSIT → REMIND/OPENED → JOIN → BID/OUTBID/UNDO/EXTEND → ENDED/WIN → CONFIRM/REJECT`.
4. Kiểm thử tải đồng thời: nhiều client gửi `JOIN` và `BID` liên tiếp trong 1 phòng → đúng 1 lệnh thắng, lệnh giá cũ nhận `ERR 422` kèm giá tối thiểu mới.
5. Ngắt Wi-Fi 1 máy đang dẫn đầu giá > 30s → server ngắt idle timeout nhưng giữ giá; bật lại & `LOGIN` → GUI tự gửi `JOIN <room_id>` hoặc nhận `EVT WIN`.
6. Đối chiếu 3 nguồn: Wireshark ↔ `logs/*.log` ↔ `sqlite3 data/auction.db "SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;"`.

---

## 5. Đợt 2 — Phần GUI riêng của Trung

* Khung cửa sổ chính + ô nhập **Server IP / Hostname** và **Port** (không hardcode `127.0.0.1`).
* Tính `clock_offset_ms = server_time_ms - local_now_ms` từ `LIST`/`DETAIL`/`ROOM`/`WIN`/`WARN` để đếm ngược đồng bộ trên nhiều máy LAN.
* Màn hình **Sảnh chờ** (lọc/tìm theo tên, trạng thái, hạng tối thiểu), **Chi tiết sản phẩm** (ảnh `assets/` hoặc URL kèm ảnh dự phòng, nút Đăng ký nhắc / Nộp cọc / Vào phòng), **Admin tạo/hủy phiên**, **Lịch sử**, **Nhật ký phiên**.
* Nhắc sớm nội bộ ở client (1 giờ / 30 phút trước giờ mở nếu cấu hình).

---

## 6. Kịch bản tự kiểm thử độc lập

1. **Test `auction_client` độc lập bằng `nc -l 5500`:**
   * Chạy `./auction_client 127.0.0.1 5500 -v`.
   * Xác nhận `stdout` **chỉ** có dòng từ server gửi xuống; `PONG` bị nuốt hoàn toàn; log `[CLIENT]` chỉ xuất hiện ở `stderr` và file `logs/client_*_pid*.log`.
   * Đợi 10–12s → cửa sổ `nc -l` phải nhận đúng dòng `PING`.
2. **Test `lobby.c` sau khi ghép `server_main.c` + `auth.c`:**
   * `CREATE` sai `step * 10 < start_price`, `buy_price` ngoài `[5x, 10x]`, `deposit_rate` ngoài `20..30`, `start_price > MAX_PRICE` → đều trả `ERR CREATE 400`.
   * `CREATE` hợp lệ → kiểm tra `deposit_amount` làm tròn đúng số nguyên `(start_price * deposit_rate + 50) / 100`.
   * `CANCEL` → tạo lại cùng `code` (tái đấu giá) phải thành công và giữ nguyên `item_id`.
   * User hạng thấp hoặc đang khóa gọi `SUB`/`DEPOSIT` → `ERR 403`.
   * Chờ đến giờ `start_ms` (ở `DEMO_MODE`) → `tick_lobby()` gửi `EVT REMIND` trước 30s và `EVT OPENED` đúng giờ.
