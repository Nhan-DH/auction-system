# Kế hoạch triển khai chi tiết — Nguyễn Khắc Thanh Liêm (20235764)

> **Nhánh Git:** `feat/liem-auction-db`
> **File ĐƯỢC sửa:** `src/auction.c`, và `src/db.c` *(đã cài đặt hoàn chỉnh + qua `make test-db`; chỉ sửa khi phát hiện bug tích hợp)*
> **File ĐÃ có sẵn (chỉ đọc/gọi):** `src/common.h`, `src/server.h`, `src/net.c`, `src/logger.h`, `src/logger.c`, `src/state.c`, `src/db.h`, `tests/test_db.c`
> **File KHÔNG được sửa:** `src/server_main.c`, `src/auth.c`, `src/client.c`, `src/lobby.c`
> **Ràng buộc:** **Không dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`, `SIGIO`; **luôn tra RAM bằng `find_*()`**, không bao giờ index mảng bằng SQLite `id`.

---

## 1. Bản đồ tái sử dụng mã nguồn HW của Liêm

| Nguồn HW thực tế | Hàm / mẫu tái sử dụng trực tiếp | Áp dụng vào |
| --- | --- | --- |
| `1/main.c` | Tư duy nạp bảng dữ liệu vào RAM lúc khởi động, kiểm tra khóa | Đã áp dụng trong `src/db.c` |
| `5/server.c` | `sha256_hex` (`EVP_Digest` SHA-256), lưu bền trạng thái khóa | Đã áp dụng trong `src/state.c` & `src/db.c` |
| `4/server.c`, `12/server.c` | Vòng lặp broadcast tới các thành viên (`i != idx`) *(bỏ UDP/`SIGIO`)* | `src/auction.c` (`broadcast_room`) |
| `9/server.c`, `11/server.c` | `send_all` (`MSG_NOSIGNAL`+`EINTR`), `send_line`, `ClientState`, quản lý vòng đời client | `src/auction.c` |

> **Tránh bẫy `11/server.c`:** tuyệt đối không giả định `conn_fd` non-blocking — `server_main.c` đã tắt `FIONBIO` trên `conn_fd` và đặt `SO_SNDTIMEO = 300ms`. Khi `send_line()` thất bại giữa vòng broadcast, **cô lập an toàn** (gọi `disconnect_conn()` cho riêng kết nối lỗi và tiếp tục gửi cho các client còn lại).

---

## 2. Đợt 1 — Phát sự kiện thời gian thực (`src/auction.c`)

1. **`send_to_user(int user_id, const char *line)`:**
   * `User *u = find_user(user_id);`
   * Nếu `!u || u->conn_idx < 0` → return `-1`.
   * `Conn *c = &g_conns[u->conn_idx];` nếu `c->fd < 0` → return `-1`.
   * Gọi `send_line(c->fd, line)`; nếu lỗi → `disconnect_conn(c, "send_failed"); return -1;` ngược lại return `0`.
2. **`broadcast_room(int session_id, int except_user_id, const char *line)`:**
   * Duyệt `g_users[0..g_user_count-1]`: nếu `u->room_id == session_id && u->id != except_user_id && u->conn_idx >= 0`:
     * Gọi `send_to_user(u->id, line)` và đếm số người nhận thành công.
   * Trả số lượng `sent` (tiện ghi log `bcast=%d`).
3. **`send_room_state(int session_id, int target_fd, long long now_epoch)`:**
   * `Session *s = find_session(session_id);`
   * Nếu `s->leader_id < 0` → `price = 0`, `leader = "-"`.
   * Ngược lại → `price = s->price`, `leader = find_user(s->leader_id)->username`.
   * Gửi:
     `EVT\tROOM\t<sid>\t<price>\t<leader_or_->\t<bid_time_ms>\t<end_ms>\t<now_epoch>\t<extensions>`.
4. **`send_win_notice(const Session *s, int target_fd, long long now_epoch)`:**
   * `long long remain = s->price - s->deposit_amount;`
   * Gửi:
     `EVT\tWIN\t<sid>\t<final_price>\t<deposit>\t<pay_remain>\t<confirm_deadline_ms>\t<now_epoch>`.

---

## 3. Đợt 1 — Lệnh phòng & đấu giá (`src/auction.c`)

| Lệnh | Cú pháp | Kiểm tra & Xử lý (chi tiết điểm biên bắt buộc) | Mã lỗi |
| --- | --- | --- | --- |
| `JOIN` | `JOIN\t<sid>` | • Phải đăng nhập (`403`); tìm `s = find_session(sid)` (`404`)<br>• Phải `s->status == ST_ACTIVE` (`409`)<br>• **Luật 1 phòng + idempotent:** nếu `u->room_id != -1 && u->room_id != sid` → `409` ("Hay roi phong hien tai truoc"). Nếu `u->room_id == sid` vẫn cho đi tiếp (idempotent khi GUI khôi phục sau `LOGIN`)!<br>• Xác định vai trò: gọi `can_bid(u->id, sid, now_epoch, NULL)` → `BIDDER` nếu trả `1`, `SPECTATOR` nếu trả `0`. Lấy `undo_used` từ `Part` (nếu có, ngược lại `0`)<br>• Gán `u->room_id = sid`<br>• Trả `OK\tJOIN\t<sid>\t<BIDDER\|SPECTATOR>\t<start_price>\t<step>\t<buy_price>\t<undo_used>` + đẩy `send_room_state(sid, c->fd, now_epoch)`<br>• Log `[ROOM]` | `400`, `403`, `404`, `409` |
| `LEAVE` | `LEAVE` | • Phải đăng nhập (`403`); nếu `u->room_id <= 0` → `409`<br>• Lưu `old_sid = u->room_id`, đặt `u->room_id = -1` *(giữ nguyên giá dẫn đầu nếu đang là leader)*<br>• Trả `OK\tLEAVE\t<old_sid>` + log `[ROOM]` | `403`, `409` |
| `BID` | `BID\t<sid>\t<amount>` | • Phải đăng nhập (`403`); `s = find_session(sid)` (`404`); `s->status == ST_ACTIVE` (`409`)<br>• Phải đang ở trong phòng `u->room_id == sid` (`409`)<br>• Gọi lại `can_bid(u->id, sid, now_epoch, &reason)` — sai trả `ERR BID 403 <reason>`<br>• Cấm tự tố giá: nếu `s->leader_id == u->id` → `409`<br>• Parse `amount` (`parse_ll`, `400`). Tính miền hợp lệ:<br>&nbsp;&nbsp;- Nếu `s->leader_id < 0`: `min_bid = s->start_price`, `max_bid = s->start_price + 5 * s->step`<br>&nbsp;&nbsp;- Ngược lại: `min_bid = s->price + s->step`, `max_bid = s->price + 5 * s->step`<br>• Nếu `amount < min_bid` → **`ERR BID 422 Gia toi thieu hien tai la <min_bid>`** *(bắt buộc kèm giá mới nhất!)*<br>• Nếu `amount > max_bid` → `ERR BID 422 Vuot tran 5 buoc gia`<br>• Kiểm tra `(amount - min_bid) % s->step == 0` → nếu không chia hết trả `ERR BID 422 Gia phai theo boi so buoc gia`<br>• Lưu `was_buynow = buy_now_avail(s)`, `old_leader_id = s->leader_id`, `s->prev_price = s->price`, `s->prev_leader_id = s->leader_id`, `s->price = amount`, `s->leader_id = u->id`, `s->bid_time_ms = now_epoch`<br>• **Chống bắn tỉa:** nếu `s->end_ms - now_epoch <= WARN_BEFORE_MS && s->extensions < MAX_EXTENSIONS`: `s->end_ms += EXTEND_STEP_MS; s->extensions++;` và `s->warned = 0` *(để cảnh báo lại ở 15s cuối mới)*; log `"EXTEND"`<br>• Transaction SQLite: `db_save_session(s)`, `db_log("BID")`; nếu `was_buynow && !buy_now_avail(s)` → `db_log("BUYNOW_OFF")`<br>• Trả `OK\tBID\t<sid>\t<amount>`<br>• Gửi `EVT ROOM` cho toàn phòng; nếu `old_leader_id > 0 && old_leader_id != u->id` gửi `EVT\tOUTBID\t<sid>\t<amount>\t<u->username>` cho người cũ<br>• Log `[ROOM] sid=%d BID uid=%d %lld (prev=%lld ext=%d) bcast=%d` | `400`, `403`, `404`, `409`, `422`, `500` |
| `UNDO` | `UNDO\t<sid>` | • Phải đăng nhập (`403`), ở phòng `u->room_id == sid` (`409`), `s->status == ST_ACTIVE` (`409`), `can_bid()` (`403`)<br>• **Đủ 4 điều kiện hoàn tác:**<br>&nbsp;&nbsp;1. `s->leader_id == u->id` (`409`)<br>&nbsp;&nbsp;2. `p && p->undo_used == 0` (`409`)<br>&nbsp;&nbsp;3. `s->bid_time_ms > 0 && now_epoch - s->bid_time_ms <= UNDO_WIN_MS` (5s) (`422`)<br>&nbsp;&nbsp;4. `s->end_ms - now_epoch > UNDO_HIDE_MS` (còn > 30s cuối) (`422`)<br>• Lưu `was_buynow = buy_now_avail(s)`<br>• Khôi phục `s->price = s->prev_price`, `s->leader_id = s->prev_leader_id`<br>• **Chống hoàn tác dây chuyền:** đặt **`s->bid_time_ms = 0`**, **`s->prev_price = 0`**, **`s->prev_leader_id = -1`**<br>• Đặt `p->undo_used = 1`<br>• Transaction SQLite: `db_save_session(s)`, `db_save_part(p)`, `db_log("UNDO")`; nếu `!was_buynow && buy_now_avail(s)` → `db_log("BUYNOW_ON")`<br>• Trả `OK\tUNDO\t<sid>` + broadcast `EVT ROOM` + log `[ROOM]` | `400`, `403`, `404`, `409`, `422`, `500` |
| `BUYNOW` | `BUYNOW\t<sid>` | • Phải đăng nhập (`403`), ở phòng `u->room_id == sid` (`409`), `s->status == ST_ACTIVE` (`409`), `can_bid()` (`403`)<br>• Kiểm tra `buy_now_avail(s)` (`422` nếu không bật hoặc `price >= buy_price`)<br>• **Cho phép cả người đang dẫn đầu giá** dùng Mua ngay!<br>• Đặt `s->price = s->buy_price`, `s->leader_id = u->id`, `s->bid_time_ms = 0`<br>• Trả `OK\tBUYNOW\t<sid>\t<buy_price>`<br>• Gọi `close_auction(s, now_epoch, "BUYNOW")` *(không gia hạn)* | `400`, `403`, `404`, `409`, `422`, `500` |
| `CONFIRM` | `CONFIRM\t<sid>` | • Phải đăng nhập (`403`), `s->status == ST_PENDING && s->winner_id == u->id` (`403`/`409`)<br>• Tính `old_tier = tier_from_points(u->points)`, `pay_remain = s->price - s->deposit_amount`<br>• Transaction SQLite: `s->status = ST_ENDED`, `s->result = RES_WON`, `p->deposit_status = DEP_DEDUCTED`, `u->points += s->price` *(1 VNĐ = 1 điểm)*; `db_save_session`, `db_save_part`, `db_save_user`, `db_log("CONFIRM")`; nếu `new_tier != old_tier` → `db_log("TIER")`<br>• Trả `OK\tCONFIRM\t<sid>\t<pay_remain>\t<new_points>\t<new_tier>`<br>• Nếu `new_tier != old_tier` → gửi `EVT\tTIER\t<old_tier>\t<new_tier>\t<new_points>` + log `[ROOM]` | `400`, `403`, `404`, `409`, `500` |
| `REJECT` | `REJECT\t<sid>` | • Phải đăng nhập (`403`), `s->status == ST_PENDING && s->winner_id == u->id` (`403`/`409`)<br>• Gọi `reject_prize(s, now_epoch, "REJECT")` → trả `OK\tREJECT\t<sid>\t<violations>\t<lock_until_ms>\t<new_points>\t<new_tier>` | `400`, `403`, `404`, `409`, `500` |

---

## 4. Đợt 1 — Hai hàm lõi `close_auction()` / `reject_prize()` và `tick_auction()`

### 4.1. `close_auction(Session *s, long long now_epoch, const char *reason)`
1. Transaction `db_begin()`:
   * Nếu `s->leader_id < 0` (**không có lượt trả giá**):
     * `s->status = ST_ENDED`, `s->result = RES_NO_BID`, `s->winner_id = -1`, `s->bid_time_ms = 0`, `s->confirm_deadline_ms = 0`.
     * Hoàn cọc **tất cả** `Part` có `deposit_status == DEP_PAID` → `DEP_REFUNDED`, ghi `db_log("REFUND")`.
     * Ghi `db_log("ENDED", -1, "-", "NO_BID")`.
   * Ngược lại (**có người thắng `s->leader_id`**):
     * `s->status = ST_PENDING`, `s->result = RES_WON`, `s->winner_id = s->leader_id`, `s->bid_time_ms = 0`, `s->confirm_deadline_ms = now_epoch + CONFIRM_WIN_MS`.
     * Hoàn cọc mọi `Part` có `user_id != s->winner_id && deposit_status == DEP_PAID` → `DEP_REFUNDED`, ghi `db_log("REFUND")`.
     * Nếu `strcmp(reason, "BUYNOW") == 0` ghi `db_log("BUYNOW")`; ghi `db_log("ENDED", s->winner_id, ...)`.
   * `db_save_session(s)`, `db_commit()`.
2. **Thông báo sau commit:**
   * Broadcast `EVT\tENDED\t<sid>\t<result>\t<winner_or_->\t<final_price>` cho cả phòng.
   * Gửi `EVT\tREFUND\t<sid>\t<deposit_amount>` cho từng người thua đang online.
   * Nếu có người thắng online → gọi `send_win_notice(s, winner_fd, now_epoch)`.
3. **Bắt buộc dọn `room_id` cho MỌI user (kể cả offline!):**
   ```c
   for (int i = 0; i < g_user_count; i++) {
       if (g_users[i].room_id == s->id) g_users[i].room_id = -1;
   }
   ```

### 4.2. `reject_prize(Session *s, long long now_epoch, const char *reason)`
* Dùng chung cho cả lệnh `REJECT` và quá hạn `CONFIRM_WIN_MS` (`reason = "TIMEOUT"`):
1. `User *w = find_user(s->winner_id); Part *p = find_part(s->id, s->winner_id);`
2. Lưu `old_tier = tier_from_points(w->points)`, `deducted = 0`, `penalized = 0`.
3. Transaction `db_begin()`:
   * `s->status = ST_ENDED`, `s->result = RES_REJECTED`, `s->confirm_deadline_ms = 0`.
   * `p->deposit_status = DEP_FORFEITED`.
   * `w->violations++`.
   * Ghi `db_log(reason)`, `db_log("FORFEIT")`.
   * **Nếu `w->violations >= VIOLATION_LIMIT` (2 điểm vi phạm):**
     * `penalized = 1`, `w->violations = 0`, `w->lock_until_ms = now_epoch + LOCK_DUR_MS`.
     * Mức trừ điểm: `deducted = s->deposit_amount`; nếu `deducted > w->points` thì `deducted = w->points` (không âm!).
     * `w->points -= deducted`.
     * Ghi `db_log("PENALTY")`; nếu `tier_from_points(w->points) != old_tier` → ghi `db_log("TIER")`.
   * `db_save_session(s)`, `db_save_part(p)`, `db_save_user(w, now_epoch)`, `db_commit()`.
4. Gửi sự kiện đích danh (nếu winner đang online):
   * `EVT\tFORFEIT\t<sid>\t<deposit_amount>`
   * Nếu `penalized`: `EVT\tPENALTY\t<deducted>\t<new_points>\t<new_tier>\t<lock_until_ms>`
   * Nếu `new_tier != old_tier`: `EVT\tTIER\t<old_tier>\t<new_tier>\t<new_points>`

### 4.3. `tick_auction(long long now_epoch, long long now_mono)`
1. **Idle timeout (dùng `now_mono`):**
   * Duyệt `i = 0..MAX_CLIENTS-1`: nếu `g_conns[i].fd >= 0 && now_mono - g_conns[i].last_seen_ms > IDLE_TIMEOUT_MS` → `disconnect_conn(&g_conns[i], "idle_timeout")`.
2. **Phiên `ST_ACTIVE` (dùng `now_epoch`):**
   * Nếu `!s->warned && s->end_ms - now_epoch <= WARN_BEFORE_MS && now_epoch < s->end_ms`:
     * `s->warned = 1`, `db_save_session(s)`, broadcast `EVT\tWARN\t<sid>\t<end_ms>\t<now_epoch>`, log `[ROOM]`.
   * Nếu `now_epoch >= s->end_ms`:
     * Gọi `close_auction(s, now_epoch, "TIMEUP")`.
3. **Phiên `ST_PENDING` (dùng `now_epoch`):**
   * Nếu `now_epoch >= s->confirm_deadline_ms`:
     * Gọi `reject_prize(s, now_epoch, "TIMEOUT")`.

---

## 5. Bảo trì tầng SQLite (`src/db.c`)

Tầng SQLite 3 đã được cài đặt hoàn chỉnh và kiểm thử trong [tests/test_db.c](../tests/test_db.c). Khi tích hợp, Liêm chịu trách nhiệm rà soát và xử lý nếu phát sinh bug:
* Chạy kiểm tra bất kỳ lúc nào: `make test-db`
* Kiểm tra dữ liệu trực tiếp: `sqlite3 data/auction.db ".tables"` và `sqlite3 data/auction.db "SELECT * FROM auction_logs ORDER BY id;"`

---

## 6. Đợt 2 — Phần GUI riêng của Liêm

* Màn hình **Phòng đấu giá thời gian thực**:
  * Đếm ngược đồng bộ theo `end_ms - (local_now_ms + clock_offset_ms)`.
  * Hiển thị rõ vai trò `BIDDER` / `SPECTATOR` (chuyển về `SPECTATOR` ngay nếu nhận `ERR 403`).
  * Hộp xác nhận khi người dùng nhảy **≥ 3 bước giá**.
  * Nút **Hoàn tác** chỉ hiện trong 5s sau khi tự mình đặt giá và **ẩn hẳn khi còn ≤ 30s cuối** (hoặc khi đã dùng).
  * Nút **Mua ngay** tự bật/tắt theo `buy_price > 0 && price < buy_price`.
  * Hiển thị thông báo `EVT OUTBID`, `EVT WARN` (15s cuối), gia hạn `extensions/5`, `EVT ENDED`.
* Hộp thoại **Xác nhận / Từ chối nhận giải** khi nhận `EVT WIN` (có đếm ngược `confirm_deadline_ms`).

---

## 7. Kịch bản tự kiểm thử độc lập

1. Chạy `make test-db` → xác nhận `=== ALL test_db CHECKS PASSED ===`.
2. Sau khi ghép với Nhân & Trung (biên dịch `make demo`):
   * `JOIN` 2 lần cùng `sid` → cả 2 lần đều trả `OK JOIN` + `EVT ROOM` (idempotent).
   * `BID` thấp hơn `min_bid` → `ERR BID 422` có chứa con số `min_bid` mới nhất.
   * `BID` khi `leader_id == -1` → trước khi trả giá `EVT ROOM` có `price=0` và leader `-`.
   * `BID` đạt `>= buy_price` → kiểm tra `auction_logs` có `BUYNOW_OFF`; `UNDO` trong 5s (còn > 30s) → `auction_logs` có `BUYNOW_ON` và `bid_time_ms` reset về `0` (gọi `UNDO` lần 2 bị chặn!).
   * `BID` trong 15s cuối → gia hạn `+15s` đúng tối đa 5 lần; lần thứ 6 không gia hạn nữa.
   * Kết thúc phiên khi có 1 user offline đang ở phòng → user đó đăng nhập lại phải có `room_id == -1` (nếu là người thắng sẽ nhận `EVT WIN`).
   * `REJECT` 2 lần → kiểm tra mất cọc, trừ điểm không âm, khóa `LOCK_DUR_MS`, reset `violations = 0`, nhận đủ `EVT FORFEIT` / `EVT PENALTY` / `EVT TIER`.
