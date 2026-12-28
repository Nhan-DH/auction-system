# Quy trình Kiểm thử trên Wireshark theo từng Nghiệp vụ — Hệ thống Đấu giá Trực tuyến

> **Mục tiêu:** Hướng dẫn từng bước cách cấu hình Wireshark **không bị nhiễu** và đối chiếu chính xác từng gói tin TCP cho **toàn bộ nghiệp vụ** của hệ thống đấu giá trực tuyến.
>
> **Kiến trúc luồng mạng:**
> ```text
> Trình duyệt  ──HTTP:8080──▶  gui/app.py  ──pipe(stdin/stdout)──▶  auction_client  ──TCP:5500──▶  auction_server
> ```
> Wireshark **bắt gói tin tại cổng TCP `5500`** (giữa `auction_client` và `auction_server`). **KHÔNG** lọc cổng Web GUI (`8000`/`8080`).
>
> **Tham số chế độ `DEMO_MODE` (`make demo`, theo [common.h](../src/common/common.h)):**
> - Thời lượng phiên (`SESSION_DUR_MS`): **2 phút** (chế độ thường: 60 phút)
> - Nhắc lịch trước mở phiên (`REMIND_BEFORE_MS`): **30 giây** (thường: 5 phút)
> - Cảnh báo sắp hết giờ (`WARN_BEFORE_MS`): **15 giây cuối**
> - Gia hạn chống bắn tỉa (`EXTEND_STEP_MS`): **+15 giây / lần**, tối đa **5 lần** (`MAX_EXTENSIONS`)
> - Hạn xác nhận giải (`CONFIRM_WIN_MS`): **60 giây** (thường: 120 phút)
> - Thời gian khóa khi đủ 2 vi phạm (`LOCK_DUR_MS`): **60 giây** (thường: 24 giờ)
> - Heartbeat: Client gửi `PING` mỗi **10 giây**; server ngắt nếu im lặng quá **30 giây**
> - Ngưỡng hạng VIP (`VIP_POINTS`): **50.000.000 điểm** (`1 VNĐ = 1 điểm`, không bị trừ khi vi phạm)

---

## Phần 0 — Chuẩn bị & cấu hình Wireshark sạch nhiễu

### 0.1. Cấp quyền bắt gói tin

- **macOS** *(nếu báo `Permission denied` ở `/dev/bpf0`)*:
  ```bash
  open "/Applications/Wireshark.app/Contents/Resources/Extras/Install ChmodBPF.pkg"
  ```
  Cài xong thoát hẳn Wireshark (`Cmd + Q`) rồi mở lại. Nếu vẫn bị chặn, chạy:
  ```bash
  sudo dseditgroup -o edit -a "$USER" -t user access_bpf
  ```
- **Ubuntu Linux**:
  ```bash
  sudo usermod -aG wireshark "$USER"
  ```
  *(Đăng xuất/đăng nhập lại, hoặc chạy tạm bằng `sudo wireshark`.)*

### 0.2. Khởi chạy hệ thống

- **Terminal 1 — Server (máy chủ):**
  ```bash
  make demo && ./auction_server 5500 -v
  ```
  Ghi lại đường dẫn log dạng `logs/run_YYYYMMDD_HHMMSS_port5500/` để đối chiếu cuối buổi.
- **Terminal 2 — Web GUI (hoặc dùng trực tiếp `./auction_client <IP> 5500 -v`):**
  ```bash
  make gui
  ```
- **Chuẩn bị tối thiểu 3 cửa sổ/tab** (hoặc 2–3 máy cùng mạng LAN):
  - **Admin:** `admin` / `admin123` (mặc định được seed khi DB mới)
  - **Alice (`USER`):** sẽ đăng ký trong `WS-04`
  - **Bob (`USER`):** sẽ đăng ký trong `WS-04`
- *(Tùy chọn khi demo LAN)* Chạy `./scripts/lan-check.sh server 5500` trên máy server để xem đúng IPv4 LAN và hướng dẫn mở firewall TCP `5500`.

### 0.3. Chọn đúng card mạng + đặt Capture Filter (chặn rác ngay từ đầu)

Tại màn hình chính của Wireshark:
1. Gõ vào ô **`Enter a capture filter`** (ngay phía trên danh sách card mạng):
   ```text
   tcp port 5500
   ```
2. **Nhấp đúp** đúng card mạng:
   - **Test trên 1 máy (`127.0.0.1:5500`):** chọn **`Loopback: lo0`** (macOS) hoặc **`Loopback: lo`** (Ubuntu).
   - **Demo 2+ máy cùng mạng LAN (`192.168.x.x:5500`):** chọn **`Wi-Fi: en0`** / card dây Ethernet (macOS) hoặc `wlp...` / `enp...` / `eth0` (Ubuntu). **KHÔNG** chọn loopback.

### 0.4. Đặt Display Filter sạch chuẩn (thanh lọc trên cùng)

Dán dòng dưới đây vào thanh **Display Filter** rồi nhấn **Enter** (nền ô chuyển **xanh lá** là hợp lệ):

```text
tcp.port == 5500 && tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a
```

- `tcp.len > 0`: ẩn toàn bộ gói ACK rỗng.
- `tcp.payload != 50:49:4e:47:0a`: ẩn đúng gói `PING\n`.
- `tcp.payload != 50:4f:4e:47:0a`: ẩn đúng gói `PONG\n`.

### 0.5. Bảng bộ lọc phụ theo tình huống

