# Đặc tả nghiệp vụ hệ thống mô phỏng đấu giá trực tuyến

*Phiên bản điều chỉnh cho đồ án Lập trình mạng. Tài liệu chỉ mô tả nghiệp vụ, không bao gồm thiết kế kỹ thuật.*

## 1. Phạm vi nghiệp vụ và phân quyền

### 1.1. Phạm vi nghiệp vụ

Hệ thống vận hành theo mô hình sàn đấu giá theo phiên có lịch trình do Quản trị viên (Admin) tổ chức. Quy trình khép kín gồm: quản lý tài khoản → khởi tạo sản phẩm và lập lịch phiên → đăng ký trước, nhắc lịch và nộp tiền cọc → cạnh tranh giá thời gian thực → xác định người thắng → xác nhận nhận giải và xử lý tiền cọc → lưu lịch sử, cập nhật và xét phạt hạng thành viên.

Tiền cọc và việc thanh toán chỉ được mô phỏng: người dùng bấm nút xác nhận đã thanh toán, hệ thống không quản lý tiền thật, không có số dư và không kết nối cổng thanh toán.

### 1.2. Quản trị viên (Admin)

- Dùng tài khoản quản trị được cấp sẵn trên hệ thống.
- **Quyền hạn:** tạo sản phẩm và phiên đấu giá (kèm thiết lập mức tiền cọc); hủy phiên khi phiên ở trạng thái Sắp diễn ra; theo dõi trực tiếp mọi phòng đấu giá; xem toàn bộ lịch sử trả giá và kết quả mọi phiên; xem danh sách tài khoản kèm hạng, điểm tích lũy, điểm vi phạm và trạng thái khóa.
- **Giới hạn (đảm bảo minh bạch):** Admin không được đăng ký tham gia phiên, đặt giá, hoàn tác giá hay bấm Mua ngay. Khi phiên đã ở trạng thái Đang đấu giá, Admin không được hủy phiên, chỉ được theo dõi.

### 1.3. Người dùng (User)

- Tự đăng ký tài khoản bằng tên đăng nhập, mật khẩu, số điện thoại và email. Mỗi tên đăng nhập, số điện thoại và email chỉ gắn với một tài khoản duy nhất. Hệ thống không gửi và không yêu cầu mã xác thực thật.
- **Quyền hạn:** xem danh sách phiên ở sảnh chờ; đăng ký nhận thông báo nhắc lịch; nộp tiền cọc (mô phỏng) rồi tham gia đấu giá (đặt giá, hoàn tác giá, mua ngay) tại các phòng phù hợp hạng thành viên; vào chế độ Chỉ xem đối với phòng cao hơn hạng hiện tại; xác nhận hoặc từ chối nhận giải khi thắng; xem lại toàn bộ phiên đấu giá (dưới dạng log) khi phiên ở trạng thái Đã kết thúc đối với những phiên đã tham gia và lịch sử tham gia của cá nhân. Các phiên khác chỉ có thể xem người thắng cuộc kèm giá thắng.

### 1.4. Quy tắc phiên đăng nhập

- Mỗi tài khoản chỉ duy trì tối đa 01 phiên đăng nhập tại một thời điểm.
- Khi tài khoản đăng nhập trên thiết bị hoặc cửa sổ mới, phiên đăng nhập cũ bị đăng xuất ngay và nhận thông báo lý do.
- Nếu người dùng đang trong một phòng đấu giá mà đăng nhập lại, quyền tham gia phòng và mọi lượt trả giá hợp lệ đã đặt vẫn được bảo toàn.
- Admin cũng chỉ có 01 phiên đăng nhập tại một thời điểm.

## 2. Phân hạng thành viên và chế tài vi phạm

### 2.1. Bảng phân hạng

Tài khoản mới mặc định ở hạng Thường với 0 điểm tích lũy. Điểm tích lũy xét hạng quy đổi 1 VNĐ = 1 điểm, tính từ tổng giá chốt của các phiên đã thắng và đã xác nhận nhận giải.

