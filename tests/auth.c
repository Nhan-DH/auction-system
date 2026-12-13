#include "handler.h"
#include "protocol.h"
#include "auth.h"
#include <assert.h>

static J *message(bool reg, Str name, Str pass, Str email, Str phone) {
    return json_pack("{s:s,s:s,s:s,s:s,s:s}", "op", reg ? "register" : "login", "user", name, "pass",
                     pass, "email", email, "phone", phone);
}
static void expect(Engine *e, Session *c, J *d, Field issue) {
    size_t before = json_object_size(e->users);
    J *reply = handle_request(e, c, d, now_ms());
    if (issue == FIELD_NONE)
        assert(!reply);
    else {
        assert(is(reply, "type", "error") && is(reply, "field", field_key(issue)));
        assert(is(reply, "op", text(d, "op")) && *text(reply, "text"));
        assert(!get(reply, "pass") && !get(reply, "hash") && !get(reply, "salt"));
        assert(!*c->user && json_object_size(e->users) == before);
    }
    json_decref(reply);
    json_decref(d);
}
static void check_formats(void) {
    Identity id;
    Str mail = "user+tag@example.com", phone = "0900000001";
    Str bad_names[] = {"", "  ", "abc def", "ab", "abcd-12", "đăng", "1234567890123456789012345", NULL};
    for (int i = 0; bad_names[i]; i++)
        assert(validate_credentials(true, bad_names[i], "secret", mail, phone, &id).field == FIELD_USER);
    Str bad_mails[] = {"",
                       "a@b",
                       "@host.com",
                       ".a@host.com",
                       "a..b@host.com",
                       "a.@host.com",
                       "a@.com",
                       "a@b..com",
                       "a@-host.vn",
                       "a@ab-.com",
                       "a@ab.c0m",
                       "a@b@d.com",
                       "a b@example.com",
                       NULL};
    for (int i = 0; bad_mails[i]; i++)
        assert(validate_credentials(true, "abc", "secret", bad_mails[i], phone, &id).field ==
               FIELD_EMAIL);
    Str bad_phones[] = {"", "1234567890", "012345678", "01234567890", "01234a6789", "090 123456", NULL};
    for (int i = 0; bad_phones[i]; i++)
        assert(validate_credentials(true, "abc", "secret", mail, bad_phones[i], &id).field ==
               FIELD_PHONE);
    Str bad_passwords[] = {"", "     ", "      ", "\u3000\u3000\u200b\u3000\u3000\u3000", "12345", "ếếếếế", NULL};
    for (int i = 0; bad_passwords[i]; i++)
        assert(validate_credentials(true, "abc", bad_passwords[i], mail, phone, &id).field ==
               FIELD_PASSWORD);
    char pass[304] = {0};
    for (int i = 0; i < 100; i++)
        strcat(pass, "ế");
    assert(!validate_credentials(true, "123456789012345678901234", pass, mail, phone, &id).message);
    strcat(pass, "ế");
    assert(validate_credentials(true, "abc", pass, mail, phone, &id).field == FIELD_PASSWORD);
    assert(validate_credentials(false, "abc", "", "", "", &id).field == FIELD_PASSWORD);
}
int main(void) {
    check_formats();
    Engine e;
    init_engine(&e);
    Session b = {0}, a = {.next = &b};
    e.sessions = &a;
    Str pass = " mật khẩu ", mail = "user@example.org", phone = "0900000001";
    expect(&e, &a, message(true, "abc", "ếếế", mail, phone), FIELD_PASSWORD);
    expect(&e, &a, message(true, "abc", pass, "a@b..vn", phone), FIELD_EMAIL);
    J *d = message(true, "abc", pass, mail, phone);
    setnum(d, "phone", 12345);
    expect(&e, &a, d, FIELD_PHONE);
    expect(&e, &a, message(true, "  User_1 ", pass, "  User@EXAMPLE.ORG ", " 0900000001 "), FIELD_NONE);
    assert(eq(a.user, "user_1"));
    J *u = get(e.users, a.user);
    assert(is(u, "email", mail) && is(u, "phone", phone) && !get(u, "pass") &&
           strlen(text(u, "hash")) == 64);
    expect(&e, &b, message(true, "UsER_1", pass, "other@example.org", "0900000002"), FIELD_USER);
    expect(&e, &b, message(true, "other", pass, "USER@EXAMPLE.ORG", "0900000002"), FIELD_EMAIL);
    expect(&e, &b, message(true, "other", pass, "other@example.org", phone), FIELD_PHONE);
    J *wrong = message(false, "user_1", "mật khẩu", "", "");
    J *unknown = message(false, "missing", pass, "", "");
    J *x = handle_request(&e, &b, wrong, now_ms()), *y = handle_request(&e, &b, unknown, now_ms());
    assert(x && y && json_equal(x, y) && eq(a.user, "user_1") && !*b.user && !a.notes);
    json_decref(x);
    json_decref(y);
    json_decref(wrong);
    json_decref(unknown);
    setstr(u, "room", "52");
    expect(&e, &b, message(false, " USER_1 ", pass, "", ""), FIELD_NONE);
    assert(!*a.user && a.notes && eq(b.user, "user_1") && eq(b.view, "52"));
    put(e.users, "legacy", make_account("ếế", "legacy@example.com", "0900000099"));
    expect(&e, &a, message(false, "legacy", "ếế", "", ""), FIELD_NONE);
    json_decref(a.notes);
    json_decref(b.notes);
    free_engine(&e);
    puts("Authentication, normalization, uniqueness, Unicode and session tests OK");
}