| Mục đích soi nhanh | Display Filter |
|---|---|
| **Chuẩn (khuyên dùng)** — chỉ lệnh & sự kiện nghiệp vụ | `tcp.port == 5500 && tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a` |
| Chỉ xem bắt tay mở/đóng kết nối TCP | `tcp.port == 5500 && (tcp.flags.syn == 1 \|\| tcp.flags.fin == 1 \|\| tcp.flags.reset == 1)` |
| Chỉ xem Heartbeat (`PING` / `PONG`) | `tcp.port == 5500 && (tcp.payload == 50:49:4e:47:0a \|\| tcp.payload == 50:4f:4e:47:0a)` |
| Chỉ xem 1 máy client cụ thể trong mạng LAN | `ip.addr == <IP_CLIENT> && tcp.port == 5500 && tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a` |
| Chỉ xem sự kiện Server đẩy chủ động (`EVT`) | `tcp.port == 5500 && tcp.payload contains "EVT"` |
| Chỉ xem đặt giá, vượt giá & mua ngay | `tcp.port == 5500 && (tcp.payload contains "BID" \|\| tcp.payload contains "BUYNOW" \|\| tcp.payload contains "OUTBID")` |
| Chỉ xem lỗi giao thức (`ERR`) | `tcp.port == 5500 && tcp.payload contains "ERR"` |
| Chỉ xem kết thúc, nhận giải & phạt khóa | `tcp.port == 5500 && (tcp.payload contains "ENDED" \|\| tcp.payload contains "WIN" \|\| tcp.payload contains "CONFIRM" \|\| tcp.payload contains "REJECT" \|\| tcp.payload contains "FORFEIT" \|\| tcp.payload contains "PENALTY")` |

### 0.6. Hai cách đọc nội dung dễ nhìn nhất

1. **Follow → TCP Stream (khuyên dùng khi demo):** chuột phải vào 1 gói tin bất kỳ của client → **Follow → TCP Stream** → chọn định dạng **`UTF-8`** ở góc dưới.
   - Chữ **đỏ**: Client gửi lên Server (`C → S`).
   - Chữ **xanh**: Server gửi về Client (`S → C`).
   - Đổi luồng giữa các client (Admin / Alice / Bob) bằng ô **`Stream`** góc dưới phải (`0`, `1`, `2`...).
   - Lưu ý: khi mở `Follow → TCP Stream`, Wireshark sẽ tạm đặt filter theo `tcp.stream eq N`; đóng hộp thoại xong nhớ dán lại Display Filter chuẩn nếu muốn xem tất cả client cùng lúc.
2. **Xem nhanh từng gói:** bấm chọn gói trong bảng trên → nhìn khung dưới cùng bên phải (**Packet Bytes**, cột ASCII) để đọc trực tiếp từng dòng lệnh phân cách bằng tab (`\t`).

> *(Tùy chọn dòng lệnh)* Nếu muốn xem nhanh không cần mở giao diện Wireshark:
> ```bash
> /Applications/Wireshark.app/Contents/MacOS/tshark -i lo0 -f "tcp port 5500" \
>   -Y "tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a" \
>   -T fields -e frame.time_relative -e ip.src -e tcp.srcport -e ip.dst -e tcp.dstport -e tcp.payload
> ```
> *(Thay `-i lo0` bằng `-i en0` khi demo 2 máy LAN; trên Ubuntu dùng `tshark` trực tiếp.)*

---

## Phần 1 — Kết nối TCP, Heartbeat & Mạng LAN

### WS-01: Bắt tay mở/đóng kết nối TCP (3-way handshake & FIN)
- **Mục tiêu:** Chứng minh lõi mạng sử dụng TCP thuần, mở kết nối 3 bước và đóng sạch khi client ngắt.
- **Filter khuyên dùng:** `tcp.port == 5500 && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)`
- **Thao tác:** Mở Client 1 (`auction_client 127.0.0.1 5500 -v` hoặc bấm **Kết nối** trên GUI), sau đó đóng Client 1.
- **Kỳ vọng trên Wireshark:**

| Chiều | Cờ TCP (`Info`) | Ý nghĩa |
|---|---|---|
| `C → S` | `[SYN]` | Client khởi tạo kết nối tới cổng `5500` |
| `S → C` | `[SYN, ACK]` | Server chấp nhận kết nối |
| `C → S` | `[ACK]` *(xem khi bỏ filter cờ)* | Hoàn tất bắt tay 3 bước |
| `C → S` / `S → C` | `[FIN, ACK]` | Đóng kết nối TCP có trật tự (nếu client crash/kill đột ngột có thể thấy `[RST]`) |

- **Tiêu chí đạt:** Đủ `[SYN]` → `[SYN, ACK]` → `[ACK]` khi kết nối và `[FIN, ACK]` khi đóng bình thường.

### WS-02: Cơ chế Heartbeat (`PING` / `PONG`) và nuốt `PONG` ở Client
- **Mục tiêu:** Xác nhận client tự gửi `PING` mỗi **10 giây**, server đáp `PONG`, nhưng `stdout` của `auction_client` (và GUI) không bị lọt dòng `PONG`.
- **Filter khuyên dùng:** `tcp.port == 5500 && (tcp.payload == 50:49:4e:47:0a || tcp.payload == 50:4f:4e:47:0a)`
- **Thao tác:** Giữ kết nối idle khoảng **25 giây** không thao tác.
- **Kỳ vọng trên Wireshark:**

| Chiều | Payload | Chu kỳ |
|---|---|---|
| `C → S` | `PING\n` (`50:49:4e:47:0a`) | ~10 giây/lần |
| `S → C` | `PONG\n` (`50:4f:4e:47:0a`) | Ngay sau mỗi `PING` |

