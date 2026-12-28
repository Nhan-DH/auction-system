# Tài liệu chi tiết phần phụ trách — Trịnh Đức Trung (20235854)

> **Tài liệu liên quan:**
> - Luồng chung toàn hệ thống: [tai-lieu-luong-he-thong-chung.md](tai-lieu-luong-he-thong-chung.md)
> - Ánh xạ HW của Trung: [mapping-hw-trung.md](mapping-hw-trung.md) *(chỉ HW của Trung, KHÔNG dùng `HW7`/`HW8`)*

## Phạm vi file sở hữu
- Mạng LAN & Wireshark: `scripts/lan-check.sh`
- Lõi Client C: `src/client/client.c`
- Module Sảnh chờ / Quản trị phiên / Quyền phòng: `src/server/lobby.c`
- Kiểm thử E2E: `tests/test_e2e.py`
- GUI Sảnh chờ / Admin / API helper: `gui/static/views-lobby.js`, `gui/static/views-admin.js`, `gui/static/api.js`

---

## Phần A — Cơ chế thiết lập mạng LAN nhiều client & Kiểm chứng Wireshark

### 1. Luồng nghiệp vụ
- Cho phép **nhiều máy cá nhân / nhiều client kết nối đồng thời trên cùng mạng LAN** (tối thiểu 2 máy vật lý khi demo), có thể kiểm chứng toàn bộ gói tin hai chiều bằng Wireshark.

### 2. Luồng hệ thống
- Server bind `0.0.0.0:<port>` và in IPv4 LAN lúc khởi động.
- Máy client nhập `<SERVER_LAN_IP> <port>`, có thể kiểm tra thông mạng trước bằng ICMP `ping` và TCP probe `nc -vz`.
- Wireshark bắt gói trên **card mạng LAN thật** (`en0`/`wlan0`/`eth0`, không phải `lo`), lọc theo 4 Display Filter và đối chiếu 3 nguồn: Wireshark ↔ `logs/run_*/` ↔ `auction_logs` SQLite.

### 3. Luồng trong code (`scripts/lan-check.sh`)
- `show_lan_ips()` (`lan-check.sh:14`): macOS dùng `ipconfig getifaddr en0/en1/en2`; Ubuntu dùng `ip -4 -o addr show scope global`.
- Mode `server [port]`: in IPv4 LAN, lệnh mở firewall (`ufw allow <port>/tcp` trên Ubuntu), lệnh chạy server `make demo && ./auction_server <port> -v`, 4 filter Wireshark chuẩn và câu SQL đối chiếu.
- Mode `client <server_lan_ip> [port]`: chạy `ping -c 3` (cảnh báo nếu bị chặn ICMP) rồi `nc -vz -w 3` kiểm tra thông cổng TCP thực tế.

---

## Phần B — Lõi mạng Client C (`src/client/client.c`)

### 1. Luồng nghiệp vụ
- Làm cầu nối mạng TCP bền vững giữa giao diện GUI (hoặc terminal) và `auction_server`.
- Tự duy trì kết nối bằng `PING` mỗi 10 giây; nếu máy chủ im lặng > 30 giây hoặc rớt mạng thì tự thoát mã `2` để GUI thông báo cho người dùng.
- Tuyệt đối giữ sạch `stdout` cho pipe GUI (không in log debug lẫn vào phản hồi giao thức).

### 2. Luồng hệ thống (Mermaid)

```mermaid
flowchart TD
    A["./auction_client &lt;host&gt; &lt;port&gt; [-v]"] --> B["signal(SIGPIPE, SIG_IGN) + sigaction(SIGINT/SIGTERM)<br/>setvbuf(stdout, _IOLBF) + log_init_client(host, port)"]
    B --> C["connect_to_server(): inet_pton -> fallback getaddrinfo<br/>alarm(5) với sigaction KHONG SA_RESTART"]
    C -->|Lỗi / Timeout| Z1["Ghi stderr + log file -> thoát mã 1"]
    C -->|Thành công| D["TCP_NODELAY + SO_SNDTIMEO=300ms<br/>Ghi log [CLIENT] connected ..."]
    D --> E["Vòng select() 200ms trên {STDIN_FILENO, sockfd}"]
    E --> F{"now_mono - last_ping >= 10s?"}
    F -->|Có| F1["send_line('PING') + log_heartbeat('TX PING')"]
    F -->|Không| G{"now_mono - last_rx > 30s?"}
    G -->|Có| Z2["Timeout -> thoát mã 2"]
    G -->|Không| H{"FD_ISSET?"}
    H -->|sockfd| H1["handle_sock_readable(): memchr/memmove<br/>PONG -> log_heartbeat + nuốt<br/>Dòng khác -> stdout + fflush"]
    H -->|STDIN_FILENO| H2["handle_stdin_readable(): đọc lệnh<br/>clean_cr() giữ \\t -> send_line(sockfd)<br/>log_tx_verbose() che pass=***"]
    H1 --> E
    H2 --> E
```

