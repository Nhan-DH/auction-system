# Kịch bản Demo Thực tế Nhiều Máy qua Mạng LAN (Máy 2, 3 chạy `auction_client` + Wireshark)

> **Mục tiêu:** Demo hệ thống đấu giá trực tuyến chạy **thật trên mạng LAN nhiều máy**, trong đó **Wireshark trên Máy 1 bắt trực tiếp gói tin TCP cổng `5500`** giữa các địa chỉ IP LAN khác nhau (`<IP_MAY_1>`, `<IP_MAY_2>`, `<IP_MAY_3>`).
>
> **Tài liệu liên quan:**
> - Chi tiết từng bộ lọc & 23 nghiệp vụ Wireshark: [quy-trinh-test-wireshark.md](../trung/quy-trinh-test-wireshark.md)
> - Kịch bản kiểm thử thủ công trên GUI: [kich-ban-test-tay.md](kich-ban-test-tay.md)

---

## Sơ đồ triển khai & Phân vai

```text
  ┌─────────────────────────────────────────────────────────────────────┐
  │  MÁY 1 — Server + Wireshark + Admin (<IP_SERVER>, vd 192.168.0.106) │
  │    • ./auction_server 5500 -v  (bind 0.0.0.0:5500, SQLite WAL)      │
  │    • Wireshark bắt trên card LAN (en0 / wlp...) cổng TCP 5500       │
  │    • Admin dùng make gui (127.0.0.1:8080) hoặc auction_client       │
  └──────────────────────────▲─────────────────────────▲────────────────┘
                             │ TCP :5500 (LAN thật)    │ TCP :5500 (LAN thật)
           ┌─────────────────┴────────┐     ┌──────────┴─────────────────┐
           │ MÁY 2 — Alice (<IP_MAY_2>)│     │ MÁY 3 — Bob (<IP_MAY_3>)   │
           │  • ./auction_client       │     │  • ./auction_client        │
           │    (trực tiếp hoặc qua    │     │    (trực tiếp hoặc qua     │
           │     make gui cục bộ)      │     │     make gui cục bộ)       │
           └───────────────────────────┘     └────────────────────────────┘
```

**Vì sao demo theo mô hình này chuẩn nhất khi chấm môn Lập trình mạng?**
- Trên **Wireshark card Wi-Fi/Ethernet (`en0` / `wlp...`)** của Máy 1 nhìn thấy **trực tiếp gói TCP cổng `5500`** trao đổi giữa 3 IP LAN khác nhau (không bị bọc trong HTTP `8080` và không nằm trong `lo0`).
- Tệp log server (`logs/run_.../01_server_events.log`) ghi rõ **IP thật và cổng nguồn thật** của Máy 2 và Máy 3.
- Chỉ có **1 cơ sở dữ liệu duy nhất** `data/auction.db` nằm trên Máy 1 — Máy 2 và Máy 3 không cần cài SQLite hay OpenSSL.

> **Chế độ biên dịch khuyên dùng:** `make demo` (phiên **2 phút**, nhắc lịch trước **30 giây**, hạn xác nhận **60 giây**, khóa vi phạm **60 giây**). Toàn bộ logic giống hệt `make` thường.

---

## Phần 1 — Chuẩn bị trên cả 3 máy (~3 phút trước giờ demo)

### 1.1. Mạng dùng chung
- Kết nối cả 3 máy vào **cùng 1 Wi-Fi / LAN** (hoặc **phát Hotspot từ điện thoại** cho cả 3 máy để tránh Wi-Fi trường bật *AP Isolation* chặn các máy nhìn thấy nhau).

### 1.2. Máy 1 (Server + Wireshark + Admin)

#### Bước 1 — Xem IP LAN & kiểm tra hướng dẫn mở firewall

```bash
./scripts/lan-check.sh server 5500
```

Ghi lại địa chỉ IPv4 LAN của Máy 1 (gọi tắt là `<IP_SERVER>`, ví dụ `192.168.0.106`).

#### Bước 2 — Mở cổng TCP `5500` trên tường lửa

- **macOS:** *System Settings → Network → Firewall → Options* → cho phép `./auction_server` nhận kết nối đến (hoặc tắt tạm Firewall khi demo).
- **Ubuntu:**

```bash
sudo ufw allow 5500/tcp
```

#### Bước 3 — Biên dịch & khởi chạy server chế độ demo có log chi tiết

