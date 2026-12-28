# Tài liệu dùng chung: Luồng hoạt động & Logic toàn hệ thống (Nhóm 11)

> **Mục đích:** Tài liệu hợp nhất **dành cho cả 3 thành viên** (Đỗ Hồng Nhân, Trịnh Đức Trung, Nguyễn Khắc Thanh Liêm), mô tả đúng theo **mã nguồn thực tế hiện tại** (bản rút gọn: **4 bảng SQLite**, **2 hạng Thường/VIP**, không hoàn tác giá, không đăng ký nhắc lịch, không trừ điểm/hạ hạng, không dùng `HW7`/`HW8`).
> **Tài liệu riêng từng người:**
> - [tai-lieu-chi-tiet-nhan.md](tai-lieu-chi-tiet-nhan.md) — Đỗ Hồng Nhân (20235797)
> - [tai-lieu-chi-tiet-trung.md](tai-lieu-chi-tiet-trung.md) — Trịnh Đức Trung (20235854)
> - [tai-lieu-chi-tiet-liem.md](tai-lieu-chi-tiet-liem.md) — Nguyễn Khắc Thanh Liêm (20235764)

---

## 1. Kiến trúc 4 tầng & Luồng dữ liệu đầu-cuối

```mermaid
flowchart LR
    B["Trình duyệt (GUI SPA)<br/>gui/static/*.js + index.html"]
    G["HTTP + SSE Bridge<br/>gui/app.py + gui/bridge.py"]
    C["auction_client (C)<br/>src/client/client.c"]
    S["auction_server (C)<br/>src/server/*.c (1 luồng select 200ms)"]
    DB[("SQLite 3 WAL<br/>data/auction.db (4 bảng)")]
    LOG[("Log theo run<br/>logs/run_&lt;ts&gt;_port&lt;port&gt;/")]

    B <-->|"POST /api/cmd, SSE /api/events<br/>(Last-Event-ID)"| G
    G <-->|"Pipe cục bộ stdin/stdout<br/>(dòng UTF-8, PONG bị nuốt)"| C
    C <-->|"TCP IPv4 plaintext qua LAN<br/>(\\t phân tách, \\n kết thúc)"| S
    S <-->|"Write-Through + Transaction<br/>(BEGIN IMMEDIATE / COMMIT)"| DB
    S --> LOG
    C -->|"stderr + client_*.log"| LOG
```

### 1.1. Hai đồng hồ tách biệt & đồng bộ thời gian
- **`now_epoch_ms()` (`CLOCK_REALTIME`, `src/common/net.c:52`):** dùng cho mọi mốc nghiệp vụ (`start_ms`, `end_ms`, `confirm_deadline_ms`, `lock_until_ms`), lưu vào SQLite và gửi kèm `server_time_ms` xuống client để mọi máy LAN hiển thị cùng 1 đồng hồ đếm ngược.
- **`now_mono_ms()` (`CLOCK_MONOTONIC`, `src/common/net.c:59`):** dùng cho `Conn.last_seen_ms`, chu kỳ `PING` 10s và `IDLE_TIMEOUT_MS` 30s — miễn nhiễm khi NTP chỉnh giờ hệ thống.
- **Đồng bộ phía GUI (`gui/static/api.js:68`):** mỗi khi nhận `LIST`, `DETAIL`, `ROOM`, `REMIND`, `WARN`, `WIN`, GUI tính `clockOffsetMs = server_time_ms - Date.now()` và luôn đếm ngược theo `serverNow() = Date.now() + clockOffsetMs`.

### 1.2. Tham số `PROD` vs `DEMO_MODE` (`src/common/common.h:15-42`)