- **Tiêu chí đạt:** Thấy cặp `PING`/`PONG` đều đặn trên Wireshark; đối chiếu thêm trong `logs/run_.../02_server_heartbeat.log` (heartbeat được tách riêng khỏi `01_server_events.log`). Chuyển lại **Filter chuẩn** là toàn bộ `PING`/`PONG` biến mất sạch.

### WS-03: Kết nối nhiều máy cùng mạng LAN
- **Mục tiêu:** Chứng minh truyền nhận gói tin thực giữa ≥ 2 máy vật lý trong mạng LAN.
- **Filter khuyên dùng:** `ip.addr == <IP_CLIENT_LAN> && tcp.port == 5500 && tcp.len > 0 && tcp.payload != 50:49:4e:47:0a && tcp.payload != 50:4f:4e:47:0a`
- **Thao tác:**
  1. Trên máy server chạy `./scripts/lan-check.sh server 5500`, mở Wireshark trên card LAN (`en0`/`wlp...`).
  2. Trên máy client chạy `./scripts/lan-check.sh client <IP_SERVER_LAN> 5500`, sau đó kết nối bằng GUI hoặc `./auction_client <IP_SERVER_LAN> 5500 -v`.
- **Kỳ vọng trên Wireshark:** Cột `Source` và `Destination` hiển thị **đúng 2 IP LAN khác nhau** (ví dụ `192.168.0.106` ↔ `192.168.0.112`), không phải `127.0.0.1`.
- **Tiêu chí đạt:** Trao đổi lệnh/phản hồi thông suốt giữa các máy LAN; có thể tách từng máy bằng filter `ip.addr == <IP_CLIENT>`.

---

## Phần 2 — Tài khoản, Đăng nhập 1 phiên & Hồ sơ cá nhân

> **Lưu ý bảo mật khi trình chiếu:** Giao thức truyền TCP **plaintext** nên `Follow → TCP Stream` sẽ hiển thị rõ mật khẩu ở lệnh `REGISTER`, `LOGIN`, `PASSWD` (đây là đặc tính của mô hình demo môn học để đọc trực tiếp giao thức). Trong tệp log của server/client, mật khẩu đã được che thành `pass=***`.

*Dùng **Filter chuẩn** ở mục 0.4 cho toàn bộ phần này.*

### WS-04: Đăng ký (`REGISTER`), Đăng nhập (`LOGIN`) & Lỗi xác thực (`401`/`409`)
- **Thao tác:**
  1. **Tab 1 (Admin):** đăng nhập `admin` / sai mật khẩu → đăng nhập lại `admin` / `admin123`.
  2. **Tab 2 (Alice):** đăng ký `alice` / `secret123` / `0911111111` / `alice@test.com` → đăng nhập `alice` / `secret123`.
  3. **Tab 3 (Bob):** đăng ký `bob` / `secret123` / `0922222222` / `bob@test.com` → đăng nhập `bob` / `secret123`.
  4. Thử đăng ký lại trùng username `alice` hoặc trùng SĐT `0911111111`.
- **Kỳ vọng trên Wireshark:**

| Nghiệp vụ | Chiều | Payload chuẩn |
|---|---|---|
| Đăng ký thành công | `C → S` | `REGISTER\t<user>\t<pass>\t<phone>\t<email>` |
| Phản hồi đăng ký | `S → C` | `OK\tREGISTER\t<uid>` |
| Đăng ký trùng dữ liệu | `S → C` | `ERR\tREGISTER\t409\t...` |
| Đăng nhập sai mật khẩu | `S → C` | `ERR\tLOGIN\t401\tSai ten dang nhap hoac mat khau` |
| Đăng nhập thành công | `C → S` | `LOGIN\t<user>\t<pass>` |
| Phản hồi đăng nhập | `S → C` | `OK\tLOGIN\t<uid>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>\t<room_id>` |

- **Tiêu chí đạt:** Mỗi tài khoản có luồng TCP (`Stream`) riêng; `role=1` cho Admin, `role=0` cho Alice/Bob; `logs/run_.../01_server_events.log` ghi `pass=***`.

### WS-05: Đá phiên cũ khi đăng nhập trùng (`EVT\tKICKED`)
- **Mục tiêu:** Xác nhận quy tắc mỗi tài khoản chỉ giữ tối đa **1 phiên đăng nhập trực tuyến**.
- **Thao tác:** Mở thêm **Tab 4**, kết nối và đăng nhập bằng `alice` / `secret123`. Sau đó xem lại luồng TCP của **Tab 2** và **Tab 4**.
- **Kỳ vọng trên Wireshark:**

| Luồng TCP | Chiều | Payload chuẩn |
|---|---|---|
| Tab 4 (mới) | `C → S` | `LOGIN\talice\tsecret123` |
| **Tab 2 (cũ)** | `S → C` | `EVT\tKICKED\tTai khoan dang nhap tu thiet bi khac` *(tiếp theo là `[FIN, ACK]` server ngắt kết nối cũ)* |
| Tab 4 (mới) | `S → C` | `OK\tLOGIN\t2\t0\t...` |

- **Tiêu chí đạt:** Luồng cũ nhận `EVT\tKICKED` trước khi bị đóng TCP; đóng Tab 4 rồi đăng nhập lại `alice` ở Tab 2 để tiếp tục.