```bash
make demo
./auction_server 5500 -v
```

*(Tùy chọn: chỉ chạy `rm -rf data` trước lệnh trên nếu muốn demo từ DB trắng.)*

**Kỳ vọng:** Terminal in `[BOOT] server 0.0.0.0:5500 lan=... mode=DEMO ...` và đường dẫn folder log `logs/run_YYYYMMDD_HHMMSS_port5500/`.

#### Bước 4 — Bật Wireshark trên Máy 1

- *(macOS nếu lỗi `/dev/bpf0: Permission denied`)* chạy lệnh cài quyền rồi thoát hẳn Wireshark (`Cmd + Q`) và mở lại:

```bash
open "/Applications/Wireshark.app/Contents/Resources/Extras/Install ChmodBPF.pkg"
```

- *(Ubuntu nếu không thấy card mạng)* chạy `sudo wireshark` (hoặc `sudo usermod -aG wireshark "$USER"` rồi đăng nhập lại).
- Ở màn hình chính, gõ vào ô **Capture Filter**:

```text
tcp port 5500
```

- **Nhấp đúp vào đúng card LAN** (`Wi-Fi: en0` / Ethernet trên macOS, hoặc `wlp...`/`enp...`/`eth0` trên Ubuntu). **KHÔNG** chọn `lo0`/`lo`.
- Dán dòng **Display Filter sạch** vào thanh lọc phía trên rồi nhấn **Enter** (ô hiện **màu xanh lá**):

```text
tcp.port == 5500 && tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a
```

#### Bước 5 — Mở giao diện Admin trên Máy 1 (một cửa sổ Terminal khác)

```bash
make gui
```

Mở `http://127.0.0.1:8080` → đăng nhập `admin` / `admin123`.
*(Lưu ý: Admin chạy nội bộ trên Máy 1 nên gói của Admin đi qua `lo0`; **Wireshark trên `en0` chỉ hiện gói LAN của Máy 2 và Máy 3**, giúp màn hình demo cực kỳ gọn và rõ!)*

### 1.3. Máy 2 (Alice) & Máy 3 (Bob)

#### Bước 1 — Biên dịch client

*(Chỉ cần `gcc`, không cần cài `libsqlite3-dev` hay `libssl-dev`; hoặc dùng `make demo` nếu máy đó đã có đủ thư viện.)*

```bash
make auction_client
```

#### Bước 2 — Kiểm tra thông mạng LAN tới Máy 1

```bash
./scripts/lan-check.sh client <IP_SERVER> 5500
```

**Kỳ vọng:** `nc -vz -w 3 <IP_SERVER> 5500` báo **`succeeded!`** (ICMP `ping` có thể bị firewall chặn nhưng chỉ cần bước TCP `nc` báo thành công là kết nối được).

#### Bước 3 — Chọn 1 trong 2 cách chạy trên Máy 2 và Máy 3

**Cách A — Chạy bằng GUI cục bộ (khuyên dùng, dễ nhìn khi thuyết trình):**

```bash
make gui
```

Mở trình duyệt ngay trên máy đó tại **`http://127.0.0.1:8080`** → bấm **`Cấu hình máy chủ LAN`** → nhập:
- **Host / IP LAN:** `<IP_SERVER>` *(ví dụ `192.168.0.106`)*
- **Port:** `5500`
→ bấm **`Kết nối`** *(hiện chấm xanh `Đã kết nối <IP_SERVER>:5500`)*.

**Cách B — Chạy trực tiếp `./auction_client` trên Terminal (thuần CLI):**

```bash
./auction_client <IP_SERVER> 5500 -v
```

*(Mẹo gõ ký tự **Tab** `\t` trong Terminal: bấm **`Ctrl + V`** rồi bấm phím **`Tab`**. Hoặc copy lệnh có tab thật từ editor. Lưu ý: mọi dòng `log` đều in ra `stderr`, còn `stdout` chỉ in phản hồi giao thức từ server, `PONG` tự động bị nuốt.)*

> Ghi lại IP LAN của Máy 2 (`<IP_MAY_2>`) và Máy 3 (`<IP_MAY_3>`) bằng `ipconfig getifaddr en0` (macOS) hoặc `hostname -I` (Ubuntu) để tiện lọc Wireshark.

---

## Phần 2 — Kịch bản Demo Phối hợp 3 Máy (~8–10 phút)