| Tham số | `PROD` (`make`) | `DEMO_MODE` (`make demo`) |
|---|---|---|
| `SESSION_DUR_MS` (thời lượng phiên) | 60 phút | 2 phút |
| `REMIND_BEFORE_MS` (nhắc trước giờ mở) | 5 phút | 30 giây |
| `CONFIRM_WIN_MS` (hạn xác nhận giải) | 120 phút | 60 giây |
| `LOCK_DUR_MS` (thời gian khóa vi phạm) | 24 giờ | 60 giây |
| `WARN_BEFORE_MS` (cảnh báo cuối phiên) | 15 giây | 15 giây |
| `EXTEND_STEP_MS` / `MAX_EXTENSIONS` | +15 giây / tối đa 5 lần | +15 giây / tối đa 5 lần |
| `PING_INTERVAL_MS` / `IDLE_TIMEOUT_MS` | 10 giây / 30 giây | 10 giây / 30 giây |
| `VIOLATION_LIMIT` | 2 điểm vi phạm | 2 điểm vi phạm |
| `VIP_POINTS` | 50.000.000 điểm | 50.000.000 điểm |
| `MAX_CLIENTS` / `LISTEN_BACKLOG` | 1000 (`< FD_SETSIZE`) / 256 | 1000 (`< FD_SETSIZE`) / 256 |

---

## 2. Vòng đời tiến trình máy chủ (`src/server/server_main.c`)

1. **Khởi động (`main:247`):**
   - Kiểm tra `<port> [db_path] [-v]`.
   - Bỏ qua `SIGPIPE`, đăng ký `sigaction(SIGINT/SIGTERM, stop_server)` đặt cờ `g_server_running = 0`.
   - `log_init_server(port, verbose)` → tạo `logs/run_YYYYMMDD_HHMMSS_port<port>/` + `clients/` + `01_server_events.log` + cập nhật `logs/.current_run_port<port>` và symlink `logs/latest`.
   - `db_init(db_path, now_epoch_ms())` → mở SQLite WAL, tạo 4 bảng/index, `load_all_tables()`, `seed_default_admin()` (`admin`/`admin123` nếu chưa có Admin), `recover_interrupted()`.
   - Tạo `listenfd` (`SO_REUSEADDR`, bind `0.0.0.0:<port>`, `ioctl(FIONBIO)`, `listen(256)`), kiểm tra `listenfd < FD_SETSIZE`.
   - In IPv4 LAN qua `print_lan_ips()` trong dòng log `[BOOT]`.
2. **Vòng lặp đơn luồng `select()` timeout 200ms (`server_main.c:354-396`):**
   - Nạp lại `rfds` và `timeval = {0, 200000}` mỗi vòng.
   - Khi `select()` trả về (kể cả timeout `n == 0`), chạy **đúng thứ tự ưu tiên**:
     1. `tick_idle(now_mono)` — ngắt kết nối im lặng `> 30s` (giữ `room_id`, `leader_id`).
     2. `tick_lobby(now_epoch)` — phát `EVT REMIND` cho `ROLE_USER` online, tự mở phiên `ST_UPCOMING` → `ST_ACTIVE`.
     3. `tick_auction(now_epoch)` — phát `EVT WARN` 15s cuối, đóng phiên hết giờ `ST_ACTIVE`, xử lý quá hạn `ST_PENDING`.
   - Nếu `n > 0`:
     4. Duyệt `g_conns[]` có `FD_ISSET` → `on_readable()` đọc TCP, tách dòng `\n` bằng `memchr()`/`memmove()`, gọi `dispatch_line()` tuần tự (**không race condition giữa `BID` và `BUYNOW`**).
     5. Nếu `listenfd` sẵn sàng → `accept_client()` chấp nhận hết hàng đợi non-blocking, tắt `FIONBIO` trên `conn_fd`, đặt `SO_SNDTIMEO = 300ms` + `TCP_NODELAY`.
3. **Thoát sạch (`server_main.c:398-406`):**
   - Đóng toàn bộ socket client (`reason=server_shutdown`), đóng `listenfd`, gọi `db_close()` (đảm bảo checkpoint SQLite WAL sạch) và `log_close()`.

---

## 3. Máy trạng thái nghiệp vụ cốt lõi

### 3.1. Vòng đời phiên đấu giá (`SessionStatus` & `SessionResult`)

