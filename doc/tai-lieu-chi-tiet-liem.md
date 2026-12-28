# Tài liệu chi tiết phần phụ trách — Nguyễn Khắc Thanh Liêm (20235764)

> **Tài liệu liên quan:**
> - Luồng chung toàn hệ thống: [tai-lieu-luong-he-thong-chung.md](tai-lieu-luong-he-thong-chung.md)
> - Ánh xạ HW của Liêm: [mapping-hw-liem.md](mapping-hw-liem.md) *(chỉ HW của Liêm, KHÔNG dùng `HW7`/`HW8`)*

## Phạm vi file sở hữu
- Module đấu giá thời gian thực: `src/server/auction.c`
- Tầng CSDL SQLite 3 (WAL, 4 bảng): `src/server/db.h`, `src/server/db.c`
- Unit test CSDL: `tests/test_db.c`
- GUI Phòng đấu giá & Hậu kiểm: `gui/static/views-room.js`

---

## Phần A — Phát sự kiện thời gian thực TCP (`src/server/auction.c:76-148`)

### 1. Luồng nghiệp vụ
- Mọi thay đổi giá, cảnh báo 15 giây, gia hạn, kết thúc phiên phải đẩy tức thì đến toàn bộ người đang ở trong phòng (`ROOM`, `WARN`, `ENDED`).
- Các thông báo cá nhân (`OUTBID`, `WIN`, `REFUND`, `FORFEIT`, `PENALTY`, `TIER`) gửi đích danh nếu người dùng đang online.
- Nếu 1 client rớt mạng giữa vòng broadcast thì **không** làm gián đoạn các client còn lại trong phòng.

### 2. Luồng hệ thống
- `send_line_fd()` cô lập lỗi từng socket: nếu `send_line()` thất bại thì tự tìm đúng slot trong `g_conns[]` và gọi `disconnect_conn()`.
- `broadcast_room()` duyệt `g_users[]` có `room_id == session_id` và đang online, trừ `except_user_id` nếu có.

### 3. Luồng trong code (`src/server/auction.c`)
- `send_line_fd(fd, line)` (`auction.c:76`): gửi dòng TCP, nếu lỗi thì gọi `disconnect_conn(&g_conns[i], "send_failed")`.
- `format_room_state(s, now_epoch, buf, sz)` (`auction.c:89`): tạo `EVT\tROOM\t<sid>\t<price>\t<leader_or_->\t<end_ms>\t<server_time_ms>\t<extensions>` (khi `leader_id < 0`: `price = 0`, leader = `-`).
- `send_to_user(user_id, line)` (`auction.c:104`): tra `find_user(user_id)`, kiểm tra `conn_idx` hợp lệ và `fd >= 0`, gọi `send_line_fd()`.
- `broadcast_room(sid, except_uid, line)` (`auction.c:116`): trả về số client gửi thành công (để ghi log `bcast=%d`).
- `send_room_state()` (`auction.c:129`) & `send_win_notice()` (`auction.c:137`): gửi trạng thái phòng và thông báo `EVT WIN` (`pay_remain = price - deposit_amount`).

---

## Phần B — Tham gia (`JOIN`) & Rời phòng (`LEAVE`) (`src/server/auction.c:328-385`)

### 1. Luồng nghiệp vụ
- Chỉ vào phòng khi phiên ở trạng thái `Đang đấu giá` (`ST_ACTIVE`).
- Người đã nộp cọc, đủ hạng, không khóa, không vướng xác nhận giải được vai trò **`BIDDER`**; ngược lại là **`SPECTATOR`** (Admin cũng chỉ xem).
- Quy tắc 1 người / 1 phòng cho **`BIDDER`** (muốn sang phòng khác phải `LEAVE` trước). `SPECTATOR`/Admin được tự động chuyển phòng.
- `LEAVE` luôn tự do; **nếu đang dẫn đầu giá, vị trí dẫn đầu vẫn giữ nguyên**.

