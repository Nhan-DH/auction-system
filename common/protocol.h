#ifndef AURA_PROTOCOL_H
#define AURA_PROTOCOL_H
#include "common.h"
#include "validation.h"
#define REQUEST_LIMIT 600000u
#define RESPONSE_LIMIT 16777216u

typedef struct {
    Str name, code, origin, info, rules, image, jpeg;
    Int price, step, buy, pct, minutes, start;
    int tier;
} RoomSpec;

// Constructors return owned references. The transport borrows them only during serialization.
J *auth_request(bool registration, const Identity *id, Str password);
J *room_request(const RoomSpec *r);
J *operation_request(Str operation, Str id);
J *bid_request(Str id, Int amount);
J *error_response(Str operation, Field field, Str message);
J *decode_message(const char *data, size_t size);
char *encode_message(J *message);
#endif