### 3. Luồng trong code (`src/client/client.c`)
- `on_stop_signal()` (`client.c:39`) & `on_alarm()` (`client.c:44`): dùng `volatile sig_atomic_t` an toàn signal.
- `clean_cr()` (`client.c:50`): đổi `\r` lẻ thành `' '` nhưng **giữ nguyên `\t`** phân tách cột giao thức.
- `log_tx_verbose()` (`client.c:57`): nếu `-v`, che mật khẩu cho `REGISTER\t`, `LOGIN\t`, `PASSWD\t` thành `pass=***`.
- `connect_to_server()` (`client.c:71`): ưu tiên `inet_pton(AF_INET, ...)`, fallback `getaddrinfo(AF_INET, SOCK_STREAM)`, kiểm tra `fd < FD_SETSIZE`, đăng ký `SIGALRM` với **`sa_flags = 0` (KHÔNG `SA_RESTART`)** để `alarm(5)` ngắt `connect()` treo trên mạng LAN, bật `TCP_NODELAY` và `SO_SNDTIMEO = 300ms`.
- `handle_sock_readable()` (`client.c:143`): ghép dòng TCP bằng `memchr()` + `memmove()`, chặn tràn dòng (`IN_BUF_SIZE`), **`PONG` được nuốt và ghi vào `log_heartbeat()`**, các dòng `OK`/`ERR`/`ITEM`/`EVT` xuất nguyên bản ra `stdout` + `fflush`.
- `handle_stdin_readable()` (`client.c:199`): trả `1` khi EOF (đóng sạch mã `0`), cờ `dropping` bỏ trọn dòng quá dài khi tràn `IN_BUF_SIZE`.
- `main()` (`client.c:252`): parse `<host_or_ip> <port> [-v]`, gọi `log_init_client(argv[1], port, verbose)` (**mọi log chỉ ghi `stderr` + tệp log**), chạy vòng `select()` 200ms theo dõi `PING` 10s và timeout 30s (`exit_code = 2`).

---

## Phần C — 5 hàm dẫn xuất trạng thái & kiểm soát quyền (`src/server/lobby.c:22-63`)

### 1. Luồng nghiệp vụ
- Tránh lưu thừa các cột dễ lệch dữ liệu trong SQLite (như `tier`, `locked`, `can_bid`). Mọi quyền đều được tính lại trực tiếp từ nguồn sự thật duy nhất ngay lúc kiểm tra.

### 2. Luồng hệ thống & Luồng trong code
| Hàm | Dòng | Logic chính xác |
|---|---|---|
| `tier_from_points(pts)` | `lobby.c:22` | `pts >= VIP_POINTS (50.000.000)` → `TIER_VIP`, ngược lại `TIER_THUONG`. |
| `is_locked(u, now_epoch)` | `lobby.c:26` | `u && now_epoch < u->lock_until_ms`. |
| `has_pending_confirm(uid)` | `lobby.c:30` | Duyệt `g_sessions[]` tìm phiên `ST_PENDING && winner_id == uid`. |
| `buy_now_avail(s)` | `lobby.c:40` | `s && s->status == ST_ACTIVE && s->buy_price > 0 && (s->leader_id < 0 || s->price < s->buy_price)`. |
| `can_bid(uid, sid, now_epoch, &reason)` | `lobby.c:46` | Kiểm tra theo thứ tự: tồn tại user/session → `ROLE_USER` → đủ `min_tier` → `!is_locked` → `!has_pending_confirm` → có `Part` với `DEP_PAID`. Trả `reason` cụ thể cho `ERR 403`. |

---

## Phần D — Quản trị phiên: `CREATE`, Tái đấu giá & `CANCEL` (`src/server/lobby.c`)

### 1. Luồng nghiệp vụ
- Admin tạo từng phiên gắn liền thông tin sản phẩm, giá, tỷ lệ cọc 20–30%, lịch mở trong tương lai.
- Phiên không có chức năng sửa: muốn đổi thông tin thì hủy phiên (chỉ khi `ST_UPCOMING`) rồi tạo lại.
- Khi hủy, hoàn cọc mô phỏng cho mọi người đã nộp và cho phép dùng lại mã sản phẩm đó.

### 2. Luồng hệ thống
- `CREATE` và `CANCEL` đều bọc transaction SQLite (`db_begin()` → `db_save_*()` → `db_log()` → `db_commit()`, lỗi thì `db_rollback()` và khôi phục trạng thái RAM).
- Gửi thông báo `EVT CANCELLED` + `EVT REFUND` chỉ thực hiện **sau khi `db_commit()` thành công**.