| Hạng | Điểm tích lũy | Phòng được tham gia đấu giá | Mức phạt khi đủ 2 điểm vi phạm |
| --- | --- | --- | --- |
| Thường | Dưới 10 triệu | Phổ thông | Khóa quyền đấu giá 24 giờ, giữ nguyên điểm tích lũy |
| Vàng | Từ 10 triệu đến dưới 50 triệu | Phổ thông, Trung cấp | Khóa quyền đấu giá 24 giờ, Trừ 5 triệu điểm tích lũy |
| Bạch kim | Từ 50 triệu đến dưới 200 triệu | Phổ thông, Trung cấp, Cao cấp | Khóa quyền đấu giá 24 giờ, Trừ 20 triệu điểm tích lũy |
| Kim cương | Từ 200 triệu trở lên | Toàn bộ sàn (gồm phòng VIP/Độc bản) | Khóa quyền đấu giá 24 giờ, Trừ 50 triệu điểm tích lũy |

Quyền lợi nghiệp vụ của mọi hạng: đấu giá thủ công, hoàn tác giá và mua ngay (khi khả dụng). Hạng cao hơn kế thừa toàn bộ quyền của hạng thấp hơn.

### 2.2. Nâng hạng và hạ hạng

- **Nâng hạng tự động:** ngay khi người thắng hoàn tất xác nhận nhận giải, giá chốt được cộng vào điểm tích lũy. Nếu tổng điểm đạt ngưỡng hạng cao hơn, tài khoản được nâng hạng ngay và áp dụng từ các thao tác kế tiếp.
- **Hạ hạng sau xử phạt:** sau mỗi lần trừ điểm, hạng được xác định lại hoàn toàn từ số điểm còn lại theo bảng ngưỡng (có thể hạ một hoặc nhiều bậc). Điểm tích lũy không xuống dưới 0.
- Muốn lấy lại hạng cũ, người dùng phải thắng và xác nhận thêm các phiên để bù phần điểm thiếu.
- **Thay đổi hạng khi đang ở trong phòng:** hạng được kiểm tra lại ở mỗi lượt thao tác giá. Nếu hạng không còn đủ, người dùng chuyển sang chế độ Chỉ xem từ thao tác tiếp theo; mức giá đang dẫn đầu của họ (nếu có) vẫn giữ nguyên hiệu lực.

### 2.3. Tích lũy điểm vi phạm

- **Hành vi vi phạm:** người thắng không bấm Xác nhận nhận giải trong thời hạn quy định, hoặc chủ động từ chối nhận giải. Mỗi lần vi phạm tính +1 điểm vi phạm.
- Khi tài khoản đủ 2 điểm vi phạm, hệ thống áp dụng hình phạt theo bảng 2.1 và **đặt lại điểm vi phạm về 0** ngay sau khi thực thi.
- Trong thời gian bị khóa 24 giờ, người dùng vẫn đăng nhập, xem sảnh chờ và vào phòng ở chế độ Chỉ xem, nhưng không được đăng ký tham gia phiên hay đấu giá.

## 3. Sản phẩm, lịch trình và thông báo

### 3.1. Thiết lập sản phẩm và phiên

Admin tạo từng phiên đấu giá cho mỗi sản phẩm với các thông tin sau.

- **Mô tả:** mã sản phẩm (duy nhất), tên, hình ảnh (đường dẫn hoặc URL), mô tả tình trạng, xuất xứ, quy định riêng (nếu có), hạng phòng tối thiểu (Thường / Vàng / Bạch kim / Kim cương).
- **Giá khởi điểm:** bắt buộc lớn hơn 0.
- **Bước giá tối thiểu:** bắt buộc từ 1/10 giá khởi điểm trở lên.
- **Giá mua ngay (tùy chọn):** nếu thiết lập, phải nằm trong khoảng từ 5 đến 10 lần giá khởi điểm.
- **Lịch:** giờ bắt đầu phải ở tương lai. Thời lượng mặc định 60 phút. Giờ kết thúc dự kiến không cần thiết lập, chỉ hiện thị thời gian còn lại của phiên đấu giá ở danh sách hiển thị các phòng đấu giá (khi phiên đấu giá đã bắt đầu). Mỗi phiên có thêm một mức tiền cọc do Admin thiết lập theo mục 3.5.

### 3.2. Vòng đời trạng thái phiên

