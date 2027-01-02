/**
 * @file lobby.c
 * @author Trịnh Đức Trung (20235854)
 * @brief Module sảnh chờ: quản trị phiên, nộp cọc mô phỏng, suy diễn quyền, lịch sử và nhật ký.
 * @details
 * Module này chạy đơn luồng trong vòng sự kiện chính của server, chịu trách nhiệm:
 * - Cung cấp 5 hàm suy diễn trạng thái/quyền dùng chung (`tier_from_points`, `is_locked`,
 *   `has_pending_confirm`, `buy_now_avail`, `can_bid`) từ dữ liệu gốc trong RAM.
 * - Xử lý 7 lệnh giao thức sảnh chờ và quản trị: `CREATE`, `CANCEL`, `LIST`, `DETAIL`,
 *   `DEPOSIT`, `HISTORY` (chỉ User) và `LOG` (chỉ Admin).
 * - Thực hiện tác vụ nền định kỳ `tick_lobby()` để gửi nhắc lịch trước giờ mở phiên cho
 *   người dùng trực tuyến (`ROLE_USER`) và tự động chuyển phiên sang `ST_ACTIVE` đúng giờ.
 * - Đảm bảo tính nhất quán dữ liệu bằng giao dịch SQLite (`db_begin`/`db_commit`/`db_rollback`)
 *   và khôi phục trạng thái RAM khi ghi cơ sở dữ liệu thất bại.
 */
#include "db.h"
#include "logger.h"
#include "server.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

/** @brief Số lượng tham số phân tách bằng `'\t'` tối đa cho một lệnh lobby. */
#define MAX_ARGS 16

/* ===================== 1. 5 hàm dẫn xuất dùng chung ===================== */

/**
 * @brief Suy diễn hạng thành viên từ tổng điểm tích lũy.
 * @details Hệ thống có 2 hạng: nếu `pts >= VIP_POINTS` thì trả về `TIER_VIP`, ngược lại là `TIER_THUONG`.
 * @param pts Tổng điểm tích lũy của người dùng.
 * @return Giá trị enum `Tier` tương ứng.
 */
Tier tier_from_points(long long pts) {
    /* Từ ngưỡng VIP_POINTS trở lên thuộc hạng VIP, ngược lại thuộc hạng Thường. */
    return (pts >= VIP_POINTS) ? TIER_VIP : TIER_THUONG;
}

/**
 * @brief Kiểm tra tài khoản người dùng có đang trong thời gian bị khóa đấu giá hay không.
 * @details So sánh mốc thời gian hiện tại với `u->lock_until_ms`.
 * @param u Con trỏ tới bản ghi người dùng cần kiểm tra.
 * @param now_epoch Thời gian thực hiện tại (epoch ms).
 * @return `1` nếu đang bị khóa, `0` nếu không khóa hoặc con trỏ NULL.
 */
int is_locked(const User *u, long long now_epoch) {
    /* Chỉ coi là đang khóa khi con trỏ hợp lệ và thời điểm hiện tại chưa vượt qua lock_until_ms. */
    return (u && now_epoch < u->lock_until_ms) ? 1 : 0;
}

/**
 * @brief Kiểm tra người dùng có đang thắng và chờ xác nhận kết quả ở bất kỳ phiên nào không.
 * @details Duyệt toàn bộ mảng `g_sessions` tìm phiên có `status == ST_PENDING` và `winner_id == user_id`.
 * @param user_id Mã định danh người dùng cần kiểm tra.
 * @return `1` nếu đang có phiên chờ xác nhận, `0` nếu không.
 */