### WS-06: Hồ sơ (`PROFILE`), Cập nhật (`UPDATE`), Đổi mật khẩu (`PASSWD`), Đăng xuất (`LOGOUT`) & Danh sách Admin (`USERS`)
- **Thao tác:**
  1. Ở **Tab 2 (Alice):** mở tab Hồ sơ → cập nhật SĐT `0911111199` & email `alice2@test.com` → đổi mật khẩu `secret123` → `newpass123` → đăng xuất → đăng nhập lại bằng `newpass123` *(có thể đổi lại `secret123` cho tiện)*.
  2. Thử sửa SĐT trùng với Bob (`0922222222`) để quan sát lỗi `409`.
  3. Ở **Tab 1 (Admin):** mở tab **Tài khoản**.
- **Kỳ vọng trên Wireshark:**

| Nghiệp vụ | Chiều | Payload chuẩn |
|---|---|---|
| Xem hồ sơ | `C → S` / `S → C` | `PROFILE` → `OK\tPROFILE\t<uid>\t<user>\t<phone>\t<email>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>` |
| Cập nhật hồ sơ OK | `C → S` / `S → C` | `UPDATE\t<phone>\t<email>` → `OK\tUPDATE` |
| Trùng SĐT/Email | `S → C` | `ERR\tUPDATE\t409\tSo dien thoai da ton tai` *(hoặc email)* |
| Đổi mật khẩu OK | `C → S` / `S → C` | `PASSWD\t<old>\t<new>` → `OK\tPASSWD` |
| Đăng xuất | `C → S` / `S → C` | `LOGOUT` → `OK\tLOGOUT` |
| Admin xem tài khoản | `C → S` / `S → C` | `USERS` → nhiều dòng `ITEM\tUSERS\t<uid>\t<user>\t<role>\t<tier>\t<points>\t<violations>\t<lock_until_ms>\t<online>` kết thúc bằng `OK\tUSERS\t<count>` |

- **Tiêu chí đạt:** Toàn bộ dòng phản hồi đúng định dạng, sai mật khẩu cũ trả `ERR\tPASSWD\t401\t...`. *(Lưu ý: nếu `alice` đang dẫn giá ở 1 phiên active rồi `LOGOUT`, khi đăng nhập lại server giữ `room_id` và tự gửi kèm `EVT\tROOM` để khôi phục phòng.)*

---

## Phần 3 — Quản trị phiên & Sảnh chờ

### WS-07: Admin tạo phiên (`CREATE`) và kiểm tra ràng buộc (`400`/`409`)
- **Thao tác:** Ở **Tab 1 (Admin)** tạo 3 phiên sau (chọn giờ mở bằng nút nhanh):
  1. **Phiên A (test hủy phiên):** mã `HUY01`, hạng **Thường**, mở **`+2 phút`**, khởi điểm `1000000`, bước giá `100000`, mua ngay `5000000`, cọc `25%` (`250000`).
  2. **Phiên B (test chặn hạng VIP):** mã `VIP01`, hạng **VIP**, mở **`+2 phút`**, khởi điểm `10000000`, bước giá `1000000`, mua ngay `0`, cọc `20%`.
  3. *(Tùy chọn qua CLI)* gửi thử lệnh sai bước giá (`< 1/10` giá khởi điểm) hoặc trùng mã `HUY01`.
- **Kỳ vọng trên Wireshark:**

| Nghiệp vụ | Chiều | Payload chuẩn |
|---|---|---|
| Tạo phiên (12 cột) | `C → S` | `CREATE\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<start_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate>` |
| Tạo thành công | `S → C` | `OK\tCREATE\t<sid>` |
| Sai số/giờ/bước giá/mua ngay | `S → C` | `ERR\tCREATE\t400\t...` |
| Trùng mã SP đang mở/đã bán | `S → C` | `ERR\tCREATE\t409\tMa san pham dang co phien hoat dong hoac da ban` |

- **Tiêu chí đạt:** Kiểm tra đúng 12 cột sau chữ `CREATE`; tiền cọc tính theo công thức làm tròn half-up `(start_price * deposit_rate + 50) / 100`.

### WS-08: Danh sách sảnh chờ (`LIST`) & Chi tiết phiên (`DETAIL`)
- **Thao tác:** Ở **Tab 2 (Alice)** bấm **Làm mới** ở Sảnh chờ, rồi bấm **Chi tiết** trên Phiên A (`HUY01`).
- **Kỳ vọng trên Wireshark:**

| Nghiệp vụ | Chiều | Payload chuẩn |
|---|---|---|
| Lấy danh sách | `C → S` | `LIST` |
| Từng phiên trong danh sách | `S → C` | `ITEM\tLIST\t<sid>\t<code>\t<name>\t<min_tier>\t<status>\t<result>\t<start_ms>\t<end_ms>\t<start_price>\t<price>\t<deposit>\t<winner_or_->\t<server_time_ms>` |
| Kết thúc danh sách | `S → C` | `OK\tLIST\t<count>` |
| Xem chi tiết | `C → S` | `DETAIL\t<sid>` |
| Phản hồi chi tiết (18 cột) | `S → C` | `OK\tDETAIL\t<sid>\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<status>\t<start_ms>\t<end_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate>\t<deposit>\t<dep_status>\t<server_time_ms>` |

- **Tiêu chí đạt:** Khi phiên đang `ST_UPCOMING` (`status=0`), cột `end_ms` = `0`; `server_time_ms` luôn đi kèm để GUI đồng bộ đồng hồ.

### WS-09: Admin hủy phiên sắp diễn ra & hoàn cọc (`CANCEL`)
- **Thao tác:**
  1. Ở **Tab 2 (Alice)** nộp cọc Phiên A (`HUY01`) — xem thêm ở `WS-10`.
  2. Ở **Tab 1 (Admin)** bấm **Hủy phiên** trên Phiên A → xác nhận.
- **Kỳ vọng trên Wireshark:**

