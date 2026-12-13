#include "ui.h"
void show_profile(void) {
    W *b, *d = dialog(current(), "Đóng", &b);
    line(b, admin() ? "Quản trị viên" : ranks[number(my_profile(), "rank")], "heading");
    line(b,
         fmt("%lld điểm tích lũy  ·  %lld/2 vi phạm", number(my_profile(), "points"),
             number(my_profile(), "bad")),
         "detail");
    run(d);
    done(d);
}