```mermaid
stateDiagram-v2
    [*] --> ST_UPCOMING: "CREATE (Admin)"
    ST_UPCOMING --> ST_CANCELLED: "CANCEL (Admin)"
    ST_UPCOMING --> ST_ACTIVE: "tick_lobby (now >= start_ms)"
    ST_ACTIVE --> ST_ENDED: "Hết giờ, không có lượt giá (RES_NO_BID)"
    ST_ACTIVE --> ST_ENDED: "Server restart (RES_INTERRUPTED)"
    ST_ACTIVE --> ST_PENDING: "Hết giờ có giá / BUYNOW (RES_WON)"
    ST_PENDING --> ST_ENDED: "CONFIRM (RES_WON)"
    ST_PENDING --> ST_ENDED: "REJECT / TIMEOUT (RES_REJECTED)"
    ST_CANCELLED --> [*]
    ST_ENDED --> [*]
```

### 3.2. Vòng đời tiền cọc mô phỏng (`DepositStatus` trên `participants`)

```mermaid
stateDiagram-v2
    [*] --> DEP_NONE
    DEP_NONE --> DEP_PAID: "DEPOSIT (ST_UPCOMING)"
    DEP_PAID --> DEP_REFUNDED: "CANCEL / Người thua khi close_auction / RES_NO_BID / RES_INTERRUPTED"
    DEP_PAID --> DEP_DEDUCTED: "Người thắng CONFIRM"
    DEP_PAID --> DEP_FORFEITED: "Người thắng REJECT / TIMEOUT"
```

---

## 4. Logic chi tiết từng trường hợp theo 9 nhóm nghiệp vụ

### NV1. Tài khoản, đăng nhập 1 phiên & hồ sơ (`src/server/auth.c`)

| Lệnh | Điều kiện & Luồng xử lý chính | Trường hợp biên / Mã lỗi |
|---|---|---|
| `REGISTER` | Chưa login, đủ 4 cột (`user`, `pass`, `phone`, `email`). `valid_username` (3–31 ký tự chữ/số/`_`), mật khẩu `6..128` ký tự, SĐT/email không trùng. Băm `salt16$sha256` bằng OpenSSL EVP (`hash_password`), ghi DB & RAM. | Đã login → `409`; sai tham số/format → `400`; trùng user/phone/email → `409`; đầy `MAX_USERS` hoặc lỗi DB → `500`. |
| `LOGIN` | Chưa login, đủ 2 cột (`user`, `pass`). Tra `find_user_by_name` + `verify_password` (constant-time `CRYPTO_memcmp`). Nếu tài khoản đang online ở `conn` cũ → gửi `EVT KICKED` và ngắt `conn` cũ. Kiểm tra `room_id`: nếu phiên không còn `ST_ACTIVE` thì reset `room_id = -1`. Trả `OK LOGIN` rồi đẩy lại `EVT ROOM` (nếu còn phòng) và `EVT WIN` (mọi phiên `ST_PENDING` user đang thắng). | Đã login → `409`; sai user/pass → `401`. **Không tự login lại ở GUI khi nhận `EVT KICKED`.** |
| `LOGOUT` | Phải login, **không có tham số dư**. Đặt `room_id = -1`, `conn_idx = -1`, `c->user_id = -1`. **Giữ nguyên `Session.leader_id`** nếu user đang dẫn đầu giá. | Chưa login → `403`; dư tham số → `400`. |
| `PROFILE` | Phải login, không tham số dư. Trả thông tin tài khoản hiện tại + `tier`, `points`, `violations`, `lock_until_ms`. | Chưa login → `403`; dư tham số → `400`. |
| `UPDATE` | Phải login, 2 cột (`phone`, `email`). Kiểm tra trùng với tài khoản khác (`id != u->id`), backup struct trước khi `db_save_user()`. | Sai format → `400`; trùng SĐT/email → `409`; lỗi DB → rollback RAM + `500`. |
| `PASSWD` | Phải login, 2 cột (`old`, `new`). Xác minh mật khẩu cũ, kiểm tra độ dài `6..128`, băm salt mới, lưu DB (rollback hash cũ nếu lỗi). | Sai mật khẩu cũ → `401`; ngắn/dài → `400`; lỗi DB → `500`. |
| `USERS` | **Admin-only**, không tham số dư. Gửi `ITEM USERS` cho từng user (kèm `online` 0/1) rồi `OK USERS <count>`. | Không phải Admin → `403`; dư tham số → `400`. |

