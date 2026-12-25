#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <arpa/inet.h>
#include "resolver.h"

/**
* @brief Phân giải tên miền sang địa chỉ IPv4 và in kết quả ra màn hình.
*
* Hàm sử dụng `getaddrinfo()` để truy vấn danh sách địa chỉ IPv4 kiểu TCP
* của tên miền. Địa chỉ đầu tiên được in là `Official IP`, các địa chỉ tiếp theo
* (nếu có) được in dưới mục `Alias IP`; nếu phân giải thất bại sẽ in
* `"Not found information"` và thoát sớm. Sau khi in, hàm giải phóng bộ nhớ
* bằng `freeaddrinfo()`.
*
* @param[in]  domain_name  Chuỗi tên miền cần phân giải.
*
* @return Trạng thái phân giải (int):
*         - `1`: Phân giải thành công và đã in thông tin IP.
*/
int resolve_domain(const char *domain_name) {
    // hint: yêu cầu gửi cho getaddrinfo
    // res: con trỏ nhận kết quả, trỏ tới nút đầu của danh sách liên kết các kết quả được phân giải do hệ thống tạo 
    // con trỏ để đi dọc danh sách
    struct addrinfo hints, *res, *p; 
    int status;     // mã trả về của getaddrinfo, 0 là thành công
    char ipstr[INET6_ADDRSTRLEN]; // mảng ký tự chưa IP ở dạng chữ để in

    // Cấu hình cho hàm getaddrinfo
    memset(&hints, 0, sizeof hints); // set hint về 0, thể hiện là hiện tại đang k có yêu cầu gì
    hints.ai_family = AF_INET;     // Chỉ lấy địa chỉ IPv4 
    hints.ai_socktype = SOCK_STREAM; // chỉ lấy kiểu TCP

    // Gọi hàm getaddrinfo 
    // Null: không chỉ định là dịch vụ hay cổng vì chỉ cần IP
    // res là địa chỉ nút đầu tiên của danh sách trả về
    // trả về 0 nếu thành công, ngược lại là lỗi thì sẽ khác 0
    status = getaddrinfo(domain_name, NULL, &hints, &res);
    if (status != 0) {
        // Nếu không tìm thấy thông tin, in đúng chuỗi yêu cầu của đề bài
        printf("Not found information\n");
        return;
    }

// 1. In ra Official IP (lấy phần tử đầu tiên res)
// res trỏ tới nút đầu tiên của danh sách (cũng là official IP)
// ép kiểu từ sockaddr xuống sockaddr_in để lấy IP
// inet_ntop(network to presentation) đổi IP dạng nhị phân 4 byte sang chuỗi x.x.x.x
// tham số lần lượt của inet_ntop: loại địa chỉ, nơi chứa IP nhị phân, mảng nhận chuỗi, kích thước mảng
    if (res != NULL) {
        struct sockaddr_in *ipv = (struct sockaddr_in *)res->ai_addr;
        inet_ntop(res->ai_family, &(ipv->sin_addr), ipstr, sizeof ipstr);
        printf("Official IP: %s\n", ipstr);
    }

// 2. Kiểm tra xem có Alias IP (từ phần tử thứ 2 trở đi) hay không
    if (res != NULL && res->ai_next != NULL) {
        printf("Alias IP:\n");
        //Duyệt danh sách các phần tử tiếp theo để in ra các Alias IP
        for (p = res->ai_next; p != NULL; p = p->ai_next) {
            struct sockaddr_in *ipv = (struct sockaddr_in *)p->ai_addr;
            inet_ntop(p->ai_family, &(ipv->sin_addr), ipstr, sizeof ipstr);
            printf("%s\n", ipstr);
        }
    }

    // Giải phóng bộ nhớ do getaddrinfo cấp phát
    freeaddrinfo(res);
    return 1;
}