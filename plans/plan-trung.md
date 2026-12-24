# Kế hoạch triển khai chi tiết — Trịnh Đức Trung (20235854)

> **Nhánh Git:** `feat/trung-client-lobby-lan`
> **File ĐƯỢC sửa:** `src/client.c`, `src/lobby.c` *(đã cài đặt sẵn 5 hàm dẫn xuất ở đầu file)*
> **File ĐÃ có sẵn (chỉ đọc/gọi):** `src/common.h`, `src/server.h`, `src/state.c`, `src/net.c`, `src/logger.h`, `src/logger.c`, `src/db.h`, `src/db.c`
> **File KHÔNG được sửa:** `src/server_main.c`, `src/auth.c`, `src/auction.c`
> **Ràng buộc:** **Không dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`; **không chép `queue_send`/`all_wset`/`wset` từ `HW11/server.c`**; **`src/client.c` tuyệt đối KHÔNG ghi log ra `stdout`** (pipe giao thức cho GUI).

---

## 1. Bản đồ ánh xạ mã nguồn HW thực tế của Trung

*(Đã đọc trực tiếp từng file nguồn trong `Mã nguồn HW từng người/Có ghi chú- Trung/`)*

| Nguồn HW thực tế | Hàm / API thực có & tái sử dụng | Áp dụng vào |
| --- | --- | --- |
| `HW1/TrinhDucTrung_20235854_HW1/main.c` | `trim_newline`, `login`, `search_acc` (tư duy tra cứu RAM & kiểm tra trạng thái tài khoản) | `src/lobby.c` (`tier_from_points`, `is_locked`, `can_bid`) |
| `HW2/TrinhDucTrung_20235854_HW2/resolver.c`, `HW3/resolver.c` | `inet_pton`, `inet_ntop`, TCP probe (`socket` + `connect`) | `src/client.c` + kiểm tra thông mạng LAN |
| `HW5/TrinhDucTrung_20235854_HW5/server.c`, `client.c` | `sha256_hex` (`EVP_Digest` — đã tích hợp trong `src/state.c`), `get_port` | Tham khảo dùng chung |
| `HW6/TrinhDucTrung_20235854_HW6 (2)/server.c`, `client.c` | `get_port`, `trim_line`, `send_all`, `setvbuf(stdout, NULL, _IOLBF, 0)`, khung kết nối TCP (`socket`, `inet_pton`, `connect`) | `src/client.c` |
| `HW11/TrinhDucTrung_20235854_HW11/server.c`, `client.c` | `select()` + `timeval`, `parse_int_arg`, `trim_line`, `memchr()` + `memmove()`, `set_nonblocking`, `FD_SETSIZE`, `while(1) accept()` | `src/client.c`, `src/lobby.c` *(KHÔNG chép `queue_send`/`all_wset`/`wset`)* |
| *Tham khảo chéo & Slide* (`Lec03`, `Lec06`, `Lec07`) | `getaddrinfo(AF_INET, SOCK_STREAM)` (**Nhân `HW2/resolver.c`**, **Liêm `2/resolver.c`**); vòng `select()` trên `{STDIN_FILENO, sockfd}` (**Nhân `HW4/client.c`**, **Liêm `4/client.c`**); `alarm(5)` timeout `connect()` với `sigaction()` không có `SA_RESTART` (`Lec07` trang 19) | `src/client.c` |

> **Lưu ý kiểm chứng mã nguồn:**
> - `HW4/client.c` của Trung dùng `SO_RCVTIMEO`, **không** dùng `select()`.
> - `HW6/client.c` và `HW11/client.c` của Trung chỉ nhắc `select()` ở comment đầu file và `#include <sys/select.h>`, chưa gọi `select()` thực tế trong `main()` — khi viết `src/client.c`, lấy mẫu vòng lặp `select({STDIN_FILENO, sockfd})` từ `Lec06` (hoặc Nhân `HW4/client.c` / Liêm `4/client.c`).

---

## 2. Đợt 1 — Hoàn thiện `src/client.c` (`auction_client`)

