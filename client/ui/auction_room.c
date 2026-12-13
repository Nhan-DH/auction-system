#include "ui.h"
static void changed_amount(W *w, gpointer data) {
    (void)data;
    g_strlcpy(ui.draft, value(w), sizeof ui.draft);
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
        ui.undo_until = MIN(number(r, "undoUntil"), number(r, "end") - 30000);
        if (ui.undo_until > clock_ms())
            ui.undo_button = button(l, "Hoàn tác lượt vừa đặt", "undo", "", NULL);
    } else {
        Int lo = v + (*text(r, "leader") ? step : 0);
        wrap(l, fmt("Từ %s đến %s", money(lo), money(v + 5 * step)), "detail");
        ui.amount = add(l, entry("Số tiền (đồng)", *ui.draft ? ui.draft : fmt("%lld", lo)), false);
        gtk_entry_set_max_length(GTK_ENTRY(ui.amount), 17);
        g_signal_connect(ui.amount, "changed", G_CALLBACK(changed_amount), NULL);
        g_object_set_data(G_OBJECT(ui.amount), "key", "bid");
        g_signal_connect(ui.amount, "activate", G_CALLBACK(clicked), NULL);
        button(l, "Đặt giá", "bid", "hot", "Gavel");
    }
    if (buy > v)
        button(l, fmt("Mua ngay  ·  %s", money(buy)), "buy", "", NULL);
}
void detail(W *l, J *r) {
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
