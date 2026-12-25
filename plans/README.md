# Kế hoạch triển khai song song Nhóm 11 (Không xung đột)

> **Tài liệu chuẩn:**
> - Đặc tả kỹ thuật & phân công: [Dac_ta_he_thong_phan_cong_nhom_11.md](../doc/Dac_ta_he_thong_phan_cong_nhom_11.md)
> - Đặc tả nghiệp vụ (bản rút gọn): [Đặc_tả_nghiệp_vụ_hệ_thống_mô_phỏng_đấu_giá_trực_tuyến_1.md](../doc/Đặc_tả_nghiệp_vụ_hệ_thống_mô_phỏng_đấu_giá_trực_tuyến_1.md)
>
> *(Bản rút gọn đã chốt: **4 bảng SQLite**, **2 hạng Thường/VIP**, không hoàn tác giá, không đăng ký nhắc lịch, `EVT REMIND` gửi **chỉ `ROLE_USER` online**, giữ `PROFILE`/`UPDATE`/`PASSWD`, chỉ khóa 24h khi đủ 2 vi phạm — không trừ điểm/hạ hạng, `LOG` chỉ Admin, `tick_idle()` ở `server_main.c`.)* **Tuyệt đối không sử dụng `HW7` và `HW8`; code của ai chỉ ánh xạ HW của người đó.**

---

## 1. Cấu trúc 3 tầng & Ma trận sở hữu file (Zero Conflict)

| File / Thư mục | Chủ sở hữu | Trạng thái | Ánh xạ HW riêng |
| --- | --- | --- | --- |
| `src/common/common.h`, `server.h`, `state.c`, `net.c`, `logger.h`, `logger.c` | **Nhân** *(dùng chung)* | ✅ Xong & đồng bộ | [mapping-hw-nhan.md](../doc/mapping-hw-nhan.md) |
| `src/server/server_main.c`, `src/server/auth.c`, `Makefile` | **Nhân** | ✅ Xong & đồng bộ | [mapping-hw-nhan.md](../doc/mapping-hw-nhan.md) |
| `src/client/client.c` | **Trung** | ✅ Xong & đồng bộ | [mapping-hw-trung.md](../doc/mapping-hw-trung.md) |
| `src/server/lobby.c` | **Trung** | ✅ Xong & đồng bộ | [mapping-hw-trung.md](../doc/mapping-hw-trung.md) |
| `scripts/lan-check.sh`, `tests/test_e2e.py` | **Trung** | ✅ Xong & đồng bộ | [mapping-hw-trung.md](../doc/mapping-hw-trung.md) |
| `src/server/auction.c` | **Liêm** | ✅ Xong & đồng bộ | [mapping-hw-liem.md](../doc/mapping-hw-liem.md) |
| `src/server/db.h`, `src/server/db.c`, `tests/test_db.c` | **Liêm** | ✅ Xong & đồng bộ | [mapping-hw-liem.md](../doc/mapping-hw-liem.md) |

---

## 2. Hợp đồng gọi chéo (`src/common/server.h`)

* **Nhân (`src/common/state.c`):** `g_users[MAX_USERS]`, `g_sessions[MAX_SESSIONS]`, `g_parts[MAX_PARTS]`, `find_user(id)`, `find_user_by_name(uname)`, `code_in_use(code)`, `find_session(id)`, `find_part(sid, uid)`, `get_or_create_part(sid, uid)`, `sha256_hex()`, `hash_password()`, `verify_password()`.
* **Nhân (`src/server/server_main.c` & `src/common/net.c`):** `send_all`, `send_line`, `now_epoch_ms`, `now_mono_ms`, `trim_line`, `sanitize_field`, `parse_ll`, `parse_int_range`, `print_lan_ips`, `reply_ok`, `reply_err`, `disconnect_conn`, `tick_idle(now_mono)`, `handle_auth_cmd`.
* **Trung (`src/server/lobby.c`):** `tier_from_points` (2 hạng `TIER_THUONG`/`TIER_VIP`), `is_locked`, `has_pending_confirm`, `buy_now_avail`, `can_bid`, `handle_lobby_cmd`, `tick_lobby(now_epoch)`.
* **Liêm (`src/server/auction.c` & `src/server/db.h`):** `db_*` (7 hàm chính + 3 hàm transaction), `send_to_user`, `broadcast_room`, `send_room_state`, `send_win_notice`, `handle_auction_cmd`, `tick_auction(now_epoch)`.

---

## 3. Liên kết kế hoạch & tài liệu ánh xạ HW

* **Đỗ Hồng Nhân (20235797):** [plan-nhan.md](plan-nhan.md) | [mapping-hw-nhan.md](../doc/mapping-hw-nhan.md)
* **Trịnh Đức Trung (20235854):** [plan-trung.md](plan-trung.md) | [mapping-hw-trung.md](../doc/mapping-hw-trung.md)
* **Nguyễn Khắc Thanh Liêm (20235764):** [plan-liem.md](plan-liem.md) | [mapping-hw-liem.md](../doc/mapping-hw-liem.md)

---

## 4. Việc còn lại để chốt Đợt 1 & bước sang Đợt 2

- [x] Đồng bộ toàn bộ `src/` (3 thư mục: `common/`, `server/`, `client/`) về đặc tả rút gọn 4 bảng / 2 hạng.
- [x] Pass `make clean && make && make demo && make test-db`, `python3 tests/test_e2e.py` (cả bản `demo` và `asan`).
- [ ] Merge thống nhất `feat/trung-client-lobby-lan` → `main` (và đồng bộ nhánh `ref`).
- [ ] Chạy nghiệm thu thực tế **6 bước mạng LAN ≥ 2 máy vật lý + Wireshark** (Trung điều phối).
- [ ] **Đợt 2:** Chốt 1 framework GUI (`Python Tkinter` hoặc `PyQt6`), không tự đăng nhập lại khi nhận `EVT KICKED`, hỏi xác nhận khi mức đặt ≥ `min_bid + 3 * step`.
