#include "ui.h"
#include <math.h>
#include <stdarg.h>
static guint toast_timer;
Str ranks[] = {"Thường", "Vàng", "Bạch kim", "Kim cương"};
Str status(Str s) {
    if (eq(s, "live"))
        return "Đang đấu giá";
    if (eq(s, "soon"))
        return "Sắp diễn ra";
    if (eq(s, "wait"))
        return "Chờ xác nhận";
    if (eq(s, "cancel"))
        return "Đã hủy";
    if (eq(s, "lost"))
        return "Không nhận giải";
    if (eq(s, "empty"))
        return "Không có lượt giá";
    return "Đã kết thúc";
}
// Temporary formatted strings are copied by GTK and Jansson during each call.
Str fmt(Str format, ...) {
    static char ring[32][1024];
    static unsigned next;
    char *p = ring[next++ % 32];
    va_list ap;
    va_start(ap, format);
    vsnprintf(p, 1024, format, ap);
    va_end(ap);
    return p;
}
Str money(Int n) {
    char digits[48], buf[72];
    snprintf(digits, sizeof digits, "%lld", n);
    int j = 0, len = (int)strlen(digits);
    for (int i = 0; i < len; i++) {
        if (i && (len - i) % 3 == 0)
            buf[j++] = '.';
        buf[j++] = digits[i];
    }
    buf[j] = 0;
    return fmt("%s ₫", buf);
}
Str date(Int ms) {
    GDateTime *d = g_date_time_new_from_unix_local(ms / 1000);
    if (!d)
        return "—";
    char *s = g_date_time_format(d, "%d/%m/%Y  %H:%M:%S");
    Str out = fmt("%s", s);
    g_free(s);
    g_date_time_unref(d);
    return out;
}
W *style(W *w, Str cls) {
    if (cls && *cls)
        gtk_style_context_add_class(gtk_widget_get_style_context(w), cls);
    return w;
}
W *box(bool horizontal, int gap) {
    return gtk_box_new(horizontal ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL, gap);
}
W *add(W *p, W *w, bool expand) {
    gtk_box_pack_start(GTK_BOX(p), w, expand, TRUE, 0);
    return w;
}
W *row(W *p, int gap) { return add(p, box(true, gap), false); }
W *pad(W *w, int px) {
    gtk_container_set_border_width(GTK_CONTAINER(w), px);
    return w;
}
W *panel(W *p, bool fill) {
    W *w = style(box(false, 13), "panel");
    gtk_widget_set_valign(w, GTK_ALIGN_START);
    add(p, w, fill);
    return add(w, pad(box(false, 13), 19), false);
}
void gap(W *p) { add(p, box(false, 0), true); }
W *label(Str s, Str cls) {
    W *l = style(gtk_label_new(s), cls);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
    return l;
}
W *line(W *p, Str s, Str cls) { return add(p, label(s, cls), false); }
W *wrap(W *p, Str s, Str cls) {
    W *l = line(p, s, cls);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 35);
    return l;
}
W *entry(Str hint, Str value) {
    W *w = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(w), hint);
    gtk_entry_set_text(GTK_ENTRY(w), value);
    return w;
}
Str value(W *w) { return gtk_entry_get_text(GTK_ENTRY(w)); }
W *icon(Str name, int size, bool light) {
    char *data = NULL;
    gsize len;
    GdkPixbuf *p = NULL;
    if (g_file_get_contents(fmt("assets/%s.svg", name), &data, &len, NULL)) {
        char *pos = strstr(data, "currentColor");
        if (pos)
            memcpy(pos, light ? "#f6f9ff     " : "#293950     ", 12);
        GdkPixbufLoader *l = gdk_pixbuf_loader_new_with_type("svg", NULL);
        if (l) {
            gdk_pixbuf_loader_set_size(l, size, size);
            gdk_pixbuf_loader_write(l, (guchar *)data, len, NULL);
            if (gdk_pixbuf_loader_close(l, NULL))
                p = gdk_pixbuf_loader_get_pixbuf(l);
            if (p)
                g_object_ref(p);
            g_object_unref(l);
        }
        g_free(data);
    }
    W *img = gtk_image_new_from_pixbuf(p);
    if (p)
        g_object_unref(p);
    return img;
}
void clicked(W *w, gpointer data) {
    (void)data;
    char *s = g_strdup(g_object_get_data(G_OBJECT(w), "key"));
    action(s);
    g_free(s);
}
W *button(W *p, Str s, Str key, Str cls, Str image) {
    W *b = style(gtk_button_new(), cls);
    W *h = box(true, 9);
    if (image)
        add(h, icon(image, 18, eq(cls, "nav") || eq(cls, "hot")), false);
    if (*s)
        line(h, s, "");
    if (!eq(cls, "nav"))
        gtk_widget_set_halign(h, GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(b), h);
    g_object_set_data_full(G_OBJECT(b), "key", g_strdup(key), g_free);
    g_signal_connect(b, "clicked", G_CALLBACK(clicked), NULL);
    if (p)
        add(p, b, false);
    return b;
}
static gboolean dismiss(gpointer data) {
    (void)data;
    gtk_widget_hide(ui.toast);
    toast_timer = 0;
    return G_SOURCE_REMOVE;
}
void notice(Str s) {
    gtk_label_set_text(GTK_LABEL(ui.toast), s);
    gtk_widget_show(ui.toast);
    if (toast_timer)
        g_source_remove(toast_timer);
    toast_timer = g_timeout_add(4800, dismiss, NULL);
}
W *dialog(Str title, Str ok, W **body) {
    ui.dialogs++;
    W *d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(ui.window), GTK_DIALOG_MODAL, "Quay lại",
                                       GTK_RESPONSE_CANCEL, ok, GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(d), 435, -1);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    style(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), GTK_RESPONSE_OK), "hot");
    *body = add(gtk_dialog_get_content_area(GTK_DIALOG(d)), pad(box(false, 13), 20), false);
    line(*body, title, "heading");
    return d;
}
bool run(W *d) {
    gtk_widget_show_all(d);
    return gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
}
void done(W *d) {
    gtk_widget_destroy(d);
    ui.dialogs--;
}
bool confirm(Str msg) {
    W *b, *d = dialog("Xác nhận", "Đồng ý", &b);
    wrap(b, msg, "detail");
    bool yes = run(d);
    done(d);
    return yes;
}
W *combo(W *p, Str *items, int count, int selected) {
    W *c = gtk_combo_box_text_new();
    for (int i = 0; i < count; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(c), items[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), selected);
    if (p)
        add(p, c, false);
    return c;
}
int selected(W *w) { return gtk_combo_box_get_active(GTK_COMBO_BOX(w)); }
Int numeric(W *w) {
    Str s = value(w);
    if (!*s)
        return 0;
    if (s[strspn(s, "0123456789")] || strlen(s) > 17)
        return -1;
    return g_ascii_strtoll(s, NULL, 10);
}