### 2. Luồng trong code (`src/server/auction.c`)
- **`cmd_join()` (`auction.c:328`):**
  1. `require_login()`, đúng 1 cột `sid`, `require_session(..., ST_ACTIVE)`.
  2. Nếu `u->room_id != -1 && u->room_id != s->id`: nếu `can_bid(u->id, u->room_id, now_epoch, NULL)` trả `1` → trả **`409 Hay roi phong hien tai truoc`**; ngược lại tự chuyển phòng.
  3. Nếu `u->room_id == s->id`: chạy **idempotent** (trả lại đầy đủ `OK JOIN` + `EVT ROOM`).
  4. Xác định `role_str` bằng `can_bid(u->id, s->id, ...)`, gán `u->room_id = s->id`, trả `OK JOIN <sid> <BIDDER|SPECTATOR> <start_price> <step> <buy_price>` và gọi `send_room_state()`.
- **`cmd_leave()` (`auction.c:365`):** `require_login()`, chặn tham số dư (`400`), yêu cầu `u->room_id > 0` (`409`), gán `u->room_id = -1`, trả `OK LEAVE <old_sid>`.

---

## Phần C — Đặt giá (`BID`), Mua ngay (`BUYNOW`) & Chống bắn tỉa (`src/server/auction.c:387-521`)

### 1. Luồng nghiệp vụ
- Lượt đầu từ `start_price`; các lượt sau từ `price + step`. Trần nhảy giá tối đa **5 bước** từ mốc tham chiếu.
- Cấm tự tố giá thủ công (người dẫn đầu vẫn được **Mua ngay** khi khả dụng).
- Nếu một lượt đặt giá thủ công khiến `price >= buy_price`, nút Mua ngay bị vô hiệu cho cả phòng (`BUYNOW_OFF`).
- **Chống bắn tỉa:** khi còn `<= 15s`, mỗi lượt `BID` hợp lệ cộng thêm **+15s** vào `end_ms` (tối đa **5 lần**). `BUYNOW` không gia hạn mà chốt phiên ngay.

### 2. Luồng hệ thống (Mermaid)

```mermaid
sequenceDiagram
    participant A as "Bidder A"
    participant B as "Bidder B"
    participant S as "auction.c (1 luồng)"
    participant DB as "SQLite WAL"

    A->>S: BID sid 1000000
    S->>S: require_bidder + check leader/min/max/step
    S->>S: extend nếu còn <=15s & ext<5 (reset warned=0)
    S->>DB: BEGIN -> save_session + log BID (+EXTEND/+BUYNOW_OFF) -> COMMIT
    S-->>A: OK BID sid 1000000
    S-->>A: EVT ROOM (giá mới, leader A, end_ms, ext)
    S-->>B: EVT ROOM (giá mới, leader A, end_ms, ext)
    B->>S: BID sid 1000000 (gần như đồng thời)
    S-->>B: ERR BID 422 Gia toi thieu hien tai la 1100000
    B->>S: BID sid 1200000
    S->>DB: BEGIN -> save_session + log BID -> COMMIT
    S-->>B: OK BID sid 1200000
    S-->>A: EVT OUTBID sid 1200000 B
```

