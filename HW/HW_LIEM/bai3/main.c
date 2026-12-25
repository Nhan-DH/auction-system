#include <stdio.h>
#include <stdlib.h>
#include "resolver.h"
#include "network_utils.h"
#include "cloudflare_filter.h"
#include "crawler.h"

int main(int argc, char *argv[]) {
    if (argc < 2) {
        printf("Cách dùng: %s <tên_miền>\n", argv[0]);
        return 1;
    }

    char *domain = argv[1];

    // 1. Kiểm tra kết nối mạng
    if (!check_internet_connection()) {
        printf("No internet connection\n");
        return 0;
    }

    // 2. Kiểm tra bộ lọc Cloudflare 1.1.1.3 (dùng hàm chuẩn trong file bạn vừa gửi)
    int blocked = is_blocked_by_cloudflare(domain);
    if (blocked) {
        printf("This site is not for you!\n");
    }

    // 3. Phân giải tên miền bình thường nếu an toàn
    int found = resolve_domain(domain);

    // 4. HW3: tên miền an toàn và tồn tại -> thu thập link, text, video
    if (found && !blocked) {
        crawl_domain(domain);
    }

    return 0;
}