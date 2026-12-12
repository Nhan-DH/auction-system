#include "net.h"
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <math.h>
#include <stdarg.h>
typedef GtkWidget W;
static W *window, *container, *toast, *scroll, *query_field, *amount, *undo_button;
static Stream server = {.fd = BAD};
static J *state, *me, *rooms;
static char host[64] = "127.0.0.1", page[20] = "home", filter[16] = "", search[256] = "", draft[32] = "";
static int port = 5050, rank_filter, dialogs;
static bool online, connecting, dirty = true;
static Int stamp, local_stamp, previous, next_try, next_ping, undo_until;
static guint toast_timer;
static GHashTable *images;
static Str ranks[] = {"Thường", "Vàng", "Bạch kim", "Kim cương"};
static Str status(Str s) {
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
static Str fmt(Str format, ...) {
    static char ring[32][1024];
    static unsigned next;
    char *p = ring[next++ % 32];
    va_list ap;
    va_start(ap, format);
    vsnprintf(p, 1024, format, ap);
    va_end(ap);
    return p;
}
static Str money(Int n) {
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
static Str date(Int ms) {
    GDateTime *d = g_date_time_new_from_unix_local(ms / 1000);
    if (!d)
        return "—";
    char *s = g_date_time_format(d, "%d/%m/%Y  %H:%M:%S");
    Str out = fmt("%s", s);
    g_free(s);
    g_date_time_unref(d);
    return out;
}
static Int mono(void) { return g_get_monotonic_time() / 1000; }
static Int clock_ms(void) { return stamp + mono() - local_stamp; }
static Str current(void) { return text(me, "name"); }
static bool admin(void) { return eq(current(), "admin"); }
static Str view(void) { return text(state, "view"); }
static J *room(void) {
    size_t i;
    J *r;
    json_array_foreach(rooms, i, r) if (is(r, "id", view())) return r;
    return NULL;
}
static void action(Str key);
static void refresh(void);
static W *style(W *w, Str cls) {
    if (cls && *cls)
        gtk_style_context_add_class(gtk_widget_get_style_context(w), cls);
    return w;
}
static W *box(bool horizontal, int gap) {
    return gtk_box_new(horizontal ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL, gap);
}
static W *add(W *p, W *w, bool expand) {
    gtk_box_pack_start(GTK_BOX(p), w, expand, TRUE, 0);
    return w;
}
static W *row(W *p, int gap) { return add(p, box(true, gap), false); }
static W *pad(W *w, int px) {
    gtk_container_set_border_width(GTK_CONTAINER(w), px);
    return w;
}
static W *panel(W *p, bool fill) {
    W *w = style(box(false, 13), "panel");
    gtk_widget_set_valign(w, GTK_ALIGN_START);
    add(p, w, fill);
    return add(w, pad(box(false, 13), 19), false);
}
static void gap(W *p) { add(p, box(false, 0), true); }
static W *label(Str s, Str cls) {
    W *l = style(gtk_label_new(s), cls);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
    return l;
}
static W *line(W *p, Str s, Str cls) { return add(p, label(s, cls), false); }
static W *wrap(W *p, Str s, Str cls) {
    W *l = line(p, s, cls);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 35);
    return l;
}
static W *entry(Str hint, Str value) {
    W *w = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(w), hint);
    gtk_entry_set_text(GTK_ENTRY(w), value);
    return w;
}
static Str value(W *w) { return gtk_entry_get_text(GTK_ENTRY(w)); }
static W *icon(Str name, int size, bool light) {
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
static void clicked(W *w, gpointer data) {
    (void)data;
    char *s = g_strdup(g_object_get_data(G_OBJECT(w), "key"));
    action(s);
    g_free(s);
}
static W *button(W *p, Str s, Str key, Str cls, Str image) {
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
    gtk_widget_hide(toast);
    toast_timer = 0;
    return G_SOURCE_REMOVE;
}
static void notice(Str s) {
    gtk_label_set_text(GTK_LABEL(toast), s);
    gtk_widget_show(toast);
    if (toast_timer)
        g_source_remove(toast_timer);
    toast_timer = g_timeout_add(4800, dismiss, NULL);
}
static void request(J *d) {
    if (online)
        enqueue(&server, d);
    else
        notice("Chưa kết nối đến máy chủ");
    json_decref(d);
}
static void op(Str name, Str id) { request(json_pack("{s:s,s:s}", "op", name, "id", id)); }
static void disconnect_server(void) {
    discard(&server);
    connecting = online = false;
    dirty = true;
    previous = 0;
    next_try = mono() + 2000;
    if (state) {
        json_decref(state);
        state = me = rooms = NULL;
    }
    g_hash_table_remove_all(images);
    draft[0] = 0;
    strcpy(page, "home");
}
static void dial(void) {
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    next_try = mono() + 2500;
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1)
        return;
    Socket fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == BAD)
        return;
    if (!nonblocking(fd) || (connect(fd, (struct sockaddr *)&a, sizeof a) && !would_block())) {
        closesocket(fd);
        return;
    }
    server = (Stream){.fd = fd, .last = now_ms()};
    connecting = true;
}
static void incoming(Stream *s, J *d) {
    (void)s;
    if (is(d, "type", "error")) {
        notice(text(d, "text"));
        return;
    }
    if (is(d, "type", "image")) {
        gsize len;
        guchar *data = g_base64_decode(text(d, "jpeg"), &len);
        GdkPixbufLoader *l = gdk_pixbuf_loader_new_with_type("jpeg", NULL);
        if (l) {
            gdk_pixbuf_loader_write(l, data, len, NULL);
            if (gdk_pixbuf_loader_close(l, NULL)) {
                GdkPixbuf *p = gdk_pixbuf_loader_get_pixbuf(l);
                if (p)
                    g_hash_table_replace(images, g_strdup(fmt("@%s", text(d, "id"))), g_object_ref(p));
            }
            g_object_unref(l);
        }
        g_free(data);
        dirty = true;
        return;
    }
    stamp = number(d, "now");
    local_stamp = mono();
    if (is(d, "type", "pong"))
        return;
    if (!is(d, "type", "state"))
        return;
    if (!is(d, "view", view()) || !is(get(d, "me"), "name", current())) {
        draft[0] = 0;
        if (scroll)
            gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)),
                                     0);
    }
    json_decref(state);
    state = json_incref(d);
    me = get(state, "me");
    rooms = get(state, "rooms");
    if (!*current())
        strcpy(page, "home");
    online = dirty = true;
    size_t i;
    J *v;
    GString *msg = g_string_new(NULL);
    json_array_foreach(get(d, "notes"), i, v) {
        if (i)
            g_string_append_c(msg, '\n');
        g_string_append(msg, json_string_value(v));
    }
    if (msg->len)
        notice(msg->str);
    g_string_free(msg, TRUE);
}
// Nonblocking TCP polling shares the GTK event loop. A modal dialog defers widget rebuilds only.
static gboolean network(gpointer data) {
    (void)data;
    if (server.fd == BAD) {
        if (mono() >= next_try)
            dial();
    } else {
        Watch w = {server.fd, POLLIN | ((connecting || server.out.size) ? POLLOUT : 0), 0};
        int count = poll(&w, 1, 0);
        if (count < 0 && !would_block())
            server.failed = true;
        if (w.revents & (POLLERR | POLLHUP | POLLNVAL))
            server.failed = true;
        if (!server.failed && connecting && (w.revents & POLLOUT)) {
            int error = 0;
#ifdef _WIN32
            int len = sizeof error;
#else
            socklen_t len = sizeof error;
#endif
            if (getsockopt(server.fd, SOL_SOCKET, SO_ERROR, (void *)&error, &len) || error)
                server.failed = true;
            connecting = false;
            next_ping = mono() + 9000;
        }
        if (!server.failed && (w.revents & POLLIN))
            receive_stream(&server, 16777216, incoming);
        if (online && mono() >= next_ping) {
            op("ping", "");
            next_ping = mono() + 9000;
        }
        if (!server.failed && (w.revents & POLLOUT))
            flush_stream(&server);
        if (server.failed || now_ms() - server.last > 30000) {
            if (online)
                notice("Mất kết nối. Hãy đăng nhập lại khi máy chủ sẵn sàng.");
            disconnect_server();
        }
    }
    if (dirty && !dialogs)
        refresh();
    return G_SOURCE_CONTINUE;
}
static W *dialog(Str title, Str ok, W **body) {
    dialogs++;
    W *d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(window), GTK_DIALOG_MODAL, "Quay lại",
                                       GTK_RESPONSE_CANCEL, ok, GTK_RESPONSE_OK, NULL);
    gtk_window_set_default_size(GTK_WINDOW(d), 435, -1);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    style(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), GTK_RESPONSE_OK), "hot");
    *body = add(gtk_dialog_get_content_area(GTK_DIALOG(d)), pad(box(false, 13), 20), false);
    line(*body, title, "heading");
    return d;
}
static bool run(W *d) {
    gtk_widget_show_all(d);
    return gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
}
static void done(W *d) {
    gtk_widget_destroy(d);
    dialogs--;
}
static bool confirm(Str msg) {
    W *b, *d = dialog("Xác nhận", "Đồng ý", &b);
    wrap(b, msg, "detail");
    bool yes = run(d);
    done(d);
    return yes;
}
static void login(bool reg) {
    W *b, *d = dialog(reg ? "Tạo tài khoản" : "Đăng nhập", reg ? "Đăng ký" : "Đăng nhập", &b);
    W *n = add(b, entry("Tên đăng nhập", ""), false),
      *p = add(b, entry("Mật khẩu · ít nhất 6 ký tự", ""), false);
    gtk_entry_set_visibility(GTK_ENTRY(p), false);
    gtk_entry_set_activates_default(GTK_ENTRY(p), true);
    W *mail = NULL, *phone = NULL;
    if (reg) {
        mail = add(b, entry("Email", ""), false);
        phone = add(b, entry("Số điện thoại", ""), false);
    }
    if (run(d)) {
        J *j = json_pack("{s:s,s:s,s:s}", "op", reg ? "register" : "login", "user", value(n), "pass",
                         value(p));
        if (reg) {
            setstr(j, "email", value(mail));
            setstr(j, "phone", value(phone));
        }
        request(j);
    }
    done(d);
}
static void settings(void) {
    W *b, *d = dialog("Máy chủ TCP", "Kết nối", &b);
    W *ip = add(b, entry("IPv4", host), false);
    W *p = add(b, gtk_spin_button_new_with_range(1, 65535, 1), false);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(p), port);
    if (run(d)) {
        struct in_addr addr;
        if (inet_pton(AF_INET, value(ip), &addr) != 1)
            notice("Vui lòng nhập địa chỉ IPv4");
        else {
            g_strlcpy(host, value(ip), sizeof host);
            port = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p));
            disconnect_server();
            next_try = 0;
        }
    }
    done(d);
}
static W *combo(W *p, Str *items, int count, int selected) {
    W *c = gtk_combo_box_text_new();
    for (int i = 0; i < count; i++)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(c), items[i]);
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), selected);
    if (p)
        add(p, c, false);
    return c;
}
static int selected(W *w) { return gtk_combo_box_get_active(GTK_COMBO_BOX(w)); }
static Int numeric(W *w) {
    Str s = value(w);
    if (!*s)
        return 0;
    if (s[strspn(s, "0123456789")] || strlen(s) > 17)
        return -1;
    return g_ascii_strtoll(s, NULL, 10);
}
static void create_room(void) {
    W *b, *d = dialog("Tạo phiên đấu giá", "Tạo phiên", &b);
    W *f[10];
    Str keys[] = {"name", "code", "origin", "info", "rules", "price", "step", "buy", "pct", "minutes"};
    Str hints[] = {"Tên sản phẩm",
                   "Mã sản phẩm",
                   "Xuất xứ",
                   "Tình trạng",
                   "Quy định riêng (tùy chọn)",
                   "Giá khởi điểm",
                   "Bước giá ≥ 10%",
                   "Mua ngay 5–10 lần (tùy chọn)",
                   "Cọc 20–30%",
                   "Thời lượng (phút)"};
    Str defaults[] = {"", "", "", "", "", "1000000", "100000", "", "25", "60"};
    W *h = NULL;
    for (int i = 0; i < 10; i++) {
        if (i % 2 == 0) {
            h = row(b, 14);
            gtk_box_set_homogeneous(GTK_BOX(h), TRUE);
        }
        W *col = add(h, box(false, 4), true);
        line(col, hints[i], "muted");
        f[i] = add(col, entry(hints[i], defaults[i]), false);
    }
    h = row(b, 12);
    W *tierbox = combo(h, ranks, 4, 0);
    GDateTime *dt = g_date_time_new_from_unix_local(clock_ms() / 1000 + 180);
    char *def = g_date_time_format(dt, "%Y-%m-%d %H:%M:%S");
    g_date_time_unref(dt);
    W *start = add(h, entry("YYYY-MM-DD HH:MM:SS", def), true);
    g_free(def);
    line(b, "Hạng tối thiểu và giờ mở theo giờ địa phương", "muted");
    h = row(b, 12);
    Str names[] = {"Đồng hồ trắng", "Đồng hồ thép", "Máy ảnh", "Tai nghe", "Giày", "Đĩa than"};
    Str codes[] = {"watch", "hero", "camera", "headphones", "shoe", "vinyl"};
    W *image = combo(h, names, 6, 0);
    W *chooser =
        add(h, gtk_file_chooser_button_new("Hoặc chọn ảnh riêng", GTK_FILE_CHOOSER_ACTION_OPEN), true);
    W *err = line(b, "", "muted");
    while (run(d)) {
        int y, m, day, hour, min, sec = 0;
        if (sscanf(value(start), "%d-%d-%d %d:%d:%d", &y, &m, &day, &hour, &min, &sec) < 5) {
            gtk_label_set_text(GTK_LABEL(err), "Nhập năm-tháng-ngày giờ:phút:giây");
            continue;
        }
        dt = g_date_time_new_local(y, m, day, hour, min, sec);
        Int ms = dt ? g_date_time_to_unix(dt) * 1000 : 0;
        if (dt)
            g_date_time_unref(dt);
        if (ms <= clock_ms() || !*value(f[0]) || !*value(f[1]) || !*value(f[2]) || !*value(f[3])) {
            gtk_label_set_text(GTK_LABEL(err), "Điền đủ thông tin và chọn thời điểm trong tương lai.");
            continue;
        }
        J *j = json_pack("{s:s,s:i,s:s}", "op", "create", "tier", selected(tierbox), "img",
                         codes[selected(image)]);
        setnum(j, "start", ms);
        for (int i = 0; i < 10; i++) {
            if (i < 5)
                setstr(j, keys[i], value(f[i]));
            else
                setnum(j, keys[i], numeric(f[i]));
        }
        char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
        if (path) {
            GdkPixbuf *p = gdk_pixbuf_new_from_file_at_scale(path, 850, 650, TRUE, NULL);
            g_free(path);
            char *data = NULL;
            gsize len = 0;
            bool ok = p &&
                      gdk_pixbuf_save_to_buffer(p, &data, &len, "jpeg", NULL, "quality", "80", NULL) &&
                      len <= 384000;
            if (p)
                g_object_unref(p);
            if (!ok) {
                g_free(data);
                json_decref(j);
                gtk_label_set_text(GTK_LABEL(err), "Hãy chọn ảnh JPEG hoặc PNG nhỏ hơn.");
                continue;
            }
            char *base64 = g_base64_encode((guchar *)data, len);
            setstr(j, "img", "upload");
            setstr(j, "jpeg", base64);
            g_free(base64);
            g_free(data);
        }
        request(j);
        break;
    }
    done(d);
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
        op("open", data);
    return TRUE;
}
static W *photo(W *p, J *r, int height, bool hero, bool plain) {
    Str img = text(r, "img");
    if (!g_hash_table_contains(images, img)) {
        if (img[0] == '@') {
            op("image", text(r, "id"));
            g_hash_table_insert(images, g_strdup(img),
                                gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 1, 1));
            gdk_pixbuf_fill(g_hash_table_lookup(images, img), 0);
        } else {
            GdkPixbuf *pic = gdk_pixbuf_new_from_file(fmt("assets/%s.jpg", img), NULL);
            if (pic)
                g_hash_table_insert(images, g_strdup(img), pic);
        }
    }
    W *overlay = add(p, gtk_overlay_new(), false);
    W *canvas = gtk_drawing_area_new();
    gtk_widget_set_size_request(canvas, 1, height);
    Photo *data = g_new0(Photo, 1);
    data->hero = hero;
    data->plain = plain;
    data->pix = g_hash_table_lookup(images, img);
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
static GList *timers;
static W *timer(W *p, Int end, bool small) {
    W *l = line(p, duration(end), small ? "clock" : "price");
    Int *v = g_new(Int, 1);
    *v = end;
    g_object_set_data_full(G_OBJECT(l), "end", v, g_free);
    timers = g_list_prepend(timers, l);
    return l;
}
static gboolean update_clocks(gpointer unused) {
    (void)unused;
    Int t = clock_ms();
    for (GList *it = timers; it; it = it->next) {
        W *l = it->data;
        Int end = *(Int *)g_object_get_data(G_OBJECT(l), "end");
        gtk_label_set_text(GTK_LABEL(l), duration(end));
        if (end - t <= 15000)
            style(l, "warn");
    }
    if (undo_button && t >= undo_until)
        gtk_widget_hide(undo_button);
    if (online && previous) {
        J *r;
        size_t i;
        json_array_foreach(rooms, i, r) if (flag(r, "sub") && is(r, "state", "soon")) for (int mins = 60;
                                                                                           mins > 0;
                                                                                           mins -= 30) {
            Int point = number(r, "start") - 60000 * mins;
            if (previous < point && point <= t)
                notice(fmt("%s mở sau %d phút", text(r, "name"), mins));
        }
    }
    previous = online ? t : 0;
    return G_SOURCE_CONTINUE;
}
static void badge(W *p, J *r) {
    Str st = text(r, "state");
    W *l = line(p, fmt("●  %s", status(st)), eq(st, "live") ? "live" : eq(st, "soon") ? "soon" : "tag");
    gtk_widget_set_halign(l, GTK_ALIGN_START);
}
static void metric(W *h, Str heading, Str val, Int end) {
    W *b = add(h, box(false, 4), false);
    line(b, heading, "muted");
    if (end)
        timer(b, end, false);
    else
        line(b, val, "price");
}
static void hero(W *l, J *r) {
    W *b = photo(l, r, 255, true, false);
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(b, GTK_ALIGN_START);
    line(b, "✦   PHIÊN NỔI BẬT", "accent");
    line(b, text(r, "name"), "heroTitle");
    W *h = row(b, 31);
    metric(h, *text(r, "leader") ? "Giá hiện tại" : "Giá khởi điểm", money(number(r, "value")), 0);
    metric(h, "Kết thúc sau", NULL, number(r, "end"));
    W *btn = button(b, "Vào phòng đấu giá", fmt("open:%s", text(r, "id")), "hot", "ArrowUpRight");
    gtk_widget_set_halign(btn, GTK_ALIGN_START);
    gtk_widget_set_margin_top(btn, 8);
}
static W *card(J *r) {
    W *w = style(box(false, 0), "panel");
    W *b = photo(w, r, 169, false, false);
    badge(b, r);
    gap(b);
    Str st = text(r, "state"), winner = text(r, "winner");
    bool live = eq(st, "live"), soon = eq(st, "soon");
    if (live || soon || eq(st, "wait")) {
        W *l = timer(b, number(r, live ? "end" : soon ? "start" : "deadline"), true);
        gtk_widget_set_halign(l, GTK_ALIGN_END);
    }
    W *details = add(w, pad(box(false, 7), 16), false);
    W *meta = line(details,
                   fmt("%s   /   %s%s", text(r, "code"), ranks[number(r, "tier")],
                       flag(r, "sub") ? "   ·   Đã đăng ký" : ""),
                   "muted");
    gtk_label_set_ellipsize(GTK_LABEL(meta), PANGO_ELLIPSIZE_END);
    W *name = line(details, text(r, "name"), "name");
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(name, text(r, "name"));
    W *h = row(details, 5);
    metric(h,
         *winner              ? "Giá chốt"
         : *text(r, "leader") ? "Giá hiện tại"
                              : "Giá khởi điểm",
         money(number(r, "value")), 0);
    gap(h);
    W *arrow = button(h, "", fmt("open:%s", text(r, "id")), "arrow", "ArrowUpRight");
    gtk_widget_set_valign(arrow, GTK_ALIGN_CENTER);
    Str sub = soon      ? fmt("Mở %s", date(number(r, "start")))
              : live    ? fmt("%lld lượt trả giá", number(r, "count"))
              : *winner ? fmt("Thắng: %s", winner)
                        : status(st);
    if (eq(page, "history") && *winner)
        sub = eq(winner, current()) ? "Bạn thắng" : "Bạn không thắng";
    W *info =
        line(details, *text(r, "paid") ? fmt("%s  ·  Cọc: %s", sub, text(r, "paid")) : sub, "muted");
    gtk_label_set_ellipsize(GTK_LABEL(info), PANGO_ELLIPSIZE_END);
    return w;
}
static void changed_query(W *w, gpointer data) {
    (void)data;
    g_strlcpy(search, value(w), sizeof search);
    dirty = true;
}
static void changed_tier(W *w, gpointer data) {
    (void)data;
    rank_filter = selected(w);
    dirty = true;
}
static bool matches(J *r, Str tab) {
    Str s = text(r, "state");
    return !*tab || eq(s, tab) ||
           (eq(tab, "done") && (eq(s, "empty") || eq(s, "lost") || eq(s, "cancel")));
}
static bool included(J *r) {
    if (eq(page, "watch") && (!flag(r, "sub") || (!is(r, "state", "soon") && !is(r, "state", "live"))))
        return false;
    if (eq(page, "history") && !*text(r, "paid"))
        return false;
    if (eq(page, "wins") && !is(r, "winner", current()))
        return false;
    if (rank_filter && number(r, "tier") != rank_filter - 1)
        return false;
    if (!*search)
        return true;
    char *full = g_utf8_casefold(fmt("%s %s", text(r, "name"), text(r, "code")), -1),
         *query = g_utf8_casefold(search, -1);
    bool ok = strstr(full, query) != NULL;
    g_free(full);
    g_free(query);
    return ok;
}
static void lobby(W *l) {
    size_t i;
    J *r, *featured = NULL;
    if (eq(page, "home") && !*search && !rank_filter && !*filter) {
        json_array_foreach(rooms, i, r) if (is(r, "state", "live") && is(r, "code", "AU-101") &&
                                            is(r, "img", "hero")) {
            featured = r;
            hero(l, r);
            break;
        }
    }
    W *h = row(l, 12);
    line(h, eq(page, "home") ? "Khám phá phiên đấu giá" : "Danh sách phiên", "heading");
    gap(h);
    query_field = add(h, entry("Tìm tên, mã sản phẩm", search), false);
    gtk_entry_set_max_length(GTK_ENTRY(query_field), 62);
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(query_field), GTK_ENTRY_ICON_PRIMARY,
                                      "edit-find-symbolic");
    g_signal_connect(query_field, "changed", G_CALLBACK(changed_query), NULL);
    Str opts[] = {"Tất cả hạng", "Thường", "Vàng", "Bạch kim", "Kim cương"};
    W *c = combo(h, opts, 5, rank_filter);
    g_signal_connect(c, "changed", G_CALLBACK(changed_tier), NULL);
    W *tabs = row(l, 4);
    Str keys[] = {"", "live", "soon", "wait", "done"};
    for (int k = 0; k < 5; k++) {
        int count = 0;
        json_array_foreach(rooms, i, r) if (included(r) && matches(r, keys[k])) count++;
        button(tabs, fmt("%s  %d", k ? status(keys[k]) : "Tất cả", count), fmt("tab:%s", keys[k]),
               eq(keys[k], filter) ? "chip" : "off", NULL);
    }
    W *g = add(l, gtk_grid_new(), false);
    gtk_grid_set_column_homogeneous(GTK_GRID(g), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(g), 17);
    gtk_grid_set_row_spacing(GTK_GRID(g), 17);
    int cols = gtk_widget_get_allocated_width(window) < 1140 ? 2 : 3, j = 0;
    json_array_foreach(rooms, i, r) if (r != featured && included(r) && matches(r, filter)) {
        gtk_grid_attach(GTK_GRID(g), card(r), j % cols, j / cols, 1, 1);
        j++;
    }
    if (!j && !featured)
        line(l, "Chưa có phiên phù hợp.", "detail");
}
static void changed_amount(W *w, gpointer data) {
    (void)data;
    g_strlcpy(draft, value(w), sizeof draft);
}
static bool waiting(void) {
    J *r;
    size_t i;
    json_array_foreach(rooms, i,
                       r) if (is(r, "state", "wait") && is(r, "winner", current())) return true;
    return false;
}
static void controls(W *l, J *r) {
    Str st = text(r, "state"), n = current();
    Int v = number(r, "value"), buy = number(r, "buy"), step = number(r, "step");
    if (eq(st, "wait") && is(r, "winner", n)) {
        line(l, "Bạn đã thắng!", "green");
        wrap(l, fmt("Còn thanh toán %s sau khi trừ cọc", money(v - number(r, "fee"))), "detail");
        button(l, "Xác nhận nhận giải", "accept", "hot", "Trophy");
        button(l, "Từ chối nhận giải", "reject", "", NULL);
        return;
    }
    if (!eq(st, "soon") && !eq(st, "live")) {
        wrap(l, *text(r, "winner") ? fmt("Người thắng: %s", text(r, "winner")) : "Không có người thắng",
             "name");
        return;
    }
    if (!*n) {
        button(l, "Đăng nhập để tham gia", "login", "hot", NULL);
        return;
    }
    if (admin()) {
        if (eq(st, "soon"))
            button(l, "Hủy phiên", "cancel", "", NULL);
        else
            line(l, "Quản trị viên · Chỉ theo dõi", "detail");
        return;
    }
    if (eq(st, "soon")) {
        if (flag(r, "eligible") || flag(r, "sub"))
            button(l, flag(r, "sub") ? "Hủy đăng ký nhắc lịch" : "Đăng ký nhắc lịch", "sub", "", "Bell");
        if (!flag(r, "eligible"))
            wrap(l, "Chưa đủ hạng hoặc đang bị khóa.", "detail");
        else if (!*text(r, "paid"))
            button(l, fmt("Nộp cọc %s", money(number(r, "fee"))), "pay", "hot", "Wallet");
        return;
    }
    if (!flag(r, "active")) {
        if (!flag(r, "eligible"))
            wrap(l, "Chỉ xem · Chưa đủ hạng hoặc đang bị khóa.", "detail");
        else if (!*text(r, "paid"))
            wrap(l, "Chỉ xem · Bạn cần nộp cọc trước giờ mở phiên.", "detail");
        else if (waiting())
            wrap(l, "Hãy xác nhận nhận giải trước khi tham gia.", "detail");
        else
            button(l, "Tham gia trả giá", fmt("open:%s", view()), "hot", "Gavel");
        return;
    }
    if (is(r, "leader", n)) {
        line(l, "Bạn đang dẫn đầu", "green");
        undo_until = MIN(number(r, "undoUntil"), number(r, "end") - 30000);
        if (undo_until > clock_ms())
            undo_button = button(l, "Hoàn tác lượt vừa đặt", "undo", "", NULL);
    } else {
        Int lo = v + (*text(r, "leader") ? step : 0);
        wrap(l, fmt("Từ %s đến %s", money(lo), money(v + 5 * step)), "detail");
        amount = add(l, entry("Số tiền (đồng)", *draft ? draft : fmt("%lld", lo)), false);
        gtk_entry_set_max_length(GTK_ENTRY(amount), 17);
        g_signal_connect(amount, "changed", G_CALLBACK(changed_amount), NULL);
        g_object_set_data(G_OBJECT(amount), "key", "bid");
        g_signal_connect(amount, "activate", G_CALLBACK(clicked), NULL);
        button(l, "Đặt giá", "bid", "hot", "Gavel");
    }
    if (buy > v)
        button(l, fmt("Mua ngay  ·  %s", money(buy)), "buy", "", NULL);
}
static void detail(W *l, J *r) {
    W *h = row(l, 18);
    gtk_box_set_homogeneous(GTK_BOX(h), TRUE);
    W *a = panel(h, true);
    photo(a, r, 282, false, true);
    line(a, "Thông tin sản phẩm", "heading");
    wrap(a, fmt("%s · %s", text(r, "info"), text(r, "origin")), "detail");
    if (*text(r, "rules"))
        wrap(a, text(r, "rules"), "detail");
    wrap(a, fmt("Mở %s  ·  %lld phút", date(number(r, "start")), number(r, "minutes")), "muted");
    wrap(a,
         fmt("Khởi điểm   %s\nBước giá   %s\nTiền cọc   %s (%lld%%)", money(number(r, "price")),
             money(number(r, "step")), money(number(r, "fee")), number(r, "pct")),
         "detail");
    if (*text(r, "paid"))
        line(a, fmt("Cọc · %s", text(r, "paid")), "green");
    W *b = panel(h, true), *head = row(b, 6);
    badge(head, r);
    gap(head);
    W *code = line(head, fmt("%s  /  %s", text(r, "code"), ranks[number(r, "tier")]), "muted");
    gtk_label_set_ellipsize(GTK_LABEL(code), PANGO_ELLIPSIZE_END);
    wrap(b, text(r, "name"), "title");
    W *stats = row(b, 16);
    metric(stats,
         *text(r, "winner")   ? "Giá chốt"
         : *text(r, "leader") ? "Giá hiện tại"
                              : "Giá khởi điểm",
         money(number(r, "value")), 0);
    gap(stats);
    bool soon = is(r, "state", "soon"), live = is(r, "state", "live");
    if (soon || live || is(r, "state", "wait"))
        metric(stats,
             soon   ? "Mở sau"
             : live ? "Kết thúc sau"
                    : "Hạn xác nhận",
             NULL,
             number(r, soon   ? "start"
                       : live ? "end"
                              : "deadline"));
    if (live)
        wrap(b,
             fmt("%s   /   Gia hạn %lld/5",
                 *text(r, "leader") ? fmt("Dẫn đầu · %s", text(r, "leader")) : "Chưa có lượt trả giá",
                 number(r, "ext")),
             "detail");
    controls(b, r);
    line(b, "Lịch sử trả giá", "name");
    line(b, fmt("%lld người đang xem", number(r, "online")), "muted");
    J *bids = get(r, "bids");
    for (size_t i = json_array_size(bids); i > 0; i--) {
        J *x = json_array_get(bids, i - 1);
        W *rh = row(b, 9);
        W *name = add(rh,
                      label(fmt("%s%s", text(x, "user"),
                                flag(x, "undo")  ? " · Đã hoàn tác"
                                : flag(x, "buy") ? " · Mua ngay"
                                                 : ""),
                            "detail"),
                      true);
        gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
        line(rh, date(number(x, "t")) + 12, "muted");
        line(rh, money(number(x, "v")), "detail");
    }
    if (admin()) {
        W *c = panel(l, false);
        line(c, "Nhật ký quản trị", "heading");
        J *logs = get(r, "logs");
        for (size_t i = json_array_size(logs); i > 0; i--) {
            J *x = json_array_get(logs, i - 1);
            wrap(c, fmt("%s    %s", date(number(x, "t")), text(x, "text")), "detail");
        }
    }
}
static void nav(W *l, Str title, Str key, Str image) {
    W *b = button(l, title, fmt("go:%s", key), "nav", image);
    if (eq(page, key))
        style(b, "selected");
}
static void sidebar(W *h) {
    W *w = add(h, box(false, 0), false);
    gtk_widget_set_name(w, "sidebar");
    gtk_widget_set_size_request(w, 209, -1);
    W *l = add(w, pad(box(false, 7), 15), true), *brand = row(l, 12);
    gtk_widget_set_margin_top(brand, 10);
    W *logo = style(pad(box(false, 0), 9), "logo");
    add(logo, icon("Gavel", 26, true), false);
    add(brand, logo, false);
    line(brand, "Aura", "brand");
    W *caption = line(l, "   KHÁM PHÁ", "caption");
    gtk_widget_set_margin_top(caption, 36);
    gtk_widget_set_margin_bottom(caption, 6);
    nav(l, "Sàn đấu giá", "home", "LayoutGrid");
    if (*current()) {
        if (admin()) {
            nav(l, "Tài khoản", "accounts", "Users");
            button(l, "Tạo phiên", "create", "nav", "Plus");
        } else {
            nav(l, "Nhắc lịch", "watch", "Bell");
            nav(l, "Lịch sử", "history", "History");
            nav(l, "Nhận giải", "wins", "Trophy");
        }
    }
    gap(l);
    button(l, "Máy chủ", "settings", "nav", "Cable");
    if (*current())
        button(l, "Đăng xuất", "logout", "nav", "LogOut");
    line(l, online ? "   ●  Đã kết nối" : "   ●  Đang kết nối", "connected");
    line(l, fmt("    %s:%d", host, port), "address");
}
static void header(W *l) {
    W *h = row(l, 10);
    Str title = eq(page, "accounts")  ? "Quản lý tài khoản"
                : eq(page, "history") ? "Lịch sử của tôi"
                : eq(page, "watch")   ? "Lịch nhắc của tôi"
                : eq(page, "wins")    ? "Nhận giải"
                                      : "Sàn đấu giá";
    if (*view())
        button(h, "Rời phòng", "leave", "", "ArrowLeft");
    else
        line(h, title, "title");
    gap(h);
    if (!*current()) {
        button(h, "Đăng nhập", "login", "off", NULL);
        button(h, "Đăng ký", "register", "hot", NULL);
    } else {
        if (admin())
            button(h, "Tạo phiên", "create", "hot", "Plus");
        else
            line(h, fmt("%s  ·  %lld điểm", ranks[number(me, "rank")], number(me, "points")), "tag");
        button(h, current(), "profile", "", "CircleUserRound");
    }
    if (number(me, "lock"))
        line(l, fmt("Khóa đấu giá đến %s", date(number(me, "lock"))), "live");
    J *r;
    size_t i;
    json_array_foreach(rooms, i, r) if (is(r, "state", "wait") && is(r, "winner", current()) &&
                                        !is(r, "id", view())) {
        W *a = row(l, 14);
        wrap(a, fmt("Bạn thắng %s", text(r, "name")), "green");
        gap(a);
        timer(a, number(r, "deadline"), false);
        button(a, "Nhận giải", fmt("open:%s", text(r, "id")), "hot", "Trophy");
    }
}
static void accounts(W *l) {
    size_t i;
    J *u;
    json_array_foreach(get(state, "accounts"), i, u) {
        W *h = row(panel(l, false), 14);
        line(h, text(u, "name"), "name");
        gap(h);
        line(h, is(u, "name", "admin") ? "Quản trị viên" : ranks[number(u, "rank")], "tag");
        line(h, fmt("%lld điểm  ·  %lld/2 vi phạm", number(u, "points"), number(u, "bad")), "detail");
        line(h, number(u, "lock") ? fmt("Khóa tới %s", date(number(u, "lock"))) : "Hoạt động", "muted");
    }
}
static double ypos;
static gboolean restore_scroll(gpointer unused) {
    (void)unused;
    if (scroll)
        gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)), ypos);
    return G_SOURCE_REMOVE;
}
static void refresh(void) {
    dirty = false;
    bool search_focus = query_field && gtk_widget_has_focus(query_field),
         amount_focus = amount && gtk_widget_has_focus(amount);
    int pos = search_focus   ? gtk_editable_get_position(GTK_EDITABLE(query_field))
              : amount_focus ? gtk_editable_get_position(GTK_EDITABLE(amount))
                             : 0;
    ypos =
        scroll
            ? gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)))
            : 0;
    g_list_free(timers);
    timers = NULL;
    undo_button = amount = query_field = scroll = NULL;
    GList *old = gtk_container_get_children(GTK_CONTAINER(container));
    for (GList *i = old; i; i = i->next)
        gtk_widget_destroy(i->data);
    g_list_free(old);
    sidebar(container);
    scroll = add(container, gtk_scrolled_window_new(NULL, NULL), true);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    W *l = pad(box(false, 17), 26);
    gtk_container_add(GTK_CONTAINER(scroll), l);
    if (!online) {
        gap(l);
        line(l, "Kết nối đến máy chủ Aura", "title");
        wrap(l, "Khởi động aura_server hoặc nhập địa chỉ IPv4 của máy chủ trong mạng LAN.", "detail");
        W *h = row(l, 8);
        button(h, "Cấu hình kết nối", "settings", "hot", "Cable");
        gap(l);
    } else {
        header(l);
        if (room())
            detail(l, room());
        else if (eq(page, "accounts") && admin())
            accounts(l);
        else
            lobby(l);
    }
    gtk_widget_show_all(container);
    W *focus = search_focus ? query_field : amount_focus ? amount : NULL;
    if (focus) {
        gtk_widget_grab_focus(focus);
        gtk_editable_set_position(GTK_EDITABLE(focus), pos);
    }
    g_idle_add(restore_scroll, NULL);
    update_clocks(NULL);
}
static void action(Str key) {
    if (eq(key, "settings")) {
        settings();
        return;
    }
    if (eq(key, "login") || eq(key, "register")) {
        login(eq(key, "register"));
        return;
    }
    if (eq(key, "create")) {
        create_room();
        return;
    }
    if (eq(key, "profile")) {
        W *b, *d = dialog(current(), "Đóng", &b);
        line(b, admin() ? "Quản trị viên" : ranks[number(me, "rank")], "heading");
        line(b, fmt("%lld điểm tích lũy  ·  %lld/2 vi phạm", number(me, "points"), number(me, "bad")),
             "detail");
        run(d);
        done(d);
        return;
    }
    if (g_str_has_prefix(key, "go:")) {
        g_strlcpy(page, key + 3, sizeof page);
        filter[0] = search[0] = draft[0] = 0;
        rank_filter = 0;
        if (*view())
            op("leave", view());
        else
            dirty = true;
        return;
    }
    if (g_str_has_prefix(key, "tab:")) {
        g_strlcpy(filter, key + 4, sizeof filter);
        dirty = true;
        return;
    }
    if (g_str_has_prefix(key, "open:")) {
        op("open", key + 5);
        return;
    }
    char id[32];
    g_strlcpy(id, view(), sizeof id);
    J *r = room();
    if (eq(key, "logout") || eq(key, "leave")) {
        draft[0] = 0;
        op(key, id);
        return;
    }
    if (!r)
        return;
    if (eq(key, "bid") && amount) {
        Int v = numeric(amount), step = number(r, "step"), price = number(r, "value"),
            lo = price + (*text(r, "leader") ? step : 0);
        if (v < lo || v > price + 5 * step) {
            notice("Giá nằm ngoài khoảng cho phép");
            return;
        }
        if (v >= lo + 3 * step && !confirm(fmt("Xác nhận nhảy giá lên %s?", money(v))))
            return;
        draft[0] = 0;
        request(json_pack("{s:s,s:s,s:I}", "op", "bid", "id", id, "v", (json_int_t)v));
        return;
    }
    if (eq(key, "buy") && !confirm(fmt("Mua ngay với giá %s?", money(number(r, "buy")))))
        return;
    if (eq(key, "pay") &&
        !confirm(
            fmt("Mô phỏng nộp cọc %s. Không được rút trước khi phiên kết thúc. Xác nhận đã thanh toán?",
                money(number(r, "fee")))))
        return;
    if (eq(key, "cancel") && !confirm("Hủy phiên và hoàn tất cả tiền cọc?"))
        return;
    if (eq(key, "reject") &&
        !confirm("Bạn sẽ mất cọc, nhận 1 vi phạm và bị khóa đấu giá 24 giờ. Tiếp tục?"))
        return;
    op(key, id);
}
static void resized(W *w, GtkAllocation *size, gpointer unused) {
    (void)w;
    (void)unused;
    static int last = 0;
    int columns = size->width >= 1140 ? 3 : 2;
    if (columns != last) {
        last = columns;
        dirty = true;
    }
}
static void unref_pixbuf(gpointer p) { g_object_unref(p); }
static void setup_ui(void) {
    images = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, unref_pixbuf);
    GtkCssProvider *css = gtk_css_provider_new();
    GError *err = NULL;
    if (!gtk_css_provider_load_from_path(css, "assets/style.css", &err)) {
        g_printerr("%s\n", err->message);
        g_error_free(err);
    }
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Aura · Đấu giá trực tuyến");
    gtk_window_set_default_size(GTK_WINDOW(window), 1280, 860);
    gtk_widget_set_size_request(window, 970, 620);
    g_signal_connect(window, "size-allocate", G_CALLBACK(resized), NULL);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    W *overlay = gtk_overlay_new();
    gtk_container_add(GTK_CONTAINER(window), overlay);
    container = box(true, 0);
    gtk_container_add(GTK_CONTAINER(overlay), container);
    toast = label("", "");
    gtk_widget_set_name(toast, "toast");
    gtk_label_set_max_width_chars(GTK_LABEL(toast), 65);
    gtk_label_set_line_wrap(GTK_LABEL(toast), TRUE);
    gtk_widget_set_halign(toast, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(toast, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(toast, 26);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), toast);
    gtk_widget_set_no_show_all(toast, true);
    gtk_widget_show_all(window);
    g_timeout_add(30, network, NULL);
    g_timeout_add(200, update_clocks, NULL);
}
#ifndef AURA_TEST
int main(int argc, char **argv) {
    if (!start_net())
        return 1;
    gtk_init(&argc, &argv);
    if (argc > 1)
        g_strlcpy(host, argv[1], sizeof host);
    if (argc > 2)
        port = atoi(argv[2]);
    if (port < 1 || port > 65535)
        return 1;
    if (!g_file_test("assets/style.css", G_FILE_TEST_EXISTS)) {
        char *dir = g_path_get_dirname(argv[0]);
        g_chdir(dir);
        g_free(dir);
    }
    setup_ui();
    gtk_main();
    discard(&server);
    json_decref(state);
    g_list_free(timers);
    g_hash_table_unref(images);
    return 0;
}
#endif
