# Mô tả chi tiết các tính năng mạng, tài khoản và ghi log

Tài liệu này mô tả các tính năng trong bảng được cung cấp và tính năng ghi log, dựa trên mã nguồn hiện tại của BTL. Nội dung đã được hiệu chỉnh hai điểm quan trọng:

- Giao thức hiện tại dùng **phân khung theo ký tự xuống dòng `\n`**, không dùng Length-Prefix Framing.
- Trạng thái đăng nhập được gắn với **kết nối TCP hiện tại**; hệ thống không cấp Session ID/token riêng cho client.

## 1. Xử lý truyền dòng

**Các thành phần chính:** [`net.c`](../src/common/net.c), [`client.c`](../src/client/client.c), [`server_main.c`](../src/server/server_main.c), [`common.h`](../src/common/common.h).

### Luồng xử lý (flow) và logic hoạt động

1. Client tạo một dòng lệnh dạng văn bản, ví dụ `LOGIN\talice\tsecret123`, rồi gửi dòng đó qua TCP. Các trường trong lệnh được phân cách bằng tab; kết thúc thông điệp là `\n`.
2. Hàm `send_line()` gọi `send_all()` để gửi đủ dữ liệu. Nếu `send()` mới gửi được một phần hoặc bị ngắt bởi `EINTR`, `send_all()` tiếp tục gửi phần còn lại hoặc thử lại.
3. TCP chỉ cung cấp luồng byte, không bảo đảm mỗi lần `recv()` tương ứng đúng một thông điệp. Server vì thế nối dữ liệu nhận được vào bộ đệm riêng của từng kết nối.
4. Server dùng `memchr()` tìm `\n`. Mỗi dòng hoàn chỉnh được tách ra, bỏ ký tự kết thúc dòng và chuyển đến bộ phân phối lệnh; phần dữ liệu chưa đủ dòng được giữ lại cho lần `recv()` tiếp theo.
5. Nếu một lần nhận chứa nhiều dòng, server xử lý lần lượt từng dòng. Sau mỗi dòng, `memmove()` đưa phần dữ liệu còn lại về đầu bộ đệm.
6. Client cũng dùng cơ chế đệm và tách dòng tương tự khi đọc phản hồi. Nó chuyển phản hồi ứng dụng ra `stdout` cho GUI; riêng `PONG` được tiêu thụ nội bộ để không xuất hiện như một thông điệp giao diện.

### Triển khai và phối hợp giữa các thành phần

- `net.c` cung cấp `send_all()` và `send_line()` dùng chung ở client và server.
- `client.c` đọc lệnh từ `stdin` (GUI giao tiếp qua pipe), gửi qua socket, rồi đọc phản hồi từ socket.
- `server_main.c` nhận byte từ từng socket, ghép dòng và chuyển lệnh đã hoàn chỉnh đến các module xác thực, sảnh chờ hoặc đấu giá.
- Giao thức dùng tab để phân tách trường, còn thông điệp dùng newline để phân định ranh giới. Các phản hồi lỗi được làm sạch trường dữ liệu để tab/newline trong thông báo không phá cấu trúc dòng.

### Lý do lựa chọn giải pháp

Giao thức văn bản theo dòng dễ quan sát khi debug bằng log hoặc Wireshark, dễ nối với giao diện qua pipe và không cần thêm trường độ dài ở đầu mỗi thông điệp. Vì TCP không giữ ranh giới thông điệp, phần đệm và tách dòng là cần thiết để giao thức vẫn hoạt động đúng khi dữ liệu đến từng phần hoặc nhiều dòng đến chung một lần đọc.

### Ngoại lệ và lỗi

- Mỗi bộ đệm có kích thước `IN_BUF_SIZE` (4096 byte). Server ngắt kết nối nếu một dòng nhận không có newline và lấp đầy bộ đệm; client bỏ dòng stdin quá dài.
- `recv()` trả 0 nghĩa là đầu bên kia đã đóng kết nối. Lỗi gửi/nhận khác được ghi log và kết nối không còn sử dụng được sẽ bị đóng.
- `EINTR` khi gửi được thử lại; một số lỗi đọc tạm thời như `EINTR`, `EAGAIN` hoặc `EWOULDBLOCK` không bị coi ngay là lỗi giao thức.
- `trim_line()` loại CR/LF ở cuối dòng. Phía client thay CR còn sót trong lệnh gửi thành dấu cách để không làm biến dạng giao thức.

