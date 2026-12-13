# Kiến trúc truyền thông Aura

## Đường đi của một lượt giá

```text
GTK 3 A ────── TCP socket ──┐                       ┌── dữ liệu theo quyền A
                             ├── poll → Engine → DB ──┤
GTK 3 B ────── TCP socket ──┘                       └── dữ liệu theo quyền B
```

Client gửi số tiền và ID phòng. Server suy ra tài khoản từ kết nối đã xác thực, chạy tick, kiểm tra quyền, thời gian, mức giá và trạng thái dẫn đầu. Nếu hợp lệ, server cập nhật lịch sử, ghi SQLite, sau đó phát trạng thái cho từng client. Thời gian do server quyết định. Client dùng g_get_monotonic_time() từ mốc thời gian gần nhất để vẽ đồng hồ.

## Ranh giới giữa GTK và truyền tin

Ví dụ khi bấm Đăng ký, `client/ui/login.c` đọc các ô nhập, đối chiếu mật khẩu và gọi bộ kiểm tra trong `common/validation.c`. Nếu hợp lệ, `client/client_handler.c` gọi `auth_request` để tạo thông điệp. `client/client_network.c` quản lý kết nối và chuyển bản tin vào bộ đệm trong `common/network.c`. GTK gọi `client_poll()` mỗi 30 ms và không gọi trực tiếp API socket.

Trên server, `server/handler.c` phân loại lệnh. `server/auth.c` kiểm tra lại dữ liệu, tra cứu thông tin trùng và xác thực bằng scrypt. Lệnh thành công trả về trạng thái cá nhân hóa. Lỗi trả về cho đúng kết nối, ví dụ

```json
{"type":"error","op":"register","field":"email","text":"Email đã được sử dụng."}
```

Client nhận lỗi qua callback `auth_result` và đặt con trỏ vào ô cần sửa. Trường `field` có thể là `user`, `pass`, `email`, `phone` hoặc chuỗi rỗng khi lỗi không gắn với một ô. Ô xác nhận mật khẩu chỉ tồn tại trong giao diện.

## Liên hệ lecture

| Bài | Áp dụng |
|---|---|
| Lec02 Review Computer Network | TCP cung cấp luồng byte đúng thứ tự trong từng kết nối. Ứng dụng quy định ranh giới thông điệp. |
| Lec03 Socket API Introduction | AF_INET, SOCK_STREAM, sockaddr_in, inet_pton, htons, htonl và ntohl trong server/server.c và common/network.c. |
| Lec04 Elementary Sockets | socket, bind, listen, accept, recv, send, close. Client gọi socket, connect và poll với timeout bằng 0 từ vòng lặp GTK. Hai bên dùng chung mã C gửi nhận ở common/network.c. |
| Lec05 Concurrent Server | Nhiều phiên độc lập cùng một tiến trình. Tách trạng thái Peer và Session theo kết nối. |
| Lec06 I/O Multiplexing | poll trên Linux, WSAPoll trên Windows. Quan tâm POLLIN khi chờ đọc và POLLOUT khi còn dữ liệu chưa gửi xong. |
| Lec07 Advanced IO và bản rút gọn | O_NONBLOCK qua fcntl hoặc FIONBIO. Giữ phần đọc thiếu, tách nhiều lệnh liền nhau, giữ đuôi gửi dở và xử lý EAGAIN. |

## Khung ứng dụng

| Vị trí | Độ dài | Ý nghĩa |
|---|---|---|
| 0 | 4 byte | uint32 không dấu, big-endian, chỉ tính phần thân |
| 4 | N byte | Đối tượng JSON mã hóa UTF-8 |

Ví dụ phần thân `{"op":"ping"}` dài 13 byte. Tiền tố hệ 16 là `00 00 00 0D`. Server chấp nhận thân 1 đến 600.000 byte. Client giới hạn bản tin nhận 16 MiB và server đóng kết nối nếu hàng đợi gửi vượt 16 MiB.

Một kết nối có thể nhận nhiều thông báo ngoài phản hồi của lệnh vừa gửi. Ứng dụng phân loại bằng type. Dữ liệu tiền là số nguyên đồng, thời gian là mili giây Unix, ID phòng là chuỗi. Ví dụ các phần thân theo thứ tự

```json
{"op":"login","user":"minh","pass":"Demo123"}
{"op":"open","id":"1"}
{"op":"bid","id":"1","v":4500000}
{"op":"undo","id":"1"}
{"op":"leave"}
```

| op | Dữ liệu | Xử lý |
|---|---|---|
| register | user, pass, email, phone | Kiểm tra duy nhất và đăng nhập |
| login, logout | user và pass khi đăng nhập | Thay phiên cũ, bảo toàn phòng |
| open, leave | id khi vào | Mở chi tiết, cấp quyền hoặc chỉ xem |
| pay, sub | id | Cọc mô phỏng và bật/tắt nhắc lịch |
| bid | id, v | Kiểm tra khoảng giá và cấm tự tố |
| buy, undo | id | Mua ngay hoặc hoàn tác |
| accept, reject | id | Xác nhận hoặc từ chối nhận giải |
| create | code, name, info, origin, rules, img, price, step, buy, pct, tier, start, minutes | Gửi jpeg dạng Base64 nếu img bằng upload. buy bằng 0 khi bỏ mua ngay. tier từ 0 đến 3 |
| cancel | id | Admin hủy trước giờ mở |
| image | id | Xin ảnh tùy chỉnh của phiên |
| ping | Không cần | Duy trì kết nối, đồng bộ thời gian |

Phản hồi gồm state (now, me, rooms, view, accounts, notes nếu có), error (op, field, text), image (id, jpeg), pong (now). Bản tin state là trạng thái mới nhất theo quyền xem. Mật khẩu và salt không nằm trong phản hồi. Nhật ký quản trị chỉ cấp cho admin.

## Đồng thời và khôi phục

Vòng lặp xử lý từng khung hoàn chỉnh theo thứ tự được đọc ở server. TCP không bảo đảm thứ tự toàn cục giữa hai máy. Khi nhiều socket cùng sẵn sàng, thứ tự duyệt của poll quyết định thứ tự xử lý. Mỗi lệnh kiểm tra giá hiện hành sau lệnh trước đó. Một lượt thành công có thể khiến lượt kế tiếp bị từ chối. Timer được kiểm tra sau poll (timeout 120 ms) và trước từng lệnh.

Client gửi ping khoảng 9 giây một lần. Server bỏ kết nối đã đóng hoặc không có khung hoàn chỉnh trong 30 giây. Mất mạng giữ các lượt giá, trạng thái cọc và phòng đang tham gia. Người dùng đăng nhập lại để tiếp tục. Việc nhắc trước 60 và 30 phút thực hiện trên client. Mốc 5 phút và giờ mở do server phát.

SQLite dùng WAL và ba bảng users, rooms, images. Hai bảng đầu lưu bản ghi JSON theo khóa, gồm cả nhật ký trong bản ghi phòng. Bảng images lưu ảnh JPEG Base64 theo ID phiên. SQLite chỉ cập nhật các bản ghi đã thay đổi trong cùng giao dịch. Server khởi động lại đọc trạng thái và đối chiếu các thời hạn đã qua. Kết nối mạng không được lưu trong DB.
