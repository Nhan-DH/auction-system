#include <unistd.h> //để dùng close()
#include <sys/socket.h> //dùng cho socket, connect
#include <netinet/in.h> // cho struct sockaddr_in và htons
#include <arpa/inet.h> // inet_pton
#include "network_utils.h"
//struct sockaddr_in là cấu trúc dữ liệu mà hệ điều hành quy định để mô tả một địa chỉ mạng IPv4

//struct sockaddr_in {
//    sa_family_t    sin_family;   // loại địa chỉ (AF_INET = IPv4)
//    in_port_t      sin_port;     // số cổng (thứ tự byte của mạng)
//    struct in_addr sin_addr;     // địa chỉ IPv4 (4 byte)
//    unsigned char  sin_zero[8];  // đệm cho đủ 16 byte
//  };

/**
* @brief Kiểm tra thiết bị hiện có kết nối Internet hay không.
*
* Hàm lần lượt thử tạo socket TCP IPv4 và kết nối tới cổng 53 (cổng chuẩn DNS)
* của máy chủ `8.8.8.8`, nếu thất bại sẽ thử tiếp `1.1.1.1`, và luôn đóng socket
* sau mỗi lần thử.
*
* @return Trạng thái kết nối mạng (int):
*         - `1`: Có kết nối Internet (bắt tay TCP thành công với ít nhất một máy chủ DNS).
*         - `0`: Mất kết nối hoặc không thể thiết lập kết nối TCP.
*/
int check_internet_connection() {
    const char *dns[] = {"8.8.8.8", "1.1.1.1"};
    for (int i = 0; i < 2; i++) {
        //htons: host to network
        // sockaddr_in: là cấu trúc mô tả địa chỉ IPv4
        // biến sa dùng để lưu của địa chỉ 1 server tại 1 thời điểm (1111 hoặc 8888)
        struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(53)};
        // s mô tả socket vừa tạo: socket IPv4, kiểu TCP, giao thức mặc định, trả về -1 nếu lỗi 
        int s = socket(AF_INET, SOCK_STREAM, 0), ok;
        //đổi chuỗi IP của dns[i] sang dạng nhị phân 4 byte và ghi vào sin_addr
        inet_pton(AF_INET, dns[i], &sa.sin_addr);
        //s >= 0: socket đã được tạo chưa
        // connect thử bắt tay TCP với server, nếu bắt tay thành công thì có mạng
        ok = ((s >= 0) && connect(s, (struct sockaddr *)&sa, sizeof sa) == 0);
        // dù thế nào cũng đóng socket 
        if (s >= 0) close(s);

        if (ok) return 1;
    }
    return 0;
}
