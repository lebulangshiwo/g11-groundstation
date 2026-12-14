#ifndef GCS_UI_H
#define GCS_UI_H
#include "lvgl.h"
#include "gcs_model.h"
#include "gcs_cloud_view.h"

typedef struct {
    bool remote_valid, radio_valid, wifi_valid, video_valid, video_active;
    int remote_pct, radio_rssi, wifi_rssi;
    bool joystick_valid;
    uint64_t joystick_sample;
    uint16_t joystick[GCS_STICK_CHANNELS];
} gcs_local_status_t;

typedef struct {
    uint64_t (*now_ms)(void);
    void (*poll)(gcs_model_t *, gcs_local_status_t *);
    void (*settings)(void);
} gcs_ui_hooks_t;
typedef struct gcs_ui gcs_ui_t;
typedef enum {
    GCS_BTN_TAKEOFF, GCS_BTN_INSPECT, GCS_BTN_HOLD, GCS_BTN_RETURN, GCS_BTN_LAND,
    GCS_BTN_DEMO, GCS_BTN_MAP, GCS_BTN_VIDEO, GCS_BTN_SETTINGS, GCS_BTN_MESSAGES, GCS_BTN_INSTRUMENTS,
    GCS_BTN_START, GCS_BTN_PAUSE, GCS_BTN_CONNECTION, GCS_BTN_EXIT,
    GCS_BTN_CLOSE, GCS_BTN_CANCEL, GCS_CONFIRM_SLIDER, GCS_CONTROL_COUNT
} gcs_control_t;
gcs_ui_t *gcs_ui_create(gcs_model_t *model, const gcs_ui_hooks_t *hooks);
void gcs_ui_destroy(gcs_ui_t *ui);
void gcs_ui_refresh(gcs_ui_t *ui);
lv_obj_t *gcs_ui_screen(gcs_ui_t *ui);
lv_obj_t *gcs_ui_control(gcs_ui_t *ui, gcs_control_t control);
gcs_cloud_view_t *gcs_ui_cloud(gcs_ui_t *ui);
bool gcs_ui_pinch(gcs_ui_t *ui, const lv_point_t points[2], bool starting);
bool gcs_ui_wants_sticks(gcs_ui_t *ui);
#endif
