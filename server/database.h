#ifndef DATABASE_H
#define DATABASE_H
#include "auction.h"
#include <sqlite3.h>
sqlite3 *load_db(Engine *e, Str path);
void save_db(sqlite3 *db, Engine *e);
#endif