| Luồng TCP | Chiều | Payload chuẩn |
|---|---|---|
| Admin | `C → S` / `S → C` | `CANCEL\t<sid>` → `OK\tCANCEL\t<sid>` |
| **Alice (đã nộp cọc)** | `S → C` | `EVT\tCANCELLED\t<sid>` |
| **Alice (đã nộp cọc)** | `S → C` | `EVT\tREFUND\t<sid>\t250000` |

- **Tiêu chí đạt:** Alice nhận đủ 2 event hủy + hoàn cọc; Admin có thể tái đấu giá lại mã `HUY01` ở phiên mới vì phiên cũ đã `ST_CANCELLED`.

---

## Phần 4 — Tiền cọc mô phỏng, Phân hạng & Nhắc lịch tự động

### WS-10: Nộp tiền cọc mô phỏng (`DEPOSIT`) & Chặn sai quyền (`403`/`409`)
- **Thao tác:**
  1. Ở **Tab 1 (Admin)** tạo **Phiên C** (mã `SP01`, hạng **Thường**, mở **`+60 giây`**, khởi điểm `10000000`, bước giá `1000000`, mua ngay `50000000`, cọc `20%` = `2000000`). *(Đặt mua ngay 50 triệu để `WS-20` test nâng hạng VIP luôn.)*
  2. Ở **Tab 2 (Alice)** và **Tab 3 (Bob)**: bấm **Nộp cọc** Phiên C.
  3. Ở **Tab 2 (Alice)** thử nộp cọc **Phiên B** (`VIP01`, yêu cầu VIP).
- **Kỳ vọng trên Wireshark:**

| Nghiệp vụ | Chiều | Payload chuẩn |
|---|---|---|
| Nộp cọc thành công | `C → S` / `S → C` | `DEPOSIT\t<sid_C>` → `OK\tDEPOSIT\t<sid_C>\t2000000` |
| Nộp trùng lần 2 | `S → C` | `ERR\tDEPOSIT\t409\tBan da nop coc cho phien nay` |
| Không đủ hạng VIP | `S → C` | `ERR\tDEPOSIT\t403\tChua du hang VIP de nop coc phien nay` |
| Tài khoản đang bị khóa | `S → C` | `ERR\tDEPOSIT\t403\tTai khoan dang bi khoa` |

- **Tiêu chí đạt:** Alice và Bob nhận `OK\tDEPOSIT\t<sid_C>\t2000000`; nộp vào phòng VIP khi điểm `< 50.000.000` trả `403`.

### WS-11: Nhắc lịch trước mở phiên (`EVT\tREMIND`) chỉ gửi `ROLE_USER`
- **Filter khuyên dùng:** `tcp.port == 5500 && tcp.payload contains "REMIND"`
- **Thao tác:** Chờ **Phiên C** còn **`≤ 30 giây`** trước giờ mở (`DEMO_MODE`), quan sát cả 3 luồng TCP (Admin, Alice, Bob).
- **Kỳ vọng trên Wireshark:**

| Luồng TCP | Chiều | Payload chuẩn |
|---|---|---|
| **Alice (`ROLE_USER`, online)** | `S → C` | `EVT\tREMIND\t<sid_C>\t<start_ms>\t<server_time_ms>` |
| **Bob (`ROLE_USER`, online)** | `S → C` | `EVT\tREMIND\t<sid_C>\t<start_ms>\t<server_time_ms>` |
| **Admin (`ROLE_ADMIN`)** | — | **KHÔNG** có gói `EVT\tREMIND` |

- **Tiêu chí đạt:** Đúng 1 gói `EVT\tREMIND` cho mỗi `ROLE_USER` online, tuyệt đối không xuất hiện trên stream của Admin.

### WS-12: Tự động mở phiên đúng giờ (không phát `EVT\tOPENED`)
- **Thao tác:** Đợi đếm ngược **Phiên C** về `00:00`, bấm **Làm mới** ở Sảnh chờ hoặc mở chi tiết Phiên C.
- **Kỳ vọng trên Wireshark:**
  - Không xuất hiện gói `EVT\tOPENED` (server chỉ âm thầm chuyển `status` từ `0` → `1` (`ST_ACTIVE`) và gán `end_ms = now + 120000`).
  - Trong phản hồi `ITEM\tLIST` / `OK\tDETAIL`, cột `status` chuyển thành `1` và `end_ms > 0`.
- **Tiêu chí đạt:** Chuyển trạng thái chính xác, không phát sự kiện thừa.

---

## Phần 5 — Phòng đấu giá, Rời/Chuyển phòng & Đồng bộ diễn biến

### WS-13: Vào phòng (`JOIN`) với vai trò `BIDDER` và `SPECTATOR`
- **Thao tác:** Khi **Phiên C** đã mở (`ST_ACTIVE`):
  1. **Tab 1 (Admin)** bấm **Vào phòng** Phiên C.
  2. **Tab 2 (Alice)** bấm **Vào phòng** Phiên C.
  3. **Tab 3 (Bob)** bấm **Vào phòng** Phiên C.
- **Kỳ vọng trên Wireshark (trên stream của người vừa vào):**

| Thứ tự | Chiều | Payload chuẩn |
|---|---|---|
| 1 | `C → S` | `JOIN\t<sid_C>` |
| 2 | `S → C` | `OK\tJOIN\t<sid_C>\t<BIDDER\|SPECTATOR>\t<start_price>\t<step>\t<buy_price>` |
| 3 | `S → C` | `EVT\tROOM\t<sid_C>\t<price>\t<leader_or_->\t<end_ms>\t<server_time_ms>\t<extensions>` |
| 4..n | `S → C` | `EVT\tFEED\t<sid_C>\t<ts_ms>\t<event_type>\t<username>\t<detail>` *(lịch sử công khai của phòng, bắt đầu từ `OPENED`)* |