1. **Sắp diễn ra:** từ lúc tạo phiên thành công đến trước giờ bắt đầu. Phiên hiển thị công khai ở sảnh chờ kèm đếm ngược tới giờ mở phòng.
2. **Đang đấu giá:** tự động kích hoạt đúng giờ bắt đầu. Kết thúc khi đồng hồ về 0 hoặc có người bấm Mua ngay hợp lệ.
3. **Chờ xác nhận:** chuyển tiếp ngay sau khi kết thúc đấu giá và có người thắng hợp lệ, kéo dài tối đa 120 phút.
4. **Đã kết thúc:** khóa mọi thao tác, công bố một trong ba kết luận: Có người thắng (đã xác nhận); Không có người thắng (không có lượt trả giá); Không có người thắng (người thắng từ chối hoặc quá hạn xác nhận).
5. **Đã hủy:** phát sinh khi Admin hủy phiên ở trạng thái Sắp diễn ra. Không có người thắng và không tính vi phạm cho ai.

### 3.3. Quy tắc quản lý phiên của Admin

- Admin chỉ được hủy phiên khi phiên ở trạng thái Sắp diễn ra. Phiên đã bắt đầu thì không hủy được.
- Phiên không có chức năng chỉnh sửa. Nếu cần thay đổi thông tin, giá hay lịch, Admin hủy phiên rồi tạo phiên mới.
- Khi hủy phiên, mọi người đã đăng ký đang trực tuyến nhận thông báo hủy ngay lập tức. Mọi người đã nộp cọc cho phiên bị hủy được hoàn cọc (mô phỏng bằng thông báo hoàn cọc gửi người đang trực tuyến).
- Sản phẩm của phiên đã hủy, hoặc phiên kết thúc không có người thắng, có thể được Admin đưa vào một phiên mới. Hệ thống không tự chuyển quyền thắng cho người đứng thứ hai.

### 3.4. Đăng ký tham gia trước và nhắc lịch

- Trong giai đoạn Sắp diễn ra, người dùng đạt hạng tối thiểu của phòng và không đang bị khóa có thể bấm Đăng ký tham gia, và Hủy đăng ký bất cứ lúc nào trước giờ mở phiên.
- Đăng ký trước chỉ phục vụ việc nhận thông báo; không phải điều kiện để vào phòng và không tự đưa người dùng vào phòng khi phiên mở.
- **Thông báo do hệ thống gửi** cho người đã đăng ký đang trực tuyến: trước giờ mở 5 phút (nhắc vào sảnh chờ) và đúng giờ bắt đầu (phòng đã mở). Nếu đăng ký quá muộn, mốc đã qua không gửi bù. Hủy đăng ký thì ngừng mọi thông báo tiếp theo của phiên đó.
- **Nhắc sớm** (1 giờ, 30 phút trước giờ mở) do ứng dụng người dùng tự hiển thị dựa trên giờ mở phiên.
- Người dùng ngoại tuyến không nhận thông báo trực tiếp (xem mục 11, hạng mục mở rộng).
- **Mở rộng:** hệ thống chặn đăng ký hai phiên có khung giờ giao nhau.

### 3.5. Tiền cọc tham gia đấu giá (mô phỏng)

