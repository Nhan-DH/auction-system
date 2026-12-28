# Kịch bản Kiểm thử Thủ công (Manual QA Script) — Hệ thống Đấu giá Trực tuyến (Nhóm 11)

> **Mục đích:** Đây là kịch bản **để người thực hiện thao tác tay trên GUI** nhằm kiểm chứng từng quy tắc trong [Đặc_tả_nghiệp_vụ_hệ_thống_mô_phỏng_đấu_giá_trực_tuyến_1.md](Đặc_tả_nghiệp_vụ_hệ_thống_mô_phỏng_đấu_giá_trực_tuyến_1.md) và [Dac_ta_he_thong_phan_cong_nhom_11.md](Dac_ta_he_thong_phan_cong_nhom_11.md).
> **Lưu ý:** Toàn bộ kịch bản chạy ở chế độ **`DEMO_MODE`** (`make demo`): thời lượng phiên = **2 phút**, nhắc lịch trước = **30 giây**, hạn xác nhận giải = **60 giây**, thời gian khóa vi phạm = **60 giây**.

---

## 0. Chuẩn bị môi trường (3 terminal + 3 tab trình duyệt)

1. **Terminal 1 — Biên dịch & chạy Server:**
   ```bash
   # Chỉ xóa data/logs nếu muốn reset toàn bộ DB về trắng:
   # rm -rf data logs
   make demo
   ./auction_server 5500 -v
   ```
   - **Kỳ vọng:** Log `[BOOT]` in `mode=DEMO`, danh sách IPv4 LAN, đường dẫn `logs/run_YYYYMMDD_HHMMSS_port5500/01_server_events.log` (heartbeat `PING->PONG` tách riêng sang `02_server_heartbeat.log`, log client cùng máy xếp trong `clients/`); log `[DB]` nạp `data/auction.db` (hoặc `seed Admin mac dinh user=admin` khi DB mới).

2. **Terminal 2 — Chạy Web GUI (gọi `./auction_client` qua pipe):**
   ```bash
   make gui
   ```
   *(hoặc `python3 gui/app.py --port 8080`)*
   - **Kỳ vọng:** In `http://127.0.0.1:8080`.

3. **Mở 3 tab trình duyệt** tại `http://127.0.0.1:8080`:
   - **Tab 1:** dùng cho **Admin** (`admin` / `admin123`).
   - **Tab 2:** dùng cho **User A** (`alice` / `secret123`).
   - **Tab 3:** dùng cho **User B** (`bob` / `secret123`).
   - *(Tùy chọn)* Mở thêm **Tab 4** để kiểm tra đá phiên (`KICKED`), `User C` hoặc chế độ Sáng/Tối.

4. **Kiểm tra giao diện cơ bản (Light / Dark & Responsive):**
   - Giao diện mặc định là **Sáng (Light Mode)** rõ nét; bấm nút **Mặt trăng / Mặt trời** góc phải header để chuyển sang **Tối (Dark Mode)** và tải lại trang (`F5`) → giữ nguyên chế độ đã chọn.
   - Thu hẹp cửa sổ trình duyệt xuống kích thước điện thoại (~375px) và mở rộng lại (~1440px) → kiểm tra màn hình Đăng nhập/Sảnh chờ/Phòng đấu giá không bị tràn ngang.

---

## 1. Tài khoản, Đăng nhập 1 phiên & Quản lý hồ sơ

### TC-01: Kết nối Server & Đăng ký tài khoản mới
- **Thao tác:**
  1. Ở **Tab 1, 2, 3**, giữ `127.0.0.1` / `5500`, bấm **Kết nối**.
  2. Ở **Tab 2**, chuyển sang tab **Đăng ký**, nhập: `alice` / `0911111111` / `alice@test.com` / `secret123` → bấm **Tạo tài khoản mới**.
  3. Lặp lại ở **Tab 3** với: `bob` / `0922222222` / `bob@test.com` / `secret123`.
  4. Thử đăng ký trùng username `alice` hoặc trùng SĐT `0911111111`.
- **Kỳ vọng:**
  - Tạo thành công `alice` và `bob`, tự chuyển sang form **Đăng nhập**.
  - Trùng username/SĐT/email báo lỗi `[409]`.
  - Mật khẩu trong `logs/server_*.log` và `logs/client_*.log` luôn bị che thành `pass=***`.