- **Tiêu chí đạt:** Admin nhận `SPECTATOR`, Alice & Bob (đã nộp cọc) nhận `BIDDER`. Ngay sau `OK\tJOIN` luôn có `EVT\tROOM` và các dòng `EVT\tFEED` đồng bộ từ DB.

### WS-14: Rời phòng (`LEAVE`), Chặn rời/chuyển phòng khi đang dẫn giá (`409`)
- **Thao tác:**
  1. **Alice** đặt giá khởi điểm `10000000` (chi tiết `WS-16`).
  2. Khi **Alice đang dẫn giá cao nhất**, thử bấm **Rời phòng** (và nếu có thêm 1 phiên active khác, thử `JOIN\t<sid_khac>`).
  3. **Tab 1 (Admin)** thử chuyển sang 1 phiên active khác (hoặc bấm **Rời phòng**).
- **Kỳ vọng trên Wireshark:**

| Nghiệp vụ | Chiều | Payload chuẩn |
|---|---|---|
| Leader thử rời phòng | `C → S` / `S → C` | `LEAVE` → `ERR\tLEAVE\t409\tDang giu gia cao nhat, khong the roi phong` |
| Leader thử nhảy phòng khác | `C → S` / `S → C` | `JOIN\t<sid_khac>` → `ERR\tJOIN\t409\tDang giu gia cao nhat, khong the sang phong khac` |
| Bidder không dẫn giá nhảy phòng | `S → C` | `ERR\tJOIN\t409\tHay roi phong hien tai truoc` |
| Rời phòng hợp lệ (Admin/Spectator/người bị vượt giá) | `C → S` / `S → C` | `LEAVE` → `OK\tLEAVE\t<old_sid>` |

- **Tiêu chí đạt:** Không thể rời hoặc đổi phòng khi đang là `leader_id` của phiên `ST_ACTIVE`.

### WS-15: Đồng bộ lại diễn biến trực tiếp (`EVT\tFEED`) khi rời rồi vào lại phòng
- **Filter khuyên dùng:** `tcp.port == 5500 && tcp.payload contains "FEED"`
- **Thao tác:** Sau khi **Bob** vượt giá Alice (`12000000`, xem `WS-16`), để **Alice** bấm **Rời phòng** (`LEAVE`) rồi **Vào lại phòng** Phiên C (`JOIN\t<sid_C>`).
- **Kỳ vọng trên Wireshark (trên stream của Alice):**
  - `OK\tJOIN\t<sid_C>\tBIDDER\t...`
  - `EVT\tROOM\t<sid_C>\t12000000\tbob\t...`
  - Chuỗi `EVT\tFEED\t<sid_C>\t...` đầy đủ theo đúng thứ tự thời gian từ DB:
    - `...\tOPENED\t-\t`
    - `...\tBID\talice\t10000000`
    - `...\tBID\tbob\t12000000`
- **Tiêu chí đạt:** Diễn biến trên stream/GUI của Alice khớp hoàn toàn với Bob và Admin.

---

## Phần 6 — Đặt giá, Vượt giá, Cảnh báo & Chống bắn tỉa

*Dùng filter `tcp.port == 5500 && (tcp.payload contains "BID" || tcp.payload contains "ROOM" || tcp.payload contains "WARN" || tcp.payload contains "FEED" || tcp.payload contains "EXTEND")` để soi rõ toàn bộ diễn biến.*

### WS-16: Đặt giá (`BID`), Lỗi bước giá (`422`) & Thông báo vượt giá (`EVT\tOUTBID`)
- **Thao tác (trong Phiên C):**
  1. **Alice** đặt `10000000` (bằng giá khởi điểm).
  2. **Alice** thử tự tố giá chính mình `11000000` → kiểm tra `409`.
  3. **Bob** thử đặt thấp (`10000000`) → kiểm tra `422`.
  4. **Bob** thử đặt vượt trần 5 bước giá (`16000000`) → kiểm tra `422`.
  5. **Bob** đặt hợp lệ `12000000`.
- **Kỳ vọng trên Wireshark:**

| Nghiệp vụ | Luồng TCP | Chiều | Payload chuẩn |
|---|---|---|---|
| Đặt giá hợp lệ | Alice | `C → S` / `S → C` | `BID\t<sid_C>\t10000000` → `OK\tBID\t<sid_C>\t10000000` |
| Cập nhật phòng (broadcast) | Cả phòng | `S → C` | `EVT\tROOM\t<sid_C>\t10000000\talice\t<end_ms>\t<server_time_ms>\t0` |
| Diễn biến (broadcast) | Cả phòng | `S → C` | `EVT\tFEED\t<sid_C>\t<ts>\tBID\talice\t10000000` |
| Tự tố giá | Alice | `S → C` | `ERR\tBID\t409\tKhong duoc tu to gia` |
| Dưới mức tối thiểu | Bob | `S → C` | `ERR\tBID\t422\tGia toi thieu hien tai la 11000000` |
| Vượt trần 5 bước | Bob | `S → C` | `ERR\tBID\t422\tVuot tran 5 buoc gia` |
| Bob vượt giá Alice | Cả phòng | `S → C` | `OK\tBID` (cho Bob) + `EVT\tROOM` (`12000000`, `bob`) + `EVT\tFEED` |
| **Riêng người bị vượt** | **Alice** | `S → C` | `EVT\tOUTBID\t<sid_C>\t12000000\tbob` |

