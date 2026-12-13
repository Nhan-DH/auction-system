#include "protocol.h"

J *auth_request(bool registration, const Identity *id, Str password) {
    J *d = json_pack("{s:s,s:s,s:s}", "op", registration ? "register" : "login", "user", id->user,
                     "pass", password);
    if (registration) {
        setstr(d, "email", id->email);
        setstr(d, "phone", id->phone);
    }
    return d;
}
J *operation_request(Str operation, Str id) { return json_pack("{s:s,s:s}", "op", operation, "id", id); }
J *bid_request(Str id, Int amount) {
    J *d = operation_request("bid", id);
    setnum(d, "v", amount);
    return d;
}
J *room_request(const RoomSpec *r) {
    J *j = json_pack("{s:s,s:i,s:s}", "op", "create", "tier", r->tier, "img",
                     r->jpeg ? "upload" : r->image);
    setstr(j, "name", r->name);
    setstr(j, "code", r->code);
    setstr(j, "origin", r->origin);
    setstr(j, "info", r->info);
    setstr(j, "rules", r->rules);
    setnum(j, "price", r->price);
    setnum(j, "step", r->step);
    setnum(j, "buy", r->buy);
    setnum(j, "pct", r->pct);
    setnum(j, "minutes", r->minutes);
    setnum(j, "start", r->start);
    if (r->jpeg)
        setstr(j, "jpeg", r->jpeg);
    return j;
}
J *error_response(Str operation, Field field, Str message) {
    return json_pack("{s:s,s:s,s:s,s:s}", "type", "error", "op", operation, "field", field_key(field),
                     "text", message);
}
J *decode_message(const char *data, size_t size) {
    J *d = json_loadb(data, size, JSON_REJECT_DUPLICATES, NULL);
    if (!json_is_object(d)) {
        json_decref(d);
        return NULL;
    }
    return d;
}
char *encode_message(J *message) { return json_dumps(message, JSON_COMPACT); }
