#ifndef AURA_VALIDATION_H
#define AURA_VALIDATION_H
#include "common.h"

// Normalized identifiers only. Never copy, trim or lowercase a password here.
typedef struct {
    char user[25], email[255], phone[11];
} Identity;

typedef enum {
    FIELD_NONE,
    FIELD_USER,
    FIELD_PASSWORD,
    FIELD_EMAIL,
    FIELD_PHONE,
    FIELD_CONFIRM,
    FIELD_COUNT
} Field;
typedef struct {
    Field field;
    Str message;
} Validation;

Validation validate_credentials(bool registration, Str user, Str password, Str email, Str phone,
                                Identity *out);
Str field_key(Field field);
#endif