*Trong suốt 7 chặng dưới đây, giữ **Display Filter sạch** ở mục 1.2 trên Wireshark của Máy 1.*

### Chặng 1: Kết nối & Xác thực từ 2 máy LAN (~1 phút)
- **Thao tác:**
  1. **Máy 2:** Đăng ký `alice` / `secret123` / `0911111111` / `alice@test.com` → đăng nhập `alice`.
  2. **Máy 3:** Đăng ký `bob` / `secret123` / `0922222222` / `bob@test.com` → đăng nhập `bob`.
- **Chỉ cho giảng viên xem trên Wireshark (Máy 1):**
  - Thấy rõ 2 IP nguồn khác nhau (`<IP_MAY_2>` và `<IP_MAY_3>`) gửi `REGISTER\t...` và `LOGIN\t...` tới `<IP_SERVER>:5500`.
  - Server trả `OK\tREGISTER\t...` và `OK\tLOGIN\t...` về đúng từng máy.
- **Đối chiếu log trên Máy 1:** mở `logs/run_.../01_server_events.log` → chỉ ra `[AUTH] [<IP_MAY_2>:<port>] LOGIN user=alice pass=*** ok` (mật khẩu được che trong log).

### Chặng 2: Đá phiên cũ giữa 2 máy vật lý (`EVT\tKICKED`) (~1 phút)
- **Thao tác:**
  1. **Máy 3:** Đăng xuất `bob`, sau đó đăng nhập lại bằng **`alice`** / `secret123`.
  2. Quay màn hình **Máy 2** cho mọi người xem.
  3. Sau đó **Máy 3** đăng xuất `alice`, đăng nhập lại `bob`; **Máy 2** đăng nhập lại `alice`.
- **Chỉ trên Wireshark:**
  - Server chủ động gửi gói `EVT\tKICKED\tTai khoan dang nhap tu thiet bi khac` tới **`<IP_MAY_2>`**, rồi đóng kết nối cũ (chuyển tạm filter cờ TCP sẽ thấy `[FIN, ACK]`).
  - **Máy 2** hiện banner đỏ báo bị đăng nhập từ thiết bị khác và không tự nối lại.

### Chặng 3: Admin tạo phiên & Hủy phiên hoàn cọc (~1 phút)
- **Thao tác:**
  1. **Máy 1 (Admin):** Tạo **Phiên 1** (mã `HUY01`, hạng **Thường**, mở **`+2 phút`**, khởi điểm `1000000`, bước giá `100000`, mua ngay `5000000`, cọc `25%` = `250000`).
  2. **Máy 2 (`alice`):** Làm mới sảnh chờ → **Chi tiết** → **Nộp tiền cọc** Phiên 1.
  3. **Máy 1 (Admin):** Bấm **Hủy phiên** trên Phiên 1 → xác nhận.
- **Chỉ trên Wireshark:**
  - Từ `<IP_MAY_2>` → `DEPOSIT\t1` → `OK\tDEPOSIT\t1\t250000`.
  - Sau khi Admin hủy → Server bắn **`EVT\tCANCELLED\t1`** và **`EVT\tREFUND\t1\t250000`** sang `<IP_MAY_2>`.

### Chặng 4: Tạo phiên chính, Nộp cọc & Nhắc lịch `EVT\tREMIND` (~1.5 phút)
- **Thao tác:**
  1. **Máy 1 (Admin):**
     - Tạo **Phiên 2** (mã `VIP01`, hạng **VIP**, mở `+2 phút`, khởi điểm `10000000`, bước giá `1000000`, mua ngay `0`, cọc `20%`).
     - Tạo **Phiên 3** (mã `SP01`, hạng **Thường**, mở **`+60 giây`**, khởi điểm `10000000`, bước giá `1000000`, mua ngay `50000000`, cọc `20%` = `2000000`).
  2. **Máy 2 (`alice`):** Thử nộp cọc **Phiên 2** (`VIP01`) → bị chặn `403`. Sau đó nộp cọc **Phiên 3**.
  3. **Máy 3 (`bob`):** Nộp cọc **Phiên 3**.
  4. Chờ đồng hồ đếm ngược Phiên 3 xuống **`≤ 30 giây`**.
- **Chỉ trên Wireshark:**
  - `alice` nhận `ERR\tDEPOSIT\t403\tChua du hang VIP de nop coc phien nay` khi bấm vào phòng VIP.
  - Đúng mốc **30 giây trước giờ mở**: Server bắn **`EVT\tREMIND\t3\t...`** đồng thời sang **cả `<IP_MAY_2>` và `<IP_MAY_3>`**.

