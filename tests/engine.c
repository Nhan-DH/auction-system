#include "database.h"
#include <assert.h>
static Engine e;
static Session a, b, admin;
static Int t;
static bool act(Session *s, Str op, Str id, Int v) {
    J *d = json_pack("{s:s,s:s,s:I}", "op", op, "id", id, "v", (json_int_t)v);
    Str error = command(&e, s, d, t);
    json_decref(d);
    return !error;
}
static void reset(void) {
    free_engine(&e);
    json_decref(a.notes);
    json_decref(b.notes);
    json_decref(admin.notes);
    init_engine(&e);
    t = now_ms();
    seed(&e, t, true);
    a = (Session){.user = "minh", .next = &b};
    b = (Session){.user = "lan", .next = &admin};
    admin = (Session){.user = "admin"};
    e.sessions = &a;
    assert(act(&a, "open", "1", 0) && act(&b, "open", "1", 0) && act(&admin, "open", "1", 0));
}
int main(void) {
    reset();
    assert(!act(&admin, "buy", "1", 0) && !act(&admin, "cancel", "1", 0));
    assert(!act(&a, "bid", "1", 4499999) && !act(&a, "bid", "1", 6750001));
    assert(act(&a, "bid", "1", 4500000) && !act(&a, "bid", "1", 4950000));
    assert(!act(&b, "bid", "1", 4949999) && act(&b, "bid", "1", 4950000));
    assert(!act(&a, "undo", "1", 0) && act(&b, "undo", "1", 0));
    assert(act(&b, "bid", "1", 4950000) && !act(&b, "undo", "1", 0));
    assert(act(&b, "buy", "1", 0) && !act(&a, "buy", "1", 0));
    assert(is(get(get(e.rooms, "1"), "paid"), "minh", "Đã hoàn"));
    assert(act(&b, "accept", "1", 0) && number(get(e.users, "lan"), "points") == 22500000);
    reset();
    for (int i = 0; i < 8; i++)
        assert(act(i % 2 ? &b : &a, "bid", "1", 4500000 + (i + 1) * 2250000));
    assert(!act(&a, "buy", "1", 0) && act(&b, "undo", "1", 0) && act(&a, "buy", "1", 0));
    J *u = get(e.users, "minh");
    setnum(u, "points", 11000000);
    setnum(u, "bad", 1);
    tick(&e, t + 7200000);
    assert(number(u, "points") == 6000000 && number(u, "bad") == 0 && number(u, "lock"));
    tick(&e, t + 7200000 + 86400000);
    assert(!number(u, "lock"));
    reset();
    assert(act(&a, "open", "3", 0) && act(&a, "sub", "3", 0) && act(&a, "pay", "3", 0) &&
           !act(&a, "pay", "3", 0));
    assert(act(&admin, "open", "3", 0) && act(&admin, "cancel", "3", 0));
    assert(is(get(get(e.rooms, "3"), "paid"), "minh", "Đã hoàn"));
    reset();
    assert(act(&a, "open", "5", 0) && act(&a, "pay", "5", 0));
    t += 900000;
    tick(&e, t);
    assert(!act(&a, "open", "5", 0) && act(&a, "open", "1", 0));
    J *r = get(e.rooms, "1");
    for (int i = 0; i < 6; i++) {
        t = number(r, "end") - 12000;
        tick(&e, t);
        assert(act(i % 2 ? &b : &a, "bid", "1", 4500000 + i * 450000));
    }
    assert(number(r, "ext") == 5 && !act(&b, "undo", "1", 0) && act(&b, "leave", "1", 0));
    tick(&e, number(r, "end"));
    assert(is(r, "winner", "lan"));
    sqlite3 *db = load_db(&e, ":memory:");
    save_db(db, &e);
    sqlite3_close(db);
    J *s = snapshot(&e, &a, t);
    assert(!get(get(s, "me"), "hash") && !get(json_array_get(get(s, "rooms"), 0), "logs"));
    json_decref(s);
    free_engine(&e);
    json_decref(a.notes);
    json_decref(b.notes);
    json_decref(admin.notes);
    puts("Business rules OK");
    return 0;
}