### 3. Luồng trong code (`src/server/lobby.c`)
- **`cmd_create()` (`lobby.c:142`):**
  1. `require_admin()` (`403`).
  2. `split_args()` bắt buộc đúng **12 cột** (`400`).
  3. Parse số: `min_tier ∈ [0,1]`, `start_ms`, `start_price`, `step`, `buy_price`, `deposit_rate ∈ [20,30]`.
  4. Ràng buộc: `start_ms > now_epoch`, `0 < start_price ≤ MAX_PRICE`, `step > 0 && step <= MAX_PRICE && step * 10 >= start_price`, `buy_price == 0 || (5*start_price <= buy_price <= 10*start_price)`.
  5. `copy_clean_checked()` kiểm tra rỗng/tràn buffer (`code`, `name`, `condition`, `origin` bắt buộc; `image`, `rules` tùy chọn).
  6. `code_in_use(tmp.code)` → `409` nếu mã SP đang ở phiên mở hoặc đã bán (`RES_WON`).
  7. Tính cọc số nguyên: `deposit_amount = (start_price * deposit_rate + 50) / 100`. Gán `status = ST_UPCOMING`, **`end_ms = 0`**, `leader_id = -1`.
  8. Backup `old_sess_count`, transaction `db_save_session()` + `db_log("CREATE")`; rollback nếu lỗi. Trả `OK CREATE <sid>`.
- **`cmd_cancel()` (`lobby.c:252`):**
  1. `require_admin()`, đúng 1 cột `sid`, `find_sid_or_fail()`.
  2. Chỉ cho hủy khi `status == ST_UPCOMING` (`409`).
  3. Transaction: `ST_CANCELLED`, `db_log("CANCEL")`, lặp `g_parts[]` đổi `DEP_PAID` → `DEP_REFUNDED` kèm `db_save_part()` + `db_log("REFUND")`.
  4. Rollback khôi phục cả `*s` và mọi `Part` đã sửa nếu lỗi.
  5. Trả `OK CANCEL <sid>`, gửi `EVT CANCELLED` + `EVT REFUND` tới các user được hoàn đang online.

---

## Phần E — Sảnh chờ, Chi tiết, Nhắc lịch & Tự mở phiên (`src/server/lobby.c`)

### 1. Luồng nghiệp vụ
- User/Admin xem danh sách và chi tiết sản phẩm kèm đếm ngược đồng bộ theo đồng hồ server.
- Trước giờ mở 5 phút (30s `DEMO_MODE`), hệ thống gửi 1 thông báo nhắc tới mọi **User (`ROLE_USER`) đang kết nối** (không gửi Admin, không gửi bù).
- Đúng giờ mở, phiên tự chuyển sang `Đang đấu giá` với thời lượng trọn vẹn tính từ lúc mở.

### 2. Luồng trong code (`src/server/lobby.c`)
- **`cmd_list()` (`lobby.c:327`):** `require_login()`, không tham số dư (`400`), duyệt `g_sessions[]` gửi `ITEM LIST` (13 trường: `sid`, `code`, `name`, `min_tier`, `status`, `result`, `start_ms`, `end_ms`, `start_price`, `cur_price` [= `0` khi `leader_id < 0`], `deposit_amount`, `winner_name`, `now_epoch`) + `OK LIST <count>`.
- **`cmd_detail()` (`lobby.c:357`):** `require_login()`, 1 cột `sid`, tra `Part` của chính người gọi để lấy `deposit_status`, trả `OK DETAIL` (18 trường kèm `now_epoch`).
- **`tick_lobby(now_epoch)` (`lobby.c:507`):**
  - Duyệt mọi phiên `ST_UPCOMING`:
    - **Nhắc lịch:** `!reminded && start_ms - now_epoch <= REMIND_BEFORE_MS && now_epoch < start_ms` → đặt `reminded = 1`, `db_save_session(s)`; lặp `g_users[]`, **chỉ gửi `EVT REMIND` nếu `role == ROLE_USER && conn_idx >= 0`**.
    - **Tự mở phiên:** `now_epoch >= start_ms` → backup `s_bak`, transaction đổi `ST_ACTIVE`, gán **`end_ms = now_epoch + SESSION_DUR_MS`**, reset `price = 0`, `leader_id = -1`, `winner_id = -1`, `confirm_deadline_ms = 0`, gọi `db_save_session()` + `db_log("OPENED")` (không phát `EVT OPENED`).

---

## Phần F — Tiền cọc mô phỏng, Lịch sử & Nhật ký Admin (`src/server/lobby.c`)

