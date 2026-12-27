# Hướng dẫn kiểm tra tải client

Tài liệu này hướng dẫn chạy bot để đo số kết nối TCP đồng thời mà server có thể duy trì và phản hồi. Bot chỉ gửi `PING`/đọc `PONG`, không đăng nhập hay chạy luồng đấu giá.

> Chỉ chạy trên máy chủ bạn sở hữu hoặc được phép kiểm thử. Nên chạy trên localhost hoặc môi trường thử nghiệm, không chạy tải lớn trên production.

## Yêu cầu

- Chạy trên Linux hoặc Ubuntu/WSL vì server C sử dụng socket POSIX.
- Có `make`, `gcc`, OpenSSL, SQLite và Python 3.
- Mở terminal tại thư mục gốc của dự án.

## Chạy bài kiểm tra

### 1. Build và khởi động server

Trong Terminal 1:

```bash
make all
./auction_server 5500 data/load_test.db
```

Server chạy ở cổng `5500`. Cơ sở dữ liệu riêng `data/load_test.db` giúp không ảnh hưởng dữ liệu ứng dụng đang dùng. Giữ terminal này mở trong lúc kiểm tra.

### 2. Chạy bot

Trong Terminal 2, tại thư mục gốc dự án:

```bash
python3 scripts/load_test.py 127.0.0.1 5500 --max-clients 1200 --ramp-delay 0.02 --duration 30
```

Bot mở kết nối lần lượt, cách nhau khoảng `0.02` giây, gửi heartbeat `PING` để tránh timeout 30 giây của server, rồi giữ kết nối thêm 30 giây sau khi tăng tải xong. Thời gian chạy thường khoảng 1 phút. Để dừng bài thử, nhấn `Ctrl+C` ở Terminal 2; sau đó nhấn `Ctrl+C` ở Terminal 1 để dừng server.

Nếu server chạy trên máy khác, thay `127.0.0.1` bằng địa chỉ IP của server. Đảm bảo cổng đã được mở trong firewall và chỉ kiểm thử máy chủ được phép.

## Đọc kết quả

- `Peak responsive clients`: số client cao nhất đã kết nối và nhận được `PONG`.
- `First unsuccessful client`: lần kết nối đầu tiên không nhận được `PONG` (ví dụ server từ chối vì đã đầy).
- `Clients lost during test`: số kết nối đã mất heartbeat trong quá trình kiểm tra.

Ví dụ: nếu kết quả cho biết đỉnh là `1000`, client đầu tiên thất bại là `1001`, và không client nào bị mất, thì trong lần kiểm tra này server duy trì được 1.000 client đồng thời và từ chối kết nối tiếp theo. Giới hạn server hiện được cấu hình là 1.000 client (`MAX_CLIENTS`); giới hạn file descriptor hoặc cấu hình hệ điều hành cũng có thể khiến kết quả thấp hơn.

Nếu bot thử đủ số client đã đặt mà không có kết nối thất bại, kết quả chỉ xác nhận server chịu được **ít nhất** số đó; hãy tăng `--max-clients` nếu muốn thử ngưỡng cao hơn.

## Tùy chọn

```text
--max-clients N    Số client tối đa bot sẽ thử (mặc định: 1000)
--ramp-delay SEC   Khoảng nghỉ giữa hai lần kết nối (mặc định: 0.02)
--duration SEC     Thời gian giữ tải sau khi tăng tải (mặc định: 30)
--ping-interval SEC Khoảng cách giữa các heartbeat (mặc định: 10, phải dưới 30)
--timeout SEC      Timeout kết nối/phản hồi (mặc định: 5)
```

Ví dụ kiểm tra nhẹ hơn:

```bash
python3 scripts/load_test.py 127.0.0.1 5500 --max-clients 100 --duration 10
```
