#ifndef AUCTION_H
#define AUCTION_H
#include "common.h"
typedef struct Session {
    char user[25], view[32], error[384];
    J *notes;
    struct Session *next;
} Session;
typedef struct {
    J *users, *rooms, *images;
    Session *sessions;
} Engine;
void init_engine(Engine *e);
void free_engine(Engine *e);
void seed(Engine *e, Int t, bool demo);
bool tick(Engine *e, Int t);
Str command(Engine *e, Session *c, J *d, Int t);
J *snapshot(Engine *e, Session *c, Int t);
#endif
