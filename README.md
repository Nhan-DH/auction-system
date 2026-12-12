# Aura C • Đồ án lập trình mạng

Client, server, công cụ nhập dữ liệu và kiểm thử đều viết bằng C17. GTK 3 dựng cửa sổ desktop. Hai tiến trình trao đổi JSON qua socket TCP. Chương trình không cần trình duyệt, Qt, trình biên dịch C++ hay Python. Tiền và thanh toán chỉ là mô phỏng.

![Sảnh đấu giá](docs/home.png)

## Chạy nhanh trên Debian hoặc Ubuntu

Đã kiểm thử trên Debian 13 x86-64. Cần môi trường desktop để hiển thị hai cửa sổ GTK. Chạy các lệnh sau từ terminal.

```sh
git clone https://github.com/Nhan-DH/auction-system.git
cd auction-system
sudo apt update
sudo apt install build-essential pkg-config libgtk-3-dev libjansson-dev libsqlite3-dev libssl-dev librsvg2-common
make -j2
sh run-demo.sh
```

Script mở một server trên 127.0.0.1:5050 và hai cửa sổ client. Đóng cả hai để dừng server demo. Server tạo tệp aura.db ở lần khởi động đầu. Có thể tạo bộ mẫu mới với `AURA_DB=demo2.db sh run-demo.sh`.

| Tài khoản | Mật khẩu | Quyền |
|---|---|---|
| minh | Demo123 | Đã cọc phiên Seiko |
| lan | Demo123 | Đã cọc phiên Seiko |
| admin | Admin123 | Quản trị |

1. Đăng nhập minh và lan ở hai cửa sổ. Vào phiên Seiko Chronograph. Minh đặt 4.500.000 đồng. Lan đặt 4.950.000 đồng. Kiểm tra thông báo vượt giá ở cửa sổ Minh.
2. Lan hoàn tác trong 5 giây. Minh mua ngay và xác nhận nhận giải. Xem trạng thái cọc của cả hai và điểm tích lũy của Minh.
3. Đăng nhập admin, tạo sản phẩm có mã mới, chọn ảnh mẫu hoặc ảnh trên máy. Chọn giờ mở sau 2 phút, thời lượng 1 phút để thử gia hạn. Xem nhật ký bằng cách mở phòng và cuộn xuống dưới.
4. Khi phiên chưa mở, người dùng có thể đăng ký nhắc lịch và xác nhận nộp cọc. Đăng ký không thay thế tiền cọc. Khi phiên mở, bấm Tham gia trả giá. Nếu chưa nộp cọc thì chỉ xem. Thử đặt giá trong 15 giây cuối.
5. Nếu đồng hồ phiên mẫu đã hết, admin có thể tạo phiên mới. Thời gian chạy theo máy chủ kể cả khi người dùng ngoại tuyến.

Chỉ biên dịch server bằng `make aura_server` nếu máy chủ không có GTK. Thư mục assets chứa ảnh, biểu tượng và quy tắc giao diện GTK. Giữ thư mục này khi sao chép client.

## Windows với MSYS2 UCRT64

Đây là hướng dẫn biên dịch dự kiến, chưa kiểm thử trên Windows. Gói không kèm .exe. Mở MSYS2 UCRT64, cài các gói sau và chuyển tới thư mục đã giải nén.

```sh
pacman -S --needed make mingw-w64-ucrt-x86_64-{gcc,pkgconf,gtk3,jansson,sqlite3,openssl,librsvg}
make -j2
sh run-demo.sh
```

Giữ terminal UCRT64 để chương trình tìm được các DLL. Windows dùng Winsock và WSAPoll. Nếu chỉ có máy Windows, có thể dùng WSL2 có WSLg và làm theo hướng dẫn Linux.

## Chạy trong LAN

Chạy lệnh đầu trên máy có IPv4 nội bộ 192.168.1.20 và lệnh thứ hai trên mỗi máy người dùng. Thay IP ví dụ bằng IP thật. Client cũng có mục Máy chủ để đổi IP và cổng.

```sh
./aura_server 5050 aura.db 192.168.1.20
./aura_client 192.168.1.20 5050
```

