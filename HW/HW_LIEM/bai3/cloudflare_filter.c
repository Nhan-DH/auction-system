#include <string.h>
#include <arpa/inet.h>
#include <resolv.h>
#include "cloudflare_filter.h"
/**
* @brief Kiểm tra tên miền có bị bộ lọc Cloudflare Family DNS chặn hay không.
*
* Hàm gửi truy vấn DNS bản ghi loại A (IPv4) cho `domain` tới máy chủ
* `CLOUDFLARE_FAMILY_DNS` (`1.1.1.3`, cổng 53 — chặn mã độc và nội dung người lớn).
* Gói tin DNS phản hồi có cấu trúc gồm phần đầu (header 12 byte), phần câu hỏi,
* phần trả lời (chứa các bản ghi tài nguyên) và các phần phụ khác. Nếu phân tích
* phần trả lời phát hiện bản ghi A mang địa chỉ `0.0.0.0` thì tên miền bị chặn.
*
* @param[in]  domain  Chuỗi tên miền cần kiểm tra.
*
* @return Kết quả kiểm tra (int):
*         - `1`: Tên miền bị Cloudflare `1.1.1.3` chặn (trả về `0.0.0.0`).
*         - `0`: Tên miền không bị chặn hoặc xảy ra lỗi khi truy vấn/phân tích DNS.
*/
int is_blocked_by_cloudflare(const char *domain) {
    struct __res_state st;      // trạng thái + cấu hình của bộ phân giải DNS
    unsigned char buf[512];     //bộ đệm chứa gói trả lời
    ns_msg msg;                 // gói trả lời sau khi tách phần đầu 
    ns_rr rr;                   // một bản ghi trong câu trả lời 
    int len, i, blocked = 0;    // độ dài trả lời, biến đếm, kết quả mặc định là 0

    //Khởi tạo và đặt server
    memset(&st, 0, sizeof st); //đặt trạng thái và cấu hình về 0
    res_ninit(&st);             //nạp cấu hình mặc định của máy vào st

    //chờ 2 giây trước khi gửi lại, gửi lại 1 lần, chỉ dùng 1 server trong danh sách
    st.retrans = 2; st.retry = 1; st.nscount = 1; 

    //danh sách server được khai báo sẵn khi gọi __res_state st rồi
    //ghi đè phần tử đầu danh sách server thành 1.1.1.3 cổng 53
    st.nsaddr_list[0].sin_family = AF_INET;
    st.nsaddr_list[0].sin_port = htons(53);
    st.nsaddr_list[0].sin_addr.s_addr = inet_addr(CLOUDFLARE_FAMILY_DNS);

    // tự dựng gói DNS, gửi cho server, nhận gói trả lời và chép vào buf
    // domain là tên miền cần hỏi, ns_c_in: lớp internet, ns_t_a: loại bản tin A-tức IPv4.
    // trả về độ dài câu trả lời(số byte của gói tin DNS gửi về), hoặc -1 nếu lỗi (cũng như tên miền không tồn tại)
    len = res_nquery(&st, domain, ns_c_in, ns_t_a, buf, sizeof buf);

    //Chỉ xử lý tiếp khi len > 0 và ns_initparse tách phần đầu gói thành công 
    if (len > 0 && ns_initparse(buf, len, &msg) >= 0)
        //Duyệt từng bản ghi tỏng phần trả lời
        for (i = 0; i < ns_msg_count(msg, ns_s_an); i++)
            //điều kiện 1: kiểm tra xem lấy bản ghi thứ i có thành công không
            //điều kiện 2: kiểm tra xem có phải bản ghi loại A hay không (IPv4) (ns_t_a là hằng số của loại A)
            //điều kiện 3: kiểm tra xem IP có phải 0.0.0.0 không
            if (ns_parserr(&msg, ns_s_an, i, &rr) == 0 && ns_rr_type(rr) == ns_t_a
                && memcmp(ns_rr_rdata(rr), "\0\0\0\0", 4) == 0)
                blocked = 1; /* bi chan -> 0.0.0.0 */

    //đóng các kết nối mà st mở ra
    res_nclose(&st);
    return blocked;
}
