#ifndef CLOUDFLARE_FILTER_H
#define CLOUDFLARE_FILTER_H

#define CLOUDFLARE_FAMILY_DNS "1.1.1.3"

int is_blocked_by_cloudflare(const char *domain);

#endif