### Khó khăn kỹ thuật và cách xử lý

Khó khăn cốt lõi là không thể giả định một lệnh được nhận trọn vẹn trong một lần `recv()`. Cách xử lý là duy trì bộ đệm theo từng kết nối, chỉ xử lý khi tìm thấy newline, đồng thời giữ lại phần chưa hoàn chỉnh và xử lý mọi dòng hoàn chỉnh trong cùng lần đọc. `send_all()` xử lý vấn đề tương ứng ở chiều gửi khi hệ điều hành chỉ chấp nhận một phần số byte được yêu cầu.

### Kiến thức đã vận dụng

TCP socket và đặc tính byte stream; phân tích giao thức văn bản; `send()`/`recv()`; xử lý gửi thiếu và `EINTR`; mảng ký tự, con trỏ, `memchr()` và `memmove()` trong C; bộ đệm cố định và kiểm tra tràn.

## 2. Cài đặt cơ chế vào/ra socket trên server

**Thành phần chính:** [`server_main.c`](../src/server/server_main.c); giới hạn kết nối được khai báo trong [`common.h`](../src/common/common.h).

### Luồng xử lý (flow) và logic hoạt động

1. Server tạo socket IPv4/TCP, bật `SO_REUSEADDR`, bind vào `INADDR_ANY` trên cổng được truyền khi chạy và đặt socket lắng nghe ở chế độ non-blocking.
2. Server gọi `listen()` với backlog 256, sau đó lặp `select()` trên socket lắng nghe và các socket client đang hoạt động. Timeout 200 ms giúp vòng lặp tiếp tục chạy các việc định kỳ kể cả khi không có socket sẵn sàng.
3. Khi socket lắng nghe sẵn sàng, `accept_client()` nhận các kết nối đang chờ. Kết nối mới được kiểm tra giới hạn file descriptor và số client; nếu hợp lệ, server cấp một ô trong mảng `g_conns`, lưu địa chỉ peer và thời điểm nhận dữ liệu gần nhất.
4. Khi socket client sẵn sàng đọc, server nhận byte, ghép dòng rồi phân phối lệnh. `PING` được xử lý tại tầng mạng và server trả `PONG`; các lệnh khác được chuyển đến module auth, lobby hoặc auction.
5. Mỗi vòng lặp, server kiểm tra kết nối im lặng quá 30 giây và gọi các hàm tick của lobby/auction để xử lý deadline.
6. Khi client đóng kết nối, gửi thất bại hoặc quá hạn, `disconnect_conn()` đóng socket, giải phóng slot và gỡ liên kết tài khoản với kết nối đó. Khi nhận `SIGINT`/`SIGTERM`, server thoát vòng lặp, đóng các kết nối, CSDL và log.

### Triển khai và phối hợp giữa các thành phần

- Một vòng lặp I/O duy nhất trong `server_main.c` quản lý listener, các kết nối và các tick nghiệp vụ.
- Listener non-blocking cho phép server nhận hết các kết nối đang đợi mà không bị chặn khi hàng đợi đã trống. Socket client được cấu hình riêng: blocking, `TCP_NODELAY` và timeout gửi `SO_SNDTIMEO` 300 ms.
- Mảng `g_conns` có tối đa `MAX_CLIENTS = 1000` slot. Mọi socket được thêm vào `select()` phải nhỏ hơn `FD_SETSIZE`.
- Sau khi ghép dòng, `dispatch_line()` định tuyến lệnh đến `auth.c`, `lobby.c` hoặc `auction.c`. Lỗi và sự kiện kết nối được ghi log qua module logger.

### Lý do lựa chọn giải pháp

`select()` và socket TCP phù hợp phạm vi BTL, giúp áp dụng trực tiếp kiến thức multiplexing mà không cần tạo thread cho từng client. Server có thể theo dõi nhiều socket trong một tiến trình và một luồng xử lý, nên trạng thái RAM dùng chung không cần cơ chế khóa giữa nhiều thread. Đổi lại, đây là mô hình giới hạn: số client bị chặn bởi `MAX_CLIENTS`, `FD_SETSIZE` và giới hạn tài nguyên của hệ điều hành; nó không nhằm thay thế kiến trúc I/O quy mô lớn.

