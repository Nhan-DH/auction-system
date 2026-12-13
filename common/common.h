#ifndef AURA_H
#define AURA_H
#include <jansson.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef json_t J;
typedef long long Int;
typedef const char *Str;
static inline J *get(J *o, Str k) { return json_object_get(o, k); }
static inline Str text(J *o, Str k) {
    Str s = json_string_value(get(o, k));
    return s ? s : "";
}
static inline Int number(J *o, Str k) { return json_integer_value(get(o, k)); }
static inline bool flag(J *o, Str k) { return json_is_true(get(o, k)); }
static inline bool eq(Str a, Str b) { return strcmp(a, b) == 0; }
static inline bool is(J *o, Str k, Str s) { return eq(text(o, k), s); }
static inline void put(J *o, Str k, J *v) { json_object_set_new(o, k, v); }
static inline void setstr(J *o, Str k, Str s) { put(o, k, json_string(s)); }
static inline void setnum(J *o, Str k, Int i) { put(o, k, json_integer(i)); }
static inline void setbool(J *o, Str k, bool b) { put(o, k, json_boolean(b)); }
static inline Int now_ms(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (Int)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#endif