int has_pending_confirm(int user_id) {
    /* Duyệt tuyến tính toàn bộ phiên đang quản lý trong RAM để tìm phiên ST_PENDING của user_id. */
    for (int i = 0; i < g_session_count; i++) {
        if (g_sessions[i].status == ST_PENDING &&
            g_sessions[i].winner_id == user_id) {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Kiểm tra nút/quyền mua ngay (`BUYNOW`) của một phiên có đang khả dụng hay không.
 * @details Mua ngay chỉ khả dụng khi phiên ở `ST_ACTIVE`, có bật `buy_price > 0`,
 * và chưa có ai đặt giá hoặc giá dẫn đầu hiện tại vẫn thấp hơn `buy_price`.
 * @param s Con trỏ tới phiên đấu giá cần kiểm tra.
 * @return `1` nếu còn khả dụng, `0` nếu không hoặc con trỏ NULL.
 */
int buy_now_avail(const Session *s) {
    /* Trả 0 ngay nếu phiên NULL. */
    if (!s) return 0;
    /* Cho phép mua ngay khi phiên đang mở, có bật giá mua ngay và giá hiện tại chưa đạt/vượt buy_price. */
    return (s->status == ST_ACTIVE && s->buy_price > 0 &&
            (s->leader_id < 0 || s->price < s->buy_price)) ? 1 : 0;
}

/**
 * @brief Kiểm tra tổng hợp người dùng có đủ quyền tham gia đặt giá trong phiên hay không.
 * @details
 * Tra cứu đồng thời `User`, `Session`, `Part` trong RAM và kiểm tra lần lượt các ràng buộc:
 * dữ liệu tồn tại, vai trò `ROLE_USER`, hạng `>= s->min_tier`, tài khoản không bị khóa,
 * không còn phiên khác chờ xác nhận giải, và đã nộp tiền cọc (`DEP_PAID`).
 * @param user_id Mã người dùng cần kiểm tra quyền.
 * @param session_id Mã phiên đấu giá.
 * @param now_epoch Thời gian thực hiện tại (epoch ms).
 * @param[out] reason_out Nếu khác NULL, nhận chuỗi lý do từ chối khi trả về `0` (hoặc NULL khi hợp lệ).
 * @return `1` nếu đủ điều kiện đặt giá (`BIDDER`), `0` nếu không đủ điều kiện.
 */
int can_bid(int user_id, int session_id, long long now_epoch,
            const char **reason_out) {
    /* Tra cứu đồng thời 3 bản ghi gốc trong RAM: người dùng, phiên và bản ghi tham gia (cọc). */
    const char *reason = NULL;
    User *u = find_user(user_id);
    Session *s = find_session(session_id);
    Part *p = find_part(session_id, user_id);

    /* Kiểm tra tuần tự 6 điều kiện chặn; dừng ở lý do vi phạm đầu tiên để trả về thông báo rõ ràng. */
    if (!u || !s)                                      reason = "Khong tim thay du lieu";
    else if (u->role != ROLE_USER)                     reason = "Admin khong duoc dau gia";
    else if (tier_from_points(u->points) < s->min_tier) reason = "Chua du hang VIP";
    else if (is_locked(u, now_epoch))                  reason = "Tai khoan dang bi khoa";
    else if (has_pending_confirm(user_id))             reason = "Dang co phien cho xac nhan giai";
    else if (!p || p->deposit_status != DEP_PAID)      reason = "Chua nop tien coc";

    /* Xuất lý do từ chối (hoặc NULL khi hợp lệ) nếu caller cần. */
    if (reason_out) *reason_out = reason;
    return reason == NULL ? 1 : 0;
}

/* ===================== 2. Helper nội bộ ===================== */

/**
 * @brief Tách chuỗi tham số lệnh tại chỗ theo dấu phân cách `'\t'`.
 * @details Dùng `strsep()` để giữ nguyên cả các trường rỗng ở giữa (ví dụ `image`/`rules`
 * không bắt buộc). Nếu số lượng trường vượt quá `max`, trả về `max + 1` để caller báo lỗi 400.
 * @param[in,out] args Chuỗi tham số (bị sửa trực tiếp bằng `'\0'`); chấp nhận NULL.
 * @param[out] out Mảng nhận con trỏ tới từng trường đã tách.
 * @param max Số lượng phần tử tối đa của mảng `out`.
 * @return Số trường tách được, hoặc `max + 1` nếu vượt giới hạn.
 */
static int split_args(char *args, char *out[], int max) {
    /* Nếu không có phần tham số sau tên lệnh thì trả về 0 cột. */
    int n = 0;
    if (!args) return 0;
    /* Dùng strsep() để tách tại chỗ theo '\t' và bảo toàn cả các cột rỗng ở giữa. */
    char *p = args, *tok;
    while ((tok = strsep(&p, "\t")) != NULL) {
        /* Vượt quá sức chứa mảng -> trả max + 1 để hàm gọi phát hiện tham số dư. */
        if (n >= max) return max + 1;
        out[n++] = tok;
    }
    return n;
}

/**
 * @brief Gửi phản hồi lỗi chuẩn giao thức `ERR\t<cmd>\t<code>\t<msg>` cho kết nối.
 * @details Nếu gửi thất bại (mất kết nối phía client), chủ động gọi `disconnect_conn()`.
 * @param c Kết nối client đang xử lý.
 * @param cmd Tên lệnh giao thức gây lỗi.
 * @param code Mã lỗi logic kiểu HTTP (400, 403, 404, 409, 500...).
 * @param msg Thông điệp lỗi ngắn gọn cho client/GUI.
 */
static void fail(Conn *c, const char *cmd, int code, const char *msg) {
    /* Nếu ghi socket lỗi thì ngắt kết nối luôn để tránh giữ socket chết trong vòng select(). */
    if (reply_err(c->fd, cmd, code, msg) != 0)
        disconnect_conn(c, "send_failed");
}

/**
 * @brief Xác minh kết nối hiện tại đã đăng nhập và trả về bản ghi `User`.
 * @details Nếu `c->user_id <= 0` hoặc không tìm thấy trong RAM thì tự động trả lỗi `403`.
 * @param c Kết nối client cần kiểm tra.
 * @param cmd Tên lệnh đang gọi (để ghi vào dòng `ERR`).
 * @return Con trỏ `User*` nếu đã đăng nhập hợp lệ, `NULL` nếu chưa.
 */
static User *require_login(Conn *c, const char *cmd) {
    /* Tra User khi kết nối đã gắn user_id hợp lệ; ngược lại gửi lỗi 403 chưa đăng nhập. */
    User *u = (c->user_id > 0) ? find_user(c->user_id) : NULL;
    if (!u) fail(c, cmd, 403, "Chua dang nhap");
    return u;
}

/**
 * @brief Xác minh kết nối đã đăng nhập với quyền Quản trị viên (`ROLE_ADMIN`).
 * @details Gọi `require_login()`, sau đó kiểm tra `u->role == ROLE_ADMIN`; nếu sai trả lỗi `403`.
 * @param c Kết nối client cần kiểm tra.
 * @param cmd Tên lệnh đang gọi.
 * @return Con trỏ `User*` của Admin nếu hợp lệ, `NULL` nếu bị từ chối.
 */
static User *require_admin(Conn *c, const char *cmd) {
    /* Yêu cầu đăng nhập trước rồi mới kiểm tra vai trò Admin. */
    User *u = require_login(c, cmd);
    if (!u) return NULL;
    if (u->role != ROLE_ADMIN) {
        fail(c, cmd, 403, "Chi Admin duoc thuc hien");
        return NULL;
    }
    return u;
}

/**
 * @brief Xác minh kết nối đã đăng nhập với vai trò người dùng thường (`ROLE_USER`).
 * @details Dùng để chặn Admin thực hiện các thao tác của Bidder (nộp cọc, xem lịch sử cá nhân).
 * @param c Kết nối client cần kiểm tra.
 * @param cmd Tên lệnh đang gọi.
 * @return Con trỏ `User*` nếu hợp lệ, `NULL` nếu bị từ chối (đã gửi lỗi `403`).
 */
static User *require_user_role(Conn *c, const char *cmd) {
    /* Yêu cầu đăng nhập trước rồi chặn nếu là tài khoản Admin. */
    User *u = require_login(c, cmd);
    if (!u) return NULL;
    if (u->role != ROLE_USER) {
        fail(c, cmd, 403, "Admin khong duoc thuc hien thao tac nay");
        return NULL;
    }
    return u;
}

/**
 * @brief Chuyển chuỗi mã phiên sang số nguyên dương và tìm `Session` trong RAM.
 * @details Kiểm tra định dạng số nguyên `[1, INT_MAX]` (sai trả `400`), sau đó gọi
 * `find_session()` (không thấy trả `404`).
 * @param c Kết nối client đang gọi lệnh.
 * @param cmd Tên lệnh đang gọi.
 * @param sid_str Chuỗi mã phiên từ giao thức.
 * @return Con trỏ `Session*` nếu tìm thấy, `NULL` nếu sai tham số hoặc không tồn tại.
 */
static Session *find_sid_or_fail(Conn *c, const char *cmd, const char *sid_str) {
    /* Bước 1: Kiểm tra sid_str phải là số nguyên dương trong [1, INT_MAX]. */
    int sid = 0;
    if (parse_int_range(sid_str, 1, INT_MAX, &sid) != 0) {
        fail(c, cmd, 400, "Ma phien khong hop le");
        return NULL;
    }
    /* Bước 2: Tra cứu phiên trong mảng g_sessions; báo 404 nếu không tồn tại. */
    Session *s = find_session(sid);
    if (!s) {
        fail(c, cmd, 404, "Khong tim thay phien");
        return NULL;
    }
    return s;
}

/**
 * @brief Sao chép, kiểm tra độ dài và làm sạch một trường văn bản trước khi lưu.
 * @details Kiểm tra con trỏ NULL, từ chối chuỗi rỗng nếu `required != 0`, chống tràn
 * bộ đệm (`len >= dst_sz`), rồi gọi `sanitize_field()` để loại ký tự phá vỡ giao thức.
 * @param[out] dst Bộ đệm đích.
 * @param dst_sz Kích thước tối đa của `dst` (tính cả byte `'\0'`).
 * @param src Chuỗi nguồn.
 * @param required `1` nếu trường bắt buộc không được rỗng, `0` nếu cho phép rỗng.
 * @return `0` nếu hợp lệ và đã sao chép xong, `-1` nếu vi phạm điều kiện.
 */
static int copy_clean_checked(char *dst, size_t dst_sz, const char *src,
                              int required) {
    /* Kiểm tra NULL, tính bắt buộc không rỗng và tránh tràn bộ đệm đích. */
    if (!src) return -1;
    size_t len = strlen(src);
    if (required && len == 0) return -1;
    if (len >= dst_sz) return -1;
    /* Sao chép kèm byte '\0' rồi chuẩn hóa ký tự có thể làm lệch cột giao thức. */
    memcpy(dst, src, len + 1);
    sanitize_field(dst);
    return 0;
}

/**
 * @brief Lấy tên hiển thị của người thắng phiên để trả về giao thức.
 * @details Chỉ trả username khi phiên có `result == RES_WON` và `winner_id > 0`
 * còn tìm thấy trong `g_users`; các trường hợp còn lại trả về `"-"`.
 * @param s Con trỏ phiên đấu giá.
 * @return Chuỗi username người thắng hoặc `"-"`.
 */
static const char *session_winner_name(const Session *s) {
    /* Chưa có người thắng hợp lệ thì trả ký hiệu "-" theo quy ước giao thức. */
    if (!s || s->result != RES_WON || s->winner_id <= 0) return "-";
    /* Tra tên tài khoản từ winner_id trong RAM; dự phòng "-" nếu không tìm thấy. */
    User *wu = find_user(s->winner_id);
    return wu ? wu->username : "-";
}

/* ===================== 3. Quản trị phiên: CREATE, CANCEL ===================== */

/**
 * @brief Xử lý lệnh `CREATE` để Admin tạo một phiên đấu giá mới ở trạng thái sắp diễn ra.
 * @details
 * Định dạng: `CREATE\t<code>\t<name>\t<image>\t<cond>\t<origin>\t<rules>\t<min_tier>\t<start_ms>\t<start_price>\t<step>\t<buy_price>\t<deposit_rate>`.
 *
 * Quy trình triển khai:
 * 1. Yêu cầu quyền Admin và đủ đúng 12 cột tham số.
 * 2. Xác thực kiểu số và quy tắc nghiệp vụ:
 *    - `min_tier` thuộc `{TIER_THUONG, TIER_VIP}`, `deposit_rate` trong `[20, 30]`.
 *    - `start_ms > now_epoch` (mở trong tương lai).
 *    - `start_price` trong `(0, MAX_PRICE]`; `step >= start_price / 10` (kiểm tra bằng `step * 10 >= start_price`).
 *    - `buy_price == 0` (tắt mua ngay) hoặc nằm trong `[5 * start_price, 10 * start_price]`.
 * 3. Làm sạch chuỗi thông tin sản phẩm (`image`, `rules` được phép rỗng) và từ chối `409`
 *    nếu mã sản phẩm đang thuộc một phiên mở hoặc đã bán (`code_in_use()`).
 * 4. Tính tiền cọc làm tròn gần nhất bằng `(start_price * deposit_rate + 50) / 100`; để
 *    `end_ms = 0` (sẽ được gán khi phiên thực sự mở trong `tick_lobby()`).
 * 5. Thêm vào `g_sessions`, lưu phiên và ghi audit log `CREATE` trong một giao dịch SQLite;
 *    rollback cả DB lẫn bộ đếm `g_session_count` nếu có lỗi.
 * @param c Kết nối của Admin gửi lệnh.
 * @param args Chuỗi 12 tham số phân tách bằng `'\t'`.
 * @param now_epoch Thời gian thực hiện tại (epoch ms).
 */
static void cmd_create(Conn *c, char *args, long long now_epoch) {
    /* Bước 1: Chỉ Admin được tạo phiên. */
    const char *cmd = "CREATE";
    User *admin = require_admin(c, cmd);
    if (!admin) return;

    /* Bước 2: Tách đúng 12 cột tham số theo thứ tự giao thức. */
    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 12) {
        fail(c, cmd, 400, "Sai so tham so CREATE (can 12 cot)");
        return;
    }

    /* Bước 3: Ép kiểu các trường số (hạng phòng, giờ mở, giá, bước giá, mua ngay, tỷ lệ cọc). */
    int min_tier = 0, deposit_rate = 0;
    long long start_ms = 0, start_price = 0, step = 0, buy_price = 0;

    if (parse_int_range(a[6], (int)TIER_THUONG, (int)TIER_VIP, &min_tier) != 0 ||
        parse_ll(a[7], &start_ms) != 0 ||
        parse_ll(a[8], &start_price) != 0 ||
        parse_ll(a[9], &step) != 0 ||
        parse_ll(a[10], &buy_price) != 0 ||
        parse_int_range(a[11], 20, 30, &deposit_rate) != 0) {
        fail(c, cmd, 400, "Gia tri so khong hop le");
        return;
    }

    /* Bước 4: Ràng buộc nghiệp vụ thời gian mở và cấu trúc giá (dùng phép nhân nguyên tránh sai số float). */
    if (start_ms <= now_epoch) {
        fail(c, cmd, 400, "Gio bat dau phai o tuong lai");
        return;
    }
    if (start_price <= 0 || start_price > MAX_PRICE) {
        fail(c, cmd, 400, "Gia khoi diem phai trong (0, MAX_PRICE]");
        return;
    }
    if (step <= 0 || step > MAX_PRICE || step * 10 < start_price) {
        fail(c, cmd, 400, "Buoc gia phai >= 1/10 gia khoi diem");
        return;
    }
    if (buy_price != 0 &&
        (buy_price < 5 * start_price || buy_price > 10 * start_price)) {
        fail(c, cmd, 400, "Gia mua ngay phai bang 0 hoac trong [5x, 10x] gia khoi diem");
        return;
    }

    /* Bước 5: Sao chép và làm sạch 6 chuỗi mô tả sản phẩm (image và rules được phép để trống). */
    Session tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (copy_clean_checked(tmp.code, sizeof(tmp.code), a[0], 1) != 0 ||
        copy_clean_checked(tmp.name, sizeof(tmp.name), a[1], 1) != 0 ||
        copy_clean_checked(tmp.image, sizeof(tmp.image), a[2], 0) != 0 ||
        copy_clean_checked(tmp.condition, sizeof(tmp.condition), a[3], 1) != 0 ||
        copy_clean_checked(tmp.origin, sizeof(tmp.origin), a[4], 1) != 0 ||
        copy_clean_checked(tmp.rules, sizeof(tmp.rules), a[5], 0) != 0) {
        fail(c, cmd, 400, "Chuoi thong tin san pham rong hoac qua dai");
        return;
    }

    /* Tái đấu giá: chỉ chặn 409 nếu mã SP đang ở phiên mở/chờ hoặc đã bán (RES_WON). */
    if (code_in_use(tmp.code)) {
        fail(c, cmd, 409, "Ma san pham dang co phien hoat dong hoac da ban");
        return;
    }
    /* Chặn khi mảng phiên trong RAM đã đạt sức chứa MAX_SESSIONS. */
    if (g_session_count >= MAX_SESSIONS) {
        fail(c, cmd, 500, "He thong da day phien");
        return;
    }

    /* Bước 6: Tính tiền cọc làm tròn half-up và khởi tạo toàn bộ trường mặc định của phiên mới. */
    long long deposit_amount = (start_price * deposit_rate + 50) / 100;
    tmp.min_tier = (Tier)min_tier;
    tmp.status = ST_UPCOMING;
    tmp.result = RES_NONE;
    tmp.start_ms = start_ms;
    tmp.end_ms = 0; /* Gán now_epoch + SESSION_DUR_MS khi phiên thực sự mở trong tick_lobby(). */
    tmp.start_price = start_price;
    tmp.step = step;
    tmp.buy_price = buy_price;
    tmp.deposit_rate = deposit_rate;
    tmp.deposit_amount = deposit_amount;
    tmp.price = 0;
    tmp.leader_id = -1;
    tmp.extensions = 0;
    tmp.winner_id = -1;
    tmp.confirm_deadline_ms = 0;
    tmp.reminded = 0;
    tmp.warned = 0;

    /* Lưu lại chỉ số cũ để rollback RAM nếu giao dịch SQLite thất bại. */
    int old_sess_count = g_session_count;
    Session *s = &g_sessions[g_session_count++];
    *s = tmp;

    /* Bước 7: Lưu phiên và ghi audit log CREATE trong cùng một transaction SQLite. */
    if (db_begin() != 0 || db_save_session(s) != 0) goto rollback;

    char detail[160];
    snprintf(detail, sizeof(detail), "code=%s start=%lld dep=%lld",
             s->code, start_price, deposit_amount);
    if (db_log(s->id, now_epoch, "CREATE", admin->id, admin->username, detail) != 0 ||
        db_commit() != 0) {
        goto rollback;
    }

    /* Ghi log server và trả mã phiên vừa tạo về cho Admin. */
    log_msg("LOBBY", "CREATE sid=%d code=%s tier=%d start=%lld step=%lld buy=%lld deposit=%lld",
            s->id, s->code, (int)s->min_tier, start_price, step, buy_price, deposit_amount);
    if (reply_ok(c->fd, cmd, "%d", s->id) != 0)
        disconnect_conn(c, "send_failed");
    return;

rollback:
    /* Hoàn tác cả SQLite lẫn bộ đếm phiên trong RAM để không sinh dữ liệu rác. */
    db_rollback();
    g_session_count = old_sess_count;
    fail(c, cmd, 500, "Loi luu phien dau gia");
}

/**
 * @brief Xử lý lệnh `CANCEL` để Admin hủy một phiên chưa mở và hoàn cọc mô phỏng.
 * @details
 * Định dạng: `CANCEL\t<sid>`.
 *
 * Quy trình triển khai:
 * 1. Kiểm tra quyền Admin, đúng 1 tham số và phiên phải đang ở trạng thái `ST_UPCOMING`.
 * 2. Mở giao dịch SQLite: chuyển trạng thái phiên sang `ST_CANCELLED`, ghi log `CANCEL`,
 *    đồng thời duyệt `g_parts` để đổi mọi bản ghi `DEP_PAID` của phiên sang `DEP_REFUNDED`
 *    và ghi log `REFUND` tương ứng. Nếu lỗi thì rollback cả DB lẫn RAM.
 * 3. Trả `OK\tCANCEL\t<sid>` cho Admin, sau đó phát `EVT\tCANCELLED` và `EVT\tREFUND`
 *    tới từng người dùng đã nộp cọc (nếu đang trực tuyến).
 * @param c Kết nối của Admin gửi lệnh.
 * @param args Chuỗi tham số chứa mã phiên `<sid>`.
 * @param now_epoch Thời gian thực hiện tại (epoch ms).
 */
static void cmd_cancel(Conn *c, char *args, long long now_epoch) {
    /* Bước 1: Kiểm tra quyền Admin, đủ đúng 1 tham số và phiên đang ở trạng thái ST_UPCOMING. */
    const char *cmd = "CANCEL";
    User *admin = require_admin(c, cmd);
    if (!admin) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;
    if (s->status != ST_UPCOMING) {
        fail(c, cmd, 409, "Chi duoc huy phien sap dien ra");
        return;
    }

    /* Mảng tĩnh lưu chỉ số các participant đã hoàn cọc để vừa phát EVT vừa rollback RAM khi lỗi. */
    static int refund_idx[MAX_PARTS];
    int rcnt = 0;

    /* Bước 2: Sao lưu trạng thái phiên rồi mở transaction SQLite chuyển sang ST_CANCELLED. */
    Session s_bak = *s;
    s->status = ST_CANCELLED;

    if (db_begin() != 0) goto rollback;
    if (db_save_session(s) != 0 ||
        db_log(s->id, now_epoch, "CANCEL", admin->id, admin->username, "") != 0) {
        goto rollback;
    }

    /* Bước 3: Duyệt toàn bộ bản ghi tham gia của phiên, hoàn cọc mô phỏng mọi trường hợp DEP_PAID. */
    char dep_str[32];
    snprintf(dep_str, sizeof(dep_str), "%lld", s->deposit_amount);
    for (int i = 0; i < g_part_count; i++) {
        Part *p = &g_parts[i];
        if (p->session_id != s->id || p->deposit_status != DEP_PAID) continue;

        /* Đổi trạng thái sang DEP_REFUNDED, ghi nhớ chỉ số để phát event/rollback và lưu DB + log. */
        p->deposit_status = DEP_REFUNDED;
        refund_idx[rcnt++] = i;
        User *pu = find_user(p->user_id);
        if (db_save_part(p) != 0 ||
            db_log(s->id, now_epoch, "REFUND", p->user_id,
                   pu ? pu->username : "-", dep_str) != 0) {
            goto rollback;
        }
    }

    /* Chốt transaction trước khi gửi phản hồi/sự kiện cho client. */
    if (db_commit() != 0) goto rollback;

    /* Bước 4: Phản hồi OK cho Admin rồi thông báo hủy phiên & hoàn cọc tới từng user đã nộp cọc. */
    if (reply_ok(c->fd, cmd, "%d", s->id) != 0)
        disconnect_conn(c, "send_failed");

    char cancel_line[128], refund_line[128];
    snprintf(cancel_line, sizeof(cancel_line), "EVT\tCANCELLED\t%d", s->id);
    snprintf(refund_line, sizeof(refund_line), "EVT\tREFUND\t%d\t%lld",
             s->id, s->deposit_amount);
    for (int i = 0; i < rcnt; i++) {
        int uid = g_parts[refund_idx[i]].user_id;
        send_to_user(uid, cancel_line);
        int sent = (send_to_user(uid, refund_line) == 0) ? 1 : 0;
        User *pu = find_user(uid);
        log_msg("LOBBY", "REFUND sid=%d uid=%d user=%s amount=%lld reason=CANCEL sent=%d",
                s->id, uid, pu ? pu->username : "-", s->deposit_amount, sent);
    }

    log_msg("LOBBY", "CANCEL sid=%d by=%s refund=%d", s->id, admin->username, rcnt);
    return;

rollback:
    /* Hoàn tác DB và khôi phục trạng thái phiên + toàn bộ các cọc đã sửa trong RAM. */
    db_rollback();
    *s = s_bak;
    for (int i = 0; i < rcnt; i++) {
        g_parts[refund_idx[i]].deposit_status = DEP_PAID;
    }
    fail(c, cmd, 500, "Loi huy phien dau gia");
}

/* ===================== 4. Sảnh chờ, Cọc, Lịch sử & Nhật ký Admin ===================== */

/**
 * @brief Xử lý lệnh `LIST` để trả danh sách toàn bộ phiên đấu giá tại sảnh chờ.
 * @details
 * Kiểm tra đã đăng nhập và không có tham số thừa. Với mỗi phiên trong `g_sessions`, gửi
 * một dòng `ITEM\tLIST\t...` gồm thông tin cơ bản, giá hiện tại (`0` nếu chưa có lượt đặt),
 * tên người thắng và `now_epoch` (giúp GUI đồng bộ đồng hồ đếm ngược). Kết thúc bằng
 * `OK\tLIST\t<count>`.
 * @param c Kết nối client đang yêu cầu danh sách.
 * @param args Tham số lệnh (bắt buộc NULL).
 * @param now_epoch Thời gian thực hiện tại của server (epoch ms).
 */
static void cmd_list(Conn *c, char *args, long long now_epoch) {
    /* Bước 1: Yêu cầu đăng nhập và từ chối nếu lệnh LIST có kèm tham số thừa. */
    const char *cmd = "LIST";
    if (!require_login(c, cmd)) return;
    if (args) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }

    /* Bước 2: Gửi lần lượt từng phiên dưới dạng dòng ITEM\tLIST\t... kèm now_epoch để đồng bộ đồng hồ. */
    char line[512];
    int count = 0;
    for (int i = 0; i < g_session_count; i++) {
        const Session *s = &g_sessions[i];
        /* Chưa có ai đặt giá (leader_id < 0) thì giá hiện tại gửi là 0. */
        long long cur_price = (s->leader_id >= 0) ? s->price : 0;
        snprintf(line, sizeof(line),
                 "ITEM\tLIST\t%d\t%s\t%s\t%d\t%d\t%d\t%lld\t%lld\t%lld\t%lld\t%lld\t%s\t%lld",
                 s->id, s->code, s->name, (int)s->min_tier,
                 (int)s->status, (int)s->result, s->start_ms, s->end_ms,
                 s->start_price, cur_price, s->deposit_amount,
                 session_winner_name(s), now_epoch);
        if (send_line(c->fd, line) != 0) {
            disconnect_conn(c, "send_failed");
            return;
        }
        count++;
    }
    /* Bước 3: Kết thúc danh sách bằng dòng tổng kết số lượng phiên đã gửi. */
    if (reply_ok(c->fd, cmd, "%d", count) != 0)
        disconnect_conn(c, "send_failed");
}

/**
 * @brief Xử lý lệnh `DETAIL` để trả thông tin chi tiết của một phiên và trạng thái cọc cá nhân.
 * @details
 * Định dạng: `DETAIL\t<sid>`.
 * Xác thực đăng nhập và tìm phiên theo `<sid>`, sau đó tra cứu bản ghi `Part` của chính
 * người dùng hiện tại để đính kèm `deposit_status` (`DEP_NONE` nếu chưa nộp cọc) cùng
 * `now_epoch` trong dòng phản hồi `OK\tDETAIL\t...`.
 * @param c Kết nối client đang xem chi tiết.
 * @param args Chuỗi tham số chứa mã phiên `<sid>`.
 * @param now_epoch Thời gian thực hiện tại của server (epoch ms).
 */
static void cmd_detail(Conn *c, char *args, long long now_epoch) {
    /* Bước 1: Kiểm tra đăng nhập, đúng 1 tham số và tìm phiên theo mã sid. */
    const char *cmd = "DETAIL";
    User *u = require_login(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;

    /* Bước 2: Tra bản ghi tham gia của chính người dùng hiện tại để lấy trạng thái cọc cá nhân. */
    Part *p = find_part(s->id, u->id);
    int dep_st = p ? (int)p->deposit_status : (int)DEP_NONE;

    /* Bước 3: Trả về 18 cột chi tiết phiên kèm dep_st và now_epoch. */
    if (reply_ok(c->fd, cmd,
                 "%d\t%s\t%s\t%s\t%s\t%s\t%s\t%d\t%d\t%lld\t%lld\t%lld\t%lld\t%lld\t%d\t%lld\t%d\t%lld",
                 s->id, s->code, s->name, s->image, s->condition,
                 s->origin, s->rules, (int)s->min_tier, (int)s->status,
                 s->start_ms, s->end_ms, s->start_price, s->step, s->buy_price,
                 s->deposit_rate, s->deposit_amount, dep_st, now_epoch) != 0) {
        disconnect_conn(c, "send_failed");
    }
}

/**
 * @brief Xử lý lệnh `DEPOSIT` để người dùng thường nộp tiền cọc mô phỏng cho phiên sắp mở.
 * @details
 * Định dạng: `DEPOSIT\t<sid>`.
 *
 * Quy trình triển khai:
 * 1. Yêu cầu vai trò `ROLE_USER` và tìm phiên hợp lệ theo `<sid>`.
 * 2. Kiểm tra điều kiện: phiên đang `ST_UPCOMING`, người dùng đủ hạng `min_tier`,
 *    không bị khóa đấu giá, và chưa ở trạng thái `DEP_PAID` cho phiên này.
 * 3. Tạo mới hoặc lấy lại bản ghi `Part`, cập nhật `deposit_status = DEP_PAID`, lưu DB
 *    và ghi audit log `DEPOSIT` trong một giao dịch SQLite (rollback RAM nếu lỗi).
 * 4. Phản hồi `OK\tDEPOSIT\t<sid>\t<deposit_amount>`.
 * @param c Kết nối của người dùng gửi lệnh.
 * @param args Chuỗi tham số chứa mã phiên `<sid>`.
 * @param now_epoch Thời gian thực hiện tại (epoch ms).
 */
static void cmd_deposit(Conn *c, char *args, long long now_epoch) {
    /* Bước 1: Chỉ tài khoản ROLE_USER mới được nộp cọc; kiểm tra đúng 1 tham số sid. */
    const char *cmd = "DEPOSIT";
    User *u = require_user_role(c, cmd);
    if (!u) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;

    /* Bước 2: Xác minh điều kiện nộp cọc: phiên chưa mở, đủ hạng VIP và không đang bị khóa. */
    if (s->status != ST_UPCOMING) {
        fail(c, cmd, 409, "Chi duoc nop coc khi phien sap dien ra");
        return;
    }
    if (tier_from_points(u->points) < s->min_tier) {
        fail(c, cmd, 403, "Chua du hang VIP de nop coc phien nay");
        return;
    }
    if (is_locked(u, now_epoch)) {
        fail(c, cmd, 403, "Tai khoan dang bi khoa");
        return;
    }

    /* Bước 3: Chặn nộp trùng nếu đã ở trạng thái DEP_PAID; lưu mốc cũ để rollback RAM khi cần. */
    int old_part_count = g_part_count;
    Part *existing = find_part(s->id, u->id);
    if (existing && existing->deposit_status == DEP_PAID) {
        fail(c, cmd, 409, "Ban da nop coc cho phien nay");
        return;
    }

    /* Lấy bản ghi sẵn có hoặc cấp phát mới trong g_parts, sao lưu rồi cập nhật sang DEP_PAID. */
    int is_new = (existing == NULL);
    Part *p = get_or_create_part(s->id, u->id);
    if (!p) {
        fail(c, cmd, 500, "Da day danh sach nguoi tham gia");
        return;
    }
    Part p_bak = *p;
    p->deposit_status = DEP_PAID;

    /* Bước 4: Lưu DB và ghi log DEPOSIT trong một transaction; rollback chính xác theo is_new nếu lỗi. */
    char dep_str[32];
    snprintf(dep_str, sizeof(dep_str), "%lld", s->deposit_amount);
    if (db_begin() != 0 ||
        db_save_part(p) != 0 ||
        db_log(s->id, now_epoch, "DEPOSIT", u->id, u->username, dep_str) != 0 ||
        db_commit() != 0) {
        db_rollback();
        if (is_new) g_part_count = old_part_count;
        else        *p = p_bak;
        fail(c, cmd, 500, "Loi luu tien coc");
        return;
    }

    /* Bước 5: Ghi log server và phản hồi mã phiên cùng số tiền cọc đã ghi nhận. */
    log_msg("LOBBY", "DEPOSIT sid=%d uid=%d user=%s amount=%lld",
            s->id, u->id, u->username, s->deposit_amount);
    if (reply_ok(c->fd, cmd, "%d\t%lld", s->id, s->deposit_amount) != 0)
        disconnect_conn(c, "send_failed");
}

/**
 * @brief Xử lý lệnh `HISTORY` để người dùng xem lịch sử các phiên mình đã nộp cọc.
 * @details
 * Yêu cầu `ROLE_USER` và không nhận tham số thừa. Duyệt `g_parts` lọc các bản ghi thuộc
 * `u->id` có `deposit_status != DEP_NONE`, ghép với `Session` tương ứng và gửi từng dòng
 * `ITEM\tHISTORY\t<sid>\t<name>\t<status>\t<result>\t<final_price>\t<winner>\t<dep_status>`,
 * kết thúc bằng `OK\tHISTORY\t<count>`.
 * @param c Kết nối của người dùng gửi lệnh.
 * @param args Tham số lệnh (bắt buộc NULL).
 */
static void cmd_history(Conn *c, char *args) {
    /* Bước 1: Chỉ ROLE_USER xem lịch sử tham gia cá nhân và không nhận tham số thừa. */
    const char *cmd = "HISTORY";
    User *u = require_user_role(c, cmd);
    if (!u) return;
    if (args) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }

    /* Bước 2: Duyệt g_parts, chỉ xuất những phiên user này đã từng phát sinh cọc (khác DEP_NONE). */
    char line[384];
    int count = 0;
    for (int i = 0; i < g_part_count; i++) {
        const Part *p = &g_parts[i];
        if (p->user_id != u->id || p->deposit_status == DEP_NONE) continue;
        const Session *s = find_session(p->session_id);
        if (!s) continue;

        /* Chỉ hiển thị giá chốt khi phiên kết thúc có người thắng (RES_WON). */
        long long final_price = (s->result == RES_WON) ? s->price : 0;
        snprintf(line, sizeof(line), "ITEM\tHISTORY\t%d\t%s\t%d\t%d\t%lld\t%s\t%d",
                 s->id, s->name, (int)s->status, (int)s->result,
                 final_price, session_winner_name(s), (int)p->deposit_status);
        if (send_line(c->fd, line) != 0) {
            disconnect_conn(c, "send_failed");
            return;
        }
        count++;
    }
    /* Bước 3: Kết thúc danh sách bằng OK\tHISTORY\t<số_dòng>. */
    if (reply_ok(c->fd, cmd, "%d", count) != 0)
        disconnect_conn(c, "send_failed");
}

/**
 * @brief Xử lý lệnh `LOG` (chỉ Admin) để truy xuất nhật ký kiểm toán của một phiên.
 * @details
 * Định dạng: `LOG\t<sid>`.
 * Kiểm tra quyền Admin và sự tồn tại của phiên, sau đó ủy quyền cho `db_send_logs()` đọc
 * trực tiếp từ bảng `auction_logs` và gửi từng dòng `ITEM\tLOG\t...` kèm `OK\tLOG\t<count>`.
 * @param c Kết nối của Admin gửi lệnh.
 * @param args Chuỗi tham số chứa mã phiên `<sid>`.
 */
static void cmd_log(Conn *c, char *args) {
    /* Kiểm tra quyền Admin, đúng 1 tham số và sự tồn tại của phiên. */
    const char *cmd = "LOG";
    if (!require_admin(c, cmd)) return;

    char *a[MAX_ARGS];
    if (split_args(args, a, MAX_ARGS) != 1) {
        fail(c, cmd, 400, "Sai so tham so");
        return;
    }
    Session *s = find_sid_or_fail(c, cmd, a[0]);
    if (!s) return;

    /* Ủy quyền truy vấn trực tiếp SQLite và đẩy dòng log qua socket cho db_send_logs(). */
    if (db_send_logs(s->id, c->fd) != 0)
        disconnect_conn(c, "send_failed");
}

/* ===================== 5. Bộ định tuyến & Tick nền ===================== */

/**
 * @brief Định tuyến lệnh giao thức thuộc phạm vi module sảnh chờ.
 * @details So khớp tên lệnh với 7 lệnh do module phụ trách (`CREATE`, `CANCEL`, `LIST`,
 * `DETAIL`, `DEPOSIT`, `HISTORY`, `LOG`) và chuyển tới hàm xử lý tương ứng.
 * @param c Kết nối client gửi lệnh.
 * @param cmd Tên lệnh đã tách khỏi dòng giao thức.
 * @param args Phần tham số còn lại sau tên lệnh (phân tách bằng `'\t'`, có thể NULL).
 * @param now_epoch Thời gian thực hiện tại (epoch ms).
 * @return `1` nếu lệnh đã được module này xử lý, `0` để tầng dispatcher chuyển module khác.
 */
int handle_lobby_cmd(Conn *c, const char *cmd, char *args, long long now_epoch) {
    /* So khớp lần lượt 7 lệnh do module lobby phụ trách; trả 0 nếu không khớp để nhường module khác. */
    if (strcmp(cmd, "CREATE") == 0)       cmd_create(c, args, now_epoch);
    else if (strcmp(cmd, "CANCEL") == 0)  cmd_cancel(c, args, now_epoch);
    else if (strcmp(cmd, "LIST") == 0)    cmd_list(c, args, now_epoch);
    else if (strcmp(cmd, "DETAIL") == 0)  cmd_detail(c, args, now_epoch);
    else if (strcmp(cmd, "DEPOSIT") == 0) cmd_deposit(c, args, now_epoch);
    else if (strcmp(cmd, "HISTORY") == 0) cmd_history(c, args);
    else if (strcmp(cmd, "LOG") == 0)     cmd_log(c, args);
    else return 0;
    return 1;
}

/**
 * @brief Tác vụ nền định kỳ quản lý nhắc lịch và tự động mở các phiên `ST_UPCOMING`.
 * @details
 * Duyệt toàn bộ mảng `g_sessions`, chỉ xét phiên có `status == ST_UPCOMING`:
 * 1. **Nhắc lịch một lần:** Khi `!s->reminded`, còn `<= REMIND_BEFORE_MS` và chưa quá giờ mở,
 *    đánh dấu `s->reminded = 1`, lưu SQLite (hoàn cờ nếu lỗi), rồi gửi `EVT\tREMIND` tới mọi
 *    tài khoản `ROLE_USER` đang trực tuyến (không gửi cho Admin, không gửi bù).
 * 2. **Tự động mở phiên:** Khi `now_epoch >= s->start_ms`, chuyển trạng thái sang `ST_ACTIVE`,
 *    đặt `end_ms = now_epoch + SESSION_DUR_MS`, đặt lại các trường đấu giá tạm, lưu phiên và
 *    ghi log `OPENED` trong giao dịch SQLite (rollback RAM nếu ghi DB thất bại).
 * @param now_epoch Thời gian thực hiện tại của server (epoch ms).
 */
void tick_lobby(long long now_epoch) {
    /* Duyệt toàn bộ phiên; bỏ qua các phiên không còn ở trạng thái sắp diễn ra (ST_UPCOMING). */
    for (int i = 0; i < g_session_count; i++) {
        Session *s = &g_sessions[i];
        if (s->status != ST_UPCOMING) continue;

        /* Pha 1: Nhắc lịch 1 lần trước 5 phút (30s ở DEMO_MODE) cho mọi ROLE_USER đang online. */
        if (!s->reminded &&
            s->start_ms - now_epoch <= REMIND_BEFORE_MS &&
            now_epoch < s->start_ms) {
            /* Đánh dấu và lưu DB trước khi phát sự kiện; nếu lưu DB lỗi thì hoàn cờ để thử lại tick sau. */
            s->reminded = 1;
            if (db_save_session(s) != 0) {
                s->reminded = 0;
            } else {
                /* Định dạng dòng EVT\tREMIND và chỉ đẩy tới các tài khoản ROLE_USER đang kết nối (conn_idx >= 0). */
                char line[128];
                snprintf(line, sizeof(line), "EVT\tREMIND\t%d\t%lld\t%lld",
                         s->id, s->start_ms, now_epoch);
                int sent = 0;
                for (int j = 0; j < g_user_count; j++) {
                    if (g_users[j].role == ROLE_USER && g_users[j].conn_idx >= 0) {
                        if (send_to_user(g_users[j].id, line) == 0) sent++;
                    }
                }
                log_msg("LOBBY", "REMIND sid=%d sent=%d", s->id, sent);
            }
        }

        /* Pha 2: Tự động mở phiên đúng giờ (end_ms = now_epoch + SESSION_DUR_MS). */
        if (now_epoch >= s->start_ms) {
            /* Sao lưu trước khi chuyển sang ST_ACTIVE và đặt lại các biến đấu giá tạm. */
            Session s_bak = *s;
            s->status = ST_ACTIVE;
            s->end_ms = now_epoch + SESSION_DUR_MS;
            s->price = 0;
            s->leader_id = -1;
            s->winner_id = -1;
            s->confirm_deadline_ms = 0;

            /* Lưu trạng thái mở phiên và log OPENED trong một transaction; rollback RAM nếu thất bại. */
            if (db_begin() != 0 ||
                db_save_session(s) != 0 ||
                db_log(s->id, now_epoch, "OPENED", -1, "-", "") != 0 ||
                db_commit() != 0) {
                db_rollback();
                *s = s_bak;
                log_msg("LOBBY", "ERR: OPENED sid=%d db failed", s->id);
                continue;
            }
            log_msg("LOBBY", "OPENED sid=%d end_ms=%lld", s->id, s->end_ms);
        }
    }
}