1. **Tham số & khởi tạo:**
   * `./auction_client <host_or_ip> <port> [-v]`. Kiểm tra `port` bằng `parse_int_range(argv[2], 1, 65535, &port)`.
   * `signal(SIGPIPE, SIG_IGN);` và `setvbuf(stdout, NULL, _IOLBF, 0);`.
   * Gọi `log_init("client", 1, verbose);` (`to_stderr = 1` → log ra **`stderr`** + `logs/client_YYYYMMDD_HHMMSS_pid<PID>.log`).
2. **Phân giải địa chỉ & kết nối LAN:**
   * Ưu tiên `inet_pton(AF_INET, host, &addr.sin_addr)` (IPv4 trực tiếp).
   * Nếu không phải IPv4 chữ số → gọi `getaddrinfo(host, port_str, &hints, &res)` với `ai_family = AF_INET`, `ai_socktype = SOCK_STREAM`, nhớ `freeaddrinfo(res)`.
   * Dùng `connect()` TCP blocking chuẩn. Nếu bật timeout `alarm(CONNECT_TIMEOUT_SEC)` (5s theo `Lec07` trang 19): **BẮT BUỘC đăng ký handler bằng `sigaction()` KHÔNG có cờ `SA_RESTART`** (vì `signal()` trên glibc tự restart `connect()`), sau `connect()` gọi ngay `alarm(0)`.
   * Bật `TCP_NODELAY` bằng `setsockopt(sockfd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on))`.
   * Log `[CLIENT] connected %s:%d log=%s`. Nếu lỗi → log `[CLIENT] ERR: connect ...` và thoát `1`.
3. **Vòng lặp `select()` trên `{STDIN_FILENO, sockfd}`:**
   * `struct timeval tv = {0, SELECT_TIMEOUT_US};` (200 ms, nạp lại mỗi vòng).
   * Theo dõi `last_ping_ms = now_mono_ms()` và `last_rx_ms = now_mono_ms()`.
   * Nếu `now_mono_ms() - last_ping_ms >= PING_INTERVAL_MS` (10s): gửi `send_line(sockfd, "PING")`, cập nhật `last_ping_ms`; nếu `log_is_verbose()` thì log `[CLIENT] TX PING`.
   * **Phát hiện mất kết nối phía client:** nếu `now_mono_ms() - last_rx_ms > IDLE_TIMEOUT_MS` (30s không nhận `PONG`/dữ liệu từ server) → log `[CLIENT] ERR: pong timeout >30s`, đóng socket và thoát `2` để GUI tự kết nối lại.
   * **Từ `STDIN_FILENO`:** đọc vào `stdin_buf[IN_BUF_SIZE]`, tách dòng `\n` bằng `memchr()` + `memmove()`, `trim_line()` (giữ nguyên `\t` phân tách cột!), gửi xuống server bằng `send_line(sockfd, line)`. Nếu stdin đóng (EOF) → đóng sạch socket và thoát `0`.
   * **Từ `sockfd`:** cập nhật `last_rx_ms = now_mono_ms()`; đọc vào `sock_buf[IN_BUF_SIZE]`, tách dòng `\n` bằng `memchr()` + `memmove()`, `trim_line()`.
     * Nếu `strcmp(line, "PONG") == 0`: **nuốt im lặng**, không xuất ra `stdout` (nếu `-v` thì log `[CLIENT] RX PONG`).
     * Các dòng khác (`OK`, `ITEM`, `ERR`, `EVT`): in nguyên văn ra `stdout` + `\n` (`fputs` + `fflush(stdout)`).
     * Nếu `line` bắt đầu bằng `EVT\t` → ghi thêm log `[CLIENT] RX %s`.
     * Nếu `recv()` trả `0` hoặc lỗi thực → log `[CLIENT] disconnected`, thoát `2`.

---

## 3. Đợt 1 — Hoàn thiện `src/lobby.c`

