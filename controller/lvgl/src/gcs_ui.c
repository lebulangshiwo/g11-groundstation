#include "gcs_ui.h"
#include "gcs_palette.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(gcs_font_32);
typedef enum { DRAWER_NONE, DRAWER_DEMO, DRAWER_MESSAGES, DRAWER_INSTRUMENTS, DRAWER_SETTINGS } drawer_page_t;
typedef enum { SLIDE_IDLE, SLIDE_DRAGGING, SLIDE_ARRIVED, SLIDE_HOLDING } slide_state_t;

struct gcs_ui {
    gcs_model_t *model;
    gcs_ui_hooks_t hooks;
    gcs_local_status_t local;
    lv_obj_t *root, *state, *mode, *age, *air, *remote, *gnss, *signal, *video, *video_empty, *placeholder, *local_link;
    lv_obj_t *values[5], *metric_titles[5], *drawer, *map, *modal, *gps, *modules;
    lv_obj_t *buttons[GCS_CONTROL_COUNT];
    lv_obj_t *slide_knob, *slide_fill, *slide_status;
    slide_state_t slide_state;
    lv_timer_t *timer, *slide_timer;
    gcs_cloud_view_t *cloud;
    drawer_page_t drawer_page;
    uint64_t rendered_notices;
};

static void text_set(lv_obj_t *obj, const char *value)
{
    if (obj && strcmp(lv_label_get_text(obj), value)) lv_label_set_text(obj, value);
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, lv_opa_t opacity)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, opacity, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y, int w, uint32_t color)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_width(obj, w);
    lv_obj_set_style_text_font(obj, &gcs_font_32, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_line_space(obj, 10, 0);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_WRAP);
    lv_label_set_text(obj, text);
    return obj;
}

static void enable(lv_obj_t *button, bool enabled)
{
    if (!button) return;
    if (enabled && lv_obj_has_state(button, LV_STATE_DISABLED)) lv_obj_clear_state(button, LV_STATE_DISABLED);
    if (!enabled && !lv_obj_has_state(button, LV_STATE_DISABLED)) lv_obj_add_state(button, LV_STATE_DISABLED);
}