- **Thiết lập:** khi tạo phiên, Admin chọn tỷ lệ tiền cọc trong khoảng 20% đến 30% giá khởi điểm (gồm cả hai đầu mút). Số tiền cọc bằng giá khởi điểm nhân tỷ lệ, làm tròn đến đồng và cố định suốt phiên.
- **Điều kiện nộp cọc:** người dùng đủ hạng tối thiểu của phòng và không đang bị khóa được nộp cọc khi phiên ở trạng thái Sắp diễn ra. Mỗi người nộp cọc một lần cho mỗi phiên và có thể nộp cọc cho nhiều phiên khác nhau. Đăng ký nhắc lịch không bắt buộc nộp cọc và không ảnh hưởng đến tiền cọc. Admin không nộp cọc.
- **Mô phỏng thanh toán:** hệ thống hiển thị số tiền cọc, người dùng bấm Xác nhận đã thanh toán thì khoản cọc được ghi nhận là đã nộp. Không có cổng thanh toán và không có số dư.
- **Quyền tham gia:** chỉ người đã nộp cọc của phiên đó mới là Bidder. Người chưa nộp cọc vẫn vào phòng ở chế độ Chỉ xem và không thể nộp cọc khi phiên đấu giá đã diễn ra.
- Người đã nộp cọc nhưng không tham gia thì sau khi hết phiên đấu giá sẽ được hoàn lại tiền như người thua.
- **Không rút cọc:** tiền cọc đã nộp chỉ được hoàn khi giai đoạn đấu giá kết thúc hoặc phiên bị hủy.
- **Hoàn cọc cho người không thắng:** ngay khi giai đoạn đấu giá kết thúc (phiên chuyển sang Chờ xác nhận, hoặc sang Đã kết thúc khi không có người thắng), tiền cọc của mọi người đã nộp cọc nhưng không phải người thắng được hoàn lại, kể cả người đã đặt giá và bị vượt. Việc hoàn cọc được mô phỏng bằng thông báo gửi tức thì đến người dùng đang trực tuyến, đồng thời cập nhật trạng thái cọc trong lịch sử. Nếu người thắng sau đó từ chối nhận giải, khoản cọc đã hoàn của người khác không bị thu lại.
- **Giữ cọc của người thắng:** tiền cọc của người thắng được giữ lại và trừ trực tiếp vào giá trị sản phẩm: số tiền còn phải thanh toán bằng giá chốt trừ tiền cọc. Số này hiển thị ở bước xác nhận nhận giải và luôn dương vì tiền cọc không quá 30% giá khởi điểm.
- **Từ chối hoặc quá hạn:** ngoài hình phạt ở mục 2.3 và 8.2, người thắng mất toàn bộ tiền cọc, không được hoàn lại.
- **Trạng thái tiền cọc** của mỗi người trong mỗi phiên gồm: Đã nộp, Đã hoàn, Đã trừ vào giá, Đã mất.

## 4. Sảnh chờ và quy tắc tham gia phòng

- **Sảnh chờ** hiển thị các phiên theo nhóm trạng thái (Đang đấu giá, Sắp diễn ra, Đã kết thúc), cho phép lọc theo hạng phòng và tìm theo tên hoặc mã sản phẩm.
- **Sức chứa:** không giới hạn số người trong một phòng nhưng tuỳ thuộc vào tải trọng hệ thống.
- **Người tham gia (Bidder):** người dùng đủ hạng tối thiểu của phòng, không bị khóa và đã nộp tiền cọc của phiên được vào phòng và trả giá đầy đủ, bình đẳng giữa người đã đăng ký và chưa đăng ký. Khi phiên đang diễn ra, nếu đã nộp cọc thì có thể vào phòng như thường.
- **Người chỉ xem (Spectator):** người dùng chưa đủ hạng, bị hạ hạng sau khi đăng ký, đang bị khóa, hoặc chưa nộp tiền cọc vẫn thấy phòng và được vào ở chế độ Chỉ xem; mọi chức năng đặt giá, hoàn tác và mua ngay bị khóa. Admin cũng chỉ vào phòng ở chế độ theo dõi.
- Hệ thống kiểm tra lại hạng và trạng thái khóa khi người dùng vào phòng và ở mỗi lượt thao tác giá.
- **Quy tắc 1 người / 1 phòng:** mỗi người dùng chỉ là Bidder của tối đa 01 phòng tại một thời điểm. Muốn sang phòng khác phải chủ động rời phòng hiện tại.
- **Tình huống biên:** người dùng đang ở Phiên A bị gia hạn chống bắn tỉa qua giờ mở của Phiên B mà họ đã đăng ký thì vẫn ở lại Phiên A đến khi kết thúc. Đăng ký trước không kéo người dùng rời phòng.
- Người dùng chỉ có thể tham gia phiên đấu giá khác sau khi đã xác nhận nhận giải ở phiên đấu giá thắng trước đó. Đối với trường hợp quá thời gian hoặc từ chối, hệ thống sẽ thực hiện lệnh cấm 24 giờ và những phiên đấu giá trong vòng 24 giờ tiếp theo nếu đã nộp cọc thì coi như không tham gia, tiền cọc sẽ được hoàn lại ngay khi phiên kết thúc.
- Trường hợp khi vừa kết thúc lệnh cấm có thể vào phòng đấu giá đang diễn ra nếu đã nộp cọc trước đó, do cọc chỉ được hoàn lại khi phiên đó kết thúc chứ không hoàn ngay sau khi bị cấm 24 giờ

## 5. Diễn biến đấu giá

### 5.1. Đặt giá thủ công

