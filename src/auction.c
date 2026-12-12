#include "auction.h"
#include <openssl/evp.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <ctype.h>
#include <stdarg.h>
#include <limits.h>
#define CHECK(test, msg)                                                                                \
    do {                                                                                                \
        if (!(test))                                                                                    \
            return (msg);                                                                               \
    } while (0)
void init_engine(Engine *e) { *e = (Engine){json_object(), json_object(), json_object(), NULL}; }
void free_engine(Engine *e) {
    json_decref(e->users);
    json_decref(e->rooms);
    json_decref(e->images);
}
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
static J *account(Str pass, Str email, Str phone) {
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
static void lower(char *dest, Str src) {
    while (*src)
        *dest++ = tolower((unsigned char)*src++);
    *dest = 0;
}
static bool valid_name(Str s, bool code) {
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && *s != '_' && (!code || *s != '-'))
            return false;
    return true;
}
static bool valid_email(Str email) {
    Str at = strchr(email, '@'), dot = strrchr(email, '.');
    return at && at != email && !strchr(at + 1, '@') && dot && dot > at + 1 && dot[1] &&
           !strpbrk(email, " \r\t\n");
}
static void note(Session *c, Str msg) {
    if (!c->notes)
        c->notes = json_array();
    json_array_append_new(c->notes, json_string(msg));
}
static void tell(Engine *e, Str n, J *r, Str msg) {
    for (Session *c = e->sessions; c; c = c->next)
        if (eq(c->user, n)) {
            char line[640];
            snprintf(line, sizeof line, "%s · %s", text(r, "name"), msg);
            note(c, line);
        }
}
static void announce(Engine *e, J *r, Str msg) {
    for (Session *c = e->sessions; c; c = c->next)
        if (is(r, "id", c->view))
            note(c, msg);
}
static void event(J *r, Int t, Str fmt, ...) {
    char msg[640];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    json_array_append_new(get(r, "logs"), json_pack("{s:I,s:s}", "t", (json_int_t)t, "text", msg));
}
static int tier(J *u) {
    Int p = number(u, "points");
    return (p >= 10000000) + (p >= 50000000) + (p >= 200000000);
}
static J *top(J *r) {
    J *bids = get(r, "bids");
    for (size_t i = json_array_size(bids); i > 0; i--) {
        J *b = json_array_get(bids, i - 1);
        if (!flag(b, "undo"))
            return b;
    }
    return NULL;
}
static Str leader(J *r) { return text(top(r), "user"); }
static Int price(J *r) {
    J *b = top(r);
    return b ? number(b, "v") : number(r, "price");
}
static bool eligible(Engine *e, Str n, J *r, Int t) {
    J *u = get(e->users, n);
    return u && !eq(n, "admin") && tier(u) >= number(r, "tier") && number(u, "lock") <= t;
}
static bool pending(Engine *e, Str n) {
    Str k;
    J *r;
    json_object_foreach(e->rooms, k, r) if (is(r, "state", "wait") && is(r, "winner", n)) return true;
    return false;
}
static bool active(Engine *e, Str n, J *r, Int t) {
    return eligible(e, n, r, t) && is(r, "state", "live") && get(get(r, "paid"), n) &&
           is(get(e->users, n), "room", text(r, "id")) && !pending(e, n);
}
static bool range(J *d, Str key, Int lo, Int hi) {
    return json_is_integer(get(d, key)) && number(d, key) >= lo && number(d, key) <= hi;
}
static Str create(Engine *e, J *d, Int t) {
    Str keys[] = {"name", "info", "origin", "code", "img", "rules"};
    for (size_t i = 0; i < 6; i++) {
        Str v = text(d, keys[i]);
        CHECK(i == 5 ? strlen(v) <= 2000 : (v[strspn(v, " \t\r\n")] && strlen(v) <= 300),
              "Kiểm tra thông tin sản phẩm");
    }
    Str code = text(d, "code"), img = text(d, "img");
    CHECK(strlen(code) <= 32 && valid_name(code, true), "Mã sản phẩm không hợp lệ");
    char a[33], b[301];
    lower(a, code);
    Str key;
    J *x;
    json_object_foreach(e->rooms, key, x) {
        if (strlen(text(x, "code")) > 300)
            continue;
        lower(b, text(x, "code"));
        if (eq(a, b))
            CHECK(is(x, "name", text(d, "name")) &&
                      (is(x, "state", "empty") || is(x, "state", "cancel") || is(x, "state", "lost")),
                  "Mã sản phẩm đã được dùng");
    }
    Int p = number(d, "price"), buy = number(d, "buy"), start = number(d, "start");
    CHECK(range(d, "price", 1, 1000000000000LL) && range(d, "step", (p + 9) / 10, 1000000000000LL) &&
              range(d, "buy", 0, p * 10) && (!buy || buy >= p * 5),
          "Kiểm tra giá khởi điểm, bước giá và mua ngay");
    CHECK(range(d, "start", t + 1, 4102444800000LL) && range(d, "minutes", 1, 10080) &&
              range(d, "pct", 20, 30) && range(d, "tier", 0, 3),
          "Kiểm tra lịch mở, hạng và tỷ lệ cọc");
    char id[32];
    snprintf(id, sizeof id, "%zu", json_object_size(e->rooms) + 1);
    if (eq(img, "upload")) {
        Str data = text(d, "jpeg");
        CHECK(strlen(data) >= 100 && strlen(data) <= 512000 && !strncmp(data, "/9j/", 4),
              "Ảnh JPEG không hợp lệ");
        setstr(e->images, id, data);
    } else
        CHECK(eq(img, "hero") || eq(img, "watch") || eq(img, "camera") || eq(img, "shoe") ||
                  eq(img, "vinyl") || eq(img, "headphones"),
              "Ảnh không hợp lệ");
    J *r = json_object();
    for (int i = 0; i < 6; i++)
        setstr(r, keys[i], text(d, keys[i]));
    if (eq(img, "upload"))
        put(r, "img", json_sprintf("@%s", id));
    Str nums[] = {"start", "minutes", "tier", "price", "buy", "step", "pct"};
    for (int i = 0; i < 7; i++)
        setnum(r, nums[i], number(d, nums[i]));
    setstr(r, "id", id);
    setstr(r, "state", "soon");
    setstr(r, "winner", "");
    setnum(r, "end", start + 60000 * number(d, "minutes"));
    setnum(r, "fee", (p * number(d, "pct") + 50) / 100);
    setnum(r, "deadline", 0);
    setnum(r, "ext", 0);
    setbool(r, "warn", false);
    setbool(r, "rem", start - t <= 300000);
    put(r, "subs", json_object());
    put(r, "paid", json_object());
    put(r, "joined", json_object());
    put(r, "undone", json_object());
    put(r, "logs", json_array());
    put(r, "bids", json_array());
    event(r, t, "Admin tạo phiên");
    put(e->rooms, id, r);
    return NULL;
}
static void deposit(Engine *e, J *r, Str n, Str status, Int t) {
    setstr(get(r, "paid"), n, status);
    event(r, t, "%s · Cọc %lld đ · %s", n, number(r, "fee"), status);
    char msg[128];
    snprintf(msg, sizeof msg, "Cọc: %s", status);
    tell(e, n, r, msg);
}
void seed(Engine *e, Int t, bool demo) {
    if (json_object_size(e->users))
        return;
    Str pass = getenv("AURA_ADMIN_PASS");
    put(e->users, "admin", account(pass ? pass : "Admin123", "", ""));
    if (!get(e->users, "admin"))
        abort();
    if (!demo)
        return;
    put(e->users, "minh", account("Demo123", "", ""));
    put(e->users, "lan", account("Demo123", "", ""));
    struct Sample {
        Str name, img, origin;
        int p, delay, rank;
    } examples[] = {{"Seiko Chronograph", "hero", "Nhật Bản", 4500000, -520, 0},
                    {"Canon EOS", "camera", "Nhật Bản", 8200000, -1520, 1},
                    {"Studio Black", "headphones", "Mỹ", 1500000, 300, 0},
                    {"Nike Air Max", "shoe", "Mỹ", 2200000, -2550, 0},
                    {"Classic LP", "vinyl", "Anh", 680000, 900, 0},
                    {"Minimal White", "watch", "Đan Mạch", 3200000, 4200, 2}};
    for (int i = 0; i < 6; i++) {
        struct Sample s = examples[i];
        J *d = json_pack("{s:s,s:s,s:s,s:s,s:i,s:i,s:i,s:i,s:i,s:i}", "name", s.name, "img", s.img,
                         "info", "Mới, nguyên hộp · Hàng chính hãng", "origin", s.origin, "price", s.p,
                         "step", s.p / 10, "buy", 5 * s.p, "tier", s.rank, "pct", 25, "minutes", 60);
        put(d, "code", json_sprintf("AU-%d", 101 + i));
        setnum(d, "start", t + s.delay * 1000);
        if (create(e, d, t - 3600000))
            abort();
        json_decref(d);
    }
    J *r = get(e->rooms, "1");
    deposit(e, r, "minh", "Đã nộp", t - 600000);
    deposit(e, r, "lan", "Đã nộp", t - 600000);
    tick(e, t);
}
static void finish(Engine *e, J *r, Int t, bool cancel) {
    Str win = cancel ? "" : leader(r), n;
    J *v;
    setstr(r, "winner", win);
    setstr(r, "state", cancel ? "cancel" : *win ? "wait" : "empty");
    setnum(r, "deadline", t + 7200000);
    if (cancel) {
        json_object_foreach(get(r, "subs"), n, v) tell(e, n, r, "Đã hủy phiên");
    }
    json_object_foreach(get(r, "paid"), n, v) if (!eq(n, win)) deposit(e, r, n, "Đã hoàn", t);
    if (*win)
        tell(e, win, r, "Bạn đã thắng, hãy xác nhận nhận giải");
    event(r, t, "%s%s",
          cancel ? "Admin hủy phiên"
          : *win ? "Chờ xác nhận · "
                 : "Không có lượt giá hợp lệ",
          win);
    json_object_foreach(e->users, n, v) if (is(v, "room", text(r, "id"))) setstr(v, "room", "");
}
static void resolve(Engine *e, J *r, Int t, bool accept, bool expired) {
    Str n = text(r, "winner");
    J *u = get(e->users, n);
    if (accept) {
        Int p = number(u, "points"), v = price(r);
        setnum(u, "points", p > LLONG_MAX - v ? LLONG_MAX : p + v);
        deposit(e, r, n, "Đã trừ vào giá", t);
        setstr(r, "state", "done");
        event(r, t, "%s xác nhận nhận giải", n);
    } else {
        deposit(e, r, n, "Đã mất", t);
        setnum(u, "lock", t + 86400000);
        setnum(u, "bad", number(u, "bad") + 1);
        event(r, t, "%s %s · +1 vi phạm, khóa 24 giờ", n, expired ? "quá hạn" : "từ chối");
        if (number(u, "bad") >= 2) {
            Int penalty[] = {0, 5000000, 20000000, 50000000};
            Int amount = penalty[tier(u)], p = number(u, "points");
            setnum(u, "points", p > amount ? p - amount : 0);
            setnum(u, "bad", 0);
            event(r, t, "%s trừ %lld điểm, đặt lại vi phạm", n, amount);
        }
        setstr(r, "state", "lost");
        setstr(r, "winner", "");
    }
}
bool tick(Engine *e, Int t) {
    bool changed = false;
    Str id, n;
    J *r, *v;
    json_object_foreach(e->rooms, id, r) {
        Int start = number(r, "start"), end = number(r, "end");
        if (is(r, "state", "soon")) {
            if (!flag(r, "rem") && t >= start - 300000) {
                setbool(r, "rem", true);
                changed = true;
                if (t < start) {
                    json_object_foreach(get(r, "subs"), n, v) tell(e, n, r, "Còn 5 phút đến giờ mở");
                }
            }
            if (t >= start) {
                setstr(r, "state", "live");
                changed = true;
                event(r, start, number(r, "buy") ? "Mở phiên · Bật mua ngay" : "Mở phiên");
                json_object_foreach(get(r, "subs"), n, v) tell(e, n, r, "Phòng đã mở");
            }
        }
        if (is(r, "state", "live")) {
            if (t >= end) {
                finish(e, r, end, false);
                changed = true;
            } else if (!flag(r, "warn") && end - t <= 15000) {
                setbool(r, "warn", true);
                changed = true;
                announce(e, r, "Chỉ còn 15 giây cuối");
            }
        }
        if (is(r, "state", "wait") && t >= number(r, "deadline")) {
            resolve(e, r, number(r, "deadline"), false, true);
            changed = true;
        }
    }
    json_object_foreach(e->users, n, v) if (number(v, "lock") && t >= number(v, "lock")) {
        setnum(v, "lock", 0);
        changed = true;
    }
    return changed;
}
static Str login(Engine *e, Session *c, J *d) {
    Str name = text(d, "user"), pass = text(d, "pass");
    char n[25];
    CHECK(!*c->user && strlen(name) >= 3 && strlen(name) <= 24 && valid_name(name, false) &&
              strlen(pass) >= 6 && strlen(pass) <= 100,
          "Tên 3–24 ký tự a-z, số, _ và mật khẩu 6–100 byte");
    lower(n, name);
    J *u = get(e->users, n);
    if (is(d, "op", "register")) {
        Str phone = text(d, "phone"), mail = text(d, "email");
        char email[255];
        CHECK(strlen(mail) <= 254 && valid_email(mail) && strlen(phone) == 10 && *phone == '0' &&
                  strspn(phone, "0123456789") == 10,
              "Kiểm tra email và số điện thoại");
        lower(email, mail);
        CHECK(!u, "Tên đã được dùng");
        Str k;
        J *x;
        json_object_foreach(e->users, k, x) CHECK(!is(x, "email", email) && !is(x, "phone", phone),
                                                  "Email hoặc số điện thoại đã có tài khoản");
        u = account(pass, email, phone);
        CHECK(u, "Không tạo được tài khoản");
        put(e->users, n, u);
    } else {
        Str hash = text(u, "hash");
        size_t len = strlen(hash);
        char actual[129];
        CHECK((len == 64 || len == 128) && digest(pass, text(u, "salt"), actual, len / 2) &&
                  !CRYPTO_memcmp(hash, actual, len),
              "Sai tài khoản hoặc mật khẩu");
    }
    for (Session *s = e->sessions; s; s = s->next)
        if (eq(s->user, n)) {
            s->user[0] = s->view[0] = 0;
            note(s, "Đã đăng xuất vì tài khoản đăng nhập ở cửa sổ khác");
        }
    strcpy(c->user, n);
    if (*text(u, "room"))
        snprintf(c->view, sizeof c->view, "%s", text(u, "room"));
    return NULL;
}
Str command(Engine *e, Session *c, J *d, Int t) {
    Str op = text(d, "op"), id = text(d, "id"), n = c->user;
    J *u = get(e->users, n);
    if (eq(op, "login") || eq(op, "register"))
        return login(e, c, d);
    if (eq(op, "logout")) {
        c->user[0] = c->view[0] = 0;
        return NULL;
    }
    if (eq(op, "leave")) {
        if (u && is(u, "room", c->view))
            setstr(u, "room", "");
        c->view[0] = 0;
        return NULL;
    }
    if (eq(op, "create")) {
        CHECK(eq(n, "admin"), "Chỉ dành cho quản trị viên");
        Str err = create(e, d, t);
        if (!err)
            note(c, "Đã tạo phiên");
        return err;
    }
    J *r = get(e->rooms, id);
    CHECK(r && strlen(id) < sizeof c->view, "Không tìm thấy phòng");
    bool soon = is(r, "state", "soon");
    J *paid = get(r, "paid"), *subs = get(r, "subs");
    if (eq(op, "open")) {
        if (is(r, "state", "live") && eligible(e, n, r, t) && get(paid, n) && !pending(e, n)) {
            CHECK(is(u, "room", "") || is(u, "room", id), "Hãy rời phòng đang đấu giá trước");
            setstr(u, "room", id);
            setbool(get(r, "joined"), n, true);
        }
        strcpy(c->view, id);
        return NULL;
    }
    CHECK(u && eq(id, c->view), "Hãy đăng nhập và vào phòng");
    if (eq(op, "cancel")) {
        CHECK(eq(n, "admin") && soon, "Không được hủy phiên");
        finish(e, r, t, true);
        return NULL;
    }
    CHECK(!eq(n, "admin"), "Quản trị viên chỉ được theo dõi");
    if (eq(op, "accept") || eq(op, "reject")) {
        CHECK(is(r, "state", "wait") && is(r, "winner", n), "Không có giải chờ xác nhận");
        resolve(e, r, t, eq(op, "accept"), false);
        return NULL;
    }
    if (eq(op, "pay") || eq(op, "sub")) {
        CHECK(soon, "Đã qua giờ mở phòng");
        if (eq(op, "sub") && get(subs, n)) {
            json_object_del(subs, n);
            note(c, "Đã hủy nhắc lịch");
            return NULL;
        }
        CHECK(eligible(e, n, r, t), "Chưa đủ hạng hoặc đang bị khóa");
        if (eq(op, "pay")) {
            CHECK(!get(paid, n), "Bạn đã nộp cọc");
            deposit(e, r, n, "Đã nộp", t);
        } else {
            Str k;
            J *x;
            json_object_foreach(e->rooms, k, x) CHECK(
                !get(get(x, "subs"), n) || (!is(x, "state", "soon") && !is(x, "state", "live")) ||
                    number(x, "start") >= number(r, "end") || number(x, "end") <= number(r, "start"),
                "Trùng lịch đăng ký");
            setbool(subs, n, true);
            tell(e, n, r, "Đã đăng ký nhắc lịch");
        }
        return NULL;
    }
    CHECK(active(e, n, r, t), "Bạn không có quyền đặt giá lúc này");
    Str prev = leader(r);
    Int current = price(r), buy = number(r, "buy"), step = number(r, "step"), end = number(r, "end");
    J *undone = get(r, "undone");
    if (eq(op, "undo")) {
        CHECK(eq(prev, n) && !get(undone, n) && end - t > 30000 && t - number(top(r), "t") <= 5000,
              "Không thể hoàn tác");
        setbool(top(r), "undo", true);
        setbool(undone, n, true);
        event(r, t, "%s hoàn tác", n);
        if (price(r) < buy && buy <= current)
            event(r, t, "Bật lại mua ngay");
        return NULL;
    }
    bool instant = eq(op, "buy");
    Int v = buy;
    if (instant) {
        CHECK(buy > current, "Mua ngay đã bị vô hiệu");
    } else {
        CHECK(eq(op, "bid") && !eq(prev, n), "Không thể tự nâng giá");
        CHECK(current <= LLONG_MAX - 5 * step, "Đã đạt giới hạn giá");
        Int lo = current + (*prev ? step : 0), hi = current + 5 * step;
        if (!range(d, "v", lo, hi)) {
            snprintf(c->error, sizeof c->error, "Giá hiện tại %lld đ. Hãy đặt từ %lld đến %lld đ",
                     current, lo, hi);
            return c->error;
        }
        v = number(d, "v");
    }
    J *bid = json_pack("{s:s,s:I,s:I,s:b,s:b}", "user", n, "t", (json_int_t)t, "v", (json_int_t)v,
                       "undo", 0, "buy", instant);
    json_array_append_new(get(r, "bids"), bid);
    event(r, t, "%s %s · %lld đ", n, instant ? "mua ngay" : "đặt giá", v);
    if (*prev && !eq(prev, n))
        tell(e, prev, r, "Bạn bị vượt giá");
    if (instant) {
        finish(e, r, t, false);
        return NULL;
    }
    if (current < buy && buy <= v)
        event(r, t, "Tắt mua ngay");
    if (end - t <= 15000 && number(r, "ext") < 5) {
        setnum(r, "end", end + 15000);
        setnum(r, "ext", number(r, "ext") + 1);
        setbool(r, "warn", false);
        event(r, t, "Gia hạn 15 giây");
        announce(e, r, "Đã gia hạn thêm 15 giây");
    }
    return NULL;
}
static J *profile(Str n, J *u) {
    J *p = json_pack("{s:s,s:i}", "name", n, "rank", tier(u));
    Str k;
    J *v;
    json_object_foreach(u, k, v) if (eq(k, "points") || eq(k, "bad") || eq(k, "lock") || eq(k, "room"))
        json_object_set(p, k, v);
    return p;
}
// Snapshot owns references to visible fields only. Serialize before handling another command.
J *snapshot(Engine *e, Session *c, Int t) {
    Str n = c->user, id;
    bool admin = eq(n, "admin");
    J *out = json_pack("{s:s,s:I,s:s,s:[],s:[]}", "type", "state", "now", (json_int_t)t, "view", c->view,
                       "rooms", "accounts");
    put(out, "me", *n ? profile(n, get(e->users, n)) : json_object());
    if (c->notes) {
        put(out, "notes", c->notes);
        c->notes = NULL;
    }
    J *r;
    if (admin) {
        json_object_foreach(e->users, id, r) json_array_append_new(get(out, "accounts"), profile(id, r));
    }
    json_object_foreach(e->rooms, id, r) {
        J *row = json_object();
        Str fields[] = {"id",    "code", "name",     "info",    "origin", "rules", "img",
                        "start", "end",  "deadline", "minutes", "tier",   "price", "step",
                        "fee",   "pct",  "buy",      "state",   "winner", "ext"};
        for (size_t i = 0; i < sizeof fields / sizeof *fields; i++)
            json_object_set(row, fields[i], get(r, fields[i]));
        bool live = is(r, "state", "live"), mine = get(get(r, "paid"), n) != NULL,
             joined = get(get(r, "joined"), n) != NULL;
        setstr(row, "paid", text(get(r, "paid"), n));
        setbool(row, "sub", get(get(r, "subs"), n) != NULL);
        setstr(row, "leader", live ? leader(r) : text(r, "winner"));
        setnum(row, "value",
               live || mine || admin || *text(r, "winner") ? price(r) : number(r, "price"));
        setbool(row, "eligible", eligible(e, n, r, t));
        setbool(row, "active", active(e, n, r, t));
        setnum(row, "count",
               live || joined || admin
                   ? json_array_size(get(r, "bids")) - json_object_size(get(r, "undone"))
                   : 0);
        if (eq(id, c->view)) {
            setnum(row, "undoUntil",
                   flag(row, "active") && eq(leader(r), n) && !get(get(r, "undone"), n)
                       ? number(top(r), "t") + 5000
                       : 0);
            J *bids = json_array(), *b;
            size_t pos;
            json_array_foreach(get(r, "bids"), pos, b) if (admin || live || joined || is(b, "user", n))
                json_array_append(bids, b);
            put(row, "bids", bids);
            if (admin)
                json_object_set(row, "logs", get(r, "logs"));
            int count = 0;
            for (Session *s = e->sessions; s; s = s->next)
                if (eq(s->view, id))
                    count++;
            setnum(row, "online", count);
        }
        json_array_append_new(get(out, "rooms"), row);
    }
    return out;
}