*(5 hàm dẫn xuất `tier_from_points` 2 hạng Thường/VIP, `is_locked`, `has_pending_confirm`, `buy_now_avail`, `can_bid` đã được viết sẵn.)*

### 3.1. Quản trị phiên (`CREATE`, `CANCEL`)

*(Bản mới đã gộp thông tin sản phẩm vào bảng `sessions`, không còn bảng `items`.)*

| Lệnh | Cú pháp | Kiểm tra & Xử lý | Mã lỗi |
| --- | --- | --- | --- |
| `CREATE` | `CREATE\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<start_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate>` | • Phải đăng nhập & `u->role == ROLE_ADMIN` → `403`<br>• Đủ 12 cột (`rules`/`image` có thể rỗng), làm sạch `sanitize_field()` → `400`<br>• Kiểm tra số nguyên chống tràn 64-bit:<br>&nbsp;&nbsp;- `min_tier` trong `0..1` (`TIER_THUONG`/`TIER_VIP`)<br>&nbsp;&nbsp;- `start_ms > now_epoch`<br>&nbsp;&nbsp;- `start_price > 0 && start_price <= MAX_PRICE`<br>&nbsp;&nbsp;- `step > 0 && step * 10 >= start_price`<br>&nbsp;&nbsp;- `buy_price == 0 || (buy_price >= 5 * start_price && buy_price <= 10 * start_price)`<br>&nbsp;&nbsp;- `deposit_rate` trong `20..30`<br>&nbsp;&nbsp;- `deposit_amount = (start_price * deposit_rate + 50) / 100`<br>• **Tái đấu giá sản phẩm:** gọi `if (code_in_use(code))` → trả `409`. *(Cho phép tạo phiên mới cùng `code` nếu các phiên cũ đều `ST_CANCELLED` hoặc `ST_ENDED` với `RES_NO_BID`/`RES_REJECTED`/`RES_INTERRUPTED` — mỗi phiên giữ bản sao thông tin SP riêng.)*<br>• Kiểm tra dung lượng `g_session_count < MAX_SESSIONS` → `500`<br>• Transaction `db_begin()`: tạo `Session` (`id=0`, `status=ST_UPCOMING`, `result=RES_NONE`, `end_ms = start_ms + SESSION_DUR_MS`, `price=0`, `leader_id=-1`, `winner_id=-1`), `db_save_session(s)`, `db_log(s->id, now_epoch, "CREATE", u->id, u->username, detail)`, `db_commit()` (lỗi → `db_rollback()` & `500`)<br>• Trả `OK\tCREATE\t<sid>` + log `[LOBBY]` | `400`, `403`, `409`, `500` |
| `CANCEL` | `CANCEL\t<sid>` | • Phải Admin → `403`; tìm `Session *s = find_session(sid)` → `404`<br>• Chỉ cho hủy khi `s->status == ST_UPCOMING` → `409`<br>• Transaction `db_begin()`: đổi `s->status = ST_CANCELLED`, `db_save_session(s)`, `db_log("CANCEL")`; với mọi `Part` của `sid` có `deposit_status == DEP_PAID` đổi sang `DEP_REFUNDED`, `db_save_part()`, `db_log("REFUND")`; `db_commit()`<br>• Đẩy `EVT\tCANCELLED\t<sid>` và `EVT\tREFUND\t<sid>\t<deposit_amount>` cho người đã nộp cọc đang online<br>• Trả `OK\tCANCEL\t<sid>` + log `[LOBBY]` | `400`, `403`, `404`, `409`, `500` |

### 3.2. Sảnh chờ, Cọc & Tra cứu (`LIST`, `DETAIL`, `DEPOSIT`, `HISTORY`, `LOG`)

* **`LIST`**: yêu cầu đăng nhập (`403`). Duyệt `g_sessions[0..g_session_count-1]`, gửi từng dòng:
  `ITEM\tLIST\t<sid>\t<code>\t<name>\t<min_tier>\t<status>\t<result>\t<start_ms>\t<end_ms>\t<start_price>\t<price>\t<deposit>\t<winner_name_or_->\t<now_epoch>`
  rồi `OK\tLIST\t<count>`.