### 3. Luồng trong code (`src/server/auction.c`)
- **`cmd_bid()` (`auction.c:387`):**
  1. Kiểm tra đủ 2 cột, `parse_ll(a[1], &amount)`, phiên `ST_ACTIVE`, `require_bidder()` (`403` nếu mất quyền).
  2. Chặn tự tố: `s->leader_id == u->id` → `409`.
  3. Tính `min_bid` và `max_bid`:
     - `amount < min_bid` → `422 Gia toi thieu hien tai la <min_bid>`.
     - `amount > max_bid` → `422 Vuot tran 5 buoc gia`.
     - **Kiểm tra bội số bước giá (`auction.c:418`):** `(amount - min_bid) % s->step != 0` → `422 Gia phai theo boi so buoc gia` (đã đồng bộ với `step="${room.step}"` ở `views-room.js`).
  4. Backup `s_bak`, ghi nhớ `was_buynow` và `old_leader_id`. Cập nhật `s->price = amount`, `s->leader_id = u->id`.
  5. Chống bắn tỉa: nếu `s->end_ms - now_epoch <= WARN_BEFORE_MS && s->extensions < MAX_EXTENSIONS` → `end_ms += EXTEND_STEP_MS; extensions++; warned = 0; extended = 1;`.
  6. Transaction SQLite: `db_save_session`, `db_log("BID")`, tùy chọn `db_log("EXTEND")`, `db_log("BUYNOW_OFF")`; lỗi thì rollback cả DB lẫn `*s = s_bak`.
  7. Trả `OK BID`, `broadcast_room(EVT ROOM)`, nếu `old_leader_id > 0 && old_leader_id != u->id` thì gửi `EVT OUTBID`.
- **`cmd_buynow()` (`auction.c:494`):** kiểm tra `require_bidder()` và `buy_now_avail(s)` (`422` nếu tắt hoặc đã bị vượt), đặt `s->price = s->buy_price`, `s->leader_id = u->id`, gọi `close_auction(s, now_epoch, "BUYNOW", c)`.

---

## Phần D — Cảnh báo 15s, Đóng phiên & Hậu kiểm (`src/server/auction.c:149-325, 523-666`)

### 1. Luồng nghiệp vụ
- Còn 15 giây cuối phát cảnh báo `WARN` cho cả phòng.
- Đóng phiên khi hết giờ hoặc `BUYNOW`:
  - **Không ai đặt giá:** chuyển thẳng `ST_ENDED` (`RES_NO_BID`), hoàn cọc tất cả.
  - **Có người dẫn đầu:** chuyển `ST_PENDING`, hoàn cọc mọi người thua ngay lập tức, giữ cọc người thắng và mở cửa sổ xác nhận (`120p` PROD / `60s` DEMO).
- Người thắng **`CONFIRM`**: trừ cọc vào giá chốt, cộng điểm `1 VNĐ = 1 điểm`, đủ 50 triệu lên **`VIP`** tức thì (`EVT TIER`).
- Người thắng **`REJECT` hoặc quá hạn `TIMEOUT`**: mất toàn bộ cọc, `+1` điểm vi phạm; đủ **2** điểm vi phạm thì **khóa đấu giá 24h (60s DEMO)** và reset vi phạm về `0` — **không trừ điểm tích lũy, không hạ hạng**.

### 2. Luồng trong code (`src/server/auction.c`)
- **`close_auction()` (`auction.c:149`):** bọc `db_begin()`: cập nhật `Session`, lặp `g_parts[]` hoàn cọc cho mọi `user_id != s->winner_id && DEP_PAID`, ghi `BUYNOW` (nếu có) + `ENDED`, `db_commit()`. Sau commit: gửi `OK BUYNOW` (nếu có), broadcast `EVT ENDED`, gửi `EVT REFUND` từng người được hoàn, gửi `EVT WIN` cho người thắng nếu online, và **reset `u->room_id = -1` cho mọi user (kể cả offline)**.
- **`reject_prize()` (`auction.c:249`):** backup `s_bak`/`w_bak`/`p_bak`, đổi `ST_ENDED`/`RES_REJECTED`/`DEP_FORFEITED`, `w->violations++`; nếu `>= VIOLATION_LIMIT (2)` thì đặt `locked = 1`, `w->violations = 0`, `w->lock_until_ms = now_epoch + LOCK_DUR_MS`. Transaction ghi `session`, `part`, `user`, `REJECT`/`TIMEOUT`, `FORFEIT`, và `LOCK` (nếu khóa). Sau commit gửi `OK REJECT`, `EVT FORFEIT`, và `EVT PENALTY`.
- **`cmd_confirm()` (`auction.c:523`):** kiểm tra `ST_PENDING` và `s->winner_id == u->id` (`403`), backup 3 struct, tính `pay_remain = price - deposit_amount`, `u->points += price`, `ST_ENDED`/`RES_WON`/`DEP_DEDUCTED`, kiểm tra `new_tier > old_tier` ghi thêm `TIER`. Transaction commit xong gửi `OK CONFIRM` và `EVT TIER` nếu vừa lên VIP.
- **`cmd_reject()` (`auction.c:603`):** kiểm tra `ST_PENDING` và `winner_id == u->id` (`403`), gọi `reject_prize(s, now_epoch, "REJECT", c)`.
- **`handle_auction_cmd()` (`auction.c:627`):** định tuyến 6 lệnh (`JOIN`, `LEAVE`, `BID`, `BUYNOW`, `CONFIRM`, `REJECT`).
- **`tick_auction(now_epoch)` (`auction.c:638`):**
  - Với `ST_ACTIVE`: phát `EVT WARN` 1 lần khi còn `<= 15s`; gọi `close_auction(..., "TIMEUP", NULL)` khi `now_epoch >= end_ms`.
  - Với `ST_PENDING`: gọi `reject_prize(..., "TIMEOUT", NULL)` khi `now_epoch >= confirm_deadline_ms`.

