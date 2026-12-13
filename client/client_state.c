#include "client_state.h"
#include <glib.h>
static J *state;
static Int stamp, local_stamp;
J *my_profile(void) { return get(state, "me"); }
J *room_list(void) { return get(state, "rooms"); }
J *account_list(void) { return get(state, "accounts"); }
bool connected(void) { return state != NULL; }
void sync_clock(Int t) {
    stamp = t;
    local_stamp = mono();
}
void replace_state(J *snapshot) {
    json_incref(snapshot);
    json_decref(state);
    state = snapshot;
    if (state)
        sync_clock(number(state, "now"));
}
Int mono(void) { return g_get_monotonic_time() / 1000; }
Int clock_ms(void) { return stamp + mono() - local_stamp; }
Str current(void) { return text(my_profile(), "name"); }
bool admin(void) { return eq(current(), "admin"); }
Str view(void) { return text(state, "view"); }
J *room(void) {
    size_t i;
    J *r;
    json_array_foreach(room_list(), i, r) if (is(r, "id", view())) return r;
    return NULL;
}
bool waiting(void) {
    J *r;
    size_t i;
    json_array_foreach(room_list(), i,
                       r) if (is(r, "state", "wait") && is(r, "winner", current())) return true;
    return false;
}
