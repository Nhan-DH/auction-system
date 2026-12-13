#include "ui.h"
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
    if (eq(ui.page, "history") && *winner)
        sub = eq(winner, current()) ? "Bạn thắng" : "Bạn không thắng";
    W *info =
        line(details, *text(r, "paid") ? fmt("%s  ·  Cọc: %s", sub, text(r, "paid")) : sub, "muted");
    gtk_label_set_ellipsize(GTK_LABEL(info), PANGO_ELLIPSIZE_END);
    return w;
}
static void changed_query(W *w, gpointer data) {
    (void)data;
    g_strlcpy(ui.search, value(w), sizeof ui.search);
    ui.dirty = true;
}
static void changed_tier(W *w, gpointer data) {
    (void)data;
    ui.rank_filter = selected(w);
    ui.dirty = true;
}
static bool matches(J *r, Str tab) {
    Str s = text(r, "state");
    return !*tab || eq(s, tab) ||
           (eq(tab, "done") && (eq(s, "empty") || eq(s, "lost") || eq(s, "cancel")));
}
static bool included(J *r) {
    if (eq(ui.page, "watch") &&
        (!flag(r, "sub") || (!is(r, "state", "soon") && !is(r, "state", "live"))))
        return false;
    if (eq(ui.page, "history") && !*text(r, "paid"))
        return false;
    if (eq(ui.page, "wins") && !is(r, "winner", current()))
        return false;
    if (ui.rank_filter && number(r, "tier") != ui.rank_filter - 1)
        return false;
    if (!*ui.search)
        return true;
    char *full = g_utf8_casefold(fmt("%s %s", text(r, "name"), text(r, "code")), -1),
         *query = g_utf8_casefold(ui.search, -1);
    bool ok = strstr(full, query) != NULL;
    g_free(full);
    g_free(query);
    return ok;
}
void lobby(W *l) {
    size_t i;
    J *r, *featured = NULL;
    if (eq(ui.page, "home") && !*ui.search && !ui.rank_filter && !*ui.filter) {
        json_array_foreach(room_list(), i, r) if (is(r, "state", "live") && is(r, "code", "AU-101") &&
                                                  is(r, "img", "hero")) {
            featured = r;
            hero(l, r);
            break;
        }
    }
    W *h = row(l, 12);
    line(h, eq(ui.page, "home") ? "Khám phá phiên đấu giá" : "Danh sách phiên", "heading");
    gap(h);
    ui.query_field = add(h, entry("Tìm tên, mã sản phẩm", ui.search), false);
    gtk_entry_set_max_length(GTK_ENTRY(ui.query_field), 62);
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(ui.query_field), GTK_ENTRY_ICON_PRIMARY,
                                      "edit-find-symbolic");
    g_signal_connect(ui.query_field, "changed", G_CALLBACK(changed_query), NULL);
    Str opts[] = {"Tất cả hạng", "Thường", "Vàng", "Bạch kim", "Kim cương"};
    W *c = combo(h, opts, 5, ui.rank_filter);
    g_signal_connect(c, "changed", G_CALLBACK(changed_tier), NULL);
    W *tabs = row(l, 4);
    Str keys[] = {"", "live", "soon", "wait", "done"};
    for (int k = 0; k < 5; k++) {
        int count = 0;
        json_array_foreach(room_list(), i, r) if (included(r) && matches(r, keys[k])) count++;
        button(tabs, fmt("%s  %d", k ? status(keys[k]) : "Tất cả", count), fmt("tab:%s", keys[k]),
               eq(keys[k], ui.filter) ? "chip" : "off", NULL);
    }
    W *g = add(l, gtk_grid_new(), false);
    gtk_grid_set_column_homogeneous(GTK_GRID(g), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(g), 17);
    gtk_grid_set_row_spacing(GTK_GRID(g), 17);
    int cols = gtk_widget_get_allocated_width(ui.window) < 1140 ? 2 : 3, j = 0;
    json_array_foreach(room_list(), i, r) if (r != featured && included(r) && matches(r, ui.filter)) {
        gtk_grid_attach(GTK_GRID(g), card(r), j % cols, j / cols, 1, 1);
        j++;
    }
    if (!j && !featured)
        line(l, "Chưa có phiên phù hợp.", "detail");
}