* **`DETAIL\t<sid>`**: yêu cầu đăng nhập (`403`), tìm `s` (`404`). Tra `Part *p = find_part(sid, u->id)` (nếu NULL thì `deposit_status=0`). Trả:
  `OK\tDETAIL\t<sid>\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<status>\t<start_ms>\t<end_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate>\t<deposit>\t<deposit_status>\t<now_epoch>`.
* **`DEPOSIT\t<sid>`**: kiểm tra `u->role == ROLE_USER`, `tier_from_points(u->points) >= s->min_tier`, `!is_locked(u, now_epoch)` (`403`), phiên `ST_UPCOMING` (`409`). Gọi `get_or_create_part(sid, u->id)`; nếu `p->deposit_status == DEP_PAID` → `409`. Gán `DEP_PAID`, `db_begin()` → `db_save_part()` + `db_log("DEPOSIT")` → `db_commit()`. Trả `OK\tDEPOSIT\t<sid>\t<deposit_amount>`.
* **`HISTORY`**: yêu cầu `u->role == ROLE_USER` (`403`). Duyệt `g_parts[]` có `user_id == u->id && deposit_status != DEP_NONE`, gửi (mỗi phiên 1 dòng, không kèm từng lượt giá):
  `ITEM\tHISTORY\t<sid>\t<s->name>\t<status>\t<result>\t<final_price>\t<winner_name_or_->\t<deposit_status>`
  (trong đó `final_price = s->price` khi `RES_WON`, ngược lại `0`) rồi `OK\tHISTORY\t<count>`.
* **`LOG\t<sid>`**: **CHỈ Admin** (`u->role != ROLE_ADMIN` → `403`), tìm `s` (`404`), gọi thẳng `db_send_logs(sid, c->fd)`!

### 3.3. `tick_lobby(long long now_epoch)`
* Duyệt `g_sessions[0..g_session_count-1]` có `s->status == ST_UPCOMING`:
  1. **Nhắc lịch sớm (5 phút / 30s ở `DEMO_MODE`):** nếu `!s->reminded && s->start_ms - now_epoch <= REMIND_BEFORE_MS && now_epoch < s->start_ms`:
     * Đặt `s->reminded = 1`, `db_save_session(s)`.
     * Gửi `EVT\tREMIND\t<sid>\t<start_ms>\t<now_epoch>` **1 lần cho mọi user đã đăng nhập đang kết nối** (không cần đăng ký, không gửi bù cho người đăng nhập sau).
     * Log `[LOBBY] REMIND sid=%d`.
  2. **Tự động mở phiên:** nếu `now_epoch >= s->start_ms`:
     * `db_begin()` → `s->status = ST_ACTIVE`, **`s->end_ms = now_epoch + SESSION_DUR_MS`** *(kể cả khi server tắt qua giờ mở vẫn đủ thời lượng)*, `s->price = 0`, `s->leader_id = -1`, `db_save_session(s)`, `db_log(s->id, now_epoch, "OPENED", -1, "-", "")`, `db_commit()`.
     * Log `[LOBBY] OPENED sid=%d end_ms=%lld`. *(Không phát sự kiện mở phiên — người dùng thấy qua `LIST`/`DETAIL`.)*

---

## 4. Cơ chế thiết lập kết nối mạng LAN nhiều client & Kiểm thử Wireshark

* **Chuẩn bị mạng & firewall:** tránh Wi-Fi bật *AP Isolation* (dùng Personal Hotspot điện thoại / router riêng). Lấy IPv4 LAN máy server từ dòng `[BOOT] ... lan=...` (hoặc `hostname -I` / `ipconfig getifaddr en0`). Mở cổng `5500/tcp` (`sudo ufw allow 5500/tcp` trên Ubuntu hoặc System Settings → Firewall trên macOS). Từ mỗi máy client chạy `ping -c 3 <SERVER_LAN_IP>` và `nc -vz <SERVER_LAN_IP> 5500`.
* **4 Display Filter Wireshark** (chọn đúng card LAN `en0` / `wlan0` / `eth0`, không chọn `lo`):
  1. `tcp.port == 5500`
  2. `tcp.port == 5500 && tcp.len > 0`
  3. `ip.addr == <CLIENT_LAN_IP> && tcp.port == 5500`
  4. `tcp.port == 5500 && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)`