- **Giá tối thiểu hợp lệ:** lượt đầu tiên từ giá khởi điểm trở lên; các lượt sau từ giá hiện tại cộng bước giá tối thiểu trở lên.
- **Trần nhảy giá:** mỗi lượt không vượt quá 5 lần bước giá tối thiểu so với mốc tham chiếu (lượt đầu: giá khởi điểm + 5 × bước giá; các lượt sau: giá hiện tại + 5 × bước giá).
- **Xác nhận nhảy giá lớn:** nếu mức đặt cao hơn mức tối thiểu từ 3 lần bước giá trở lên, giao diện yêu cầu người dùng xác nhận lại số tiền trước khi gửi.
- **Cấm tự tố giá:** người đang dẫn đầu không được đặt thêm giá cho đến khi có người khác vượt qua.
- **Cam kết vô điều kiện:** mọi lượt trả giá hợp lệ đã ghi nhận là cam kết ràng buộc, không hủy kể cả khi người đặt rời phòng hoặc mất kết nối (trừ trường hợp Hoàn tác hợp lệ).
- **Cập nhật tức thì:** mỗi lượt hợp lệ cập nhật ngay giá hiện tại và người dẫn đầu cho mọi người trong phòng; người vừa mất vị trí dẫn đầu nhận thông báo Bị vượt giá.
- **Xử lý đồng thời:** các yêu cầu đặt giá hoặc Mua ngay đến cùng lúc được xử lý tuần tự theo thứ tự hệ thống nhận được. Yêu cầu đến trước và hợp lệ được chấp nhận; các yêu cầu sau không còn thỏa mãn điều kiện giá mới bị từ chối kèm thông báo mức giá vừa cập nhật.
- Phòng chưa có lượt giá nào ở trạng thái Chưa có lượt trả giá.

### 5.2. Hoàn tác giá (Undo)

Người đang dẫn đầu được rút lại lượt trả giá gần nhất của chính mình, đưa phòng về trạng thái liền trước (nếu hoàn tác lượt đầu tiên, phòng quay về Chưa có lượt trả giá). Chỉ hợp lệ khi thỏa mãn đồng thời:

1. Bấm trong vòng 5 giây kể từ lúc lượt giá được ghi nhận.
2. Chưa có người khác đặt giá đè lên lượt đó.
3. Thời gian còn lại của phiên lớn hơn 30 giây. Nút Hoàn tác biến mất trong 30 giây cuối.
4. Mỗi tài khoản chỉ được hoàn tác tối đa 01 lần trong một phiên.

**Làm rõ:** vì Hoàn tác không khả dụng trong 30 giây cuối, một lượt giá đã kích hoạt gia hạn chống bắn tỉa không bao giờ bị hoàn tác, nên không cần hoàn lại lượt gia hạn. Lượt giá đã hoàn tác được ghi trong lịch sử với nhãn đã hoàn tác và không còn hiệu lực.

### 5.3. Mua ngay (Buy Now)

- Chỉ áp dụng cho sản phẩm có giá mua ngay. Nút Mua ngay hiển thị công khai với Bidder ngay từ lúc phiên mở.
- Người đủ điều kiện đầu tiên bấm Mua ngay trở thành người thắng tạm thời ở mức giá mua ngay. Phiên kết thúc ngay (chuyển sang Chờ xác nhận), từ chối mọi lệnh đến sau và không kích hoạt gia hạn.
- Người đang dẫn đầu vẫn được bấm Mua ngay (lệnh cấm tự tố giá chỉ áp dụng cho đặt giá thủ công).
- Người dùng vẫn được đặt giá thủ công bằng hoặc cao hơn giá mua ngay, miễn tuân thủ bước giá và trần nhảy giá.
- **Vô hiệu hóa:** ngay khi có lượt giá hợp lệ khiến giá hiện tại từ giá mua ngay trở lên, nút Mua ngay bị vô hiệu cho toàn phòng. Phiên tiếp tục bằng các lượt giá thủ công.
- **Kích hoạt lại:** nếu người đặt giá vượt ngưỡng hoàn tác hợp lệ khiến giá hiện tại thấp hơn giá mua ngay, nút Mua ngay khả dụng trở lại.

## 6. Kiểm soát thời gian và chống bắn tỉa

