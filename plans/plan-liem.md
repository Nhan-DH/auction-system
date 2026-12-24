# Kế hoạch triển khai chi tiết — Nguyễn Khắc Thanh Liêm (20235764)

> **Nhánh Git:** `feat/liem-auction-db`
> **File ĐƯỢC sửa:** `src/auction.c`, và `src/db.c` *(đã đồng bộ 4 bảng + qua `make test-db`; chỉ sửa khi phát hiện bug tích hợp)*
> **File ĐÃ có sẵn (chỉ đọc/gọi):** `src/common.h`, `src/server.h`, `src/state.c`, `src/net.c`, `src/logger.h`, `src/logger.c`, `src/db.h`, `tests/test_db.c`
> **File KHÔNG được sửa:** `src/server_main.c`, `src/auth.c`, `src/client.c`, `src/lobby.c`
> **Ràng buộc:** **Không dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`, `SIGIO`; **luôn tra RAM bằng `find_*()`**, không bao giờ index mảng bằng SQLite `id`.

---

## 1. Bản đồ ánh xạ mã nguồn HW thực tế của Liêm

*(Đã đọc trực tiếp từng file nguồn trong `Mã nguồn HW từng người/Ko ghi chú - Liêm/`)*

| Nguồn HW thực tế | Hàm / API thực có & tái sử dụng | Áp dụng vào |
| --- | --- | --- |
| `1/main.c` | `load`, `save`, `signin`, `search` (tư duy nạp dữ liệu vào RAM, kiểm tra khóa) | Đã áp dụng trong `src/db.c` |
| `5/server.c` | `sha256_hex` (`EVP_Digest` SHA-256), `load`, `save` | Đã áp dụng trong `src/state.c` & `src/db.c` |
| `4/server.c` | `reply`, vòng lặp broadcast/chuyển tiếp | `src/auction.c` (`broadcast_room`) |
| `12/server.c` | Chỉ tham khảo mẫu vòng lặp broadcast (`i != idx`) — **KHÔNG mang `SIGIO`/UDP** | `src/auction.c` |
| `9/server.c`, `11/server.c` | `select()`, `send_all` (`MSG_NOSIGNAL`+`EINTR`), `send_line`, `memchr`+`memmove`, `process_client`, `ClientState`, `FD_SETSIZE` | `src/auction.c` *(KHÔNG gọi `send_all` kiểu blocking trên `conn_fd` non-blocking)* |

> **Tránh bẫy `11/server.c`:** `server_main.c` đã tắt `FIONBIO` trên `conn_fd` và đặt `SO_SNDTIMEO = 300ms`. Khi `send_line()` thất bại giữa vòng broadcast, **cô lập an toàn** (gọi `disconnect_conn()` cho riêng kết nối lỗi rồi tiếp tục gửi cho các client còn lại).

---

## 2. Đợt 1 — Phát sự kiện thời gian thực (`src/auction.c`)

1. **`send_to_user(int user_id, const char *line)`:**
   * `User *u = find_user(user_id);` nếu `!u || u->conn_idx < 0` → return `-1`.
   * `Conn *c = &g_conns[u->conn_idx];` nếu `c->fd < 0` → return `-1`.
   * Gọi `send_line(c->fd, line)`; lỗi → `disconnect_conn(c, "send_failed"); return -1;` ngược lại return `0`.
2. **`broadcast_room(int session_id, int except_user_id, const char *line)`:**
   * Duyệt `g_users[0..g_user_count-1]`: nếu `u->room_id == session_id && u->id != except_user_id && u->conn_idx >= 0`: gọi `send_to_user(u->id, line)` và đếm số người nhận thành công. Trả `sent`.
3. **`send_room_state(int session_id, int target_fd, long long now_epoch)`:**
   * `Session *s = find_session(session_id);`
   * Nếu `s->leader_id < 0` → `price = 0`, `leader = "-"`. Ngược lại → `price = s->price`, `leader = find_user(s->leader_id)->username`.
   * Gửi *(bản rút gọn đã bỏ `bid_time_ms`)*:
     `EVT\tROOM\t<sid>\t<price>\t<leader_or_->\t<end_ms>\t<now_epoch>\t<extensions>`.
4. **`send_win_notice(const Session *s, int target_fd, long long now_epoch)`:**
   * `long long remain = s->price - s->deposit_amount;`
   * Gửi:
     `EVT\tWIN\t<sid>\t<final_price>\t<deposit>\t<pay_remain>\t<confirm_deadline_ms>\t<now_epoch>`.

---

## 3. Đợt 1 — Lệnh phòng & đấu giá (`src/auction.c`)

*(Bản mới đã bỏ hoàn tác giá, chỉ còn 2 hạng Thường/VIP và chỉ khóa 24h khi đủ 2 vi phạm.)*

| Lệnh | Cú pháp | Kiểm tra & Xử lý (điểm biên bắt buộc) | Mã lỗi |
| --- | --- | --- | --- |
| `JOIN` | `JOIN\t<sid>` | • Phải đăng nhập (`403`); tìm `s = find_session(sid)` (`404`); phải `s->status == ST_ACTIVE` (`409`)<br>• **Luật 1 phòng cho Bidder + idempotent:**<br>&nbsp;&nbsp;- Nếu `u->room_id == sid`: **idempotent**, cho đi tiếp (khi GUI khôi phục sau `LOGIN`).<br>&nbsp;&nbsp;- Nếu `u->room_id != -1 && u->room_id != sid`: gọi `can_bid(u->id, u->room_id, now_epoch, NULL)`. Nếu trả `1` (đang là **Bidder** ở phòng cũ) → trả `409` ("Hay roi phong hien tai truoc"). Nếu trả `0` (là **Spectator** hoặc **Admin**) → tự rời phòng cũ và chuyển sang phòng `sid`.<br>• Vai trò tại phòng `sid`: `can_bid(u->id, sid, now_epoch, NULL)` → `BIDDER` hoặc `SPECTATOR`.<br>• Gán `u->room_id = sid`.<br>• Trả `OK\tJOIN\t<sid>\t<BIDDER\|SPECTATOR>\t<start_price>\t<step>\t<buy_price>` + `send_room_state(sid, c->fd, now_epoch)` + log `[ROOM]`. | `400`, `403`, `404`, `409` |
| `LEAVE` | `LEAVE` | • Phải đăng nhập (`403`); nếu `u->room_id <= 0` → `409`.<br>• Lưu `old_sid = u->room_id`, đặt `u->room_id = -1` *(giữ nguyên giá dẫn đầu nếu đang là leader)*.<br>• Trả `OK\tLEAVE\t<old_sid>` + log `[ROOM]`. | `403`, `409` |
| `BID` | `BID\t<sid>\t<amount>` | • Phải đăng nhập (`403`); `s = find_session(sid)` (`404`); `s->status == ST_ACTIVE` (`409`); đang ở trong phòng `u->room_id == sid` (`409`).<br>• Gọi lại `can_bid(u->id, sid, now_epoch, &reason)` — sai trả `ERR BID 403 <reason>`.<br>• Cấm tự tố giá: `s->leader_id == u->id` → `409`.<br>• Parse `amount` (`parse_ll`, `400`). Tính miền hợp lệ:<br>&nbsp;&nbsp;- `s->leader_id < 0`: `min_bid = s->start_price`, `max_bid = s->start_price + 5 * s->step`<br>&nbsp;&nbsp;- Ngược lại: `min_bid = s->price + s->step`, `max_bid = s->price + 5 * s->step`<br>• `amount < min_bid` → **`ERR BID 422 Gia toi thieu hien tai la <min_bid>`** *(bắt buộc kèm giá mới nhất!)*.<br>• `amount > max_bid` → `ERR BID 422 Vuot tran 5 buoc gia`.<br>• `(amount - min_bid) % s->step != 0` → `ERR BID 422 Gia phai theo boi so buoc gia`.<br>• Lưu `was_buynow = buy_now_avail(s)`, `old_leader_id = s->leader_id`, cập nhật `s->price = amount`, `s->leader_id = u->id`.<br>• **Chống bắn tỉa:** nếu `s->end_ms - now_epoch <= WARN_BEFORE_MS && s->extensions < MAX_EXTENSIONS`: `s->end_ms += EXTEND_STEP_MS; s->extensions++; s->warned = 0;` và ghi `db_log("EXTEND")`.<br>• Transaction SQLite: `db_save_session(s)`, `db_log("BID")`; nếu `was_buynow && !buy_now_avail(s)` → `db_log("BUYNOW_OFF")`.<br>• Trả `OK\tBID\t<sid>\t<amount>`, broadcast `EVT ROOM` cả phòng; nếu `old_leader_id > 0 && old_leader_id != u->id` gửi `EVT\tOUTBID\t<sid>\t<amount>\t<u->username>` cho người cũ.<br>• Log `[ROOM] sid=%d BID uid=%d %lld (ext=%d) bcast=%d`. | `400`, `403`, `404`, `409`, `422`, `500` |
| `BUYNOW` | `BUYNOW\t<sid>` | • Phải đăng nhập (`403`), ở phòng `u->room_id == sid` (`409`), `s->status == ST_ACTIVE` (`409`), `can_bid()` (`403`).<br>• Kiểm tra `buy_now_avail(s)` (`422` nếu không bật hoặc `price >= buy_price`).<br>• **Cho phép cả người đang dẫn đầu giá** bấm Mua ngay.<br>• Đặt `s->price = s->buy_price`, `s->leader_id = u->id`.<br>• Trả `OK\tBUYNOW\t<sid>\t<buy_price>` + gọi `close_auction(s, now_epoch, "BUYNOW")` *(không gia hạn)*. | `400`, `403`, `404`, `409`, `422`, `500` |
| `CONFIRM` | `CONFIRM\t<sid>` | • Phải đăng nhập (`403`), `s->status == ST_PENDING && s->winner_id == u->id` (`403`/`409`).<br>• Tính `old_tier = tier_from_points(u->points)`, `pay_remain = s->price - s->deposit_amount`.<br>• Transaction SQLite: `s->status = ST_ENDED`, `s->result = RES_WON`, `p->deposit_status = DEP_DEDUCTED`, `u->points += s->price` *(1 VNĐ = 1 điểm)*; `db_save_session`, `db_save_part`, `db_save_user`, `db_log("CONFIRM")`; nếu `new_tier > old_tier` → `db_log("TIER")`.<br>• Trả `OK\tCONFIRM\t<sid>\t<pay_remain>\t<new_points>\t<new_tier>`.<br>• Nếu `new_tier > old_tier` (lên `TIER_VIP`) → gửi `EVT\tTIER\t<new_tier>\t<new_points>` + log `[ROOM]`. | `400`, `403`, `404`, `409`, `500` |
| `REJECT` | `REJECT\t<sid>` | • Phải đăng nhập (`403`), `s->status == ST_PENDING && s->winner_id == u->id` (`403`/`409`).<br>• Gọi `reject_prize(s, now_epoch, "REJECT")` → trả `OK\tREJECT\t<sid>\t<violations>\t<lock_until_ms>`. | `400`, `403`, `404`, `409`, `500` |

---

## 4. Đợt 1 — Hai hàm lõi `close_auction()`, `reject_prize()` và `tick_auction()`

### 4.1. `close_auction(Session *s, long long now_epoch, const char *reason)`
1. Transaction `db_begin()`:
   * Nếu `s->leader_id < 0` (**không có lượt trả giá**):
     * `s->status = ST_ENDED`, `s->result = RES_NO_BID`, `s->winner_id = -1`, `s->confirm_deadline_ms = 0`.
     * Hoàn cọc tất cả `Part` có `deposit_status == DEP_PAID` → `DEP_REFUNDED`, ghi `db_log("REFUND")`.
     * Ghi `db_log("ENDED", -1, "-", "NO_BID")`.
   * Ngược lại (**có người thắng `s->leader_id`**):
     * `s->status = ST_PENDING`, `s->result = RES_WON`, `s->winner_id = s->leader_id`, `s->confirm_deadline_ms = now_epoch + CONFIRM_WIN_MS`.
     * Hoàn cọc mọi `Part` có `user_id != s->winner_id && deposit_status == DEP_PAID` → `DEP_REFUNDED`, ghi `db_log("REFUND")`.
     * Nếu `strcmp(reason, "BUYNOW") == 0` ghi `db_log("BUYNOW")`; ghi `db_log("ENDED", s->winner_id, ...)`.
   * `db_save_session(s)`, `db_commit()`.
2. **Thông báo sau commit:**
   * Broadcast `EVT\tENDED\t<sid>\t<result>\t<winner_or_->\t<final_price>` cả phòng.
   * Gửi `EVT\tREFUND\t<sid>\t<deposit_amount>` cho từng người thua đang online.
   * Nếu người thắng online → gọi `send_win_notice(s, winner_fd, now_epoch)`.
3. **Bắt buộc dọn `room_id` cho MỌI user (kể cả offline!):**
   ```c
   for (int i = 0; i < g_user_count; i++) {
       if (g_users[i].room_id == s->id) g_users[i].room_id = -1;
   }
   ```

### 4.2. `reject_prize(Session *s, long long now_epoch, const char *reason)`
* Dùng chung cho cả `REJECT` và quá hạn `CONFIRM_WIN_MS` (`reason = "TIMEOUT"`):
1. `User *w = find_user(s->winner_id); Part *p = find_part(s->id, s->winner_id);`
2. Transaction `db_begin()`:
   * `s->status = ST_ENDED`, `s->result = RES_REJECTED`, `s->confirm_deadline_ms = 0`.
   * `p->deposit_status = DEP_FORFEITED`.
   * `w->violations++`.
   * Ghi `db_log(reason)`, `db_log("FORFEIT")`.
   * **Nếu `w->violations >= VIOLATION_LIMIT` (2 điểm vi phạm):**
     * `locked = 1`, `w->violations = 0`, `w->lock_until_ms = now_epoch + LOCK_DUR_MS` *(24h / 60s ở `DEMO_MODE`; **không trừ điểm, không hạ hạng**)*.
     * Ghi `db_log(s->id, now_epoch, "LOCK", w->id, w->username, ...)`.
   * `db_save_session(s)`, `db_save_part(p)`, `db_save_user(w, now_epoch)`, `db_commit()`.
3. Gửi sự kiện đích danh (nếu winner đang online):
   * `EVT\tFORFEIT\t<sid>\t<deposit_amount>`
   * Nếu `locked`: `EVT\tPENALTY\t<lock_until_ms>`

### 4.3. `tick_auction(long long now_epoch)` *(1 tham số — `tick_idle` đã ở `server_main.c`)*
1. **Phiên `ST_ACTIVE`:**
   * Nếu `!s->warned && s->end_ms - now_epoch <= WARN_BEFORE_MS && now_epoch < s->end_ms`:
     * `s->warned = 1`, `db_save_session(s)`, broadcast `EVT\tWARN\t<sid>\t<end_ms>\t<now_epoch>`, log `[ROOM]`.
   * Nếu `now_epoch >= s->end_ms`:
     * Gọi `close_auction(s, now_epoch, "TIMEUP")`.
2. **Phiên `ST_PENDING`:**
   * Nếu `now_epoch >= s->confirm_deadline_ms`:
     * Gọi `reject_prize(s, now_epoch, "TIMEOUT")`.

---

## 5. Bảo trì tầng SQLite (`src/db.c`)

Tầng SQLite 3 (4 bảng: `users`, `sessions`, `participants`, `auction_logs`) đã được đồng bộ và kiểm thử qua [tests/test_db.c](../tests/test_db.c). Khi tích hợp, Liêm rà soát nếu phát sinh bug:
* `make test-db`
* `sqlite3 data/auction.db ".tables"` và `sqlite3 data/auction.db "SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;"`

---

## 6. Đợt 2 — Phần GUI riêng của Liêm

* Màn hình **Phòng đấu giá thời gian thực**:
  * Đếm ngược đồng bộ theo `end_ms - (local_now_ms + clock_offset_ms)`.
  * Hiển thị rõ vai trò `BIDDER` / `SPECTATOR` (chuyển về `SPECTATOR` ngay nếu nhận `ERR 403`).
  * Hộp xác nhận khi mức đặt **≥ mức tối thiểu + 3 × bước giá**.
  * Nút **Mua ngay** tự bật/tắt theo `buy_price > 0 && price < buy_price`.
  * Hiển thị `EVT OUTBID`, `EVT WARN` (15s cuối), số lần gia hạn `extensions/5`, `EVT ENDED`.
* Hộp thoại **Xác nhận / Từ chối nhận giải** khi nhận `EVT WIN` (có đếm ngược `confirm_deadline_ms`).

---

## 7. Kịch bản tự kiểm thử độc lập

1. Chạy `make test-db` → xác nhận `=== ALL test_db CHECKS PASSED ===`.
2. Sau khi ghép với Nhân & Trung (`make demo`):
   * `JOIN` 2 lần cùng `sid` → cả 2 đều trả `OK JOIN` + `EVT ROOM` (idempotent).
   * Đang là `SPECTATOR` hoặc `ADMIN` ở phòng A gọi `JOIN B` → tự rời A, vào B; đang là `BIDDER` ở phòng A gọi `JOIN B` → trả `409`.
   * `BID` khi `leader_id == -1` → trước đó `EVT ROOM` có `price=0`, leader `-`.
   * `BID` thấp hơn `min_bid` → `ERR BID 422` kèm con số `min_bid` mới nhất.
   * `BID` đạt `>= buy_price` → `auction_logs` có `BUYNOW_OFF`, không còn Mua ngay được nữa.
   * `BID` trong 15s cuối → gia hạn `+15s` tối đa 5 lần, đặt lại `warned = 0`; lần 6 không gia hạn nữa.
   * Kết thúc phiên khi có user offline đang ở phòng → đăng nhập lại phải có `room_id == -1` (người thắng nhận `EVT WIN`).
   * `CONFIRM` đạt `>= 50M` điểm → lên `TIER_VIP`, nhận `EVT TIER`.
   * `REJECT` 2 lần → mất cọc, khóa `LOCK_DUR_MS`, `violations = 0`, **không trừ điểm**, nhận `EVT FORFEIT` + `EVT PENALTY <lock_until_ms>`, `auction_logs` có sự kiện `LOCK`.