### Ngoại lệ và lỗi

- Lỗi tạo socket, bind, cấu hình hoặc `listen()` làm server ghi log, giải phóng tài nguyên đã mở và dừng khởi động.
- `select()` bị ngắt bởi `EINTR` thì vòng lặp tiếp tục; lỗi khác được ghi log.
- Nếu `cfd >= FD_SETSIZE` hoặc đã đủ `MAX_CLIENTS`, server trả `ERR CONNECT 503` với thông báo server đầy rồi đóng socket.
- Client đóng socket, gửi lỗi, tràn dòng hoặc không hoạt động quá 30 giây sẽ bị ngắt và giải phóng slot.
- Server bỏ qua `SIGPIPE`; lỗi gửi được xử lý như lỗi kết nối thay vì làm tiến trình kết thúc đột ngột.

### Khó khăn kỹ thuật và cách xử lý

Server vừa phải nhận kết nối mới, vừa xử lý lệnh và deadline mà không để một listener rỗng chặn toàn bộ tiến trình. Listener non-blocking kết hợp `select()` giải quyết việc chờ I/O; timeout của `select()` tạo nhịp cho các tác vụ định kỳ. Mặt khác, `select()` yêu cầu kiểm tra giới hạn descriptor trước khi dùng `FD_SET`, nên server kiểm tra `FD_SETSIZE` tại listener và từng client. Giới hạn 1000 là cấu hình ứng dụng, không phải cam kết rằng mọi hệ điều hành đều cho phép giữ đủ 1000 socket.

### Kiến thức đã vận dụng

Socket IPv4/TCP; `bind()`, `listen()`, `accept()`; `select()` và `fd_set`; non-blocking I/O; `SO_REUSEADDR`, `TCP_NODELAY`, timeout socket; signal handling bằng `sigaction()` và `sig_atomic_t`; đồng hồ monotonic cho timeout; quản lý file descriptor và giải phóng tài nguyên.

## 3. Đăng ký và quản lý tài khoản

**Các thành phần chính:** [`auth.c`](../src/server/auth.c), [`state.c`](../src/common/state.c), [`db.c`](../src/server/db.c), [`common.h`](../src/common/common.h).

### Luồng xử lý (flow) và logic hoạt động

1. Client gửi `REGISTER\t<username>\t<password>\t<phone>\t<email>`.
2. `auth.c` kiểm tra số trường và dữ liệu đầu vào: username dài 3–31 ký tự, chỉ gồm chữ, số hoặc `_`; mật khẩu dài 6–128 ký tự; số điện thoại và email không rỗng, không vượt kích thước bộ đệm; email phải có ký tự `@`.
3. Server kiểm tra username, số điện thoại và email đã được tài khoản khác sử dụng chưa. Nếu hợp lệ, tài khoản mới mặc định có vai trò `ROLE_USER`.
4. `state.c` tạo salt ngẫu nhiên 8 byte bằng OpenSSL `RAND_bytes()`, chuyển thành 16 ký tự hex, rồi tính SHA-256 của chuỗi `salt$password`. CSDL lưu chuỗi dạng `<salt>$<hash>` thay vì mật khẩu gốc.
5. `db_save_user()` ghi tài khoản vào SQLite bằng prepared statement. Chỉ khi lưu thành công, server mới thêm tài khoản vào mảng người dùng trong RAM và trả `OK REGISTER` cùng ID tài khoản.
6. Sau đăng ký, người dùng đã đăng nhập có thể dùng `PROFILE` xem thông tin của mình, `UPDATE` đổi số điện thoại/email và `PASSWD` đổi mật khẩu. `USERS` trả danh sách tài khoản nhưng chỉ dành cho Admin.

### Triển khai và phối hợp giữa các thành phần