### NV2. Tạo phiên, tái đấu giá & hủy phiên (`src/server/lobby.c`)
- **`CREATE` (12 cột, Admin-only):**
  - Ràng buộc số: `min_tier ∈ {0,1}`, `start_ms > now_epoch`, `0 < start_price ≤ MAX_PRICE (1.000 tỷ)`, `step > 0 && step * 10 >= start_price` (số nguyên, tránh chia float), `buy_price == 0 || (5 * start_price <= buy_price <= 10 * start_price)`, `deposit_rate ∈ [20, 30]`.
  - Tiền cọc cố định làm tròn số nguyên: `deposit_amount = (start_price * deposit_rate + 50) / 100`.
  - Chuỗi: `code`, `name`, `condition`, `origin` bắt buộc không rỗng; `image`, `rules` có thể rỗng; đổi `\t/\r/\n` thành `' '`.
  - **Tái sử dụng mã SP (`code_in_use`, `state.c:40`):** chỉ trả `409` nếu `code` đang gắn với phiên `ST_UPCOMING` / `ST_ACTIVE` / `ST_PENDING` hoặc `ST_ENDED` có `RES_WON`. Nếu phiên cũ `ST_CANCELLED` hoặc `RES_NO_BID`/`RES_REJECTED`/`RES_INTERRUPTED` thì được tạo phiên mới bình thường.
  - Khi tạo, `end_ms = 0` (chỉ gán `now_epoch + SESSION_DUR_MS` lúc phiên mở thật sự). Bọc `db_begin()` → `db_save_session()` → `db_log("CREATE")` → `db_commit()` (lỗi thì rollback + trả lại `g_session_count`).
- **`CANCEL` (Admin-only):**
  - Chỉ hợp lệ khi `status == ST_UPCOMING` (khác → `409`).
  - Trong 1 transaction: đổi `ST_CANCELLED`, ghi `CANCEL`, chuyển mọi `Part` có `DEP_PAID` sang `DEP_REFUNDED` và ghi `REFUND`.
  - Sau commit: gửi `OK CANCEL`, rồi đẩy `EVT CANCELLED` + `EVT REFUND` tới các user đã nộp cọc đang online.

### NV3. Sảnh chờ, nhắc lịch & tự mở phiên (`src/server/lobby.c`)
- **`LIST`:** trả `ITEM LIST` (13 trường, không có `<registered>`) kèm `server_time_ms` để đồng bộ đồng hồ; khi `leader_id < 0` thì `price = 0`.
- **`DETAIL`:** trả đầy đủ metadata sản phẩm nhúng trong `Session`, `deposit_rate`, `deposit_amount`, `deposit_status` của chính người gọi và `server_time_ms`.
- **`tick_lobby(now_epoch)` (`lobby.c:507`):**
  1. **Nhắc lịch (`EVT REMIND`):** với phiên `ST_UPCOMING`, nếu `!reminded && start_ms - now_epoch <= REMIND_BEFORE_MS && now_epoch < start_ms`: đặt `reminded = 1`, lưu DB, chỉ gửi tới các tài khoản **`ROLE_USER` đang online** (**không** gửi Admin, **không** gửi bù cho người đăng nhập sau).
  2. **Tự mở phiên:** khi `now_epoch >= start_ms`: transaction chuyển `ST_ACTIVE`, gán `end_ms = now_epoch + SESSION_DUR_MS`, ghi `db_log("OPENED")` (**không** phát `EVT OPENED`). Trên GUI, `tickCountdowns()` tự gọi lại `LIST` 1 lần sau 1,2s khi đồng hồ `ST_UPCOMING` về `00:00`.

