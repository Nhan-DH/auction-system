#include "ui.h"
UI ui = {.page = "home", .dirty = true};

static void settings(void) {
    W *b, *d = dialog("Máy chủ TCP", "Kết nối", &b);
    W *ip = add(b, entry("IPv4", client_host()), false);
    W *p = add(b, gtk_spin_button_new_with_range(1, 65535, 1), false);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(p), client_port());
    if (run(d) && !client_configure(value(ip), gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(p))))
        notice("Vui lòng nhập địa chỉ IPv4");
    done(d);
}
static void state_changed(bool reset) {
    ui.dirty = true;
    if (!connected()) {
        ui.previous = 0;
        g_hash_table_remove_all(ui.images);
    }
    if (!*current())
        strcpy(ui.page, "home");
    if (reset) {
        ui.draft[0] = 0;
        if (ui.scroll)
            gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(ui.scroll)),
                                     0);
    }
}
static void nav(W *l, Str title, Str key, Str image) {
    W *b = button(l, title, fmt("go:%s", key), "nav", image);
    if (eq(ui.page, key))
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
    line(l, connected() ? "   ●  Đã kết nối" : "   ●  Đang kết nối", "connected");
    line(l, fmt("    %s:%d", client_host(), client_port()), "address");
}
static void header(W *l) {
    W *h = row(l, 10);
    Str title = eq(ui.page, "accounts")  ? "Quản lý tài khoản"
                : eq(ui.page, "history") ? "Lịch sử của tôi"
                : eq(ui.page, "watch")   ? "Lịch nhắc của tôi"
                : eq(ui.page, "wins")    ? "Nhận giải"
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
            line(h,
                 fmt("%s  ·  %lld điểm", ranks[number(my_profile(), "rank")],
                     number(my_profile(), "points")),
                 "tag");
        button(h, current(), "profile", "", "CircleUserRound");
    }
    if (number(my_profile(), "lock"))
        line(l, fmt("Khóa đấu giá đến %s", date(number(my_profile(), "lock"))), "live");
    J *r;
    size_t i;
    json_array_foreach(room_list(), i, r) if (is(r, "state", "wait") && is(r, "winner", current()) &&
                                              !is(r, "id", view())) {
        W *a = row(l, 14);
        wrap(a, fmt("Bạn thắng %s", text(r, "name")), "green");
        gap(a);
        timer(a, number(r, "deadline"), false);
        button(a, "Nhận giải", fmt("open:%s", text(r, "id")), "hot", "Trophy");
    }
}
static double ypos;
static gboolean restore_scroll(gpointer unused) {
    (void)unused;
    if (ui.scroll)
        gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(ui.scroll)),
                                 ypos);
    return G_SOURCE_REMOVE;
}
static void refresh(void) {
    ui.dirty = false;
    bool search_focus = ui.query_field && gtk_widget_has_focus(ui.query_field),
         amount_focus = ui.amount && gtk_widget_has_focus(ui.amount);
    int pos = search_focus   ? gtk_editable_get_position(GTK_EDITABLE(ui.query_field))
              : amount_focus ? gtk_editable_get_position(GTK_EDITABLE(ui.amount))
                             : 0;
    ypos = ui.scroll ? gtk_adjustment_get_value(
                           gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(ui.scroll)))
                     : 0;
    g_list_free(ui.timers);
    ui.timers = NULL;
    ui.undo_button = ui.amount = ui.query_field = ui.scroll = NULL;
    GList *old = gtk_container_get_children(GTK_CONTAINER(ui.container));
    for (GList *i = old; i; i = i->next)
        gtk_widget_destroy(i->data);
    g_list_free(old);
    sidebar(ui.container);
    ui.scroll = add(ui.container, gtk_scrolled_window_new(NULL, NULL), true);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ui.scroll), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    W *l = pad(box(false, 17), 26);
    gtk_container_add(GTK_CONTAINER(ui.scroll), l);
    if (!connected()) {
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
        else if (eq(ui.page, "accounts") && admin())
            accounts(l);
        else
            lobby(l);
    }
    gtk_widget_show_all(ui.container);
    W *focus = search_focus ? ui.query_field : amount_focus ? ui.amount : NULL;
    if (focus) {
        gtk_widget_grab_focus(focus);
        gtk_editable_set_position(GTK_EDITABLE(focus), pos);
    }
    g_idle_add(restore_scroll, NULL);
    update_clocks(NULL);
}
void action(Str key) {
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
        show_profile();
        return;
    }
    if (g_str_has_prefix(key, "go:")) {
        g_strlcpy(ui.page, key + 3, sizeof ui.page);
        ui.filter[0] = ui.search[0] = ui.draft[0] = 0;
        ui.rank_filter = 0;
        if (*view())
            client_action("leave", view());
        else
            ui.dirty = true;
        return;
    }
    if (g_str_has_prefix(key, "tab:")) {
        g_strlcpy(ui.filter, key + 4, sizeof ui.filter);
        ui.dirty = true;
        return;
    }
    if (g_str_has_prefix(key, "open:")) {
        client_action("open", key + 5);
        return;
    }
    char id[32];
    g_strlcpy(id, view(), sizeof id);
    J *r = room();
    if (eq(key, "logout") || eq(key, "leave")) {
        ui.draft[0] = 0;
        client_action(key, id);
        return;
    }
    if (!r)
        return;
    if (eq(key, "bid") && ui.amount) {
        Int v = numeric(ui.amount), step = number(r, "step"), price = number(r, "value"),
            lo = price + (*text(r, "leader") ? step : 0);
        if (v < lo || v > price + 5 * step) {
            notice("Giá nằm ngoài khoảng cho phép");
            return;
        }
        if (v >= lo + 3 * step && !confirm(fmt("Xác nhận nhảy giá lên %s?", money(v))))
            return;
        ui.draft[0] = 0;
        client_bid(id, v);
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
    client_action(key, id);
}
static void resized(W *w, GtkAllocation *size, gpointer unused) {
    (void)w;
    (void)unused;
    static int last = 0;
    int columns = size->width >= 1140 ? 3 : 2;
    if (columns != last) {
        last = columns;
        ui.dirty = true;
    }
}
static void unref_pixbuf(gpointer p) { g_object_unref(p); }