- **Nguồn thời gian duy nhất** là đồng hồ máy chủ. Ứng dụng người dùng hiển thị đếm ngược dựa trên mốc thời gian do máy chủ gửi.
- **Cảnh báo:** khi còn 15 giây cuối, hệ thống phát cảnh báo sắp kết thúc tới toàn bộ người trong phòng.
- **Gia hạn chống bắn tỉa:** mỗi lượt trả giá thủ công hợp lệ khi còn từ 15 giây trở xuống cộng thêm 15 giây vào giờ kết thúc. Tối đa 05 lần gia hạn mỗi phiên (tổng tối đa 75 giây). Dùng hết 5 lần thì đồng hồ đếm thẳng về 0.
- **Ngoại lệ:** Mua ngay hợp lệ trong 15 giây cuối chốt phiên ngay và không gia hạn.

## 7. Rời phòng và mất kết nối

### 7.1. Chủ động rời phòng

- Mọi người dùng được rời phòng bất cứ lúc nào.
- **Không giữ giá cao nhất:** rời tự do và vào ngay phòng khác; các lượt giá cũ vẫn lưu trong lịch sử.
- **Đang giữ giá cao nhất:** mức giá và vị trí dẫn đầu vẫn giữ nguyên hiệu lực. Người khác phải trả cao hơn mới thắng. Hết giờ không ai vượt qua thì người đã rời vẫn thắng và có nghĩa vụ xác nhận nhận giải.

### 7.2. Mất kết nối đột ngột

- Hệ thống coi người dùng mất kết nối khi không còn liên lạc trong một khoảng thời gian quy định (mặc định 30 giây), hoặc khi kết nối bị đóng. Người đó chuyển sang trạng thái ngoại tuyến trong phòng nhưng toàn bộ lịch sử và mức giá cao nhất đã đặt hợp lệ được giữ nguyên (không hủy, không hoàn).
- Kết nối lại kịp thời trước khi phiên kết thúc: người dùng quay lại phòng và tiếp tục như bình thường.
- Trong lúc mất kết nối, nếu có người trả cao hơn thì vị trí dẫn đầu chuyển sang người đó theo diễn biến tự nhiên.
- Nếu vẫn dẫn đầu khi đồng hồ về 0, người dùng vẫn thắng phiên và nhận yêu cầu Xác nhận nhận giải ngay khi trực tuyến lại, trong khung 120 phút.

## 8. Kết thúc phiên, xác nhận nhận giải và lịch sử

### 8.1. Các kịch bản kết thúc đấu giá

1. **Hết giờ, có người thắng:** đồng hồ về 0 và có người dẫn đầu hợp lệ. Phiên sang Chờ xác nhận.
2. **Kết thúc sớm bằng Mua ngay:** giá chốt bằng giá mua ngay, phiên sang Chờ xác nhận.
3. **Hết giờ, không có người thắng:** không có lượt giá nào. Phiên sang thẳng Đã kết thúc với kết luận Không có người thắng. Mọi khoản tiền cọc được hoàn lại.
4. **Admin hủy trước giờ mở:** phiên sang Đã hủy, không có người thắng, không có vi phạm, tiền cọc đã nộp được hoàn lại.

### 8.2. Xác nhận nhận giải

Khi phiên sang Chờ xác nhận, hệ thống thông báo trực tiếp và mở cửa sổ 120 phút cho người thắng. Thời hạn tính theo đồng hồ máy chủ, kể cả khi người thắng đang ngoại tuyến. Cùng lúc phiên sang Chờ xác nhận, tiền cọc của những người không thắng được hoàn lại (mục 3.5).

- **Xác nhận thành công:** người thắng bấm Xác nhận nhận giải trong 120 phút. Phiên sang Đã kết thúc (Thành công). Tiền cọc được trừ trực tiếp vào giá trị sản phẩm (số còn phải thanh toán bằng giá chốt trừ tiền cọc). Giá chốt cộng ngay vào điểm tích lũy theo toàn bộ giá trị và kiểm tra nâng hạng tức thì.
- **Từ chối hoặc quá hạn:** người thắng bấm Từ chối nhận giải hoặc hết 120 phút không phản hồi. Giao dịch hủy, phiên sang Đã kết thúc (Người thắng từ chối). Tài khoản bị +1 điểm vi phạm, mất toàn bộ tiền cọc (không hoàn lại) và được đối chiếu ngưỡng 2 điểm để áp dụng hình phạt theo mục 2. Hệ thống không chuyển quyền thắng cho người đứng thứ hai.

