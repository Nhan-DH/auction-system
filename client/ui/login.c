#include "ui.h"

typedef struct {
    W *dialog, *fields[FIELD_COUNT], *feedback, *submit;
    bool pending;
} AuthForm;

// GTK modal loop still processes client events while the server checks credentials.
static AuthForm *active_form;
static void feedback(AuthForm *f, Field field, Str message) {
    gtk_label_set_text(GTK_LABEL(f->feedback), message);
    for (int i = 1; i < FIELD_COUNT; i++)
        if (f->fields[i]) {
            GtkStyleContext *css = gtk_widget_get_style_context(f->fields[i]);
            if (i == (int)field) {
                gtk_style_context_add_class(css, "invalid");
                gtk_widget_grab_focus(f->fields[i]);
            } else
                gtk_style_context_remove_class(css, "invalid");
        }
}
static void pending(AuthForm *f, bool busy) {
    f->pending = busy;
    gtk_widget_set_sensitive(f->submit, !busy);
    for (int i = 1; i < FIELD_COUNT; i++)
        if (f->fields[i])
            gtk_widget_set_sensitive(f->fields[i], !busy);
}
void auth_result(Field field, Str error) {
    AuthForm *f = active_form;
    if (!f || !f->pending) {
        if (error && connected())
            notice(error);
        return;
    }
    if (!error) {
        gtk_dialog_response(GTK_DIALOG(f->dialog), GTK_RESPONSE_APPLY);
        return;
    }
    pending(f, false);
    feedback(f, field, error);
}
static W *input_field(AuthForm *f, W *parent, Field field, Str caption, Str hint) {
    W *col = add(parent, box(false, 4), false);
    line(col, caption, "detail");
    W *w = add(col, entry(hint, ""), false);
    f->fields[field] = w;
    gtk_widget_set_name(w, field_key(field));
    if (field == FIELD_PASSWORD || field == FIELD_CONFIRM) {
        gtk_entry_set_visibility(GTK_ENTRY(w), FALSE);
        gtk_entry_set_input_purpose(GTK_ENTRY(w), GTK_INPUT_PURPOSE_PASSWORD);
    }
    return w;
}
static void toggle_password(GtkToggleButton *button, gpointer data) {
    AuthForm *f = data;
    bool show = gtk_toggle_button_get_active(button);
    gtk_entry_set_visibility(GTK_ENTRY(f->fields[FIELD_PASSWORD]), show);
    if (f->fields[FIELD_CONFIRM])
        gtk_entry_set_visibility(GTK_ENTRY(f->fields[FIELD_CONFIRM]), show);
}
void login(bool reg) {
    AuthForm form = {0};
    W *b;
    form.dialog = dialog(reg ? "Tạo tài khoản" : "Đăng nhập", reg ? "Đăng ký" : "Đăng nhập", &b);
    form.submit = gtk_dialog_get_widget_for_response(GTK_DIALOG(form.dialog), GTK_RESPONSE_OK);
    active_form = &form;
    W *n = input_field(&form, b, FIELD_USER, "Tên đăng nhập", "3–24 ký tự: A–Z, 0–9 hoặc _");
    if (reg) {
        input_field(&form, b, FIELD_EMAIL, "Email", "nhan@example.com");
        input_field(&form, b, FIELD_PHONE, "Số điện thoại", "10 chữ số, bắt đầu bằng 0");
    }
    W *p = input_field(&form, b, FIELD_PASSWORD, "Mật khẩu", reg ? "6–100 ký tự" : "Nhập mật khẩu");
    W *repeat =
        reg ? input_field(&form, b, FIELD_CONFIRM, "Xác nhận mật khẩu", "Nhập lại mật khẩu") : NULL;
    gtk_entry_set_activates_default(GTK_ENTRY(reg ? repeat : p), true);
    W *toggle = add(b, gtk_check_button_new_with_label("Hiện mật khẩu"), false);
    g_signal_connect(toggle, "toggled", G_CALLBACK(toggle_password), &form);
    form.feedback = wrap(b, "", "auth-feedback");
    gtk_widget_set_name(form.feedback, "auth-feedback");
    gtk_widget_grab_focus(n);
    while (run(form.dialog)) {
        if (form.pending)
            continue;
        Identity id;
        Str pass = value(p);
        Validation v =
            validate_credentials(reg, value(n), pass, reg ? value(form.fields[FIELD_EMAIL]) : "",
                                 reg ? value(form.fields[FIELD_PHONE]) : "", &id);
        if (v.message) {
            feedback(&form, v.field, v.message);
            continue;
        }
        if (reg && !eq(pass, value(repeat))) {
            feedback(&form, FIELD_CONFIRM, "Mật khẩu xác nhận không khớp.");
            continue;
        }
        if (!client_auth(reg, &id, pass)) {
            feedback(&form, FIELD_NONE, "Chưa kết nối đến máy chủ.");
            continue;
        }
        feedback(&form, FIELD_NONE, "Đang kiểm tra…");
        pending(&form, true);
    }
    active_form = NULL;
    done(form.dialog);
}