* **Kịch bản nghiệm thu 6 bước:**
  1. Thông mạng `ping` + `nc -vz` từ mọi máy client.
  2. Bật Wireshark + `./auction_server 5500 -v` (xác nhận `[BOOT]` & `[DB]`).
  3. Đa client (≥ 2 máy vật lý) chạy đủ luồng: `CREATE` → `DEPOSIT` → `REMIND` → `JOIN` → `BID`/`OUTBID`/gia hạn → `ENDED`/`WIN` → `CONFIRM`/`REJECT`.
  4. Kiểm thử tải đồng thời: nhiều client gửi `JOIN`/`BID` liên tiếp trong 1 phòng → 1 lệnh thắng, lệnh giá cũ nhận `ERR 422` kèm giá tối thiểu mới.
  5. Ngắt Wi-Fi 1 máy đang dẫn đầu > 30s → server idle timeout nhưng giữ giá; bật lại & `LOGIN` → GUI tự gửi `JOIN <room_id>` hoặc nhận `EVT WIN`.
  6. Đối chiếu **Wireshark (`Follow → TCP Stream`)** ↔ `logs/server_*.log` & `logs/client_*_pid*.log` ↔ `sqlite3 data/auction.db "SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;"`.

---

## 5. Đợt 2 — Phần GUI riêng của Trung

* Khung cửa sổ chính + ô nhập **Server IP / Hostname** và **Port** (không hardcode `127.0.0.1`).
* Tính `clock_offset_ms = server_time_ms - local_now_ms` để đếm ngược đồng bộ trên nhiều máy LAN.
* Màn hình **Sảnh chờ** (nhóm trạng thái, lọc theo hạng Thường/VIP, tìm theo tên hoặc mã SP), **Chi tiết sản phẩm** (ảnh `assets/` hoặc URL kèm ảnh dự phòng, nút Nộp cọc / Vào phòng), **Admin tạo/hủy phiên**, **Lịch sử của tôi**, **Nhật ký phiên (chỉ Admin)**.

---

## 6. Kịch bản tự kiểm thử độc lập

1. **Test `auction_client` độc lập bằng `nc -l 5500`:**
   * Chạy `./auction_client 127.0.0.1 5500 -v`.
   * Xác nhận `stdout` chỉ có dòng từ server; `PONG` bị nuốt; log `[CLIENT]` chỉ ở `stderr` và `logs/client_*_pid*.log`.
   * Đợi 10–12s → `nc -l` nhận `PING`. Không trả `PONG` quá 30s → client tự thoát mã `2`.
2. **Test `lobby.c` sau khi ghép `server_main.c` + `auth.c`:**
   * `CREATE` sai `min_tier` (`>1`), `step * 10 < start_price`, `buy_price` ngoài `[5x, 10x]`, `deposit_rate` ngoài `20..30`, `start_price > MAX_PRICE` → đều trả `400`.
   * `CREATE` hợp lệ → kiểm tra `deposit_amount = (start_price * deposit_rate + 50) / 100`.
   * `CANCEL` → tạo lại cùng `code` phải thành công và tạo `sid` mới (giữ nguyên dữ liệu phiên đã hủy).
   * User gọi `LOG <sid>` → phải trả `403`.
   * User hạng thấp (`TIER_THUONG` vào phòng `TIER_VIP`) hoặc đang bị khóa gọi `DEPOSIT` → `403`.
   * Chờ đến giờ `start_ms` (`DEMO_MODE`) → `tick_lobby()` phát `EVT REMIND` trước 30s cho mọi client đang đăng nhập và tự mở phiên với `end_ms = now_epoch + SESSION_DUR_MS`.