### TC-02: Đăng nhập mặc định Admin & Đăng nhập sai
- **Thao tác:**
  1. Ở **Tab 1**, bấm **Điền nhanh Admin** rồi nhập sai mật khẩu → bấm **Đăng nhập**.
  2. Sửa lại `admin` / `admin123` → bấm **Đăng nhập**.
  3. Đăng nhập `alice` ở **Tab 2** và `bob` ở **Tab 3**.
- **Kỳ vọng:**
  - Sai mật khẩu báo `[401]`.
  - Admin thấy tab **Tạo phiên**, **Tài khoản** (không có tab **Lịch sử của tôi**).
  - `alice` & `bob` thấy hạng **Thường**, **0 điểm**, **0/2 vi phạm**, có tab **Lịch sử của tôi** (không thấy tab **Tạo phiên**/**Tài khoản**).

### TC-03: Đá phiên cũ khi đăng nhập trùng (1 phiên / tài khoản)
- **Thao tác:**
  1. Mở **Tab 4**, kết nối server và đăng nhập bằng `alice` / `secret123`.
  2. Quay lại xem **Tab 2**.
- **Kỳ vọng:**
  - **Tab 2** hiện banner đỏ **"Phiên đăng nhập đã bị ngắt: Tai khoan dang nhap tu thiet bi khac"** và **không** tự đăng nhập lại.
  - **Tab 4** hoạt động bình thường với `alice`.
  - Đóng **Tab 4** và đăng nhập lại `alice` ở **Tab 2** để tiếp tục.

### TC-04: Hồ sơ cá nhân (`PROFILE`, `UPDATE`, `PASSWD`) & Danh sách Admin (`USERS`)
- **Thao tác:**
  1. Ở **Tab 2 (`alice`)**, vào tab **Hồ sơ**:
     - Thử sửa SĐT sang `0922222222` (trùng `bob`) → bấm **Lưu thay đổi**.
     - Sửa sang `0911111199` và `alice_new@test.com` → bấm **Lưu thay đổi**.
     - Ở ô **Đổi mật khẩu**: nhập sai mật khẩu cũ → báo lỗi; sau đó đổi `secret123` → `newpass123`.
     - Bấm **Đăng xuất**, đăng nhập lại với `newpass123` (lưu ý đổi lại `secret123` nếu muốn).
  2. Ở **Tab 1 (Admin)**, vào tab **Tài khoản**.
- **Kỳ vọng:**
  - Trùng SĐT báo `[409]`.
  - Đổi mật khẩu thành công, đăng nhập bằng mật khẩu mới OK.
  - Tab **Tài khoản** của Admin hiển thị đúng `admin`, `alice`, `bob` với trạng thái **Online**, hạng, điểm và vi phạm.

---

## 2. Tạo phiên, Kiểm tra ràng buộc, Hủy phiên & Tái sử dụng mã SP

### TC-05: Validation khi Admin tạo phiên (`CREATE`)
- **Thao tác:** Ở **Tab 1 (Admin)** → **Tạo phiên**:
  1. Chọn ảnh mẫu `assets/sample-watch.svg` → xác nhận ảnh xem trước hiển thị đúng.
  2. Thử các trường hợp sai:
     - `step` = `99999` khi `start_price` = `1000000` (nhỏ hơn 1/10).
     - `buy_price` = `4000000` (nhỏ hơn 5×) hoặc `11000000` (lớn hơn 10×).
     - Thời gian mở phòng ở quá khứ.
  3. Tạo **Phiên #1 (kiểm tra làm tròn cọc & hủy):**
     - Mã: `SP-HUY`, Tên: `Bình gốm thử hủy`, Hạng: `Thường`, Ảnh: `assets/sample-vase.svg`
     - `start_price`: `1002`, `step`: `101`, `buy_price`: `0` (tắt), `deposit_rate`: `25%` → kiểm tra hiển thị cọc làm tròn = **`251 đ`** (`1002 * 25 / 100 = 250.5 -> 251`).
     - Thời gian mở: bấm preset **`+60 giây`** → bấm **Tạo phiên đấu giá**.
- **Kỳ vọng:**
  - Các trường hợp sai bị chặn (báo lỗi rõ ràng ngay dưới form).
  - Phiên #1 tạo thành công, xuất hiện ở **Sảnh chờ** nhóm **Sắp diễn ra** với đếm ngược **Mở phòng sau**.

### TC-06: Nộp cọc, Hủy phiên (`CANCEL`) & Tái đấu giá mã sản phẩm
- **Thao tác:**
  1. Ở **Tab 2 (`alice`)**, vào **Sảnh chờ** → bấm **Nộp cọc** ở Phiên #1 (`SP-HUY`) → xem chi tiết → bấm **Nộp tiền cọc (Mô phỏng)** → **Xác nhận đã thanh toán**.
  2. Ở **Tab 1 (Admin)**, tạo thử 1 phiên mới cũng dùng mã `SP-HUY` khi Phiên #1 đang **Sắp diễn ra** → phải bị từ chối `[409]`.
  3. Ở **Tab 1 (Admin)**, quay về **Sảnh chờ**, bấm **Hủy phiên** trên Phiên #1 → **Hủy phiên ngay**.
  4. Ngay sau đó, Admin tạo lại 1 phiên mới dùng đúng mã **`SP-HUY`**.
- **Kỳ vọng:**
  - Khi hủy Phiên #1, **Tab 2 (`alice`)** nhận ngay toast **đã bị Admin hủy** và **hoàn cọc mô phỏng 251 đ**.
  - Trạng thái cọc của `alice` trong **Lịch sử của tôi** là **`Đã hoàn`**.
  - Admin tạo lại phiên mới bằng mã `SP-HUY` **thành công** (vì phiên cũ đã `Đã hủy`).

---

## 3. Sảnh chờ, Nhắc lịch (`EVT REMIND`), Tiền cọc & Vào phòng

### TC-07: Nhắc lịch 30s (chỉ gửi `User`, không gửi `Admin`)
- **Thao tác:**
  1. Ở **Tab 1 (Admin)**, tạo **Phiên #3** (dùng để test đấu giá thủ công, Mua ngay, chống bắn tỉa):
     - Mã: `DH-01`, Tên: `Đồng hồ cơ Chronograph`, Hạng: `Thường`, Ảnh: `assets/sample-watch.svg`
     - `start_price`: `1000000`, `step`: `100000`, `buy_price`: `5000000`, `deposit_rate`: `25%` (cọc **`250.000 đ`**)
     - Thời gian mở: bấm preset **`+45 giây`**.
  2. Đợi đồng hồ còn **30 giây** trước giờ mở.
  3. Kiểm tra song song **Tab 1 (Admin)**, **Tab 2 (`alice`)**, **Tab 3 (`bob`)**.
- **Kỳ vọng:**
  - **Tab 2 (`alice`)** và **Tab 3 (`bob`)** nhận banner & toast **Nhắc lịch: Phiên #3 sắp mở!**.
  - **Tab 1 (Admin)** **KHÔNG** nhận banner/toast nhắc lịch.
  - Thử tìm kiếm `DH-01` và lọc theo hạng **VIP** / trạng thái **Sắp diễn ra** ở thanh filter Sảnh chờ hoạt động mượt.

### TC-08: Nộp cọc trước giờ mở & Quyền `BIDDER` vs `SPECTATOR`
- **Thao tác:**
  1. Trước khi Phiên #3 mở:
     - **Tab 2 (`alice`)** bấm **Chi tiết** → **Nộp tiền cọc (Mô phỏng)** → **Xác nhận đã thanh toán** (`250.000 đ`).
     - **Tab 3 (`bob`)** **chưa** nộp cọc vội (để kiểm tra Spectator).
  2. Đợi Phiên #3 tự chuyển sang **Đang đấu giá** (không có toast/lệnh `EVT OPENED`, bấm **Làm mới** nếu cần).
  3. Cả 3 tab bấm **Vào phòng** ở Phiên #3.
- **Kỳ vọng:**
  - **Tab 2 (`alice`)**: nhãn **`BIDDER`**, thấy đầy đủ nút **Đặt giá**, quick-bid và **Mua ngay 5.000.000 đ**.
  - **Tab 3 (`bob`)**: nhãn **`SPECTATOR (Chỉ xem)`**, hiện thông báo chưa nộp cọc; vào **Chi tiết SP** không còn nút nộp cọc (vì phiên đã diễn ra).
  - **Tab 1 (Admin)**: nhãn **`SPECTATOR (Chỉ xem)`**, ghi rõ Admin chỉ theo dõi trực tiếp.

### TC-09: Quy tắc 1 người / 1 phòng cho Bidder & Rời phòng giữ giá
- **Thao tác:** *(Tạo 2 phiên **Phiên A** và **Phiên B** đều `Đang đấu giá`)*
  1. Cho `alice` nộp cọc cả **A** và **B** trước khi mở.
  2. `alice` vào phòng **A** (`BIDDER`), đặt giá **`1.000.000 đ`**.
  3. Chưa rời phòng **A**, sang **Sảnh chờ** bấm **Vào phòng B** → **Kỳ vọng:** báo lỗi **`[409] Hay roi phong hien tai truoc`**.
  4. Quay lại phòng **A**, bấm **Rời phòng**, rồi vào phòng **B** → **Kỳ vọng:** vào thành công (`BIDDER`).
  5. Vào lại phòng **A** (rời B trước) → **Kỳ vọng:** giá dẫn đầu **`1.000.000 đ` của `alice` vẫn được giữ nguyên**.
  6. Đối với **Admin** hoặc **Spectator (`bob`)**: đang ở phòng **A**, bấm thẳng **Vào phòng B** không cần rời → **Kỳ vọng:** tự chuyển phòng thành công.

---

## 4. Diễn biến đấu giá: Đặt giá thủ công, Mua ngay & Chống bắn tỉa

### TC-10: Đặt giá thủ công, xác nhận nhảy giá ≥ 3 bước, cấm tự tố & `OUTBID`
*(Chuẩn bị 1 phiên `Đang đấu giá` có `start_price = 1.000.000`, `step = 100.000`, `buy_price = 5.000.000`, cả `alice` và `bob` đều đã nộp cọc và đang ở trong phòng.)*
- **Thao tác:**
  1. Kiểm tra trạng thái ban đầu: hiện **`Chưa có lượt giá`**.
  2. **`alice`** chọn mức **`Tối thiểu`** (`1.000.000 đ`) → bấm **Đặt giá**.
  3. Kiểm tra nút **Đặt giá** của `alice`: bị vô hiệu (cấm tự tố giá).
  4. **`bob`** thử nhập `1.600.000` (cao hơn `1.000.000 + 5 * 100.000 = 1.500.000`) → bấm **Đặt giá**.
  5. **`bob`** bấm nút quick-bid **`+3 bước`** (`1.400.000 đ`, vì `minBid = 1.100.000` → `1.400.000 = minBid + 3*step`) → bấm **Đặt giá**.
  6. Bấm **Xác nhận đặt 1.400.000 đ** trên hộp thoại **Xác nhận nhảy giá lớn**.
- **Kỳ vọng:**
  - Bước 2: cả phòng cập nhật ngay `1.000.000 đ` (dẫn đầu: `alice`).
  - Bước 3: `alice` không đặt giá thủ công tiếp được.
  - Bước 4: bị từ chối (vượt trần 5 bước — form HTML hoặc lỗi `[422]`).
  - Bước 5: GUI **bắt buộc** hiện hộp thoại **Xác nhận nhảy giá lớn** trước khi gửi.
  - Bước 6: **`alice`** nhận ngay toast cảnh báo **`Bạn vừa bị bob vượt giá`**.

### TC-11: Vô hiệu hóa Mua ngay khi giá ≥ `buy_price`
- **Thao tác:** *(Trên phiên có `start_price = 1.000.000`, `step = 1.000.000`, `buy_price = 5.000.000`)*
  1. Cho `alice` và `bob` đặt giá luân phiên đẩy giá hiện tại lên **`5.000.000 đ`** (hoặc cao hơn).
- **Kỳ vọng:**
  - Nút **Mua ngay** trên màn hình cả `alice` và `bob` tự động **bị vô hiệu** (`disabled`), kèm dòng giải thích *"Đã bị vô hiệu hóa vì giá hiện tại đã đạt hoặc vượt giá mua ngay"*.
  - Trong `Nhật ký` của Admin có dòng `BUYNOW_OFF`.

### TC-12: Cảnh báo 15 giây cuối & Chống bắn tỉa (tối đa 5 lần)
- **Thao tác:** *(Chờ 1 phiên `Đang đấu giá` đếm còn `≤ 15 giây`)*
  1. Quan sát khi đồng hồ chạm **00:15**.
  2. Cho `alice` và `bob` luân phiên đặt giá **mỗi khi đồng hồ còn ≤ 15 giây**, lặp lại đủ **6 lần**.
- **Kỳ vọng:**
  - Ở `00:15`: hiện banner đỏ **Cảnh báo sắp hết giờ!**, ô đồng hồ đổi màu đỏ và nhấp nháy.
  - 5 lượt đầu: mỗi lượt cộng thêm **+15 giây**, bộ đếm hiển thị `Gia hạn: 1/5` → `5/5`, ghi nhận `EXTEND` trong **Nhật ký** Admin.
  - Lượt thứ 6: giá vẫn hợp lệ nhưng **KHÔNG** cộng thêm giây (`5/5`), đồng hồ đếm thẳng về `00:00`.

---

## 5. Mua ngay, Xác nhận giải, Lên hạng VIP & Khóa vi phạm 24h (60s demo)

### TC-13: Mua ngay khi đang dẫn đầu & Xác nhận nhận giải lên hạng VIP
- **Thao tác:**
  1. Admin tạo phiên **VIP-TEST**: `start_price = 10.000.000`, `step = 1.000.000`, `buy_price = 50.000.000`, `deposit_rate = 20%` (cọc **`2.000.000 đ`**), hạng `Thường`, mở sau `+45s`.
  2. **`alice`** và **`bob`** nộp cọc. Khi mở phòng, **`alice`** đặt giá `10.000.000 đ` (đang dẫn đầu).
  3. Ngay khi đang dẫn đầu, **`alice`** bấm **Mua ngay 50.000.000 đ** → **Xác nhận Mua ngay** *(thử làm cả khi còn ≤ 15s nếu muốn xác nhận không gia hạn)*.
  4. Kiểm tra **Tab 3 (`bob`)** và **Tab 2 (`alice`)**.
  5. Trên modal **Xác nhận nhận giải** của **`alice`**, kiểm tra:
     - Giá chốt: `50.000.000 đ`
     - Tiền cọc đã giữ (được trừ): `- 2.000.000 đ`
     - **Số tiền còn phải thanh toán: `48.000.000 đ`**
  6. Bấm **Để sau** (thử cố vào một phiên khác khi đang pending confirm → kiểm tra bị khóa `SPECTATOR`), rồi bấm **Xác nhận ngay** trên banner vàng → **Xác nhận nhận giải**.
- **Kỳ vọng:**
  - Người dẫn đầu vẫn được Mua ngay.
  - Phiên chuyển thẳng `Chờ xác nhận` (không gia hạn).
  - **`bob`** nhận ngay toast **hoàn cọc mô phỏng 2.000.000 đ**.
  - Sau khi `alice` xác nhận: **`alice`** được **+50.000.000 điểm**, nhận toast **nâng lên hạng VIP**, badge góc phải đổi sang **`VIP`**.
  - Lịch sử của `alice`: cọc = **`Đã trừ vào giá`**, kết quả = **`Có người thắng`**.

### TC-14: Kiểm tra phòng VIP sau khi lên hạng
- **Thao tác:**
  1. Admin tạo 1 phiên hạng **`VIP`** (`min_tier = 1`).
  2. **`bob`** (vẫn hạng `Thường`) bấm **Nộp cọc** → nút bị vô hiệu / báo lỗi chưa đủ hạng VIP.
  3. **`alice`** (đã lên `VIP`) bấm **Nộp cọc** → nộp thành công!

### TC-15: Từ chối nhận giải 2 lần → Khóa đấu giá (60s demo), **KHÔNG trừ điểm / KHÔNG hạ hạng**
- **Thao tác:**
  1. Tạo 2 phiên Thường giá nhỏ (hoặc `start_price = 1.000.000`, `buy_price = 5.000.000`). Cho **`alice`** (đang **VIP, 50.000.000 điểm**) thắng cả 2 phiên lần lượt.
  2. **Lần 1:** khi hiện modal **Xác nhận nhận giải**, **`alice`** bấm **Từ chối nhận giải** → **Vẫn từ chối**.
     - Kiểm tra **Hồ sơ** của `alice`: vi phạm **`1 / 2`**, vẫn `VIP` / `50.000.000 điểm`, chưa bị khóa; lịch sử ghi cọc **`Đã mất`**.
  3. **Lần 2:** cho `alice` thắng phiên tiếp theo rồi bấm **Từ chối nhận giải** → **Vẫn từ chối** *(hoặc để hết 60 giây không bấm để test `TIMEOUT`)*.
- **Kỳ vọng:**
  - **`alice`** nhận toast đỏ **"đã đủ 2 điểm vi phạm và bị khóa quyền đấu giá"**, bị mất cọc.
  - **Vi phạm reset về `0 / 2`**, trạng thái **Đang bị khóa** (đếm ngược **60 giây** ở `DEMO_MODE`).
  - **Điểm tích lũy vẫn giữ nguyên `50.000.000 điểm`**, **hạng vẫn là `VIP`** (không trừ điểm, không hạ hạng).
  - Trong thời gian khóa, `alice` vẫn đăng nhập và vào phòng **Chỉ xem (`SPECTATOR`)**, nhưng **không** nộp cọc / đặt giá / mua ngay được (`[403]`).
  - Các người thua của phiên **không** bị thu lại tiền cọc đã hoàn.
  - Phiên bị từ chối có thể tạo phiên mới bằng cùng mã sản phẩm.

---

## 6. Lịch sử User, Nhật ký Admin, Mất kết nối & Khởi động lại Server

### TC-16: Đối chiếu `HISTORY` (User) vs `LOG` (Admin)
- **Thao tác:**
  1. **`alice`** vào tab **Lịch sử của tôi**.
  2. **Admin** vào **Sảnh chờ** → bấm **Nhật ký** ở một phiên đã đấu giá.
- **Kỳ vọng:**
  - User chỉ thấy **1 dòng / phiên đã nộp cọc** (gồm sản phẩm, trạng thái, kết quả, giá chốt, người thắng, trạng thái cọc), **không** thấy từng lượt giá.
  - Admin thấy đầy đủ dòng thời gian: `CREATE`, `DEPOSIT`, `OPENED`, `BID`, `BUYNOW`/`BUYNOW_OFF`, `EXTEND`, `ENDED`, `REFUND`, `CONFIRM`/`REJECT`/`TIMEOUT`, `FORFEIT`, `LOCK`, `TIER`.

### TC-17: Mất kết nối đột ngột > 30s & Khôi phục khi Server khởi động lại
- **Thao tác A (Mất kết nối client > 30s):**
  1. Mở 1 terminal chạy trực tiếp `./auction_client 127.0.0.1 5500 -v` hoặc đóng đột ngột tab của `bob` khi `bob` đang dẫn đầu giá trong phòng.
  2. Chờ quá 30s (nếu client bị ngắt mạng) → kiểm tra log server `[NET]`.
  3. Đăng nhập lại `bob`: nếu phiên còn `Đang đấu giá` → GUI tự gửi `JOIN <room_id>` vào lại phòng; nếu phiên đã sang `Chờ xác nhận` → hiện ngay modal **Xác nhận nhận giải**.
- **Thao tác B (Khởi động lại server giữa phiên):**
  1. Khi có 1 phiên đang `Đang đấu giá` (đã có người nộp cọc), nhấn **`Ctrl+C`** ở **Terminal 1 (Server)** → kiểm tra server đóng SQLite sạch (`db_close`).
  2. Chạy lại `./auction_server 5500 -v`.
- **Kỳ vọng:**
  - Log `[DB]` báo `interrupted=1`.
  - Phiên đang chạy dở chuyển thành **`Đã kết thúc` (`Gián đoạn`)**, cọc của người tham gia chuyển thành **`Đã hoàn`**, **không ai bị +1 vi phạm**.

---

## 7. Kiểm thử mạng LAN nhiều máy & Đối chiếu Wireshark (3 nguồn)

1. **Trên máy Server:**
   ```bash
   ./scripts/lan-check.sh server 5500
   ```
   - Ghi lại IPv4 LAN (vd `192.168.1.15`). Mở firewall TCP cổng `5500`.
2. **Mở Wireshark** trên máy Server, chọn đúng card mạng LAN (`en0` trên macOS, `wlan0`/`eth0` trên Ubuntu — **không** chọn `Loopback`). Dùng 4 filter:
   - `tcp.port == 5500`
   - `tcp.port == 5500 && tcp.len > 0`
   - `ip.addr == <IP_CLIENT_LAN> && tcp.port == 5500`
   - `tcp.port == 5500 && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)`
3. **Trên máy Client (khác máy vật lý cùng mạng LAN / hotspot):**
   ```bash
   ./scripts/lan-check.sh client <IP_SERVER_LAN> 5500
   ```
   - Xác nhận `nc -vz` báo `succeeded`.
   - Trong GUI (máy chạy `python3 gui/app.py`), nhập **`<IP_SERVER_LAN>`** và **`5500`**, bấm **Kết nối**, thực hiện đặt giá thực tế.
4. **Đối chiếu 3 nguồn bằng chứng:**
   - **Wireshark:** chuột phải 1 gói TCP → **Follow → TCP Stream** thấy nguyên văn `LOGIN\t...`, `BID\t...`, `EVT\tROOM\t...`.
   - **File log:** kiểm tra `logs/server_*.log` và `logs/client_*_pid*.log` (timestamp, tag `[BOOT]`/`[NET]`/`[AUTH]`/`[LOBBY]`/`[ROOM]`/`[DB]`/`[CLIENT]`, mật khẩu che `pass=***`).
   - **SQLite:**
     ```bash
     sqlite3 data/auction.db "SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;"
     ```

---

## Bảng tổng hợp nghiệm thu thủ công

| Mã | Hạng mục kiểm tra | Trạng thái | Ghi chú |
| --- | --- | --- | --- |
| TC-01 | Kết nối & Đăng ký (chống trùng `[409]`, che `pass=***`) | [ ] Đạt / [ ] Lỗi | |
| TC-02 | Đăng nhập Admin / User & phân quyền tab | [ ] Đạt / [ ] Lỗi | |
| TC-03 | Đá phiên cũ `KICKED` (1 phiên / tài khoản, không tự login lại) | [ ] Đạt / [ ] Lỗi | |
| TC-04 | `PROFILE` / `UPDATE` / `PASSWD` & `USERS` (Admin) | [ ] Đạt / [ ] Lỗi | |
| TC-05 | Validation `CREATE` & làm tròn tiền cọc số nguyên (`251 đ`) | [ ] Đạt / [ ] Lỗi | |
| TC-06 | `CANCEL` hoàn cọc & tái sử dụng mã sản phẩm | [ ] Đạt / [ ] Lỗi | |
| TC-07 | `EVT REMIND` trước 30s demo (chỉ `User`, không `Admin`) | [ ] Đạt / [ ] Lỗi | |
| TC-08 | `DEPOSIT` trước giờ mở & `BIDDER` vs `SPECTATOR` | [ ] Đạt / [ ] Lỗi | |
| TC-09 | Luật 1 phòng Bidder (`[409]`), Spectator tự chuyển, `LEAVE` giữ giá | [ ] Đạt / [ ] Lỗi | |
| TC-10 | `BID` min/max 5x, hỏi lại ≥ +3 bước, cấm tự tố, `OUTBID` | [ ] Đạt / [ ] Lỗi | |
| TC-11 | `BUYNOW` tự tắt khi giá ≥ `buy_price` (`BUYNOW_OFF`) | [ ] Đạt / [ ] Lỗi | |
| TC-12 | Cảnh báo 15s (`WARN`) & chống bắn tỉa tối đa 5 lần | [ ] Đạt / [ ] Lỗi | |
| TC-13 | Người dẫn đầu `BUYNOW`, `CONFIRM` trừ cọc & lên `VIP` | [ ] Đạt / [ ] Lỗi | |
| TC-14 | Phòng `VIP` chặn `Thường` và cho phép `VIP` nộp cọc | [ ] Đạt / [ ] Lỗi | |
| TC-15 | 2x `REJECT`/timeout → khóa 60s, reset 0/2, **không trừ điểm/hạ hạng** | [ ] Đạt / [ ] Lỗi | |
| TC-16 | `HISTORY` (User tổng hợp) vs `LOG` (Admin chi tiết) | [ ] Đạt / [ ] Lỗi | |
| TC-17 | Mất kết nối giữ giá & khởi động lại server (`RES_INTERRUPTED`) | [ ] Đạt / [ ] Lỗi | |
| LAN | ≥ 2 máy LAN + Wireshark 3 nguồn đối chiếu | [ ] Đạt / [ ] Lỗi | |
