#include <string.h>
#include <arpa/inet.h>
#include <resolv.h>
#include "cloudflare_filter.h"

int is_blocked_by_cloudflare(const char *domain) {
    struct __res_state st;
    unsigned char buf[512];
    ns_msg msg;
    ns_rr rr;
    int len, i, blocked = 0;

    memset(&st, 0, sizeof st);
    res_ninit(&st);

    st.retrans = 2; st.retry = 1; st.nscount = 1;

    st.nsaddr_list[0].sin_family = AF_INET;
    st.nsaddr_list[0].sin_port = htons(53);
    st.nsaddr_list[0].sin_addr.s_addr = inet_addr(CLOUDFLARE_FAMILY_DNS);

    len = res_nquery(&st, domain, ns_c_in, ns_t_a, buf, sizeof buf);

    if (len > 0 && ns_initparse(buf, len, &msg) >= 0)

        for (i = 0; i < ns_msg_count(msg, ns_s_an); i++)

            if (ns_parserr(&msg, ns_s_an, i, &rr) == 0 && ns_rr_type(rr) == ns_t_a
                && memcmp(ns_rr_rdata(rr), "\0\0\0\0", 4) == 0)
                blocked = 1;

    res_nclose(&st);
    return blocked;
}