### NV4. Tiền cọc mô phỏng & kiểm soát quyền (`src/server/lobby.c:22-63, 384-443`)
- **`DEPOSIT` (`ROLE_USER`):** chỉ cho phép khi `ST_UPCOMING` (`409` nếu sai trạng thái), `tier_from_points(u->points) >= s->min_tier` (`403` nếu chưa đủ VIP), `!is_locked(u, now_epoch)` (`403` nếu đang khóa), và chưa nộp (`DEP_PAID` → `409`). Lưu `Part.deposit_status = DEP_PAID` + `db_log("DEPOSIT")` trong transaction.
- **5 điều kiện của `can_bid(uid, sid, now_epoch, &reason_out)` (`lobby.c:46`):**
  1. `u->role == ROLE_USER` (Admin chỉ xem)
  2. `tier_from_points(u->points) >= s->min_tier` (`Thường` < 50M, `VIP` ≥ 50M)
  3. `!is_locked(u, now_epoch)` (`now_epoch >= u->lock_until_ms`)
  4. `!has_pending_confirm(uid)` (không vướng phiên `ST_PENDING` chờ xác nhận)
  5. Có `Part` với `deposit_status == DEP_PAID`
- Thiếu bất kỳ điều kiện nào → vào phòng với vai trò **`SPECTATOR`**, hoặc nếu thao tác `BID`/`BUYNOW` thì trả **`403 <lý do cụ thể>`** (GUI tự chuyển phòng về `SPECTATOR`).

### NV5. Vào / Rời phòng & luật 1 người / 1 phòng (`src/server/auction.c:328-385`)
- **`JOIN <sid>`:**
  - Phiên phải `ST_ACTIVE` (`409` nếu không).
  - Nếu `u->room_id == sid`: **idempotent** (trả lại `OK JOIN` + `EVT ROOM`, phục vụ khôi phục phòng sau reconnect).
  - Nếu `u->room_id != -1 && u->room_id != sid`: gọi `can_bid(u->id, u->room_id)`: nếu đang là **`BIDDER`** ở phòng cũ thì trả **`409 Hay roi phong hien tai truoc`**; nếu là `SPECTATOR` hoặc Admin thì tự chuyển phòng sang `sid`.
  - Xác định vai trò `BIDDER`/`SPECTATOR`, trả `OK JOIN` + gọi `send_room_state()`.
- **`LEAVE`:** không tham số dư (`400`), yêu cầu đang ở trong phòng (`409`). Đặt `u->room_id = -1`, **giữ nguyên `Session.leader_id`**.

### NV6. Đặt giá thủ công, xử lý đồng thời & nhảy giá lớn (`src/server/auction.c:387-492`)
- **Trình tự kiểm tra nghiêm ngặt trong `cmd_bid()`:**
  1. Đủ 2 tham số, `parse_ll` hợp lệ (`400`).
  2. Phiên `ST_ACTIVE` (`404`/`409`).
  3. `require_bidder()` kiểm tra `u->room_id == sid` (`409`) và gọi lại `can_bid()` (`403`).
  4. Cấm tự tố giá: `s->leader_id == u->id` → `409`.
  5. `min_bid = (leader_id < 0) ? start_price : price + step`.
  6. `max_bid = (leader_id < 0) ? start_price + 5 * step : price + 5 * step`.
  7. `amount < min_bid` → **`422 Gia toi thieu hien tai la <min_bid>`**.
  8. `amount > max_bid` → **`422 Vuot tran 5 buoc gia`**.
  9. **Lưu ý rà soát code (`auction.c:418`):** code hiện kiểm tra thêm **`(amount - min_bid) % s->step != 0`** → `422 Gia phai theo boi so buoc gia` (khớp `step="${room.step}"` ở `gui/static/views-room.js`).