static void control_event(lv_event_t *event);
static lv_obj_t *button(gcs_ui_t *ui, lv_obj_t *parent, gcs_control_t id, const char *text,
                        int x, int y, int w, int h)
{
    lv_obj_t *obj = lv_btn_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, 7, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(GCS_COLOR_CONTROL), 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(GCS_COLOR_ACTIVE), LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(obj, lv_color_hex(GCS_COLOR_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(obj, lv_color_hex(GCS_COLOR_DISABLED), LV_STATE_DISABLED);
    lv_obj_set_style_text_color(obj, lv_color_hex(GCS_COLOR_TEXT), 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(GCS_COLOR_INACTIVE), LV_STATE_DISABLED);
    lv_obj_set_style_border_width(obj, 1, 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(GCS_COLOR_BORDER), 0);
    lv_obj_set_style_border_color(obj, lv_color_hex(GCS_COLOR_ACCENT), LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(obj, 8, 0);
    lv_obj_t *txt = label(obj, text, 0, 0, w - 16, GCS_COLOR_TEXT);
    lv_obj_remove_local_style_prop(txt, LV_STYLE_TEXT_COLOR, 0);
    if (id==GCS_BTN_SETTINGS || id==GCS_BTN_MESSAGES)
        lv_obj_set_style_text_font(txt,&lv_font_montserrat_32,0);
    lv_obj_set_style_text_align(txt, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(txt);
    lv_obj_add_event_cb(obj, control_event, LV_EVENT_CLICKED, ui);
    ui->buttons[id] = obj;
    return obj;
}

static void hide_drawer(gcs_ui_t *ui)
{
    if (!ui->drawer) return;
    lv_obj_del(ui->drawer);
    ui->drawer = ui->gps = ui->modules = ui->local_link = NULL;
    ui->drawer_page = DRAWER_NONE;
    for (int i = GCS_BTN_START; i <= GCS_BTN_CLOSE; i++) ui->buttons[i] = NULL;
}

static void drawer(gcs_ui_t *ui, drawer_page_t page)
{
    hide_drawer(ui);
    ui->drawer_page = page;
    ui->rendered_notices = ui->model->notice_revision;
    ui->drawer = box(ui->root, 1440, 180, 464, 744, GCS_COLOR_PANEL, LV_OPA_COVER);
    lv_obj_add_flag(ui->drawer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(ui->drawer, 1, 0);
    lv_obj_set_style_border_color(ui->drawer, lv_color_hex(GCS_COLOR_BORDER), 0);
    const char *titles[] = {"", "模拟演示", "最近消息", "仪表与链路", "设备设置"};
    label(ui->drawer, titles[page], 24, 29, 275, GCS_COLOR_TEXT);
    button(ui, ui->drawer, GCS_BTN_CLOSE, "关闭", 318, 14, 125, 74);
    box(ui->drawer, 22, 100, 418, 1, GCS_COLOR_BORDER, LV_OPA_COVER);
    if (page == DRAWER_MESSAGES) {
        lv_obj_t *scroll = box(ui->drawer, 24, 118, 416, 604, 0, LV_OPA_TRANSP);
        lv_obj_add_flag(scroll, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
        int y = 0;
        for (unsigned i = 0; i < ui->model->notice_count; i++) {
            lv_obj_t *item = label(scroll, ui->model->notices[i], 0, y, 400, i ? GCS_COLOR_MUTED : GCS_COLOR_TEXT);
            lv_obj_update_layout(item);
            y += lv_obj_get_height(item) + 26;
        }
        if (!ui->model->notice_count) label(scroll, "暂无消息", 0, 0, 396, GCS_COLOR_MUTED);
    } else if (page == DRAWER_DEMO) {
        label(ui->drawer, "飞行操作仅用于本地演练。", 24, 118, 414, GCS_COLOR_MUTED);
        button(ui, ui->drawer, GCS_BTN_START, "开始模拟演示", 24, 190, 414, 88);
        button(ui, ui->drawer, GCS_BTN_PAUSE, ui->model->paused ? "恢复模拟样本" : "暂停模拟样本", 24, 292, 414, 88);
        button(ui, ui->drawer, GCS_BTN_CONNECTION, ui->model->connected ? "断开模拟链路" : "恢复模拟链路", 24, 394, 414, 88);
        button(ui, ui->drawer, GCS_BTN_EXIT, "退出模拟演示", 24, 496, 414, 88);
    } else if (page == DRAWER_INSTRUMENTS) {
        label(ui->drawer, "定位", 24, 120, 410, GCS_COLOR_ACCENT);
        ui->gps = label(ui->drawer, "GPS --", 24, 174, 412, GCS_COLOR_TEXT);
        label(ui->drawer, "模块状态", 24, 348, 410, GCS_COLOR_ACCENT);
        ui->modules = label(ui->drawer, "--", 24, 400, 412, GCS_COLOR_TEXT);
        label(ui->drawer, "遥控器链路", 24, 570, 410, GCS_COLOR_ACCENT);
        ui->local_link = label(ui->drawer, "--", 24, 624, 412, GCS_COLOR_TEXT);
    } else {
        label(ui->drawer, "电脑预览未连接硬件。\n设备设置在 G11 本机打开。", 24, 118, 412, GCS_COLOR_MUTED);
    }
}

static void toggle_drawer(gcs_ui_t *ui, drawer_page_t page)
{
    if (ui->drawer_page == page) hide_drawer(ui);
    else drawer(ui, page);
}

static void show_workspace(gcs_ui_t *ui, bool cloud)
{
    hide_drawer(ui);
    if (cloud) lv_obj_clear_flag(ui->map, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ui->map, LV_OBJ_FLAG_HIDDEN);
    gcs_cloud_view_visible(ui->cloud, cloud);
}

enum { SLIDE_WIDTH=916, SLIDE_HEIGHT=124, SLIDE_KNOB=108, SLIDE_HOLD_MS=160 };

static void finish_slide(lv_timer_t *timer)
{
    gcs_ui_t *ui=timer->user_data;
    lv_timer_pause(timer);
    if (ui->slide_state!=SLIDE_HOLDING || !ui->modal) return;
    ui->slide_state=SLIDE_IDLE;
    gcs_model_confirm(ui->model,100,ui->hooks.now_ms());
    gcs_ui_refresh(ui);
}

static void slide_knob_drawn(lv_event_t *event)
{
    gcs_ui_t *ui=lv_event_get_user_data(event);
    if (ui->slide_state!=SLIDE_ARRIVED) return;
    // Start the feedback interval when LVGL draws the thumb at its final position.
    ui->slide_state=SLIDE_HOLDING;
    lv_timer_reset(ui->slide_timer);
    lv_timer_resume(ui->slide_timer);
}

static void slider_event(lv_event_t *event)
{
    gcs_ui_t *ui = lv_event_get_user_data(event);
    lv_event_code_t code=lv_event_get_code(event);
    lv_indev_t *input=lv_indev_get_act();
    if (!input || (code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING &&
        code!=LV_EVENT_RELEASED && code!=LV_EVENT_PRESS_LOST)) return;
    lv_point_t point;
    lv_area_t area;
    lv_indev_get_point(input,&point);
    lv_obj_get_coords(lv_event_get_target(event),&area);
    int x=point.x-area.x1, y=point.y-area.y1;
    int travel=SLIDE_WIDTH-SLIDE_KNOB;
    if (code==LV_EVENT_PRESSED) {
        if (ui->slide_state==SLIDE_IDLE && x<=SLIDE_KNOB+20) ui->slide_state=SLIDE_DRAGGING;
        return;
    }
    if (ui->slide_state!=SLIDE_DRAGGING) return;
    if (code==LV_EVENT_PRESSING) {
        if (x>=SLIDE_WIDTH-SLIDE_KNOB/2-34 && x<=SLIDE_WIDTH+70 &&
            y>=-80 && y<=SLIDE_HEIGHT+80) {
            ui->slide_state=SLIDE_ARRIVED;
            lv_obj_set_x(ui->slide_knob,travel);
            lv_obj_set_width(ui->slide_fill,SLIDE_WIDTH);
            text_set(ui->slide_status,"确认中");
            return;
        }
        int shift=x-SLIDE_KNOB/2;
        if (shift<0) shift=0;
        if (shift>travel) shift=travel;
        lv_obj_set_x(ui->slide_knob,shift);
        lv_obj_set_width(ui->slide_fill,shift+SLIDE_KNOB/2);
        return;
    }
    ui->slide_state=SLIDE_IDLE;
    lv_obj_set_x(ui->slide_knob,0);
    lv_obj_set_width(ui->slide_fill,SLIDE_KNOB/2);
    gcs_ui_refresh(ui);
}

static void show_confirmation(gcs_ui_t *ui)
{
    hide_drawer(ui);
    ui->modal = box(ui->root, 0, 0, 1920, 1080, 0x000000, LV_OPA_70);
    lv_obj_add_flag(ui->modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *card = box(ui->modal, 450, 245, 1020, 590, GCS_COLOR_DIALOG, LV_OPA_COVER);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(GCS_COLOR_BORDER), 0);
    char title[96];
    snprintf(title, sizeof(title), "%s演练确认", gcs_action_name(ui->model->pending));
    label(card, title, 44, 32, 810, GCS_COLOR_TEXT);
    label(card, "按住左边箭头，滑到最右侧即确认。\n操作只用于本地演练。", 48, 119, 910, GCS_COLOR_MUTED);
    lv_obj_t *slider=box(card,52,252,SLIDE_WIDTH,SLIDE_HEIGHT,GCS_COLOR_BACKGROUND,LV_OPA_COVER);
    lv_obj_set_style_radius(slider,16,0);
    lv_obj_set_style_clip_corner(slider,true,0);
    lv_obj_add_flag(slider,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_set_ext_click_area(slider,20);
    ui->slide_fill=box(slider,0,0,SLIDE_KNOB/2,SLIDE_HEIGHT,GCS_COLOR_ACTIVE,LV_OPA_COVER);
    lv_obj_clear_flag(ui->slide_fill,LV_OBJ_FLAG_CLICKABLE);
    ui->slide_knob=box(slider,0,0,SLIDE_KNOB,SLIDE_HEIGHT,GCS_COLOR_ACCENT,LV_OPA_COVER);
    lv_obj_set_style_radius(ui->slide_knob,16,0);
    lv_obj_clear_flag(ui->slide_knob,LV_OBJ_FLAG_CLICKABLE);
    label(ui->slide_knob,">>",32,42,64,GCS_COLOR_BACKGROUND);
    lv_obj_add_event_cb(ui->slide_knob,slide_knob_drawn,LV_EVENT_DRAW_POST_END,ui);
    ui->slide_status=label(slider,"向右滑动确认",346,42,300,GCS_COLOR_TEXT);
    ui->slide_state=SLIDE_IDLE;
    lv_obj_add_event_cb(slider,slider_event,LV_EVENT_ALL,ui);
    ui->buttons[GCS_CONFIRM_SLIDER] = slider;
    lv_obj_t *cancel=button(ui,card,GCS_BTN_CANCEL,"取消",52,424,SLIDE_WIDTH,112);
    lv_obj_remove_event_cb(cancel,control_event);
    lv_obj_add_event_cb(cancel,control_event,LV_EVENT_PRESSED,ui);
    lv_obj_set_ext_click_area(cancel,20);
}

static void control_event(lv_event_t *event)
{
    gcs_ui_t *ui = lv_event_get_user_data(event);
    lv_obj_t *target = lv_event_get_target(event);
    int id;
    for (id = 0; id < GCS_CONTROL_COUNT; id++) if (ui->buttons[id] == target) break;
    uint64_t now = ui->hooks.now_ms();
    if (id <= GCS_BTN_LAND) {
        if (gcs_model_request(ui->model, (gcs_action_t)(id + 1), now)) show_confirmation(ui);
    } else switch (id) {
        case GCS_BTN_DEMO: toggle_drawer(ui, DRAWER_DEMO); break;
        case GCS_BTN_MESSAGES: toggle_drawer(ui, DRAWER_MESSAGES); break;
        case GCS_BTN_INSTRUMENTS: toggle_drawer(ui, DRAWER_INSTRUMENTS); break;
        case GCS_BTN_CLOSE: hide_drawer(ui); break;
        case GCS_BTN_SETTINGS:
            if (ui->hooks.settings) { hide_drawer(ui); ui->hooks.settings(); }
            else toggle_drawer(ui, DRAWER_SETTINGS);
            break;
        case GCS_BTN_START: gcs_model_start_simulation(ui->model, now); hide_drawer(ui); break;
        case GCS_BTN_PAUSE: gcs_model_pause(ui->model, !ui->model->paused); drawer(ui, DRAWER_DEMO); break;
        case GCS_BTN_CONNECTION: gcs_model_sim_connection(ui->model, !ui->model->connected, now); drawer(ui, DRAWER_DEMO); break;
        case GCS_BTN_EXIT: gcs_model_stop(ui->model); hide_drawer(ui); break;
        case GCS_BTN_MAP: show_workspace(ui, true); break;
        case GCS_BTN_VIDEO: show_workspace(ui, false); break;
        case GCS_BTN_CANCEL: gcs_model_cancel(ui->model); break;
        default: break;
    }
    gcs_ui_refresh(ui);
}

static void metric(gcs_ui_t *ui, int index, const char *name, int x)
{
    ui->metric_titles[index] = label(ui->root, name, x, 937, 180, GCS_COLOR_MUTED);
    ui->values[index] = label(ui->root, "--", x, 975, 184, GCS_COLOR_TEXT);
    lv_obj_set_style_text_font(ui->values[index], &lv_font_montserrat_38, 0);
}

void gcs_ui_refresh(gcs_ui_t *ui)
{
    uint64_t now = ui->hooks.now_ms();
    if (ui->hooks.poll) ui->hooks.poll(ui->model, &ui->local);
    gcs_cloud_view_input(ui->cloud, ui->local.joystick_valid && gcs_ui_wants_sticks(ui) ?
        ui->local.joystick : NULL, ui->local.joystick_sample);
    gcs_model_tick(ui->model, now);
    gcs_cloud_view_set_now(ui->cloud,now);
    bool fresh = gcs_model_fresh(ui->model, now);
    bool can = gcs_model_can_rehearse(ui->model, now);
    text_set(ui->state, gcs_model_state(ui->model, now));
    char buf[128];
    const char *mode = gcs_model_field_valid(ui->model,GCS_MODE,now) ? ui->model->sample.mode : "--";
    snprintf(buf, sizeof(buf), "模式 %s", mode);
    text_set(ui->mode, buf);
    int64_t age = gcs_model_age(ui->model, now);
    if (age < 0) snprintf(buf, sizeof(buf), "尚无遥测样本");
    else snprintf(buf, sizeof(buf), ui->model->sample.per_field_expiry ? "界面快照年龄 %.1f s" : "样本年龄 %.1f s", (double)age / 1000.0);
    text_set(ui->age, buf);
    if (gcs_model_field_valid(ui->model,GCS_BATTERY,now)) snprintf(buf, sizeof(buf), "飞机 %d%%", ui->model->sample.battery_pct);
    else if (gcs_model_field_valid(ui->model,GCS_VOLTAGE,now)) snprintf(buf,sizeof(buf),"飞机 %.2f V",(double)ui->model->sample.battery_voltage_v);
    else snprintf(buf, sizeof(buf), "飞机 --");
    text_set(ui->air, buf);
    if (ui->local.remote_valid) snprintf(buf, sizeof(buf), "遥控器 %d%%", ui->local.remote_pct);
    else snprintf(buf, sizeof(buf), "遥控器 --");
    text_set(ui->remote, buf);
    if (gcs_model_field_valid(ui->model,GCS_SATELLITES,now)) snprintf(buf, sizeof(buf), "GPS / GNSS %d", ui->model->sample.satellites);
    else if (gcs_model_field_valid(ui->model,GCS_GPS,now)) snprintf(buf,sizeof(buf),"GPS FIX %d",ui->model->sample.gps_fix);
    else snprintf(buf, sizeof(buf), "GPS / GNSS --");
    text_set(ui->gnss, buf);
    char gps[128],modules[160];
    if(gcs_model_field_valid(ui->model,GCS_GPS,now)) snprintf(gps,sizeof(gps),"纬度 %.6f\n经度 %.6f\nWGS84 %.1f m",
        ui->model->sample.latitude_deg,ui->model->sample.longitude_deg,ui->model->sample.altitude_wgs84_m);
    else snprintf(gps,sizeof(gps),"GPS --");
    if(gcs_model_field_valid(ui->model,GCS_MODULES,now)) snprintf(modules,sizeof(modules),"已知 %u   正常 %u\n异常 %u   退出 %u\n未知 %u",
        ui->model->sample.modules_known,ui->model->sample.modules_healthy,ui->model->sample.modules_degraded,
        ui->model->sample.modules_dead,ui->model->sample.modules_unknown);
    else snprintf(modules,sizeof(modules),"模块状态未知");
    text_set(ui->gps,gps);
    text_set(ui->modules,modules);
    text_set(ui->metric_titles[0],ui->model->sample.local_coordinates ? "局部 Z" : "相对高度");
    text_set(ui->metric_titles[4],ui->model->sample.local_coordinates ? "局部偏航" : "航向");
    char rf[32], wifi[32];
    if (ui->local.radio_valid) snprintf(rf, sizeof(rf), "%d", ui->local.radio_rssi);
    else snprintf(rf, sizeof(rf), "--");
    if (ui->local.wifi_valid) snprintf(wifi, sizeof(wifi), "%d dBm", ui->local.wifi_rssi);
    else snprintf(wifi, sizeof(wifi), "--");
    snprintf(buf, sizeof(buf), "信号 RF %s", rf);
    text_set(ui->signal, buf);
    snprintf(buf, sizeof(buf), "RF %s\nWi-Fi %s", rf, wifi);
    text_set(ui->local_link, buf);
    bool demo_video=ui->model->source==GCS_SIMULATION;
    bool video_active=ui->local.video_valid && ui->local.video_active && !demo_video;
    text_set(ui->video,video_active ? "收到视频码流" : "");
    if (video_active) lv_obj_add_flag(ui->video_empty,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(ui->video_empty,LV_OBJ_FLAG_HIDDEN);
    text_set(ui->placeholder,demo_video ? "模拟演示未接入飞机视频" : "等待飞机图传");
    const bool cloud_open = !lv_obj_has_flag(ui->map, LV_OBJ_FLAG_HIDDEN);
    const gcs_control_t tabs[] = {GCS_BTN_VIDEO, GCS_BTN_MAP, GCS_BTN_INSTRUMENTS, GCS_BTN_MESSAGES, GCS_BTN_DEMO, GCS_BTN_SETTINGS};
    const bool active[] = {!cloud_open, cloud_open, ui->drawer_page==DRAWER_INSTRUMENTS, ui->drawer_page==DRAWER_MESSAGES,
        ui->drawer_page==DRAWER_DEMO, ui->drawer_page==DRAWER_SETTINGS};
    for (unsigned i=0; i<sizeof(tabs)/sizeof(tabs[0]); i++) {
        lv_obj_t *tab = ui->buttons[tabs[i]];
        if (active[i] && !lv_obj_has_state(tab, LV_STATE_CHECKED)) lv_obj_add_state(tab, LV_STATE_CHECKED);
        if (!active[i] && lv_obj_has_state(tab, LV_STATE_CHECKED)) lv_obj_clear_state(tab, LV_STATE_CHECKED);
    }
    for (int i = 0; i < 5; i++) enable(ui->buttons[i], can);
    enable(ui->buttons[GCS_BTN_START], ui->model->source != GCS_EXTERNAL);
    enable(ui->buttons[GCS_BTN_PAUSE], ui->model->source == GCS_SIMULATION && ui->model->connected);
    enable(ui->buttons[GCS_BTN_CONNECTION], ui->model->source == GCS_SIMULATION);
    enable(ui->buttons[GCS_BTN_EXIT], ui->model->source == GCS_SIMULATION);
    if (ui->modal && ui->model->pending == GCS_ACTION_NONE) {
        lv_timer_pause(ui->slide_timer);
        ui->slide_state=SLIDE_IDLE;
        lv_obj_del(ui->modal); ui->modal = NULL;
        ui->buttons[GCS_BTN_CANCEL] = ui->buttons[GCS_CONFIRM_SLIDER] = NULL;
    }
    const uint32_t bits[] = {GCS_ALTITUDE, GCS_SPEED, GCS_VERTICAL, GCS_DISTANCE, GCS_HEADING};
    const float values[] = {ui->model->sample.altitude_m, ui->model->sample.speed_mps,
        ui->model->sample.vertical_mps, ui->model->sample.distance_m, ui->model->sample.heading_deg};
    const char *units[] = {"m", "m/s", "m/s", "m", "deg"};
    for (int i = 0; i < 5; i++) {
        bool field_fresh=gcs_model_field_valid(ui->model,bits[i],now);
        if (field_fresh) snprintf(buf, sizeof(buf), "%.1f %s", (double)values[i], units[i]);
        else snprintf(buf, sizeof(buf), "--");
        text_set(ui->values[i], buf);
        uint32_t color = field_fresh ? GCS_COLOR_TEXT : GCS_COLOR_MUTED;
        if (lv_color_to32(lv_obj_get_style_text_color(ui->values[i], 0)) != lv_color_to32(lv_color_hex(color)))
            lv_obj_set_style_text_color(ui->values[i], lv_color_hex(color), 0);
    }
    uint32_t state_color = fresh ? GCS_COLOR_TEXT : GCS_COLOR_WARNING;
    if (lv_color_to32(lv_obj_get_style_text_color(ui->state, 0)) != lv_color_to32(lv_color_hex(state_color)))
        lv_obj_set_style_text_color(ui->state, lv_color_hex(state_color), 0);
    uint32_t air_color = fresh ? GCS_COLOR_TEXT : GCS_COLOR_MUTED;
    if (lv_color_to32(lv_obj_get_style_text_color(ui->air, 0)) != lv_color_to32(lv_color_hex(air_color)))
        lv_obj_set_style_text_color(ui->air, lv_color_hex(air_color), 0);
    if (ui->drawer_page == DRAWER_MESSAGES && ui->rendered_notices != ui->model->notice_revision)
        drawer(ui, DRAWER_MESSAGES);
}

bool gcs_ui_pinch(gcs_ui_t *ui, const lv_point_t points[2], bool starting)
{
    return ui && !ui->modal && !ui->drawer && lv_scr_act()==ui->root &&
        gcs_cloud_view_pinch(ui->cloud,points,starting);
}

bool gcs_ui_wants_sticks(gcs_ui_t *ui)
{
    return ui && ui->model->source!=GCS_EXTERNAL && !ui->modal && !ui->drawer &&
        lv_scr_act()==ui->root && gcs_cloud_view_data(ui->cloud)->cursor_mode;
}

static void refresh_timer(lv_timer_t *timer) { gcs_ui_refresh(timer->user_data); }

gcs_ui_t *gcs_ui_create(gcs_model_t *model, const gcs_ui_hooks_t *hooks)
{
    if (!model || !hooks || !hooks->now_ms) return NULL;
    gcs_ui_t *ui = calloc(1, sizeof(*ui));
    if (!ui) return NULL;
    ui->model = model; ui->hooks = *hooks;
    ui->root = box(NULL, 0, 0, 1920, 1080, 0, LV_OPA_TRANSP);
    lv_obj_clear_flag(ui->root, LV_OBJ_FLAG_CLICKABLE);
    ui->video_empty = box(ui->root, 0, 168, 1920, 768, GCS_COLOR_BACKGROUND, LV_OPA_COVER);
    ui->placeholder = label(ui->video_empty, "等待飞机图传", 480, 347, 960, GCS_COLOR_MUTED);
    lv_obj_set_style_text_align(ui->placeholder, LV_TEXT_ALIGN_CENTER, 0);

    box(ui->root, 0, 0, 1920, 84, GCS_COLOR_BAR, LV_OPA_COVER);
    box(ui->root, 0, 84, 1920, 84, GCS_COLOR_PANEL, LV_OPA_COVER);
    box(ui->root, 0, 83, 1920, 1, GCS_COLOR_BORDER, LV_OPA_COVER);
    box(ui->root, 20, 28, 6, 26, GCS_COLOR_ACCENT, LV_OPA_COVER);
    label(ui->root, "G11 巡检地面站", 42, 22, 268, GCS_COLOR_TEXT);
    button(ui, ui->root, GCS_BTN_VIDEO, "第一视角", 322, 7, 152, 70);
    button(ui, ui->root, GCS_BTN_MAP, "点云", 484, 7, 152, 70);
    ui->video = label(ui->root, "", 660, 22, 556, GCS_COLOR_MUTED);
    button(ui, ui->root, GCS_BTN_INSTRUMENTS, "仪表", 1244, 7, 156, 70);
    button(ui, ui->root, GCS_BTN_MESSAGES, LV_SYMBOL_LIST, 1410, 7, 156, 70);
    button(ui, ui->root, GCS_BTN_DEMO, "演示", 1576, 7, 156, 70);
    button(ui, ui->root, GCS_BTN_SETTINGS, LV_SYMBOL_SETTINGS, 1742, 7, 156, 70);
    label(ui->root, "飞行操作", 24, 103, 150, GCS_COLOR_MUTED);
    const char *titles[] = {"一键起飞", "开始巡检", "悬停", "返航", "降落"};
    for (int i = 0; i < 5; i++)
        button(ui, ui->root, (gcs_control_t)i, titles[i], 190 + i * 182, 91, 170, 70);

    box(ui->root, 0, 936, 1920, 144, GCS_COLOR_PANEL, LV_OPA_COVER);
    box(ui->root, 0, 936, 1920, 1, GCS_COLOR_BORDER, LV_OPA_COVER);
    metric(ui, 0, "相对高度", 24); metric(ui, 1, "水平速度", 214);
    metric(ui, 2, "垂直速度", 404); metric(ui, 3, "距返航点", 594);
    metric(ui, 4, "航向", 784);
    box(ui->root, 977, 947, 1, 66, GCS_COLOR_BORDER, LV_OPA_COVER);
    label(ui->root, "电量与遥测", 1000, 937, 884, GCS_COLOR_MUTED);
    ui->air = label(ui->root, "飞机 --", 1000, 975, 235, GCS_COLOR_TEXT);
    ui->remote = label(ui->root, "遥控器 --", 1248, 975, 216, GCS_COLOR_TEXT);
    ui->age = label(ui->root, "尚无遥测样本", 1480, 975, 418, GCS_COLOR_MUTED);
    lv_obj_set_height(ui->age, 42);
    lv_obj_set_style_text_align(ui->age, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(ui->age, LV_LABEL_LONG_DOT);

    box(ui->root, 0, 1022, 1920, 58, GCS_COLOR_BAR, LV_OPA_COVER);
    box(ui->root, 0, 1022, 1920, 1, GCS_COLOR_BORDER, LV_OPA_COVER);
    ui->signal = label(ui->root, "信号 RF --", 24, 1033, 270, GCS_COLOR_MUTED);
    ui->gnss = label(ui->root, "GPS / GNSS --", 336, 1033, 252, GCS_COLOR_MUTED);
    label(ui->root, "姿态 --", 604, 1033, 218, GCS_COLOR_MUTED);
    ui->mode = label(ui->root, "模式 --", 866, 1033, 600, GCS_COLOR_TEXT);
    lv_obj_set_height(ui->mode, 42);
    lv_label_set_long_mode(ui->mode, LV_LABEL_LONG_DOT);
    ui->state = label(ui->root, "未连接飞机", 1488, 1033, 410, GCS_COLOR_WARNING);
    lv_obj_set_style_text_align(ui->state, LV_TEXT_ALIGN_RIGHT, 0);
    ui->map = box(ui->root, 0, 168, 1920, 768, GCS_COLOR_PANEL, LV_OPA_COVER);
    lv_obj_t *map_content=box(ui->map,16,12,1888,744,GCS_COLOR_PANEL,LV_OPA_COVER);
    ui->cloud = gcs_cloud_view_create(map_content, model);
    if (!ui->cloud) { lv_obj_del(ui->root); free(ui); return NULL; }
    lv_obj_add_flag(ui->map, LV_OBJ_FLAG_HIDDEN);
    ui->timer = lv_timer_create(refresh_timer, 100, ui);
    ui->slide_timer=lv_timer_create(finish_slide,SLIDE_HOLD_MS,ui);
    if (!ui->timer || !ui->slide_timer) { gcs_ui_destroy(ui); return NULL; }
    lv_timer_pause(ui->slide_timer);
    if (getenv("GCS_CLOUD_BENCHMARK")) show_workspace(ui,true);
    gcs_ui_refresh(ui);
    return ui;
}

void gcs_ui_destroy(gcs_ui_t *ui)
{
    if (!ui) return;
    gcs_cloud_view_destroy(ui->cloud);
    if (ui->timer) lv_timer_del(ui->timer);
    if (ui->slide_timer) lv_timer_del(ui->slide_timer);
    lv_obj_del(ui->root);
    free(ui);
}
lv_obj_t *gcs_ui_screen(gcs_ui_t *ui) { return ui->root; }
gcs_cloud_view_t *gcs_ui_cloud(gcs_ui_t *ui) { return ui->cloud; }
lv_obj_t *gcs_ui_control(gcs_ui_t *ui, gcs_control_t control)
{
    return control >= 0 && control < GCS_CONTROL_COUNT ? ui->buttons[control] : NULL;
}