Server nhận lần lượt cổng, đường dẫn SQLite, địa chỉ lắng nghe. Chỉ chạy một tiến trình server cho mỗi tệp DB. Mỗi client là một tiến trình riêng. Phòng và giá dẫn đầu được giữ khi mất kết nối. Client tự nối lại và yêu cầu đăng nhập lại.

## Giữ dữ liệu cũ

- Bản desktop trước đã dùng SQLite. Dừng server cũ, sao lưu DB rồi dùng bản sao làm đối số thứ hai của server C. Không cần chuyển đổi. Nếu có tệp WAL đi kèm, nên sao lưu bằng chức năng backup của SQLite.
- Bản Web cũ dùng JSON. Chạy `./aura_import aura.json migrated.db` rồi `./aura_server 5050 migrated.db`. Tệp đích phải chưa tồn tại. Có thể truyền thêm đối số thứ ba cho aura_import là thư mục ảnh riêng, ví dụ 7.jpg theo ID phiên, tối đa 384.000 byte. Ảnh URL không có bản cục bộ sẽ dùng ảnh mẫu. Các mốc thời gian đã qua được xử lý khi khôi phục.
- Biến AURA_EMPTY=1 bỏ tài khoản và phiên mẫu khi tạo tệp mới. AURA_ADMIN_PASS thay mật khẩu admin mặc định khi khởi tạo.

## Kiểm thử

Chạy lần lượt các lệnh ở thư mục gốc. Hai kiểm thử tích hợp dùng tệp DB tạm. Cần cổng 15521 trống, có thể thay bằng AURA_TEST_PORT.

```sh
make test
make test-network
make test-desktop
```

- tests/engine.c kiểm tra quyền, giá, hoàn tác, mua ngay, phạt, cọc, giới hạn gia hạn, bảo mật dữ liệu hiển thị và ghi SQLite.
- tests/tcp.c dùng socket thật để gửi khung chia nhỏ, gộp lệnh, đặt cùng giá và kiểm tra thay thế phiên.
- tests/desktop.c thao tác trên GTK, từ đăng nhập đến nhận giải. Cần màn hình đồ họa. Có thể dùng `xvfb-run -a make test-desktop` nếu đã cài Xvfb.

![Phòng đấu giá](docs/room.png)

## Tệp chính và giới hạn

- src/client.c dựng giao diện, gọi connect, nhận bản tin và cập nhật thời gian. src/server.c lắng nghe TCP và xử lý nhiều kết nối với poll. src/net.c chứa mã đóng khung, gửi nhận dùng chung.
- src/auction.c quản lý tài khoản, đấu giá và thời hạn. src/storage.c xử lý giao dịch SQLite. src/import.c chuyển bản xuất JSON cũ. Xem [tài liệu mạng](docs/NETWORK.md) để đối chiếu các bài giảng.
- Theo mục 4 đặc tả, từ chối hoặc quá hạn nhận giải sẽ khóa quyền đấu giá 24 giờ. Theo mục 2, khi đủ hai vi phạm mới xét trừ điểm theo hạng và đặt lại số vi phạm.
- Môi trường lớp học và LAN tin cậy. TCP chưa có TLS, không dùng mật khẩu thật. Dữ liệu đăng nhập được băm bằng scrypt với salt ngẫu nhiên. Chưa có hộp thư ngoại tuyến, giới hạn tần suất đăng nhập hoặc đo tải lớn. Việc băm mật khẩu và ghi SQLite chạy đồng bộ trên máy chủ.
- Biểu tượng Lucide đi kèm LICENSE-icons. Ảnh từ Unsplash dùng minh họa cho dữ liệu mô phỏng.
- hero https://images.unsplash.com/photo-1523170335258-f5ed11844a49
- camera https://images.unsplash.com/photo-1516035069371-29a1b244cc32
- headphones https://images.unsplash.com/photo-1546435770-a3e426bf472b
- shoe https://images.unsplash.com/photo-1542291026-7eec264c27ff
- vinyl https://images.unsplash.com/photo-1603048588665-791ca8aea617
- watch https://images.unsplash.com/photo-1523275335684-37898b6baf30
