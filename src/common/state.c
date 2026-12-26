/* Chu file: Do Hong Nhan (20235797) — kho RAM dung chung & bam mat khau OpenSSL EVP
 * Tai su dung HW cua Nhan:
 * - HW6/code/common.c: OpenSSL EVP digest API (sha256_hex / hash_password / verify_password).
 * - HW1/user.c & HW5/server.c: tu duy tra cuu tai khoan tren RAM (find_user / find_user_by_name).
 * - Slide Lec01 (cau truc RAM), Lec04.
 */
#include "server.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <string.h>

/* Kho RAM dung chung (Write-Through voi SQLite 3) */
User    g_users[MAX_USERS];
int     g_user_count = 0;
Session g_sessions[MAX_SESSIONS];
int     g_session_count = 0;
Part    g_parts[MAX_PARTS];
int     g_part_count = 0;

User *find_user(int id) {
    if (id <= 0) return NULL;
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].id == id) return &g_users[i];
    }
    return NULL;
}

User *find_user_by_name(const char *username) {
    if (!username || username[0] == '\0') return NULL;
    for (int i = 0; i < g_user_count; i++) {
        if (strcmp(g_users[i].username, username) == 0) return &g_users[i];
    }
    return NULL;
}

/* Tra 1 neu ma SP dang gan voi phien sap mo/dang chay/cho xac nhan hoac da ban (RES_WON) */
int code_in_use(const char *code) {
    if (!code || code[0] == '\0') return 0;
    for (int i = 0; i < g_session_count; i++) {
        const Session *s = &g_sessions[i];
        if (strcmp(s->code, code) != 0) continue;
        if (s->status == ST_UPCOMING || s->status == ST_ACTIVE ||
            s->status == ST_PENDING  ||
            (s->status == ST_ENDED && s->result == RES_WON)) {
            return 1;
        }
    }
    return 0;
}

Session *find_session(int id) {
    if (id <= 0) return NULL;
    for (int i = 0; i < g_session_count; i++) {
        if (g_sessions[i].id == id) return &g_sessions[i];
    }
    return NULL;
}

Part *find_part(int session_id, int user_id) {
    for (int i = 0; i < g_part_count; i++) {
        if (g_parts[i].session_id == session_id && g_parts[i].user_id == user_id) {
            return &g_parts[i];
        }
    }
    return NULL;
}

Part *get_or_create_part(int session_id, int user_id) {
    Part *p = find_part(session_id, user_id);
    if (p) return p;
    if (g_part_count >= MAX_PARTS) return NULL;

    p = &g_parts[g_part_count++];
    p->session_id = session_id;
    p->user_id = user_id;
    p->deposit_status = DEP_NONE;
    return p;
}

/* OpenSSL EVP SHA-256 (tuong thich OpenSSL 3.x & 4.x, khong dung SHA256() deprecated) */
int sha256_hex(const char *input, char out_hex[65]) {
    if (!input || !out_hex) return -1;
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;

    if (EVP_Digest(input, strlen(input), digest, &digest_len, EVP_sha256(), NULL) != 1 ||
        digest_len > 32) {
        return -1;
    }
    static const char hex[] = "0123456789abcdef";
    for (unsigned int i = 0; i < digest_len; i++) {
        out_hex[i * 2]     = hex[(digest[i] >> 4) & 0x0F];
        out_hex[i * 2 + 1] = hex[digest[i] & 0x0F];
    }
    out_hex[digest_len * 2] = '\0';
    return 0;
}

/* Tao chuoi "<16-hex-salt>$<64-hex-sha256>" tu salt ngau nhien 8 byte */
int hash_password(const char *plain, char out_hash[96]) {
    if (!plain || !out_hash) return -1;
    unsigned char salt_raw[8];
    if (RAND_bytes(salt_raw, (int)sizeof(salt_raw)) != 1) {
        return -1;
    }
    static const char hex[] = "0123456789abcdef";
    char salt_hex[17];
    for (size_t i = 0; i < sizeof(salt_raw); i++) {
        salt_hex[i * 2]     = hex[(salt_raw[i] >> 4) & 0x0F];
        salt_hex[i * 2 + 1] = hex[salt_raw[i] & 0x0F];
    }
    salt_hex[16] = '\0';

    char combined[256];
    int n = snprintf(combined, sizeof(combined), "%s$%s", salt_hex, plain);
    if (n < 0 || (size_t)n >= sizeof(combined)) return -1;

    char digest_hex[65];
    if (sha256_hex(combined, digest_hex) != 0) return -1;

    snprintf(out_hash, 96, "%s$%s", salt_hex, digest_hex);
    return 0;
}

int verify_password(const char *plain, const char *stored_hash) {
    if (!plain || !stored_hash) return 0;
    const char *sep = strchr(stored_hash, '$');
    if (!sep) return 0;

    size_t salt_len = (size_t)(sep - stored_hash);
    if (salt_len == 0 || salt_len > 32) return 0;

    char salt[33];
    memcpy(salt, stored_hash, salt_len);
    salt[salt_len] = '\0';

    char combined[256];
    int n = snprintf(combined, sizeof(combined), "%s$%s", salt, plain);
    if (n < 0 || (size_t)n >= sizeof(combined)) return 0;

    char digest_hex[65];
    if (sha256_hex(combined, digest_hex) != 0) return 0;

    const char *expected = sep + 1;
    if (strlen(expected) != 64) return 0;
    return CRYPTO_memcmp(digest_hex, expected, 64) == 0 ? 1 : 0;
}
