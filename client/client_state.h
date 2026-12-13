#ifndef AURA_CLIENT_STATE_H
#define AURA_CLIENT_STATE_H
#include "common.h"

// Borrowed views into the most recent snapshot. Do not retain across events.
J *my_profile(void);
J *room_list(void);
J *account_list(void);
J *room(void);
Str current(void);
Str view(void);
bool admin(void);
bool waiting(void);
bool connected(void);
Int mono(void);
Int clock_ms(void);
void sync_clock(Int server_time);
void replace_state(J *snapshot);
#endif