- **Tiêu chí đạt:** Chỉ Alice (người dẫn giá cũ) nhận `EVT\tOUTBID`; cả phòng (kể cả Admin Spectator) nhận `EVT\tROOM` và `EVT\tFEED`.

### WS-17: Cảnh báo sắp hết giờ (`EVT\tWARN` ở 15 giây cuối)
- **Thao tác:** Đợi một phiên `ST_ACTIVE` (chưa mua ngay) còn **`≤ 15 giây`**. *(Hoặc tạo riêng 1 phiên D để test riêng `WS-17` & `WS-18`.)*
- **Kỳ vọng trên Wireshark (mọi client đang trong phòng):**
  - `EVT\tWARN\t<sid>\t<end_ms>\t<server_time_ms>`
  - `EVT\tFEED\t<sid>\t<ts>\tWARN\t-\t`
- **Tiêu chí đạt:** Phát đúng 1 lần khi bước vào 15 giây cuối.

### WS-18: Gia hạn chống bắn tỉa (`EXTEND`: `+15 giây`, tối đa 5 lần)
- **Thao tác:** Ngay sau khi thấy `EVT\tWARN` (khi còn `≤ 15 giây`), để người **không dẫn giá** đặt thêm 1 bước giá hợp lệ.
- **Kỳ vọng trên Wireshark:**
  - `EVT\tROOM\t<sid>\t<price>\t<new_leader>\t<end_ms_moi>\t<server_time_ms>\t<ext>` trong đó `end_ms_moi` tăng đúng **`+15000` ms** và `ext` tăng thêm `1` (tối đa `5`).
  - `EVT\tFEED\t<sid>\t<ts>\tEXTEND\t<user>\text=<ext> end_ms=<end_ms_moi>`
  - Khi bộ đếm mới lại xuống `≤ 15 giây`, server phát lại `EVT\tWARN`.
- **Tiêu chí đạt:** `end_ms` tăng đúng 15 giây mỗi lần, và nếu giá đạt `buy_price` sẽ thấy thêm `EVT\tFEED\t...\tBUYNOW_OFF\t<user>\t<amount>`.

---

## Phần 7 — Mua ngay, Xác nhận, Từ chối & Khóa vi phạm

### WS-19: Mua ngay (`BUYNOW`) & Kết thúc phiên (`EVT\tENDED`, `EVT\tWIN`, `EVT\tREFUND`)
- **Thao tác:** Trong **Phiên C** (đang có Alice và Bob, giá mua ngay `50000000`), để **Alice** bấm **Mua ngay** → xác nhận.
- **Kỳ vọng trên Wireshark:**

| Luồng TCP | Chiều | Payload chuẩn |
|---|---|---|
| Alice | `C → S` / `S → C` | `BUYNOW\t<sid_C>` → `OK\tBUYNOW\t<sid_C>\t50000000` |
| Cả phòng (Admin, Alice, Bob) | `S → C` | `EVT\tENDED\t<sid_C>\t1\talice\t50000000` |
| Cả phòng | `S → C` | `EVT\tFEED\t<sid_C>\t<ts>\tBUYNOW\talice\t50000000` |
| Cả phòng | `S → C` | `EVT\tFEED\t<sid_C>\t<ts>\tENDED\talice\t50000000` |
| **Bob (người thua đã nộp cọc)** | `S → C` | `EVT\tREFUND\t<sid_C>\t2000000` |
| **Alice (người thắng)** | `S → C` | `EVT\tWIN\t<sid_C>\t50000000\t2000000\t48000000\t<confirm_deadline_ms>\t<server_time_ms>` |

- **Tiêu chí đạt:** Số tiền còn lại phải trả đúng `50000000 - 2000000 = 48000000`; chỉ người thua nhận `EVT\tREFUND`, chỉ người thắng nhận `EVT\tWIN`. *(Với phiên kết thúc do hết giờ mà không có lượt đặt giá, `result=2`, `winner=-`, `price=0`, và mọi người nộp cọc đều nhận `EVT\tREFUND`.)*

### WS-20: Xác nhận giải (`CONFIRM`) & Nâng hạng VIP (`EVT\tTIER`)
- **Thao tác:** Trong vòng 60 giây (`DEMO_MODE`), **Alice** bấm **Xác nhận mua**.
- **Kỳ vọng trên Wireshark (stream của Alice):**
  - `C → S`: `CONFIRM\t<sid_C>`
  - `S → C`: `OK\tCONFIRM\t<sid_C>\t48000000\t50000000\t1` *(số tiền còn lại, tổng điểm mới, hạng mới `1=VIP`)*
  - `S → C`: `EVT\tTIER\t1\t50000000` *(chỉ phát khi vượt ngưỡng lên VIP)*
- **Tiêu chí đạt:** Alice lên hạng VIP (`tier=1`) và đủ quyền nộp cọc vào Phiên B (`VIP01`)!

### WS-21: Từ chối giải (`REJECT`), Mất cọc (`EVT\tFORFEIT`) & 2 vi phạm → Khóa (`EVT\tPENALTY`)
- **Thao tác:**
  1. Tạo 2 phiên nhanh (`REJ1`, `REJ2`, mở sau +45s, khởi điểm `1000000`, mua ngay `5000000`, cọc `20%` = `200000`).
  2. **Alice** nộp cọc, vào phòng, mua ngay rồi bấm **Từ chối** ở **lần 1 (`REJ1`)** và **lần 2 (`REJ2`)**. *(Hoặc để hết 60 giây không bấm xác nhận để kiểm thử nhánh `TIMEOUT`.)*