static gboolean pump(gpointer unused) {
    (void)unused;
    client_poll();
    if (ui.dirty && !ui.dialogs)
        refresh();
    return G_SOURCE_CONTINUE;
}
void setup_ui(void) {
    ui.images = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, unref_pixbuf);
    GtkCssProvider *css = gtk_css_provider_new();
    GError *err = NULL;
    if (!gtk_css_provider_load_from_path(css, "assets/style.css", &err)) {
        g_printerr("%s\n", err->message);
        g_error_free(err);
    }
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
    ui.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(ui.window), "Aura · Đấu giá trực tuyến");
    gtk_window_set_default_size(GTK_WINDOW(ui.window), 1280, 860);
    gtk_widget_set_size_request(ui.window, 970, 620);
    g_signal_connect(ui.window, "size-allocate", G_CALLBACK(resized), NULL);
    g_signal_connect(ui.window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    W *overlay = gtk_overlay_new();
    gtk_container_add(GTK_CONTAINER(ui.window), overlay);
    ui.container = box(true, 0);
    gtk_container_add(GTK_CONTAINER(overlay), ui.container);
    ui.toast = label("", "");
    gtk_widget_set_name(ui.toast, "toast");
    gtk_label_set_max_width_chars(GTK_LABEL(ui.toast), 65);
    gtk_label_set_line_wrap(GTK_LABEL(ui.toast), TRUE);
    gtk_widget_set_halign(ui.toast, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(ui.toast, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(ui.toast, 26);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), ui.toast);
    gtk_widget_set_no_show_all(ui.toast, true);
    gtk_widget_show_all(ui.window);
    client_observe((ClientEvents){state_changed, notice, receive_image, auth_result});
    g_timeout_add(30, pump, NULL);
    g_timeout_add(200, update_clocks, NULL);
}
void shutdown_ui(void) {
    g_list_free(ui.timers);
    g_hash_table_unref(ui.images);
}