- `auth.c` nhận và kiểm tra lệnh, áp dụng kiểm tra đăng nhập/quyền và tạo phản hồi giao thức.
- `state.c` quản lý cấu trúc `User` trong RAM và cung cấp `hash_password()`/`verify_password()`. Khi so sánh hash, `verify_password()` dùng `CRYPTO_memcmp()`.
- `db.c` lưu dữ liệu người dùng vào bảng `users`; các cột username, phone và email có ràng buộc `UNIQUE`.
- `common.h` định nghĩa sức chứa RAM `MAX_USERS = 1024`, cấu trúc `User` và vùng lưu hash.
- `UPDATE` giữ bản sao dữ liệu cũ và khôi phục RAM nếu lưu DB thất bại. `PASSWD` giữ hash cũ và phục hồi nếu bước tạo hash hoặc ghi DB không thành công.

### Lý do lựa chọn giải pháp

Tách handler giao thức, trạng thái RAM, xử lý mật khẩu và CSDL thành module riêng giúp mỗi phần có trách nhiệm rõ ràng. SQLite phù hợp với BTL chạy một server cục bộ, không cần triển khai dịch vụ CSDL riêng. Prepared statements và ràng buộc `UNIQUE` giúp ghi dữ liệu có cấu trúc và ngăn trùng lặp ở tầng lưu trữ, ngoài bước kiểm tra trước trong RAM.

### Ngoại lệ và lỗi

- Sai cấu trúc lệnh hoặc dữ liệu không hợp lệ: trả mã `400`.
- Username/số điện thoại/email trùng: trả `409`.
- Đạt giới hạn `MAX_USERS`, lỗi tạo salt/hash hoặc lỗi ghi CSDL: trả lỗi server `500`; tài khoản mới không được thêm vào RAM nếu ghi DB thất bại.
- Số điện thoại hiện chỉ được kiểm tra không rỗng và độ dài; email chỉ được kiểm tra có `@` và độ dài, chưa xác thực đầy đủ định dạng thực tế.
- Khi cập nhật thông tin hoặc mật khẩu thất bại ở CSDL, trạng thái RAM được khôi phục để không lệch với dữ liệu đã lưu.
- Hash mật khẩu hiện là SHA-256 có salt ngẫu nhiên, nhưng chưa phải thuật toán chuyên dụng chậm như Argon2/bcrypt/scrypt. Giao thức TCP cũng chưa mã hóa dữ liệu truyền, vì vậy không nên coi đây là triển khai bảo mật production.

### Khó khăn kỹ thuật và cách xử lý

Một khó khăn là giữ dữ liệu nhất quán giữa mảng RAM và SQLite khi thao tác lưu thất bại. Với đăng ký, hệ thống ghi DB trước rồi mới thêm vào RAM; với cập nhật, hệ thống sao lưu cấu trúc trước và hoàn tác khi ghi lỗi. Một khó khăn khác là không lưu mật khẩu thô: hệ thống dùng salt khác nhau cho mỗi tài khoản và xác minh bằng cách tính lại hash. Các kiểm tra phone/email hiện là kiểm tra cơ bản, vì vậy không nên mô tả chúng như kiểm tra cú pháp đầy đủ.

### Kiến thức đã vận dụng

Tách module và kiểm tra dữ liệu trong C; mảng/cấu trúc; OpenSSL EVP SHA-256, sinh số ngẫu nhiên và so sánh an toàn; SQLite prepared statements, khóa duy nhất và xử lý lỗi DB; mã phản hồi giao thức; nguyên tắc không ghi mật khẩu trực tiếp vào log.

## 4. Đăng nhập và quản lý phiên

**Các thành phần chính:** [`auth.c`](../src/server/auth.c), [`server_main.c`](../src/server/server_main.c), [`common.h`](../src/common/common.h), [`state.c`](../src/common/state.c).

### Luồng xử lý (flow) và logic hoạt động

