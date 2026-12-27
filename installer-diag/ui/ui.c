/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Diagnostic screens using the donor LVGL fbdev/evdev front end and visual primitives.
 * Adapted from yzddmr6/onepluspad-2pro-macos@8ba1bac, boot/installer/ui/ui.c.
 * No installation, partitioning, reboot, account or write transaction actions. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"

#define BG 0x0A0B0E
#define WELL 0x14161B
#define BORDER 0x262A33
#define FG 0xF2F4F8
#define MUTED 0x8E94A0
static lv_obj_t *root, *status_label, *result_label, *networks, *ssid, *password, *keyboard;
static const lv_font_t *face;
static cJSON *last_status;
static int width, height;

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

static lv_obj_t *button(lv_obj_t *p, const char *s, int x, int y, int w, int h,
                         lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_button_create(p);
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
    lv_keyboard_set_textarea(keyboard, lv_event_get_target_obj(e));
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
        lv_label_set_text(result_label, "诊断操作失败 / Diagnostic operation failed\n查看 USB status/logs；没有存储写入。");
    } else if (cJSON_IsObject(r)) {
        if (cJSON_GetObjectItem(r, "https_status"))
            lv_label_set_text(result_label, "DNS + HTTPS 成功 / Successful\n证书已验证 / Certificate verified · ≤64 KiB");
        else if (cJSON_GetObjectItem(r, "ip")) {
            char line[180];
            snprintf(line, sizeof line, "已关联并取得 IP / Associated + DHCP\nIP: %s\n点击 HTTPS 测试验证 DNS/TLS。", string(r, "ip"));
            lv_label_set_text(result_label, line);
        }
    }
    cJSON_Delete(msg);
}

int ui_locate(const char *s, lv_point_t *pt)
{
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
    width = lv_display_get_horizontal_resolution(disp);
    height = lv_display_get_vertical_resolution(disp);
    if (width < height) { int a = width; width = height; height = a; }
    root = lv_display_get_screen_active(disp);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_style_bg_color(root, lv_color_hex(BG), 0);
    lv_obj_set_style_text_font(root, face, 0);
    text(root, "sheng · RAM 触摸与 Wi-Fi 诊断 / Touch + Wi-Fi diagnostics", 180, 110, width - 360);
    text(root, "仅 RAM · 无安装操作 / RAM only · Diagnostic session", 180, 180, width - 360);
    status_label = text(root, "等待诊断状态 / Waiting for status…", 180, 280, width - 360);
    button(root, "刷新状态 / Status", 180, 810, 550, 110, action, "status");
    button(root, "扫描 Wi-Fi / Scan", 760, 810, 550, 110, action, "scan");
    button(root, "DNS + HTTPS 测试 / Probe", 1340, 810, 700, 110, action, "probe");
    button(root, "触摸方向 / Transform", 2070, 810, 750, 110, transform, NULL);
    networks = lv_obj_create(root);
    lv_obj_set_pos(networks, 180, 960);
    lv_obj_set_size(networks, width / 2 - 160, 470);
    lv_obj_set_style_bg_color(networks, lv_color_hex(WELL), 0);
    ssid = lv_textarea_create(root);
    lv_obj_set_pos(ssid, width / 2 + 70, 960);
    lv_obj_set_size(ssid, width / 2 - 250, 100);
    lv_textarea_set_one_line(ssid, true);
    lv_textarea_set_placeholder_text(ssid, "网络名称 / SSID");
    lv_textarea_set_max_length(ssid, 32);
    lv_obj_add_event_cb(ssid, focus, LV_EVENT_FOCUSED, NULL);
    password = lv_textarea_create(root);
    lv_obj_set_pos(password, width / 2 + 70, 1090);
    lv_obj_set_size(password, width / 2 - 250, 100);
    lv_textarea_set_one_line(password, true);
    lv_textarea_set_password_mode(password, true);
    lv_textarea_set_max_length(password, 63);
    lv_textarea_set_placeholder_text(password, "密码 / Password (WPA2/WPA3 Personal)");
    lv_obj_add_event_cb(password, focus, LV_EVENT_FOCUSED, NULL);
    button(root, "连接 / Join", width / 2 + 70, 1220, 540, 110, join, NULL);
    result_label = text(root, "扫描与凭据仅留在设备 RAM；USB 日志不导出网络名称。", width / 2 + 70, 1360, width / 2 - 250);
    keyboard = lv_keyboard_create(root);
    lv_obj_set_size(keyboard, width - 360, 410);
    lv_obj_set_pos(keyboard, 180, height - 480);
    lv_keyboard_set_textarea(keyboard, password);
    button(root, "左上 / TL", 0, 0, 160, 100, corner, "top-left");
    button(root, "右上 / TR", width - 160, 0, 160, 100, corner, "top-right");
    button(root, "左下 / BL", 0, height - 100, 160, 100, corner, "bottom-left");
    button(root, "右下 / BR", width - 160, height - 100, 160, 100, corner, "bottom-right");
    return 0;
}