- **Kỳ vọng trên Wireshark (stream của Alice):**

| Lần | Chiều | Payload chuẩn |
|---|---|---|
| **Lần 1 (`REJ1`)** | `C → S` / `S → C` | `REJECT\t<sid_1>` → `OK\tREJECT\t<sid_1>\t1\t0` *(vi phạm = `1`, chưa khóa)* |
| **Lần 1** | `S → C` | `EVT\tFORFEIT\t<sid_1>\t200000` *(không có `EVT\tPENALTY`)* |
| **Lần 2 (`REJ2`)** | `C → S` / `S → C` | `REJECT\t<sid_2>` → `OK\tREJECT\t<sid_2>\t0\t<lock_until_ms>` *(reset vi phạm = `0`, gán mốc khóa +60s)* |
| **Lần 2** | `S → C` | `EVT\tFORFEIT\t<sid_2>\t200000` |
| **Lần 2** | `S → C` | `EVT\tPENALTY\t<lock_until_ms>` |

- **Tiêu chí đạt:** Thử gọi `DEPOSIT` mới khi đang bị khóa sẽ nhận `ERR\tDEPOSIT\t403\tTai khoan dang bi khoa`; gọi `PROFILE` kiểm tra điểm vẫn giữ nguyên **`50000000`** (không bị trừ điểm).

---

## Phần 8 — Lịch sử cá nhân & Nhật ký kiểm toán

### WS-22: Lịch sử tham gia của người dùng (`HISTORY`)
- **Thao tác:** Ở **Tab 2 (Alice)** mở tab **Lịch sử của tôi**.
- **Kỳ vọng trên Wireshark:**
  - `C → S`: `HISTORY`
  - `S → C`: mỗi phiên Alice đã nộp cọc trả **1 dòng**: `ITEM\tHISTORY\t<sid>\t<name>\t<status>\t<result>\t<final_price>\t<winner_or_->\t<dep_status>`
  - Kết thúc: `OK\tHISTORY\t<count>`
- **Tiêu chí đạt:** Không trả chi tiết từng lượt giá; cột `dep_status` phản ánh đúng (`2`=Đã hoàn, `3`=Đã trừ vào giá, `4`=Đã mất).

### WS-23: Nhật ký kiểm toán chỉ dành cho Admin (`LOG`)
- **Thao tác:**
  1. Ở **Tab 1 (Admin)** bấm **Nhật ký** trên **Phiên C**.
  2. *(Tùy chọn qua CLI)* từ tài khoản Alice gửi `LOG\t<sid_C>`.
- **Kỳ vọng trên Wireshark:**
  - **Admin:** `LOG\t<sid_C>` → các dòng `ITEM\tLOG\t<ts_ms>\t<event_type>\t<username>\t<detail>` (gồm `CREATE`, `DEPOSIT`, `OPENED`, `BID`, `BUYNOW`, `ENDED`, `REFUND`, `CONFIRM`, `TIER`...) kết thúc bằng `OK\tLOG\t<count>`.
  - **Alice (`ROLE_USER`):** `ERR\tLOG\t403\tChi Admin duoc thuc hien`.
- **Tiêu chí đạt:** Đúng thứ tự sự kiện và chặn `403` với tài khoản thường.

---

## Phần 9 — Lưu bằng chứng, Đối chiếu 3 nguồn & Xử lý lỗi thường gặp

### 9.1. Lưu file bắt gói
1. Bấm nút **Stop (ô vuông đỏ)** trên Wireshark.
2. Chọn **`File → Save As...`** → lưu dạng `.pcapng` (ví dụ `wireshark_demo_nhom11.pcapng`).

### 9.2. Đối chiếu chéo 3 nguồn sau kiểm thử
1. **Wireshark:** `Follow → TCP Stream (UTF-8)` từng `Stream` (`0`, `1`, `2`...).
2. **File log hệ thống:**
   - Sự kiện nghiệp vụ: `logs/run_.../01_server_events.log` *(mật khẩu được che `pass=***`)*
   - Nhịp `PING`/`PONG`: `logs/run_.../02_server_heartbeat.log`
   - Log client cục bộ: `logs/run_.../clients/`
3. **Cơ sở dữ liệu SQLite:**
   ```bash
   sqlite3 data/auction.db "SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;"
   ```

### 9.3. Khắc phục nhanh khi không thấy gói tin

| Triệu chứng | Nguyên nhân phổ biến | Cách sửa |
|---|---|---|
| `Permission denied` `/dev/bpf0` (macOS) | Chưa cài `ChmodBPF` | Cài `Install ChmodBPF.pkg` (mục 0.1), `Cmd + Q` rồi mở lại Wireshark |
| Không thấy card mạng (Ubuntu) | Thiếu quyền capture | `sudo usermod -aG wireshark "$USER"` rồi đăng nhập lại, hoặc `sudo wireshark` |
| Trống trơn không có gói nào | Chọn nhầm card mạng | Test `127.0.0.1` → `lo0`/`lo`; test LAN → `en0`/`wlp...`/`eth0` |
| Thấy toàn gói lạ HTTPS/iCloud | Quên đặt Capture Filter | Dừng capture, nhập `tcp port 5500` vào **Capture Filter** trước khi bấm bắt |
| Ô Display Filter **màu đỏ** | Sai cú pháp hoặc dán thừa ký tự | Copy nguyên văn dòng filter ở mục 0.4; ô phải hiện **màu xanh lá** |
| Chỉ thấy gói `HTTP` | Đang bắt cổng Web GUI `8000`/`8080` | Đổi filter sang cổng lõi mạng **`tcp port 5500`** |
