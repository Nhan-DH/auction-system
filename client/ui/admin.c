#include "ui.h"
void create_room(void) {
    W *b, *d = dialog("Tạo phiên đấu giá", "Tạo phiên", &b);
    W *f[10];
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

        RoomSpec spec = {.name = value(f[0]),
                         .code = value(f[1]),
                         .origin = value(f[2]),
                         .info = value(f[3]),
                         .rules = value(f[4]),
                         .price = numeric(f[5]),
                         .step = numeric(f[6]),
                         .buy = numeric(f[7]),
                         .pct = numeric(f[8]),
                         .minutes = numeric(f[9]),
                         .start = ms,
                         .tier = selected(tierbox),
                         .image = codes[selected(image)]};
        char *base64 = NULL;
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

                gtk_label_set_text(GTK_LABEL(err), "Hãy chọn ảnh JPEG hoặc PNG nhỏ hơn.");
                continue;
            }
            base64 = g_base64_encode((guchar *)data, len);

            spec.jpeg = base64;

            g_free(data);
        }
        client_create(&spec);
        g_free(base64);
        break;
    }
    done(d);
}
void accounts(W *l) {
    size_t i;
    J *u;
    json_array_foreach(account_list(), i, u) {
        W *h = row(panel(l, false), 14);
        line(h, text(u, "name"), "name");
        gap(h);
        line(h, is(u, "name", "admin") ? "Quản trị viên" : ranks[number(u, "rank")], "tag");
        line(h, fmt("%lld điểm  ·  %lld/2 vi phạm", number(u, "points"), number(u, "bad")), "detail");
        line(h, number(u, "lock") ? fmt("Khóa tới %s", date(number(u, "lock"))) : "Hoạt động", "muted");
    }
}
