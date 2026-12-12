// Test driver for the actual GTK client, using a disposable local server.
#define AURA_TEST
#include "../src/client.c"
#include <assert.h>
static int stage;
static Int started;
static W *find_button(W *w, Str key) {
    Str name = g_object_get_data(G_OBJECT(w), "key");
    if (GTK_IS_BUTTON(w) && name && eq(name, key) && gtk_widget_get_visible(w))
        return w;
    if (!GTK_IS_CONTAINER(w))
        return NULL;
    GList *children = gtk_container_get_children(GTK_CONTAINER(w));
    W *found = NULL;
    for (GList *it = children; it && !found; it = it->next)
        found = find_button(it->data, key);
    g_list_free(children);
    return found;
}
static void click(Str key) {
    W *b = find_button(container, key);
    if (!b) {
        fprintf(stderr, "Missing %s\n", key);
        abort();
    }
    gtk_button_clicked(GTK_BUTTON(b));
}
static gboolean fill_dialog(gpointer name) {
    GList *windows = gtk_window_list_toplevels();
    bool found = false;
    for (GList *i = windows; i; i = i->next)
        if (GTK_IS_DIALOG(i->data) && gtk_widget_get_visible(i->data)) {
            GtkDialog *d = GTK_DIALOG(i->data);
            if (name) {
                GList *boxes = gtk_container_get_children(GTK_CONTAINER(gtk_dialog_get_content_area(d)));
                for (GList *j = boxes; j; j = j->next)
                    if (GTK_IS_BOX(j->data)) {
                        GList *kids = gtk_container_get_children(GTK_CONTAINER(j->data));
                        int index = 0;
                        for (GList *k = kids; k; k = k->next)
                            if (GTK_IS_ENTRY(k->data))
                                gtk_entry_set_text(GTK_ENTRY(k->data), index++ ? "Demo123" : (Str)name);
                        g_list_free(kids);
                    }
                g_list_free(boxes);
            }
            gtk_dialog_response(d, GTK_RESPONSE_OK);
            found = true;
            break;
        }
    g_list_free(windows);
    return !found;
}
static void shot(Str name) {
    if (!getenv("AURA_SHOTS"))
        return;
    GdkWindow *w = gtk_widget_get_window(window);
    GdkPixbuf *p =
        gdk_pixbuf_get_from_window(w, 0, 0, gdk_window_get_width(w), gdk_window_get_height(w));
    assert(p);
    assert(gdk_pixbuf_save(p, name, "png", NULL, NULL));
    g_object_unref(p);
}
static gboolean simulate(gpointer data) {
    (void)data;
    if (mono() - started > 16000) {
        fprintf(stderr, "Timed out in stage %d\n", stage);
        exit(1);
    }
    if (dirty || dialogs || !online)
        return TRUE;
    switch (stage) {
    case 0:
        g_timeout_add(70, fill_dialog, "minh");
        click("login");
        break;
    case 1:
        if (!eq(current(), "minh"))
            return TRUE;
        shot("docs/home.png");
        click("open:1");
        break;
    case 2:
        if (!amount)
            return TRUE;
        shot("docs/room.png");
        click("bid");
        break;
    case 3:
        if (!undo_button)
            return TRUE;
        click("undo");
        break;
    case 4:
        if (!amount)
            return TRUE;
        click("bid");
        break;
    case 5:
        if (!is(room(), "leader", "minh"))
            return TRUE;
        g_timeout_add(60, fill_dialog, NULL);
        click("buy");
        break;
    case 6:
        if (!is(room(), "state", "wait"))
            return TRUE;
        click("accept");
        break;
    case 7:
        if (!is(room(), "state", "done"))
            return TRUE;
        assert(number(me, "rank") == 1);
        click("leave");
        break;
    case 8:
        if (*view())
            return TRUE;
        click("go:history");
        break;
    default:
        puts("GTK login, bid, undo, buy, accept, history OK");
        gtk_main_quit();
        return FALSE;
    }
    stage++;
    return TRUE;
}
int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    assert(start_net());
    port = atoi(argv[1]);
    setup_ui();
    started = mono();
    g_timeout_add(370, simulate, NULL);
    gtk_main();
    return 0;
}
