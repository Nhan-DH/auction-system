// Test driver for the actual GTK client, using a disposable local server.
#include "ui/ui.h"
#include "client_network.h"
#include <assert.h>
static int stage = -2;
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
    W *b = find_button(ui.container, key);
    if (!b) {
        fprintf(stderr, "Missing %s\n", key);
        abort();
    }
    gtk_button_clicked(GTK_BUTTON(b));
}
static W *find_widget(W *w, Str name) {
    if (eq(gtk_widget_get_name(w), name))
        return w;
    if (!GTK_IS_CONTAINER(w))
        return NULL;
    GList *children = gtk_container_get_children(GTK_CONTAINER(w));
    W *found = NULL;
    for (GList *i = children; i && !found; i = i->next)
        found = find_widget(i->data, name);
    g_list_free(children);
    return found;
}
static gboolean exercise_auth(gpointer data) {
    (void)data;
    static int step = 0;
    GList *windows = gtk_window_list_toplevels();
    W *d = NULL;
    for (GList *i = windows; i; i = i->next)
        if (GTK_IS_DIALOG(i->data) && gtk_widget_get_visible(i->data)) {
            d = i->data;
            break;
        }
    g_list_free(windows);
    if (!d)
        return TRUE;
    W *feedback = find_widget(d, "auth-feedback");
    Str error = gtk_label_get_text(GTK_LABEL(feedback));
    if (!gtk_widget_get_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), GTK_RESPONSE_OK)))
        return TRUE;
    W *name = find_widget(d, "user"), *password = find_widget(d, "pass");
    assert(name && password && !gtk_entry_get_visibility(GTK_ENTRY(password)));
    switch (step) {
    case 0:
        gtk_entry_set_text(GTK_ENTRY(name), "Minh");
        gtk_entry_set_text(GTK_ENTRY(password), "Demo123");
        gtk_entry_set_text(GTK_ENTRY(find_widget(d, "confirm")), "nomatch");
        gtk_entry_set_text(GTK_ENTRY(find_widget(d, "email")), "new@example.com");
        gtk_entry_set_text(GTK_ENTRY(find_widget(d, "phone")), "0901111222");
        break;
    case 1:
        assert(strstr(error, "không khớp") && eq(value(name), "Minh"));
        gtk_entry_set_text(GTK_ENTRY(find_widget(d, "confirm")), "Demo123");
        break;
    case 2:
        assert(strstr(error, "đã được sử dụng") &&
               eq(value(find_widget(d, "email")), "new@example.com"));
        gtk_entry_set_text(GTK_ENTRY(name), " New_User ");
        break;
    case 3:
        gtk_entry_set_text(GTK_ENTRY(name), "MINH");
        gtk_entry_set_text(GTK_ENTRY(password), "wrong-password");
        break;
    case 4:
        assert(strstr(error, "không đúng") && eq(value(name), "MINH"));
        gtk_entry_set_text(GTK_ENTRY(password), "Demo123");
        break;
    default:
        abort();
    }
    step++;
    gtk_dialog_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    return step != 3 && step != 5;
}
static gboolean watchdog(gpointer unused) {
    (void)unused;
    fprintf(stderr, "GTK timeout at stage %d\n", stage);
    exit(1);
}
static gboolean fill_dialog(gpointer unused) {
    (void)unused;
    GList *windows = gtk_window_list_toplevels();
    bool found = false;
    for (GList *i = windows; i; i = i->next)
        if (GTK_IS_DIALOG(i->data) && gtk_widget_get_visible(i->data)) {
            GtkDialog *d = GTK_DIALOG(i->data);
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
    GdkWindow *w = gtk_widget_get_window(ui.window);
    GdkPixbuf *p =
        gdk_pixbuf_get_from_window(w, 0, 0, gdk_window_get_width(w), gdk_window_get_height(w));
    assert(p);
    assert(gdk_pixbuf_save(p, name, "png", NULL, NULL));
    g_object_unref(p);
}
static gboolean simulate(gpointer data) {
    (void)data;
    if (mono() - started > 28000) {
        fprintf(stderr, "Timed out in stage %d\n", stage);
        exit(1);
    }
    if (ui.dirty || ui.dialogs || !connected())
        return TRUE;
    switch (stage) {
    case -2:
        g_timeout_add(140, exercise_auth, NULL);
        click("register");
        break;
    case -1:
        if (!eq(current(), "new_user"))
            return TRUE;
        click("logout");
        break;
    case 0:
        if (*current())
            return TRUE;
        g_timeout_add(140, exercise_auth, NULL);
        click("login");
        break;
    case 1:
        if (!eq(current(), "minh"))
            return TRUE;
        shot("docs/home.png");
        click("open:1");
        break;
    case 2:
        if (!ui.amount)
            return TRUE;
        shot("docs/room.png");
        click("bid");
        break;
    case 3:
        if (!ui.undo_button)
            return TRUE;
        click("undo");
        break;
    case 4:
        if (!ui.amount)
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
        assert(number(my_profile(), "rank") == 1);
        click("leave");
        break;
    case 8:
        if (*view())
            return TRUE;
        click("go:history");
        break;
    default:
        puts("GTK register, inline validation, retries, login, bid, undo, buy, accept, history OK");
        gtk_main_quit();
        return FALSE;
    }
    stage++;
    return TRUE;
}
int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    assert(connection_init("127.0.0.1", atoi(argv[1])));
    setup_ui();
    started = mono();
    g_timeout_add_seconds(30, watchdog, NULL);
    g_timeout_add(370, simulate, NULL);
    gtk_main();
    return 0;
}