---

## Phần E — Tầng CSDL SQLite 3 WAL, 4 bảng & Khôi phục (`src/server/db.h`, `db.c`)

### 1. Luồng nghiệp vụ
- Mọi thay đổi nghiệp vụ phải được ghi bền ngay xuống đĩa (Write-Through), bảo toàn nguyên tử (ACID) khi có nhiều thao tác liên bảng (cọc, đặt giá, hủy phiên, xác nhận/từ chối giải).
- Khi server tắt đột ngột giữa phiên đấu giá, lần khởi động sau tự hoàn cọc các phiên đang chạy dở mà không phạt ai, và giữ nguyên thời hạn các phiên đang chờ xác nhận.

### 2. Lược đồ 4 bảng (`SCHEMA_SQL`, `db.c:19-80`)
- PRAGMA bắt buộc: `journal_mode=WAL`, `synchronous=NORMAL`, `foreign_keys=ON`, `busy_timeout=3000`.
- 4 bảng: `users` (`username`/`phone`/`email` UNIQUE), `sessions` (nhúng toàn bộ cột sản phẩm, index `idx_sessions_status` & `idx_sessions_code` không UNIQUE để tái đấu giá), `participants` (3 cột, khóa chính `(session_id, user_id)`), `auction_logs` (bất biến, index `idx_logs_session(session_id, id)`).

### 3. Luồng trong code (`src/server/db.c`)
- **3 hàm transaction (`db.c:121-123`):** `db_begin()` (`BEGIN IMMEDIATE;`), `db_commit()`, `db_rollback()`.
- **7 hàm chính:**
  - `db_init(path, now_epoch_ms)` (`db.c:481`): `ensure_parent_dir()` → `sqlite3_open()` → `exec_sql(SCHEMA_SQL)` → `load_all_tables()` (`db.c:333`) → `seed_default_admin()` (`db.c:410`, tạo `admin`/`admin123` nếu chưa có `ROLE_ADMIN`) → `recover_interrupted()` (`db.c:436`).
  - `db_close()` (`db.c:520`): gọi `sqlite3_close()`.
  - `db_save_user()` (`db.c:125`): `INSERT` (gán `u->id = sqlite3_last_insert_rowid()`) khi `u->id == 0`, ngược lại `UPDATE`.
  - `db_save_session()` (`db.c:202`): dùng `bind_session_fields()` (`db.c:176`), `INSERT`/`UPDATE` đủ 23 cột (đã bỏ `db_save_item()`).
  - `db_save_part()` (`db.c:245`): `INSERT OR REPLACE INTO participants`.
  - `db_log()` (`db.c:266`): ghi nối 1 dòng sự kiện bằng prepared statement.
  - `db_send_logs(sid, fd)` (`db.c:290`): truy vấn theo `ORDER BY id ASC`, sanitize các trường text, stream thẳng `ITEM LOG` + `OK LOG <count>` xuống socket Admin.