- **Xử lý nhảy giá lớn (phía GUI):** nếu `amount >= minBid + 3 * step`, `views-room.js` bật hộp thoại xác nhận trước khi gửi `BID`.
- **Xử lý đồng thời:** do server đơn luồng `select()`, 2 lệnh `BID` đến cùng lúc luôn được xử lý tuần tự; lệnh đến trước cập nhật `s->price`, lệnh đến sau gặp `amount < min_bid` mới và nhận `422` kèm giá tối thiểu mới nhất.
- **Sau khi hợp lệ:** kiểm tra chống bắn tỉa (NV7) + cờ `BUYNOW_OFF`, lưu DB (`BID`, tùy chọn `EXTEND`/`BUYNOW_OFF`) trong 1 transaction, trả `OK BID`, `broadcast_room()` phát `EVT ROOM` cho cả phòng và `send_to_user()` phát `EVT OUTBID` cho người dẫn đầu cũ.

### NV7. Mua ngay (`BUYNOW`) & Chống bắn tỉa (`WARN`/`EXTEND`)
- **`BUYNOW` (`auction.c:494`):** kiểm tra `require_bidder()` và `buy_now_avail(s)` (`status == ST_ACTIVE && buy_price > 0 && (leader_id < 0 || price < buy_price)`). **Người đang dẫn đầu vẫn được Mua ngay.** Nếu trước đó giá thủ công đã đẩy `price >= buy_price` thì đã ghi `BUYNOW_OFF` và `BUYNOW` trả `422`. Khi hợp lệ, gán `price = buy_price`, `leader_id = u->id`, gọi `close_auction(..., "BUYNOW", c)` — chốt ngay sang `ST_PENDING`, **không gia hạn**.
- **Chống bắn tỉa (`auction.c:434-439`, `642-655`):**
  - Khi `end_ms - now_epoch <= 15000ms` và `!s->warned`: `tick_auction()` đặt `warned = 1`, lưu DB, broadcast `EVT WARN`.
  - Khi có `BID` hợp lệ lúc `end_ms - now_epoch <= 15000ms` và `extensions < 5`: `end_ms += 15000ms; extensions++; warned = 0;` và ghi `EXTEND`. Đủ 5 lần thì không gia hạn nữa, đồng hồ đếm thẳng về `0`.

### NV8. Kết thúc phiên, hậu kiểm giải thưởng, nâng VIP & khóa 24h (`auction.c:149-325, 523-623`)
- **`close_auction()`:**
  - Nếu `leader_id < 0`: `ST_ENDED`, `RES_NO_BID`, `price = 0`, hoàn cọc mọi người (`DEP_REFUNDED`).
  - Nếu `leader_id >= 0`: `ST_PENDING`, `RES_WON`, `winner_id = leader_id`, `confirm_deadline_ms = now_epoch + CONFIRM_WIN_MS`, hoàn cọc mọi người **không phải người thắng** (`DEP_REFUNDED`).
  - Trong cả 2 nhánh: ghi DB trong 1 transaction, gửi `OK BUYNOW` (nếu có), broadcast `EVT ENDED`, gửi `EVT REFUND` từng người được hoàn, gửi `EVT WIN` cho người thắng nếu đang online, và **đặt lại `room_id = -1` cho mọi user trong phòng (kể cả offline)**.
- **`CONFIRM <sid>` (người thắng):**
  - Phiên `ST_PENDING`, `s->winner_id == u->id`.
  - Trong 1 transaction: `ST_ENDED`, `RES_WON`, `DEP_DEDUCTED`, `pay_remain = price - deposit_amount`, **`u->points += price`**, kiểm tra lên `TIER_VIP` nếu đạt `50.000.000` điểm (ghi thêm `TIER`).
  - Sau commit: trả `OK CONFIRM`; nếu vừa lên VIP thì phát `EVT TIER <new_tier> <points>`.
- **`REJECT <sid>` hoặc quá hạn `TIMEOUT` (`reject_prize()`):**
  - Trong 1 transaction: `ST_ENDED`, `RES_REJECTED`, `DEP_FORFEITED` (mất cọc), `w->violations++`; nếu `w->violations >= 2` thì `w->violations = 0`, `w->lock_until_ms = now_epoch + LOCK_DUR_MS`, ghi `LOCK`. **KHÔNG trừ điểm, KHÔNG hạ hạng VIP.** Tiền cọc đã hoàn của người thua không bị thu lại.
  - Sau commit: trả `OK REJECT`, gửi `EVT FORFEIT`, và `EVT PENALTY` nếu bị khóa.