1. Kết nối mới bắt đầu với `Conn.user_id = -1`, nghĩa là chưa xác thực.
2. Client gửi `LOGIN\t<username>\t<password>`. Server tìm tài khoản và gọi `verify_password()` để kiểm tra mật khẩu với salt/hash đã lưu.
3. Nếu thông tin đúng, server kiểm tra tài khoản đã có kết nối đang hoạt động chưa. Nếu có, kết nối cũ nhận `EVT KICKED`, sau đó bị đóng để một tài khoản không đồng thời đăng nhập trên nhiều kết nối.
4. Server gắn `user_id` vào `Conn` hiện tại và lưu vị trí kết nối vào `User.conn_idx`. Phản hồi đăng nhập chứa user ID, vai trò, hạng, điểm, vi phạm, thời điểm khóa và room ID.
5. Nếu tài khoản có room ID, server chỉ phục hồi phòng khi phiên đó còn `ST_ACTIVE`; trạng thái phòng được gửi lại cho client. Các thông báo nhận giải còn hạn của tài khoản cũng được gửi sau khi đăng nhập.
6. Khi `LOGOUT`, server xóa liên kết đăng nhập trên kết nối và tài khoản. Nếu người dùng vẫn đang dẫn đầu một phòng hoạt động, room ID được giữ để có thể tiếp tục sau khi đăng nhập lại.
7. Khi kết nối bị đóng ngoài ý muốn, `disconnect_conn()` gỡ `conn_idx` nhưng không xóa tài khoản. Lần đăng nhập sau có thể khôi phục phòng còn hoạt động; room ID không còn hợp lệ sẽ bị xóa.

### Triển khai và phối hợp giữa các thành phần

- `server_main.c` tạo `Conn` cho mỗi socket và định tuyến lệnh `LOGIN`/`LOGOUT` đến `auth.c`.
- `auth.c` xác minh thông tin, quản lý chính sách một kết nối đăng nhập cho mỗi tài khoản và gửi phản hồi hoặc sự kiện `KICKED`.
- `User.conn_idx` trỏ đến slot kết nối hiện tại; `Conn.user_id` xác định user đang gắn với socket. Các trường này là trạng thái RAM, không phải Session ID lưu trong SQLite.
- Tài khoản và hash tồn tại trong SQLite; phiên đăng nhập đang hoạt động tồn tại trong bộ nhớ của tiến trình. Khi server dừng/khởi động lại, client phải đăng nhập lại.
- Các lệnh yêu cầu xác thực dùng `require_login()`. `USERS` còn kiểm tra vai trò Admin; các quyền nghiệp vụ khác tiếp tục được kiểm tra ở module tương ứng.

### Lý do lựa chọn giải pháp

Vì client của BTL kết nối trực tiếp bằng TCP, gắn trạng thái xác thực vào socket giúp server xác định người dùng của từng lệnh mà không cần thêm cơ chế cookie/token. `conn_idx` cũng cho phép tìm kết nối hiện tại để gửi sự kiện hoặc ngắt phiên cũ. Giải pháp phù hợp mô hình một tiến trình server của BTL; nó không phải cơ chế session phân tán và trạng thái đăng nhập không sống qua lần khởi động lại server.

### Ngoại lệ và lỗi

- Username không tồn tại hoặc mật khẩu sai trả `401` với thông báo chung, không phân biệt trường nào sai.
- Lệnh sai tham số trả `400`; kết nối đã đăng nhập gửi `LOGIN` lần nữa hoặc gọi lệnh yêu cầu đăng nhập khi chưa xác thực sẽ bị từ chối.
- Nếu cùng tài khoản đăng nhập từ kết nối khác, phiên cũ nhận `EVT KICKED` và bị đóng trước khi phiên mới được gắn vào tài khoản.
- Nếu room ID lưu trong RAM không còn trỏ đến phiên hoạt động, server xóa room ID thay vì gửi trạng thái phòng cũ.
- Gửi phản hồi/sự kiện thất bại dẫn đến đóng kết nối; tài khoản vẫn còn trong SQLite.
- Mật khẩu được gửi trong lệnh TCP dạng văn bản hiện tại; việc che mật khẩu trong log không mã hóa dữ liệu trên mạng. Không dùng cơ chế này trên mạng không tin cậy khi chưa có TLS.

### Khó khăn kỹ thuật và cách xử lý

