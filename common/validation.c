#include "validation.h"
#include <ctype.h>

Str field_key(Field field) {
    static Str names[] = {"", "user", "pass", "email", "phone", "confirm"};
    return names[field];
}

static bool normalize(Str raw, char *out, size_t capacity) {
    while (*raw && isspace((unsigned char)*raw))
        raw++;
    size_t len = strlen(raw);
    while (len && isspace((unsigned char)raw[len - 1]))
        len--;
    if (len >= capacity)
        return false;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = raw[i];
        if (ch > 127)
            return false;
        // ASCII case folding must not depend on the locale installed by GTK.
        out[i] = (char)((ch >= 'A' && ch <= 'Z') ? ch + ('a' - 'A') : ch);
    }
    out[len] = 0;
    return true;
}

// Unquoted ASCII local part and DNS-style labels. This checks syntax only.
static bool email_ok(Str address) {
    Str at = strchr(address, '@');
    if (!at || at == address || at - address > 64 || *address == '.' || at[-1] == '.' ||
        strstr(address, ".."))
        return false;
    for (Str p = address; p < at; p++)
        if (!isalnum((unsigned char)*p) && !strchr(".!#$%&'*+-/=?^_`{|}~", *p))
            return false;
    Str domain = at + 1, last = strrchr(domain, '.');
    if (!last || strlen(last + 1) < 2 || strlen(domain) > 253)
        return false;
    for (Str p = domain;;) {
        Str end = strchr(p, '.');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (!n || n > 63 || p[0] == '-' || p[n - 1] == '-')
            return false;
        for (size_t i = 0; i < n; i++) {
            unsigned char ch = p[i];
            if (end ? (!isalnum(ch) && ch != '-') : !isalpha(ch))
                return false;
        }
        if (!end)
            return true;
        p = end + 1;
    }
}

static bool space_codepoint(unsigned cp) {
    return cp <= 32 || (cp >= 127 && cp <= 160) || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200b) ||
           cp == 0x2028 || cp == 0x2029 || cp == 0x202f || cp == 0x205f || cp == 0x3000 || cp == 0xfeff;
}

// GTK and Jansson provide valid, NUL-terminated UTF-8.
static Str password_issue(Str pass, bool registration) {
    if (!*pass)
        return "Hãy nhập mật khẩu.";
    size_t length = 0;
    bool visible = false;
    const unsigned char *p = (const unsigned char *)pass;
    while (*p) {
        unsigned cp = *p++;
        if (cp >= 0xc0) {
            cp &= cp < 0xe0 ? 31 : cp < 0xf0 ? 15 : 7;
            while ((*p & 0xc0) == 0x80)
                cp = (cp << 6) | (*p++ & 63);
        }
        if (!space_codepoint(cp))
            visible = true;
        if (++length > 100)
            return "Mật khẩu tối đa 100 ký tự.";
    }
    // Older accounts used a minimum measured in bytes. Login compares the original bytes.
    if (registration) {
        if (!visible)
            return "Mật khẩu không được chỉ gồm khoảng trắng.";
        if (length < 6)
            return "Mật khẩu cần ít nhất 6 ký tự.";
    }
    return NULL;
}

Validation validate_credentials(bool registration, Str user, Str password, Str email, Str phone,
                                Identity *out) {
    *out = (Identity){0};
    if (!normalize(user, out->user, sizeof out->user) || strlen(out->user) < 3 ||
        out->user[strspn(out->user, "abcdefghijklmnopqrstuvwxyz0123456789_")])
        return (Validation){FIELD_USER, "Tên đăng nhập cần 3–24 ký tự gồm chữ cái A–Z, số hoặc dấu _."};
    Str issue = password_issue(password, registration);
    if (issue)
        return (Validation){FIELD_PASSWORD, issue};
    if (registration) {
        if (!normalize(email, out->email, sizeof out->email) || !email_ok(out->email))
            return (Validation){FIELD_EMAIL, "Email chưa hợp lệ. Ví dụ nhan@example.com."};
        if (!normalize(phone, out->phone, sizeof out->phone) || strlen(out->phone) != 10 ||
            out->phone[0] != '0' || strspn(out->phone, "0123456789") != 10)
            return (Validation){FIELD_PHONE, "Số điện thoại cần 10 chữ số và bắt đầu bằng 0."};
    }
    return (Validation){FIELD_NONE, NULL};
}
