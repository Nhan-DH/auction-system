#ifndef CLOUDFLARE_FILTER_H
#define CLOUDFLARE_FILTER_H

#define CLOUDFLARE_FAMILY_DNS "1.1.1.3" /* Cloudflare 1.1.1.1 for Families */

/* Tra ve 1 neu 1.1.1.3 chan ten mien (tra ve 0.0.0.0), 0 neu khong bi chan hoac loi */
int is_blocked_by_cloudflare(const char *domain);

#endif
