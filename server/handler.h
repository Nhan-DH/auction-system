#ifndef AURA_HANDLER_H
#define AURA_HANDLER_H
#include "auction.h"
// A direct response belongs to the caller. NULL means publish the new state.
J *handle_request(Engine *e, Session *c, J *d, Int t);
#endif