Thách thức chính là đồng bộ hai chiều liên kết giữa `Conn.user_id` và `User.conn_idx`, đặc biệt khi client mất kết nối hoặc đăng nhập từ thiết bị khác. Hệ thống dùng `disconnect_conn()` làm điểm dọn kết nối chung và chỉ xóa liên kết user nếu `conn_idx` vẫn trỏ đúng slot đang đóng. Khi đăng nhập mới, server ngắt kết nối cũ trước khi gắn kết nối mới; khi phục hồi phòng, server kiểm tra trạng thái phiên trước khi gửi dữ liệu. Cách này tránh để tài khoản trỏ đến một slot đã được tái sử dụng hoặc một phòng không còn hoạt động.

### Kiến thức đã vận dụng

Quản lý trạng thái client/server; ánh xạ tài khoản với socket; xác thực bằng hash; kiểm soát quyền theo vai trò; xử lý reconnect và sự kiện bất đồng bộ; vòng đời file descriptor; cấu trúc dữ liệu trong RAM và phân biệt dữ liệu tạm thời với dữ liệu lưu bền.

## 5. Ghi log hoạt động và lỗi

**Các thành phần chính:** [`logger.c`](../src/common/logger.c), [`logger.h`](../src/common/logger.h); nơi gọi logger gồm [`server_main.c`](../src/server/server_main.c), [`auth.c`](../src/server/auth.c), [`lobby.c`](../src/server/lobby.c), [`auction.c`](../src/server/auction.c) và [`client.c`](../src/client/client.c).

### Luồng xử lý (flow) và logic hoạt động

1. Khi server khởi động, `log_init_server(port, verbose)` tạo thư mục log cho lần chạy theo dạng `logs/run_<timestamp>_port<port>/`, kèm thư mục `clients/`. Nó mở `01_server_events.log` để ghi sự kiện server và chuẩn bị đường dẫn `02_server_heartbeat.log` cho heartbeat.
2. Logger ghi đường dẫn lần chạy hiện tại vào `logs/.current_run_port<port>` để client chạy cùng máy có thể đưa log vào đúng thư mục. Nó cũng cập nhật symlink `logs/latest` nếu hệ thống tệp hỗ trợ.
3. Khi client khởi động, `log_init_client(host, port, verbose)` tìm marker theo port. Nếu tìm được thư mục client của lần chạy server, log được ghi vào đó; nếu không, client dùng `logs/clients_lan/`. Tên log gồm thời gian, PID, host đã làm sạch ký tự và port.
4. Mỗi lời gọi `log_msg(tag, ...)` định dạng thời gian `HH:MM:SS.mmm`, nhãn như `BOOT`, `NET`, `AUTH`, `LOBBY`, `ROOM`, `DB` hoặc `CLIENT`, rồi ghi ra console và tệp log chính. Mỗi dòng được flush ngay.
5. `log_heartbeat(tag, ...)` ghi `PING`/`PONG` vào tệp heartbeat riêng. Tệp chỉ được mở khi có heartbeat đầu tiên; heartbeat không được đưa lên console để tránh làm nhiễu luồng sự kiện chính.
6. Khi client chạy qua GUI, console của client là `stderr`, còn `stdout` chỉ dành cho dữ liệu giao thức để GUI đọc. Cờ `-v` được các nơi gọi kiểm tra qua `log_is_verbose()` để bật thêm thông tin TX/RX và heartbeat.
7. Khi tiến trình kết thúc, `log_close()` flush và đóng tệp sự kiện cùng tệp heartbeat đang mở.

### Triển khai và phối hợp giữa các thành phần

- `logger.h` công bố API khởi tạo log server/client, ghi log thường, ghi heartbeat, truy vấn verbose, lấy đường dẫn log hiện tại và đóng log.
- `logger.c` giữ trạng thái file handle, mức verbose và đường dẫn hiện tại bằng biến static. `log_msg()` nhận tag và chuỗi định dạng kiểu `printf`; phần nội dung được tạo bằng `vsnprintf()`.
- `server_main.c` ghi log khởi động, giới hạn, kết nối/ngắt kết nối, lỗi socket và heartbeat ở tầng mạng.
- `auth.c`, `lobby.c`, `auction.c` và `db.c` ghi sự kiện nghiệp vụ hoặc lỗi theo tag riêng để có thể lọc và đối chiếu với trạng thái CSDL.
- `client.c` ghi kết nối, lỗi và lệnh/nhận dữ liệu tùy mức verbose. Log client đi ra `stderr`, không chiếm `stdout` mà GUI dùng làm pipe.
- Trước khi ghi password-bearing commands, client che giá trị password thành `***`; các log xác thực trên server cũng che mật khẩu thay vì ghi nội dung thật.