### Chặng 5: Đấu giá thời gian thực, Chặn rời phòng & Đồng bộ diễn biến (~2 phút)
- **Thao tác:**
  1. Đợi Phiên 3 về `00:00` (tự mở `ST_ACTIVE`, không phát `EVT\tOPENED`).
  2. Cả 3 máy (**Máy 1 Admin**, **Máy 2 Alice**, **Máy 3 Bob**) bấm **Vào phòng** Phiên 3.
  3. **Máy 2 (`alice`):** Đặt giá `10000000`.
  4. **Máy 2 (`alice`):** Thử bấm **Rời phòng** khi đang dẫn giá → bị chặn!
  5. **Máy 3 (`bob`):** Đặt giá thấp `10000000` (bị chặn `422`) → đặt hợp lệ `12000000`.
  6. **Máy 2 (`alice`):** Bấm **Rời phòng** (lúc này rời được!) rồi **Vào lại phòng** Phiên 3 → kiểm tra bảng diễn biến trực tiếp giống hệt Máy 3 và Máy 1.
- **Chỉ trên Wireshark:**
  - `JOIN\t3` → `OK\tJOIN\t3\tBIDDER\t...` + `EVT\tROOM\t...` + `EVT\tFEED\t...`.
  - Khi `alice` thử rời lúc dẫn giá: `ERR\tLEAVE\t409\tDang giu gia cao nhat, khong the roi phong`.
  - Khi `bob` đặt `12000000`: cả phòng nhận `EVT\tROOM` & `EVT\tFEED`, **riêng `<IP_MAY_2>` nhận thêm `EVT\tOUTBID\t3\t12000000\tbob`**.
  - Khi `alice` vào lại: Server gửi bù toàn bộ `EVT\tFEED\t3\t...` (`OPENED`, `BID alice`, `BID bob`) thẳng tới `<IP_MAY_2>`.
- *(Tùy chọn mở rộng)* Đợi đồng hồ còn **`≤ 15 giây`** để xem `EVT\tWARN` và để `alice` đặt thêm `13000000` xem gia hạn chống bắn tỉa `+15000 ms` (`EXTEND`).

### Chặng 6: Mua ngay (`BUYNOW`), Xác nhận (`CONFIRM`) & Lên hạng VIP (~1 phút)
- **Thao tác:**
  1. **Máy 2 (`alice`):** Bấm **Mua ngay** (`50.000.000 đ`) → xác nhận.
  2. **Máy 2 (`alice`):** Trong vòng 60 giây bấm **Xác nhận mua**.
  3. **Máy 2 (`alice`):** Mở tab **Lịch sử của tôi** (`HISTORY`).
  4. **Máy 1 (Admin):** Bấm **Nhật ký** trên Phiên 3 (`LOG`).
- **Chỉ trên Wireshark:**
  - `alice` (`<IP_MAY_2>`) nhận: `OK\tBUYNOW\t3\t50000000`, `EVT\tENDED`, `EVT\tWIN\t3\t50000000\t2000000\t48000000\t...`.
  - `bob` (`<IP_MAY_3>`) nhận: `EVT\tENDED`, `EVT\tREFUND\t3\t2000000`.
  - Sau khi `CONFIRM`: `alice` nhận `OK\tCONFIRM\t3\t48000000\t50000000\t1` và **`EVT\tTIER\t1\t50000000`** (tự động lên **VIP**!).

### Chặng 7 (tùy chọn): 2 lần Từ chối giải → Khóa 60s (`DEMO_MODE`), không trừ điểm (~2 phút)
- **Thao tác:**
  1. Admin tạo 2 phiên nhanh (`REJ1`, `REJ2`, mở `+45s`, khởi điểm `1000000`, mua ngay `5000000`, cọc `20%`).
  2. **Máy 2 (`alice`)** nộp cọc → vào phòng → mua ngay → **Từ chối** lần 1 và lần 2.
  3. Thử nộp cọc vào một phiên mới khi đang bị khóa.