- **`cmd_deposit()` (`lobby.c:384`):**
  - `require_user_role()` (chặn Admin `403`).
  - Kiểm tra `ST_UPCOMING` (`409`), `tier_from_points >= min_tier` (`403`), `!is_locked` (`403`), chưa có `DEP_PAID` (`409`).
  - `get_or_create_part()`, đặt `DEP_PAID`, transaction `db_save_part()` + `db_log("DEPOSIT")`; lỗi thì rollback (`g_part_count = old_part_count` nếu là slot mới). Trả `OK DEPOSIT <sid> <deposit_amount>`.
- **`cmd_history()` (`lobby.c:445`):** `require_user_role()`, không tham số dư, duyệt `g_parts[]` theo `user_id` (`deposit_status != DEP_NONE`), gửi `ITEM HISTORY` (1 dòng/phiên, `final_price = (result == RES_WON) ? price : 0`, không kèm từng lượt giá).
- **`cmd_log()` (`lobby.c:477`):** `require_admin()`, 1 cột `sid`, gọi thẳng `db_send_logs(s->id, c->fd)` của tầng DB.
- **`handle_lobby_cmd()` (`lobby.c:495`):** định tuyến 7 lệnh sảnh chờ (`CREATE`, `CANCEL`, `LIST`, `DETAIL`, `DEPOSIT`, `HISTORY`, `LOG`).

---

## Phần G — Kiểm thử E2E (`tests/test_e2e.py`) & GUI Sảnh chờ / Admin

- **`tests/test_e2e.py`:**
  - `test_client_stdout_purity()` (`test_e2e.py:127`): xác nhận `auction_client` nuốt `PONG`, không in log ra `stdout`, trả mã `0` khi stdin EOF và mã `2` khi server đóng.
  - `test_full_flow()` (`test_e2e.py:150`): kiểm thử đủ `REGISTER`/`LOGIN`/`KICKED`, `PROFILE`/`UPDATE`/`PASSWD`, `CREATE` validation + làm tròn cọc `251 đ`, `CANCEL` hoàn cọc + tái sử dụng mã SP, `EVT REMIND` **chỉ gửi `alice`/`bob` và KHÔNG gửi `admin`**, không phát `EVT OPENED`, `JOIN` idempotent/auto-switch/`409`, `BID`/`422`/`OUTBID`/`UNDO 400`, `BUYNOW`+`CONFIRM` lên VIP (`EVT TIER`), 2× `REJECT` → `LOCK` không trừ điểm, `LOG` Admin-only, SQLite chỉ có 4 bảng (không có `items`).
- **GUI (`gui/static/api.js`, `views-lobby.js`, `views-admin.js`):**
  - `api.js`: `syncServerTime()`/`serverNow()` đồng bộ đồng hồ; `parseListItem()`/`parseDetail()` đúng chỉ số cột từ `lobby.c`; bộ SVG icon, `confirmDialog()`, `toast()`.
  - `views-lobby.js`: lọc trạng thái/hạng/tìm kiếm, gắn `data-upcoming-sid` để `main.js` tự refresh khi phiên mở, modal `DETAIL` + xác nhận nộp cọc 2 bước, bảng `HISTORY`, nút `Hủy phiên` có xác nhận.
  - `views-admin.js`: form `CREATE` đủ 12 trường + chọn ảnh mẫu `assets/` + xem trước + tính sẵn cọc số nguyên `(start_price * rate + 50) / 100` + preset thời gian mở; bảng `USERS`; modal `LOG <sid>`.

---

## Phần H — Checklist câu hỏi bảo vệ thường gặp (Trung)
1. *Vì sao `client.c` phải đăng ký `SIGALRM` bằng `sigaction` với `sa_flags = 0`?* → Nếu dùng `signal()` mặc định trên glibc (có `SA_RESTART`), `connect()` bị treo trên mạng LAN sẽ tự restart thay vì trả `EINTR` sau 5s.
2. *Làm sao Wireshark bắt được gói tin khi có GUI Web?* → GUI **không** nối TCP tới server; mỗi tab spawn `./auction_client` C qua pipe, nên gói tin giữa `auction_client` và `auction_server` vẫn là TCP IPv4 plaintext chuẩn.
3. *Vì sao kiểm tra bước giá dùng `step * 10 >= start_price` thay vì `step >= start_price / 10`?* → Tránh sai số làm tròn chia nguyên (vd `start_price = 1002` → `1002/10 = 100`, nhưng `100 * 10 = 1000 < 1002`).
4. *Làm sao đồng bộ đồng hồ đếm ngược giữa nhiều máy LAN lệch giờ?* → Server luôn đính kèm `server_time_ms` trong `LIST`/`DETAIL`/`ROOM`/`REMIND`/`WARN`/`WIN`; client tính `clockOffsetMs = server_time_ms - Date.now()`.
5. *Khi `tick_lobby()` mở phiên sau lúc server bị trễ, `end_ms` tính thế nào?* → Gán `now_epoch + SESSION_DUR_MS` để phiên luôn đủ thời lượng đấu giá.
