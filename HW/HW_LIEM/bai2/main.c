#include <stdio.h>
#include <stdlib.h>
#include "resolver.h"
#include "network_utils.h"
#include "cloudflare_filter.h"

int main(int argc, char *argv[]) {
    if (argc < 2) {
        printf("Cách dùng: %s <tên_miền>\n", argv[0]);
        return 1;
    }

    char *domain = argv[1];

    if (!check_internet_connection()) {
        printf("No internet connection\n");
        return 0;
    }

    if (is_blocked_by_cloudflare(domain)) {
        printf("This site is not for you!\n");
    }

    resolve_domain(domain);

    return 0;
}