- **Chỉ trên Wireshark (luồng `<IP_MAY_2>`):**
  - Lần 1: `OK\tREJECT\t<sid>\t1\t0` + `EVT\tFORFEIT\t<sid>\t200000`.
  - Lần 2: `OK\tREJECT\t<sid>\t0\t<lock_until_ms>` + `EVT\tFORFEIT\t<sid>\t200000` + **`EVT\tPENALTY\t<lock_until_ms>`**.
  - Nộp cọc khi khóa: `ERR\tDEPOSIT\t403\tTai khoan dang bi khoa`.
  - Điểm của `alice` vẫn giữ nguyên **`50.000.000`** (không bị trừ điểm).

---

## Phần 3 — Trình chiếu Wireshark & Đối chiếu 3 nguồn bằng chứng

1. **Dừng capture** (nút vuông đỏ trên Wireshark) → **`File → Save As...`** → lưu `.pcapng`.
2. **Xem hội thoại gọn như chat:** chuột phải 1 gói của Máy 2 (hoặc Máy 3) → **`Follow → TCP Stream`** → chọn **`UTF-8`**:
   - Chữ **đỏ** = lệnh từ `./auction_client` trên Máy 2/3.
   - Chữ **xanh** = phản hồi / sự kiện đẩy từ `auction_server` trên Máy 1.
3. **Bộ lọc tách nhanh khi giảng viên hỏi:**
   - **Chỉ xem Máy 2:** `ip.addr == <IP_MAY_2> && tcp.port == 5500 && tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a`
   - **Chỉ xem Máy 3:** `ip.addr == <IP_MAY_3> && tcp.port == 5500 && tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a`
   - **Chỉ xem Heartbeat (`PING`/`PONG`):** `tcp.port == 5500 && (tcp.payload == 50:49:4e:47:0a || tcp.payload == 50:4f:4e:47:0a)`
   - **Chỉ xem bắt tay TCP:** `tcp.port == 5500 && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)`
4. **Đối chiếu chéo 3 nguồn trên Máy 1:**
   - **Wireshark:** file `.pcapng` vừa lưu.
   - **Log server:** `logs/run_.../01_server_events.log` (thấy rõ IP Máy 2/3, mật khẩu `pass=***`) và `logs/run_.../02_server_heartbeat.log`. *(Log client tương ứng nằm tại `logs/run_...` hoặc `logs/` trên Máy 2 và Máy 3.)*
   - **SQLite:**

```bash
sqlite3 data/auction.db "SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;"
```

---

## Phần 4 — Xử lý nhanh sự cố ngay tại buổi demo

| Sự cố | Nguyên nhân | Cách xử lý ngay |
|---|---|---|
| Máy 2/3 chạy `lan-check.sh client` bị timeout | Wi-Fi công cộng/trường bật *AP Isolation* | Bật **Hotspot điện thoại**, nối cả 3 máy vào hotspot đó rồi chạy lại `lan-check.sh server` lấy IP mới |
| `nc -vz` báo `Connection refused` / timeout | Chưa mở firewall cổng `5500` hoặc chưa bật server | Kiểm tra `./auction_server 5500 -v` đang chạy; mở Firewall cho `auction_server` (macOS) hoặc `sudo ufw allow 5500/tcp` (Ubuntu) |
| Wireshark trống trơn dù Máy 2/3 chạy bình thường | Đang bắt nhầm `lo0`/`lo` | Dừng capture, nhập lại Capture Filter `tcp port 5500`, chọn đúng card LAN **`en0` / `wlp...`** |
| Trên Máy 2/3 báo không thấy chỗ nhập IP server | Chưa bấm mở cấu hình LAN | Ở màn hình đăng nhập bấm nút **`Cấu hình máy chủ LAN`** bên dưới khung giới thiệu |
| Đồng hồ Máy 2/3 lệch vài giây so với Máy 1 | Giờ hệ thống các máy không đồng bộ NTP | Không sao — giao thức luôn gửi kèm `server_time_ms` để GUI tự đồng bộ đếm ngược theo Máy 1 |
| Phiên tạo ra có thời lượng 60 phút thay vì 2 phút | Quên biên dịch bằng `make demo` | Chạy `make demo` rồi khởi động lại `./auction_server 5500 -v` (kiểm tra chữ `mode=DEMO` ở dòng `[BOOT]`) |
| `Follow → TCP Stream` hiện rõ mật khẩu | Giao thức dùng TCP plaintext cho mục đích học/bắt gói | Chủ động giải thích rõ: *mật khẩu đã được băm `salt$SHA-256` trong SQLite và che `pass=***` trong mọi file log; TCP thuần giúp kiểm chứng giao thức trên Wireshark* |
