#ifndef AURA_AUTH_H
#define AURA_AUTH_H
#include "auction.h"
#include "validation.h"
J *make_account(Str pass, Str email, Str phone);
Validation authenticate(Engine *e, Session *c, J *d);
#endif