- **`recover_interrupted()` (`db.c:436`):** chỉ chạy transaction khi có ít nhất 1 phiên `ST_ACTIVE`; chuyển `ST_ACTIVE` → `ST_ENDED`/`RES_INTERRUPTED`, hoàn cọc `DEP_PAID` → `DEP_REFUNDED`, ghi `INTERRUPTED` + `REFUND`; **giữ nguyên** các phiên `ST_PENDING`.

---

## Phần F — Unit test DB (`tests/test_db.c`) & GUI Phòng đấu giá (`gui/static/views-room.js`)

- **`tests/test_db.c`:**
  - `test_init_and_seed()` (`test_db.c:22`): kiểm tra seed Admin mặc định và `verify_password()`.
  - `test_crud_and_logs()` (`test_db.c:36`): kiểm tra CRUD 4 bảng, `code_in_use()`, rollback transaction, và `db_send_logs()` qua `socketpair`.
  - `test_recovery()` (`test_db.c:127`): đóng/mở lại DB xác nhận `ST_ACTIVE` → `RES_INTERRUPTED` + `DEP_REFUNDED` và `ST_PENDING` được giữ nguyên.
- **`gui/static/views-room.js`:**
  - `renderRoomScreen()`: telemetry giá hiện tại / đồng hồ `data-room-timer` (nhấp nháy đỏ khi `<= 15s`) / thông số giá; quick-bid buttons; input `step="${room.step}"`; **hộp thoại xác nhận nhảy giá khi `val >= minBid + 3 * room.step`**; nút `BUYNOW` tự tắt khi `price >= buy_price`; feed sự kiện trực tiếp.
  - `openWinModal()`: hiển thị giá chốt, tiền cọc đã giữ, số tiền còn phải thanh toán (`pay_remain`), đếm ngược hạn xác nhận, nút `Xác nhận nhận giải` (`CONFIRM`) và `Từ chối nhận giải` (cảnh báo mất cọc +1 vi phạm trước khi gửi `REJECT`).

---

## Phần G — Checklist câu hỏi bảo vệ thường gặp (Liêm)
1. *Vì sao trong `reject_prize()` và `cmd_confirm()` phải backup struct RAM trước khi gọi transaction?* → Nếu SQLite lỗi giữa chừng và gọi `db_rollback()`, dữ liệu trên RAM vẫn phải khớp với DB (không bị lệch trạng thái).
2. *Khi 1 client gửi `BID` nhưng rớt mạng đúng lúc server broadcast, các client khác có bị ảnh hưởng không?* → Không; `send_line_fd()` bắt lỗi và chỉ ngắt riêng kết nối bị hỏng, vòng `broadcast_room()` vẫn chạy tiếp.
3. *Vì sao `close_auction()` đặt lại `room_id = -1` cho cả user offline?* → Để khi user kết nối lại sau khi phiên đã kết thúc, GUI không gửi `JOIN` vào phiên cũ mà đi thẳng vào sảnh chờ (hoặc hiện `EVT WIN` nếu là người thắng).
4. *Vì sao dùng `BEGIN IMMEDIATE` thay vì `BEGIN` thường?* → Lấy khóa ghi ngay đầu transaction, kết hợp `busy_timeout = 3000` giúp tránh lỗi `SQLITE_BUSY` khi xem DB bằng `sqlite3` CLI song song lúc server đang chạy.
5. *Vì sao `sessions.code` không đặt `UNIQUE` trong SQLite?* → Để hỗ trợ tái đấu giá sản phẩm sau khi phiên cũ bị hủy hoặc kết thúc không có người thắng; tính duy nhất với phiên đang hoạt động/đã bán được kiểm soát ở `code_in_use()`.