void receive_image(Str id, Str jpeg) {
    gsize len;
    guchar *data = g_base64_decode(jpeg, &len);
    GdkPixbufLoader *l = gdk_pixbuf_loader_new_with_type("jpeg", NULL);
    if (l) {
        gdk_pixbuf_loader_write(l, data, len, NULL);
        if (gdk_pixbuf_loader_close(l, NULL)) {
            GdkPixbuf *p = gdk_pixbuf_loader_get_pixbuf(l);
            if (p)
                g_hash_table_replace(ui.images, g_strdup(fmt("@%s", id)), g_object_ref(p));
        }
        g_object_unref(l);
    }
    g_free(data);
    ui.dirty = true;
}
typedef struct {
    GdkPixbuf *pix;
    bool hero, plain;
} Photo;
static void release_photo(gpointer data) {
    Photo *p = data;
    if (p->pix)
        g_object_unref(p->pix);
    g_free(p);
}
static gboolean draw_photo(W *w, cairo_t *cr, gpointer data) {
    Photo *p = data;
    double width = gtk_widget_get_allocated_width(w), height = gtk_widget_get_allocated_height(w);
    double radius = 16, x = p->hero ? width * .35 : 0, y = height + (p->hero || p->plain ? 0 : radius);
    cairo_arc(cr, width - radius, radius, radius, -G_PI_2, 0);
    cairo_arc(cr, width - radius, y - radius, radius, 0, G_PI_2);
    cairo_arc(cr, radius, y - radius, radius, G_PI_2, G_PI);
    cairo_arc(cr, radius, radius, radius, G_PI, 3 * G_PI_2);
    cairo_close_path(cr);
    cairo_clip(cr);
    cairo_set_source_rgb(cr, .94, .935, .928);
    cairo_paint(cr);
    if (p->pix) {
        double iw = gdk_pixbuf_get_width(p->pix), ih = gdk_pixbuf_get_height(p->pix);
        double scale = fmax((width - x) / iw, height / ih);
        cairo_save(cr);
        cairo_rectangle(cr, x, 0, width - x, height);
        cairo_clip(cr);
        cairo_translate(cr, x + (width - x - iw * scale) / 2, (height - ih * scale) / 2);
        cairo_scale(cr, scale, scale);
        gdk_cairo_set_source_pixbuf(cr, p->pix, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
    }
    if (p->hero) {
        cairo_pattern_t *g = cairo_pattern_create_linear(0, 0, width, 0);
        cairo_pattern_add_color_stop_rgb(g, .36, .94, .935, .928);
        cairo_pattern_add_color_stop_rgba(g, .47, .94, .935, .928, .93);
        cairo_pattern_add_color_stop_rgba(g, .70, .94, .935, .928, 0);
        cairo_set_source(cr, g);
        cairo_paint(cr);
        cairo_pattern_destroy(g);
    }
    return FALSE;
}
static gboolean photo_click(W *w, GdkEventButton *ev, gpointer data) {
    (void)w;
    if (ev->button == 1)
        client_action("open", data);
    return TRUE;
}
W *photo(W *p, J *r, int height, bool hero, bool plain) {
    Str img = text(r, "img");
    if (!g_hash_table_contains(ui.images, img)) {
        if (img[0] == '@') {
            client_action("image", text(r, "id"));
            g_hash_table_insert(ui.images, g_strdup(img),
                                gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 1, 1));
            gdk_pixbuf_fill(g_hash_table_lookup(ui.images, img), 0);
        } else {
            GdkPixbuf *pic = gdk_pixbuf_new_from_file(fmt("assets/%s.jpg", img), NULL);
            if (pic)
                g_hash_table_insert(ui.images, g_strdup(img), pic);
        }
    }
    W *overlay = add(p, gtk_overlay_new(), false);
    W *canvas = gtk_drawing_area_new();
    gtk_widget_set_size_request(canvas, 1, height);
    Photo *data = g_new0(Photo, 1);
    data->hero = hero;
    data->plain = plain;
    data->pix = g_hash_table_lookup(ui.images, img);
    if (data->pix)
        g_object_ref(data->pix);
    g_object_set_data_full(G_OBJECT(canvas), "photo", data, release_photo);
    g_signal_connect(canvas, "draw", G_CALLBACK(draw_photo), data);
    if (!plain) {
        gtk_widget_add_events(canvas, GDK_BUTTON_RELEASE_MASK);
        char *id = g_strdup(text(r, "id"));
        g_object_set_data_full(G_OBJECT(canvas), "id", id, g_free);
        g_signal_connect(canvas, "button-release-event", G_CALLBACK(photo_click), id);
    }
    gtk_container_add(GTK_CONTAINER(overlay), canvas);
    W *b = pad(box(false, hero ? 8 : 3), hero ? 24 : 13);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), b);
    return b;
}
static Str duration(Int end) {
    Int s = MAX(0, (end - clock_ms() + 999) / 1000);
    return fmt("%02lld : %02lld : %02lld", s / 3600, s / 60 % 60, s % 60);
}
W *timer(W *p, Int end, bool small) {
    W *l = line(p, duration(end), small ? "clock" : "price");
    Int *v = g_new(Int, 1);
    *v = end;
    g_object_set_data_full(G_OBJECT(l), "end", v, g_free);
    ui.timers = g_list_prepend(ui.timers, l);
    return l;
}
gboolean update_clocks(gpointer unused) {
    (void)unused;
    Int t = clock_ms();
    for (GList *it = ui.timers; it; it = it->next) {
        W *l = it->data;
        Int end = *(Int *)g_object_get_data(G_OBJECT(l), "end");
        gtk_label_set_text(GTK_LABEL(l), duration(end));
        if (end - t <= 15000)
            style(l, "warn");
    }
    if (ui.undo_button && t >= ui.undo_until)
        gtk_widget_hide(ui.undo_button);
    if (connected() && ui.previous) {
        J *r;
        size_t i;
        json_array_foreach(room_list(), i,
                           r) if (flag(r, "sub") && is(r, "state", "soon")) for (int mins = 60; mins > 0;
                                                                                 mins -= 30) {
            Int point = number(r, "start") - 60000 * mins;
            if (ui.previous < point && point <= t)
                notice(fmt("%s mở sau %d phút", text(r, "name"), mins));
        }
    }
    ui.previous = connected() ? t : 0;
    return G_SOURCE_CONTINUE;
}
void badge(W *p, J *r) {
    Str st = text(r, "state");
    W *l = line(p, fmt("●  %s", status(st)), eq(st, "live") ? "live" : eq(st, "soon") ? "soon" : "tag");
    gtk_widget_set_halign(l, GTK_ALIGN_START);
}
void metric(W *h, Str heading, Str val, Int end) {
    W *b = add(h, box(false, 4), false);
    line(b, heading, "muted");
    if (end)
        timer(b, end, false);
    else
        line(b, val, "price");
}