### 8.3. Lưu vết và phân quyền xem lịch sử

- **Admin** truy xuất toàn bộ nhật ký mọi phiên: từng lượt trả giá kèm mốc thời gian, các sự kiện Hoàn tác, thời điểm kích hoạt hoặc vô hiệu hóa Mua ngay, các lần gia hạn, trạng thái xác nhận nhận giải, các điểm vi phạm phát sinh và các sự kiện về tiền cọc (nộp, hoàn, trừ vào giá, tịch thu).
- **Người dùng** xem được kết quả chung cuộc (người thắng và giá chốt) của mọi phiên đã kết thúc, cùng lịch sử chi tiết các lượt giá và kết quả thắng/thua của riêng mình, kèm trạng thái tiền cọc của từng phiên (đã nộp, đã hoàn, đã trừ vào giá, đã mất).

## 9. Tham số cấu hình

Các con số trong đặc tả là giá trị mặc định. Ở chế độ kiểm thử hoặc trình diễn, có thể rút ngắn các tham số thời gian để thể hiện đủ các nhánh nghiệp vụ.

| Tham số | Giá trị mặc định |
| --- | --- |
| Thời lượng phiên | 60 phút |
| Hạn xác nhận nhận giải | 120 phút |
| Thời gian khóa | 24 giờ |
| Cửa sổ Hoàn tác | 5 giây |
| Ngưỡng ẩn nút Hoàn tác | 30 giây cuối |
| Cảnh báo sắp hết giờ | 15 giây cuối |
| Mỗi lần gia hạn | 15 giây, tối đa 5 lần |
| Ngưỡng coi là mất kết nối | 30 giây |
| Điểm vi phạm để bị phạt | 2 điểm |
| Tỷ lệ tiền cọc | 20% đến 30% giá khởi điểm, do Admin chọn cho từng phiên |

## 10. Các điểm đã làm rõ so với bản gốc

1. Hoàn tác không bao giờ trùng với gia hạn, nên không cần hoàn lại lượt gia hạn (mục 5.2).
2. Người dẫn đầu được phép Mua ngay (mục 5.3).
3. Người bị hạ hạng khi đang trong phòng chuyển sang Chỉ xem từ thao tác kế tiếp, giá dẫn đầu giữ nguyên (mục 2.2).
4. Thứ tự đến trước dựa trên thời điểm máy chủ nhận yêu cầu (mục 5.1).
5. Hạn 120 phút chạy theo đồng hồ máy chủ kể cả khi người thắng ngoại tuyến (mục 8.2).
6. Điểm tích lũy không xuống dưới 0 sau khi trừ phạt (mục 2.2).

## 11. Phạm vi triển khai

| Mức | Nội dung |
| --- | --- |
| **Bắt buộc (lõi)** | Đăng ký, đăng nhập một phiên; sảnh chờ; vào và rời phòng theo hạng; nộp cọc (mô phỏng) để làm Bidder; hoàn, giữ và tịch thu cọc; đặt giá, Bị vượt giá, cấm tự tố giá, trần nhảy giá; Mua ngay; chống bắn tỉa; kết thúc phiên; xác nhận nhận giải 120 phút; mất kết nối giữ giá; nhật ký cho Admin; Admin tạo và hủy phiên |
| **Nên có** | Hoàn tác; điểm vi phạm, phạt, nâng và hạ hạng; đăng ký trước kèm hai thông báo hệ thống |
| **Mở rộng (nếu còn thời gian)** | Hộp thư thông báo cho người ngoại tuyến; chặn đăng ký trùng khung giờ; khôi phục phiên đang diễn ra khi máy chủ khởi động lại; lịch sử cá nhân chi tiết |
| **Lược bỏ so với bản gốc** | Xác thực OTP, nhắc lịch 1 giờ và 30 phút từ hệ thống (chuyển sang ứng dụng người dùng), hoàn lương, quyền xem sớm của Bạch kim, chỉnh sửa phiên (chỉ còn hủy), tự hủy đăng ký khi nâng yêu cầu hạng phòng, thông báo cập nhật khi sửa phiên |

Nếu máy chủ khởi động lại mà chưa hỗ trợ khôi phục, các phiên đang diễn ra được ghi nhận là gián đoạn, không tính vi phạm cho ai và hoàn lại tiền cọc (mô phỏng).