### Lý do lựa chọn giải pháp

Logger dùng thư viện C tiêu chuẩn và API variadic nên có thể ghi thống nhất từ nhiều module mà không thêm dependency. Tách log sự kiện khỏi heartbeat giúp log nghiệp vụ không bị lặp dày bởi `PING`/`PONG`; tách `stderr` khỏi `stdout` phía client bảo toàn hợp đồng pipe với GUI. Thư mục theo lần chạy, port và PID hỗ trợ ghép log client với log server khi kiểm thử nhiều client hoặc nhiều máy LAN.

### Ngoại lệ và lỗi

- Không tạo được thư mục hoặc mở tệp log chính: logger ghi thông báo lỗi ra `stderr` và hàm khởi tạo trả `-1`. Hiện các `main()` gọi hàm khởi tạo nhưng không kiểm tra giá trị trả về, nên ứng dụng có thể tiếp tục chạy mà không có file log.
- Không mở được tệp heartbeat: `log_heartbeat()` bỏ qua lần ghi đó; lỗi này không làm dừng xử lý kết nối.
- Không đọc được marker, không tồn tại thư mục client tương ứng hoặc hệ thống tệp không hỗ trợ symlink `latest`: client dùng thư mục `clients_lan` hoặc ứng dụng tiếp tục mà không có symlink tiện ích.
- Tên host được làm sạch trước khi đưa vào tên tệp; ký tự ngoài chữ/số, dấu chấm, gạch ngang và gạch dưới được thay bằng `_`.
- `-v` chỉ bật thêm các log mà caller chủ động kiểm tra cờ verbose; các log sự kiện/lỗi thông thường vẫn được ghi.
- Hệ thống hiện không có cơ chế xoay vòng hoặc tự xóa log cũ; log lưu trong `logs/` cho đến khi được dọn thủ công.

### Khó khăn kỹ thuật và cách xử lý

Một khó khăn là log debug không được làm lẫn với dữ liệu giao thức mà GUI nhận qua pipe. Logger client vì vậy dùng `stderr` cho console, còn `stdout` được giữ sạch cho phản hồi từ server. Một khó khăn khác là cần đối chiếu hoạt động trên nhiều tiến trình; server tạo thư mục theo lần chạy và marker theo port, client cùng máy đọc marker để đặt log vào cùng run. Heartbeat được tách ra để tần suất cao không che khuất các sự kiện như đăng nhập, đặt giá hoặc lỗi CSDL. Nếu marker hoặc cấu trúc thư mục không dùng được, client chuyển sang thư mục fallback.

### Kiến thức đã vận dụng

Tách module bằng header/API; file I/O trong C (`fopen()`, `fputs()`, `fflush()`, `fclose()`); variadic functions (`va_list`, `vsnprintf()`); định dạng thời gian POSIX (`clock_gettime()`, `localtime_r()`); quản lý thư mục/tệp và quyền truy cập; tách luồng `stdout`/`stderr`; sanitize thành phần tên tệp; dùng log để debug, kiểm thử LAN và đối chiếu sự kiện.

## Ghi chú khi đưa vào bảng mô tả

- Với tính năng 1, thay nội dung “Length-Prefix Framing” bằng “phân khung thông điệp theo newline (`\n`), trường phân cách bằng tab; xử lý gói TCP bị chia/gộp bằng buffer”.
- Với tính năng 4, thay nội dung “Session-Based Authentication ... Session ID” bằng “xác thực gắn với kết nối TCP (`Conn.user_id`/`User.conn_idx`), mỗi tài khoản một kết nối; không có Session ID/token riêng”.
- Nếu cần báo cáo đúng trải nghiệm cá nhân của người thực hiện, hãy chỉnh phần “Khó khăn kỹ thuật” theo những khó khăn nhóm thực tế gặp; tài liệu này mô tả các thách thức và cách xử lý thể hiện trong mã nguồn.