### NV9. Mất kết nối, khôi phục sự cố, lịch sử, log & Wireshark
- **Mất kết nối client > 30s:** `tick_idle()` đóng socket nhưng giữ `room_id` và `leader_id`; khi user `LOGIN` lại, nếu phiên còn `ST_ACTIVE` thì GUI tự gửi `JOIN <room_id>` khôi phục phòng; nếu đã `ST_PENDING` thì nhận ngay `EVT WIN`.
- **Server khởi động lại (`recover_interrupted`, `db.c:436`):** mọi phiên `ST_ACTIVE` chuyển sang `ST_ENDED` / `RES_INTERRUPTED`, hoàn cọc `DEP_PAID` → `DEP_REFUNDED`, ghi `INTERRUPTED` + `REFUND`, **không tính vi phạm**. Các phiên `ST_PENDING` giữ nguyên `confirm_deadline_ms` (quá hạn sẽ bị `tick_auction()` xử lý ngay).
- **`HISTORY` (User) vs `LOG` (Admin):** User chỉ thấy 1 dòng/phiên đã nộp cọc (không xem từng lượt giá); Admin stream trực tiếp bảng `auction_logs`.
- **Tổ chức thư mục log (`src/common/logger.c`):**
  ```text
  logs/
  ├── latest -> run_YYYYMMDD_HHMMSS_port5500/
  ├── run_YYYYMMDD_HHMMSS_port5500/
  │   ├── 01_server_events.log        # log nghiệp vụ sạch (KHÔNG có PING->PONG)
  │   ├── 02_server_heartbeat.log     # chỉ PING->PONG
  │   └── clients/
  │       ├── client_HHMMSS_pid<PID>_<host>_<port>.log
  │       └── client_HHMMSS_pid<PID>_<host>_<port>.heartbeat.log
  └── clients_lan/                    # client chạy ở máy LAN khác
  ```
- **Đối chiếu 3 nguồn khi kiểm thử LAN:** Wireshark (`Follow → TCP Stream` trên `tcp.port == 5500`) ↔ `logs/run_*/01_server_events.log` & `clients/*.log` ↔ `sqlite3 data/auction.db "SELECT * FROM auction_logs ORDER BY id;"`.

---

## 5. Hợp đồng gọi chéo (`src/common/server.h`) & Sở hữu module

| Thành viên | File phụ trách | Hàm cung cấp cho nhóm |
|---|---|---|
| **Đỗ Hồng Nhân** (20235797) | `src/common/{common.h,server.h,state.c,net.c,logger.h,logger.c}`, `src/server/{server_main.c,auth.c}`, `Makefile`, `gui/{app.py,bridge.py}`, `gui/static/{views-auth.js,main.js}` | `find_*()`, `code_in_use()`, `hash_password()`, `verify_password()`, `send_all()`, `send_line()`, `now_epoch_ms()`, `now_mono_ms()`, `sanitize_field()`, `parse_*()`, `print_lan_ips()`, `log_*()`, `reply_ok()`, `reply_err()`, `disconnect_conn()`, `handle_auth_cmd()` |
| **Trịnh Đức Trung** (20235854) | `scripts/lan-check.sh`, `src/client/client.c`, `src/server/lobby.c`, `tests/test_e2e.py`, `gui/static/{views-lobby.js,views-admin.js,api.js}` | `tier_from_points()`, `is_locked()`, `has_pending_confirm()`, `buy_now_avail()`, `can_bid()`, `handle_lobby_cmd()`, `tick_lobby()` |
| **Nguyễn Khắc Thanh Liêm** (20235764) | `src/server/{auction.c,db.h,db.c}`, `tests/test_db.c`, `gui/static/views-room.js` | `db_*()` (7 hàm chính + 3 hàm transaction), `send_to_user()`, `broadcast_room()`, `send_room_state()`, `send_win_notice()`, `handle_auction_cmd()`, `tick_auction()` |
