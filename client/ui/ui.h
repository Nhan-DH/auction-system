#ifndef AURA_UI_H
#define AURA_UI_H
#include <gtk/gtk.h>
#include "client_handler.h"
typedef GtkWidget W;
typedef struct {
    W *window, *container, *toast, *scroll, *query_field, *amount, *undo_button;
    char page[20], filter[16], search[256], draft[32];
    int rank_filter, dialogs;
    bool dirty;
    Int previous, undo_until;
    GHashTable *images;
    GList *timers;
} UI;
extern UI ui;
extern Str ranks[];
void show_profile(void);
void login(bool registration);
void auth_result(Field field, Str error);
void shutdown_ui(void);
void receive_image(Str id, Str jpeg);
gboolean update_clocks(gpointer unused);
Str status(Str s);
Str fmt(Str format, ...);
Str money(Int n);
Str date(Int ms);
W *style(W *w, Str cls);
W *box(bool horizontal, int gap);
W *add(W *p, W *w, bool expand);
W *row(W *p, int gap);
W *pad(W *w, int px);
W *panel(W *p, bool fill);
void gap(W *p);
W *label(Str s, Str cls);
W *line(W *p, Str s, Str cls);
W *wrap(W *p, Str s, Str cls);
W *entry(Str hint, Str value);
Str value(W *w);
W *icon(Str name, int size, bool light);
void clicked(W *w, gpointer data);
W *button(W *p, Str s, Str key, Str cls, Str image);
void notice(Str s);
W *dialog(Str title, Str ok, W **body);
bool run(W *d);
void done(W *d);
bool confirm(Str msg);
W *combo(W *p, Str *items, int count, int selected);
int selected(W *w);
Int numeric(W *w);
W *photo(W *p, J *r, int height, bool hero, bool plain);
W *timer(W *p, Int end, bool small);
void badge(W *p, J *r);
void metric(W *h, Str heading, Str val, Int end);
void lobby(W *l);
void detail(W *l, J *r);
void accounts(W *l);
void create_room(void);
void action(Str key);
void setup_ui(void);
#endif
