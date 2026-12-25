# Kế hoạch triển khai chi tiết — Nguyễn Khắc Thanh Liêm (20235764)

> **File phụ trách:** `src/server/auction.c`, `src/server/db.h`, `src/server/db.c`, `tests/test_db.c`
> **Tài liệu ánh xạ HW (CHỈ dùng HW của Liêm):** [mapping-hw-liem.md](../doc/mapping-hw-liem.md)
> **Ràng buộc:** **KHÔNG dùng `HW7`, `HW8`**; không dùng `fork`, `pthread`, `SIGIO`; luôn tra RAM bằng `find_*()`.

---

## 1. Phạm vi kỹ thuật Đợt 1 (đã đồng bộ đặc tả rút gọn)

1. **Phát sự kiện thời gian thực (`src/server/auction.c`):**
   * `send_to_user(uid, line)` và `broadcast_room(sid, except_uid, line)` cô lập lỗi từng kết nối (`disconnect_conn()` khi gửi thất bại).
   * `send_room_state`: `EVT\tROOM\t<sid>\t<price>\t<leader_or_->\t<end_ms>\t<server_time_ms>\t<extensions>` (đã bỏ `bid_time_ms`).
   * `send_win_notice`: `EVT\tWIN\t<sid>\t<final_price>\t<deposit>\t<pay_remain>\t<confirm_deadline_ms>\t<server_time_ms>`.
2. **Lệnh phòng & đấu giá (`src/server/auction.c`):**
   * `JOIN`: `ST_ACTIVE`, idempotent khi `u->room_id == sid`; đang ở phòng khác thì `409` nếu là `BIDDER`, tự chuyển phòng nếu là `SPECTATOR`/`ADMIN`; trả `OK\tJOIN\t<sid>\t<BIDDER|SPECTATOR>\t<start_price>\t<step>\t<buy_price>` + `EVT ROOM`.
   * `LEAVE`: kiểm tra `args != NULL -> 400`, giữ nguyên giá dẫn đầu.
   * `BID`: kiểm tra `can_bid()`, cấm tự tố giá (`409`), `ERR BID 422` kèm `min_bid` mới nhất, trần 5 bước, chống bắn tỉa (`+15s`, tối đa 5 lần, reset `warned = 0`), ghi `BUYNOW_OFF` khi `price >= buy_price`.
   * `BUYNOW`: cho phép cả người dẫn đầu, chốt ngay không gia hạn.
   * `CONFIRM`: trừ cọc, cộng điểm (1 VNĐ = 1 điểm), đủ 50M lên `TIER_VIP`, gửi `EVT\tTIER\t<new_tier>\t<points>`, ghi `db_log("TIER")`.
   * `REJECT` / quá hạn `confirm_deadline_ms`: mất cọc (`DEP_FORFEITED`), `+1` vi phạm; đủ 2 vi phạm → khóa `LOCK_DUR_MS` (24h / 60s `DEMO_MODE`), reset `violations = 0`, **không trừ điểm, không hạ hạng**, ghi `db_log("LOCK")`, trả `OK\tREJECT\t<sid>\t<violations>\t<lock_until_ms>`, gửi `EVT\tFORFEIT` + `EVT\tPENALTY\t<lock_until_ms>`.
   * `tick_auction(long long now_epoch)` (1 tham số; `tick_idle` đã chuyển về `src/server/server_main.c`): cảnh báo 15s cuối (`EVT WARN`), hết giờ gọi `close_auction()` (reset `room_id = -1` cả user offline), quá hạn `ST_PENDING` gọi `reject_prize()`.
3. **Tầng SQLite 3 (`src/server/db.h`, `src/server/db.c`, `tests/test_db.c`):**
   * 4 bảng (`users`, `sessions` gộp thông tin SP + `idx_sessions_code`, `participants` 3 cột, `auction_logs`), WAL + `NORMAL` + `foreign_keys=ON` + `busy_timeout=3000`.
   * 7 hàm chính (`db_init`, `db_close`, `db_save_user`, `db_save_session`, `db_save_part`, `db_log`, `db_send_logs`) + 3 hàm transaction (`db_begin`, `db_commit`, `db_rollback`).
   * Seed Admin mặc định (`admin`/`admin123`), khôi phục gián đoạn (`ST_ACTIVE` → `RES_INTERRUPTED` + hoàn cọc, giữ `ST_PENDING`).

---

## 2. Ánh xạ HW tóm tắt (CHỈ HW của Liêm)

* `1/main.c`: `load`, `save`, `signin`, `search` → `src/server/db.c`
* `5/server.c`: `load`, `save` (lưu bền trạng thái khóa) → `src/server/db.c`
* `4/server.c`, `12/server.c`: `reply`, vòng lặp broadcast *(không mang `SIGIO`/UDP)* → `src/server/auction.c`
* `9/server.c`, `11/server.c`: `select()`, `send_all`, `send_line`, `memchr` + `memmove`, `process_client`, `ClientState`, `FD_SETSIZE` → `src/server/auction.c`

---

## 3. Đợt 2 — Phần GUI riêng của Liêm

* Màn hình Phòng đấu giá thời gian thực: đếm ngược theo `end_ms - (local_now_ms + clock_offset_ms)`, vai trò `BIDDER`/`SPECTATOR`, hỏi xác nhận khi đặt giá ≥ `min_bid + 3 * step`, nút Mua ngay bật/tắt theo `buy_price > 0 && price < buy_price`, hiển thị `OUTBID`/`WARN`/`extensions/5`/`ENDED`.
* Hộp thoại Xác nhận / Từ chối nhận giải khi nhận `EVT WIN`.
