#include "auth.h"
#include <openssl/evp.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>
static void hex(char *out, unsigned char *bytes, size_t n) {
    for (size_t i = 0; i < n; i++)
        sprintf(out + 2 * i, "%02x", bytes[i]);
}
static bool digest(Str pass, Str salt, char *out, size_t n) {
    unsigned char key[64];
    if (!EVP_PBE_scrypt(pass, strlen(pass), (unsigned char *)salt, strlen(salt), 16384, 8, 1,
                        64 * 1024 * 1024, key, n))
        return false;
    hex(out, key, n);
    OPENSSL_cleanse(key, sizeof key);
    return true;
}
J *make_account(Str pass, Str email, Str phone) {
    unsigned char random[16];
    char salt[33], hash[65];
    if (RAND_bytes(random, sizeof random) != 1)
        return NULL;
    hex(salt, random, 16);
    if (!digest(pass, salt, hash, 32))
        return NULL;
    return json_pack("{s:s,s:s,s:s,s:s,s:i,s:i,s:i,s:s}", "salt", salt, "hash", hash, "email", email,
                     "phone", phone, "points", 0, "bad", 0, "lock", 0, "room", "");
}

static bool matches_password(J *u, Str pass) {
    Str hash = text(u, "hash");
    size_t size = strlen(hash);
    // Imported accounts have a 64-byte derived key, native accounts use 32.
    size_t bytes = size == 128 ? 64 : 32;
    char actual[129];
    bool derived = digest(pass, u ? text(u, "salt") : "00000000000000000000000000000000", actual, bytes);
    bool valid = derived && size == 2 * bytes && !CRYPTO_memcmp(hash, actual, size);
    OPENSSL_cleanse(actual, sizeof actual);
    return valid;
}

Validation authenticate(Engine *e, Session *c, J *d) {
    if (*c->user)
        return (Validation){FIELD_NONE, "Hãy đăng xuất trước khi đổi tài khoản."};
    bool reg = is(d, "op", "register");
    Identity id;
    Str pass = text(d, "pass");
    Validation result =
        validate_credentials(reg, text(d, "user"), pass, text(d, "email"), text(d, "phone"), &id);
    if (result.message)
        return result;
    J *u = get(e->users, id.user);
    if (reg) {
        if (u)
            return (Validation){FIELD_USER, "Tên đăng nhập đã được sử dụng."};
        Str k;
        J *other;
        json_object_foreach(e->users, k, other) {
            if (is(other, "email", id.email))
                return (Validation){FIELD_EMAIL, "Email đã được sử dụng."};
            if (is(other, "phone", id.phone))
                return (Validation){FIELD_PHONE, "Số điện thoại đã được sử dụng."};
        }
        u = make_account(pass, id.email, id.phone);
        if (!u)
            return (Validation){FIELD_NONE, "Không tạo được tài khoản."};
        put(e->users, id.user, u);
    } else if (!matches_password(u, pass)) {
        return (Validation){FIELD_PASSWORD, "Tên đăng nhập hoặc mật khẩu không đúng."};
    }

    // Do not invalidate a session until credentials have been verified.
    for (Session *s = e->sessions; s; s = s->next)
        if (eq(s->user, id.user)) {
            s->user[0] = s->view[0] = 0;
            if (!s->notes)
                s->notes = json_array();
            json_array_append_new(s->notes,
                                  json_string("Đã đăng xuất vì tài khoản đăng nhập ở cửa sổ khác"));
        }
    strcpy(c->user, id.user);
    if (*text(u, "room"))
        snprintf(c->view, sizeof c->view, "%s", text(u, "room"));
    return (Validation){FIELD_NONE, NULL};
}
