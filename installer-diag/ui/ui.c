/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Diagnostic screens using the donor LVGL fbdev/evdev front end and visual primitives.
 * Adapted from yzddmr6/onepluspad-2pro-macos@8ba1bac, boot/installer/ui/ui.c.
 * No installation, partitioning, reboot, account or write transaction actions. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
/* Pinned LVGL 9.6.1 geometry is used only by the headless touch-key locator. */
#include "src/widgets/buttonmatrix/lv_buttonmatrix_private.h"

#define BG 0x0A0B0E
#define WELL 0x14161B
#define BORDER 0x262A33
#define FG 0xF2F4F8
#define MUTED 0x8E94A0
static lv_obj_t *root, *status_label, *result_label, *session_label, *networks, *ssid, *password, *proxy, *keyboard, *focused_field;
static lv_font_t *face;
static cJSON *last_status;
static int width, height;
static int restoring_proxy, proxy_edited;

static lv_obj_t *text(lv_obj_t *p, const char *s, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(l, lv_color_hex(FG), 0);
    lv_obj_set_style_text_font(l, face, 0);
    return l;
}

static void send_op(const char *op)
{
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "op", op);
    ui_send(j);
}

static void action(lv_event_t *e) { send_op(lv_event_get_user_data(e)); }

static void probe_action(lv_event_t *e)
{
    (void)e;
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "op", "probe");
    cJSON_AddStringToObject(j, "proxy", lv_textarea_get_text(proxy));
    ui_send(j);
}

static lv_obj_t *button(lv_obj_t *p, const char *s, int x, int y, int w, int h,
                         lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_button_create(p);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(WELL), 0);
    lv_obj_set_style_border_color(b, lv_color_hex(BORDER), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_radius(b, 24, 0);
    lv_obj_t *l = text(b, s, 0, 0, w - 24);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    return b;
}

static void join(lv_event_t *e)
{
    (void)e;
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "op", "join");
    cJSON_AddStringToObject(j, "ssid", lv_textarea_get_text(ssid));
    cJSON_AddStringToObject(j, "password", lv_textarea_get_text(password));
    cJSON_AddStringToObject(j, "proxy", lv_textarea_get_text(proxy));
    ui_send(j);
    lv_textarea_set_text(password, "");
    lv_label_set_text(result_label, "正在连接 / Joining…\n凭据仅在 RAM 中 / Credentials stay in RAM");
}

static void selected(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target_obj(e);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    lv_textarea_set_text(ssid, lv_label_get_text(l));
}

static void focus(lv_event_t *e)
{
    if (focused_field)
        lv_obj_remove_state(focused_field, LV_STATE_FOCUSED);
    focused_field = lv_event_get_target_obj(e);
    lv_obj_add_state(focused_field, LV_STATE_FOCUSED);
    lv_keyboard_set_textarea(keyboard, focused_field);
}

static void clear_field(lv_event_t *e)
{
    (void)e;
    if (focused_field) {
        lv_textarea_set_text(focused_field, "");
        /* Pinned LVGL emits no change event for empty set_text with max_length.
         * Use the existing guarded callback to sync this explicit user clear. */
        if (focused_field == proxy)
            lv_obj_send_event(proxy, LV_EVENT_VALUE_CHANGED, NULL);
    }
}

static void backspace_field(lv_event_t *e)
{
    (void)e;
    if (focused_field)
        lv_textarea_delete_char(focused_field);
}

static void style_field(lv_obj_t *field)
{
    /* Same dark input well and visible cursor as the pinned donor's field(). */
    lv_obj_set_style_bg_color(field, lv_color_hex(WELL), 0);
    lv_obj_set_style_bg_opa(field, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(field, lv_color_hex(FG), 0);
    lv_obj_set_style_text_color(field, lv_color_hex(MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(field, lv_color_hex(BORDER), 0);
    lv_obj_set_style_border_width(field, 2, 0);
    lv_obj_set_style_border_color(field, lv_color_hex(FG), LV_STATE_FOCUSED);
    lv_obj_set_style_radius(field, 20, 0);
    lv_obj_set_style_pad_hor(field, 24, 0);
    lv_obj_set_style_pad_ver(field, 12, 0);
    lv_obj_remove_flag(field, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_style_border_color(field, lv_color_hex(FG), LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(field, 3, LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_border_side(field, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR | LV_STATE_FOCUSED);
}

static void proxy_changed(lv_event_t *e)
{
    (void)e;
    if (restoring_proxy)
        return;
    proxy_edited = 1;
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "op", "ui_proxy");
    cJSON_AddStringToObject(j, "value", lv_textarea_get_text(proxy));
    ui_send(j);
}

static void corner(lv_event_t *e)
{
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "op", "corner");
    cJSON_AddStringToObject(j, "corner", lv_event_get_user_data(e));
    ui_send(j);
}

static void transform(lv_event_t *e)
{
    static const char *values[] = { "", "swap", "swap flipx", "swap flipy", "flipx", "flipy", "flipx flipy", "swap flipx flipy" };
    unsigned index = 0;
    const char *current = getenv("ERHAI_UI_TOUCH");
    (void)e;
    if (current)
        for (unsigned i = 0; i < 8; i++)
            if (!strcmp(current, values[i])) { index = i; break; }
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "op", "transform");
    cJSON_AddStringToObject(j, "value", values[(index + 1) % 8]);
    ui_send(j);
}

static const char *string(cJSON *j, const char *name)
{
    cJSON *v = cJSON_GetObjectItem(j, name);
    return cJSON_IsString(v) ? v->valuestring : "—";
}

void ui_show(cJSON *msg)
{
    cJSON *private_ui = cJSON_GetObjectItem(msg, "ui");
    cJSON *proxy_text = cJSON_GetObjectItem(private_ui, "proxy_text");
    if (!proxy_edited && cJSON_IsString(proxy_text) && strlen(proxy_text->valuestring) <= 320) {
        restoring_proxy = 1;
        lv_textarea_set_text(proxy, proxy_text->valuestring);
        restoring_proxy = 0;
    }
    cJSON *s = cJSON_GetObjectItem(msg, "status");
    if (s) {
        cJSON_Delete(last_status);
        last_status = cJSON_Duplicate(s, 1);
        char info[1800];
        cJSON *mem = cJSON_GetObjectItem(s, "memory_kib"), *cpus = cJSON_GetObjectItem(s, "cpus_online");
        snprintf(info, sizeof info,
                 "小米平板 6S Pro · 16 GB 机型 / sheng 16 GB target\n"
                 "Linux 实测可用内存 / MemTotal: %.2f GiB · CPU online: %d\n"
                 "存储 / Storage: %s\nUSB: %s\n触摸 / Touch: %s\n网络 / Network: %s\n时钟 / Clock: %s\n%s",
                 cJSON_IsNumber(mem) ? mem->valuedouble / 1048576.0 : 0,
                 cJSON_IsNumber(cpus) ? cpus->valueint : 0,
                 string(s, "storage"), string(s, "usb"), string(s, "touch"), string(s, "network"),
                 string(s, "clock"), string(s, "kernel"));
        lv_label_set_text(status_label, info);
    }
    cJSON *r = cJSON_GetObjectItem(msg, "result");
    cJSON *list = cJSON_GetObjectItem(r, "networks");
    if (cJSON_IsArray(list)) {
        lv_obj_clean(networks);
        cJSON *item;
        int y = 0;
        cJSON_ArrayForEach(item, list) {
            button(networks, string(item, "ssid"), 0, y, width / 2 - 200, 100, selected, NULL);
            y += 120;
        }
        lv_label_set_text(result_label, y ? "选择网络 / Select a network" : "未发现网络 / No networks found");
    } else if (cJSON_IsFalse(cJSON_GetObjectItem(msg, "ok"))) {
        const char *error = string(msg, "error");
        const char *detail = "操作失败 / Operation failed\n查看 USB 日志 / See USB logs";
        if (!strcmp(error, "InvalidProxy"))
            detail = "代理格式有误 / Invalid proxy\nhost:port；清空可直连 / Clear for direct";
        else if (!strcmp(error, "wifi-interface-missing"))
            detail = "未识别 Wi-Fi 网卡 / Wi-Fi interface missing";
        else if (!strcmp(error, "wifi-scan-failed"))
            detail = "扫描未成功 / Scan failed\n请重新扫描 / Try scanning again";
        else if (!strcmp(error, "wifi-association-timeout"))
            detail = "连接热点超时 / Wi-Fi connection timed out";
        else if (!strcmp(error, "wifi-dhcp-failed"))
            detail = "未获取 IP 地址 / No IP address obtained";
        else if (!strcmp(error, "update-source-failed") || !strcmp(error, "update-source-timeout"))
            detail = "更新源访问失败 / Release feed unavailable";
        lv_label_set_text(result_label, detail);
    } else if (cJSON_IsObject(r)) {
        if (cJSON_GetObjectItem(r, "https_status")) {
            const char *tag = string(r, "release_tag");
            const char *label = cJSON_IsTrue(cJSON_GetObjectItem(r, "proxy_enabled")) ?
                                "已通过代理访问更新源 / Feed reached via proxy" :
                                "已访问更新源 / Release feed reached";
            char line[768];
            snprintf(line, sizeof line, "%s\n%s%s", label,
                     *tag ? "发布版本 / Release: " : "暂无发布版本 / No releases", tag);
            lv_label_set_text(result_label, line);
        } else if (cJSON_GetObjectItem(r, "ip")) {
            char line[180];
            snprintf(line, sizeof line, "已连接 / Joined · IP: %s\n可以检查更新 / Ready to check updates", string(r, "ip"));
            lv_label_set_text(result_label, line);
        }
    }
    cJSON_Delete(msg);
}

int ui_locate(const char *s, lv_point_t *pt)
{
    lv_obj_update_layout(root);
    lv_obj_t *field = !strcmp(s, "field:ssid") ? ssid : !strcmp(s, "field:password") ? password :
                      !strcmp(s, "field:proxy") ? proxy : NULL;
    if (field) {
        lv_area_t a;
        lv_obj_get_coords(field, &a);
        pt->x = (a.x1 + a.x2) / 2;
        pt->y = (a.y1 + a.y2) / 2;
        return 1;
    }
    if (!strncmp(s, "key:", 4)) {
        const char *key = !strcmp(s + 4, "BACKSPACE") ? LV_SYMBOL_BACKSPACE : s + 4;
        lv_buttonmatrix_t *matrix = (lv_buttonmatrix_t *)keyboard;
        lv_area_t origin;
        lv_obj_get_coords(keyboard, &origin);
        for (uint32_t i = 0; i < matrix->btn_cnt; i++) {
            const char *label = lv_keyboard_get_button_text(keyboard, i);
            if (label && !strcmp(label, key)) {
                lv_area_t a = matrix->button_areas[i];
                pt->x = origin.x1 + (a.x1 + a.x2) / 2;
                pt->y = origin.y1 + (a.y1 + a.y2) / 2;
                return 1;
            }
        }
        return 0;
    }
    /* A bounded tree walk used by the reused donor headless protocol tests. */
    lv_obj_t *stack[512];
    int n = 1;
    stack[0] = root;
    while (n) {
        lv_obj_t *o = stack[--n];
        if (lv_obj_check_type(o, &lv_label_class) && !strcmp(lv_label_get_text(o), s)) {
            lv_area_t a;
            lv_obj_get_coords(o, &a);
            pt->x = (a.x1 + a.x2) / 2;
            pt->y = (a.y1 + a.y2) / 2;
            return 1;
        }
        for (unsigned i = 0; i < lv_obj_get_child_count(o) && n < 512; i++)
            stack[n++] = lv_obj_get_child(o, i);
    }
    return 0;
}

void ui_test_inputs(void)
{
    /* Called only by main.c's --headless test protocol, never a device action. */
    cJSON *j = cJSON_CreateObject(), *inputs = cJSON_AddObjectToObject(j, "test_inputs");
    cJSON_AddStringToObject(inputs, "ssid", lv_textarea_get_text(ssid));
    cJSON_AddStringToObject(inputs, "password", lv_textarea_get_text(password));
    cJSON_AddStringToObject(inputs, "proxy", lv_textarea_get_text(proxy));
    cJSON_AddBoolToObject(inputs, "password_masked", lv_textarea_get_password_mode(password));
    ui_send(j);
}

void ui_test_fixture(void)
{
    lv_label_set_text(session_label, "CI 合成测试 / Synthetic UI fixture · no hardware measurement or runtime credentials");
}

void ui_test_geometry(void)
{
    /* Headless report of resolved layout, separate from strict input values. */
    lv_obj_update_layout(root);
    lv_area_t a;
    lv_obj_get_coords(keyboard, &a);
    lv_display_t *display = lv_obj_get_display(root);
    int viewport[] = {lv_display_get_horizontal_resolution(display), lv_display_get_vertical_resolution(display)};
    int bounds[] = {a.x1, a.y1, a.x2, a.y2};
    cJSON *j = cJSON_CreateObject(), *geometry = cJSON_AddObjectToObject(j, "test_geometry");
    cJSON_AddItemToObject(geometry, "viewport", cJSON_CreateIntArray(viewport, 2));
    cJSON_AddItemToObject(geometry, "keyboard", cJSON_CreateIntArray(bounds, 4));
    ui_send(j);
}

int ui_init(lv_display_t *disp, const char *font_path, int english)
{
    (void)english;
    if (!font_path) return -1;
    FILE *f = fopen(font_path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    void *data = malloc((size_t)size);
    if (!data || fread(data, 1, (size_t)size, f) != (size_t)size) { fclose(f); return -1; }
    fclose(f);
    face = lv_tiny_ttf_create_data_ex(data, (size_t)size, 40, LV_FONT_KERNING_NORMAL, 256);
    if (!face) return -1;
    /* LVGL's bundled Montserrat includes its real control-symbol glyphs. */
    face->fallback = &lv_font_montserrat_40;
    width = lv_display_get_horizontal_resolution(disp);
    height = lv_display_get_vertical_resolution(disp);
    if (width < height) { int a = width; width = height; height = a; }
    root = lv_display_get_screen_active(disp);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_style_bg_color(root, lv_color_hex(BG), 0);
    lv_obj_set_style_text_font(root, face, 0);
    text(root, "安装与更新 / Install and update", 180, 110, width - 360);
    session_label = text(root, "Wi-Fi 与更新检查 · RAM 测试版 / RAM preview", 180, 180, width - 360);
    status_label = text(root, "正在准备网络 / Preparing network…", 180, 280, width - 360);
    button(root, "刷新状态 / Status", 180, 810, 550, 110, action, "status");
    button(root, "扫描 Wi-Fi / Scan", 760, 810, 550, 110, action, "scan");
    button(root, "检查更新源 / Check updates", 1340, 810, 700, 110, probe_action, NULL);
    button(root, "触摸方向 / Transform", 2070, 810, 750, 110, transform, NULL);
    networks = lv_obj_create(root);
    lv_obj_set_pos(networks, 180, 960);
    lv_obj_set_size(networks, width / 2 - 160, 470);
    lv_obj_set_style_bg_color(networks, lv_color_hex(WELL), 0);
    ssid = lv_textarea_create(root);
    style_field(ssid);
    lv_obj_set_pos(ssid, width / 2 + 70, 945);
    lv_obj_set_size(ssid, width / 2 - 250, 90);
    lv_textarea_set_one_line(ssid, true);
    lv_textarea_set_placeholder_text(ssid, "网络名称 / SSID");
    lv_textarea_set_max_length(ssid, 32);
    lv_obj_add_event_cb(ssid, focus, LV_EVENT_CLICKED, NULL);
    password = lv_textarea_create(root);
    style_field(password);
    lv_obj_set_pos(password, width / 2 + 70, 1055);
    lv_obj_set_size(password, width / 2 - 250, 90);
    lv_textarea_set_one_line(password, true);
    lv_textarea_set_password_mode(password, true);
    lv_textarea_set_max_length(password, 63);
    lv_textarea_set_placeholder_text(password, "密码 / Password (WPA2/WPA3 Personal)");
    lv_obj_add_event_cb(password, focus, LV_EVENT_CLICKED, NULL);
    text(root, "HTTP 代理（可选）/ Optional proxy", width / 2 + 70, 1147, width / 2 - 250);
    proxy = lv_textarea_create(root);
    style_field(proxy);
    lv_obj_set_pos(proxy, width / 2 + 70, 1210);
    lv_obj_set_size(proxy, width / 2 - 250, 90);
    lv_textarea_set_one_line(proxy, true);
    lv_textarea_set_max_length(proxy, 320);
    lv_textarea_set_placeholder_text(proxy, "留空直连 / Blank = direct · host:port");
    lv_obj_add_event_cb(proxy, focus, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(proxy, proxy_changed, LV_EVENT_VALUE_CHANGED, NULL);
    button(root, "连接 / Join", width / 2 + 70, 1325, 340, 95, join, NULL);
    button(root, "退格 / Backspace", width / 2 + 430, 1325, 450, 95, backspace_field, NULL);
    button(root, "清空 / Clear", width / 2 + 900, 1325, width / 2 - 1080, 95, clear_field, NULL);
    result_label = text(root, "输入仅留在 RAM / Inputs stay in RAM", width / 2 + 70, 1435, width / 2 - 250);
    keyboard = lv_keyboard_create(root);
    lv_obj_remove_flag(keyboard, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_size(keyboard, width - 360, 410);
    /* The keyboard constructor defaults to BOTTOM_MID; these are absolute
     * screen offsets, so reset alignment rather than adding a bottom offset. */
    lv_obj_align(keyboard, LV_ALIGN_TOP_LEFT, 180, height - 480);
    lv_keyboard_set_textarea(keyboard, password);
    focused_field = password;
    lv_obj_add_state(password, LV_STATE_FOCUSED);
    button(root, "左上 / TL", 0, 0, 160, 100, corner, "top-left");
    button(root, "右上 / TR", width - 160, 0, 160, 100, corner, "top-right");
    button(root, "左下 / BL", 0, height - 100, 160, 100, corner, "bottom-left");
    button(root, "右下 / BR", width - 160, height - 100, 160, 100, corner, "bottom-right");
    return 0;
}
