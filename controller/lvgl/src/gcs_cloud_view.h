#ifndef GCS_CLOUD_VIEW_H
#define GCS_CLOUD_VIEW_H
#include "gcs_cloud.h"
#include "gcs_model.h"
#include "gcs_live_cloud.h"
#include "lvgl.h"
#define GCS_STICK_CHANNELS 16
typedef enum {
    CLOUD_ZOOM_IN, CLOUD_ZOOM_OUT, CLOUD_FIT, CLOUD_VIEW, CLOUD_PICK_MODE,
    CLOUD_CURSOR_MODE, CLOUD_NEXT, CLOUD_CONFIRM, CLOUD_PAN_MODE, CLOUD_TOPOLOGY, CLOUD_SOURCE,
    CLOUD_CALIBRATE, CLOUD_ROUTE_UNDO, CLOUD_FOLLOW, CLOUD_GROUND, CLOUD_CONTROLS
} gcs_cloud_control_t;
typedef struct gcs_cloud_view gcs_cloud_view_t;
gcs_cloud_view_t *gcs_cloud_view_create(lv_obj_t *parent, gcs_model_t *model);
void gcs_cloud_view_destroy(gcs_cloud_view_t *view);
bool gcs_cloud_view_pinch(gcs_cloud_view_t *view, const lv_point_t points[2], bool starting);
void gcs_cloud_view_set_now(gcs_cloud_view_t *view, uint64_t now);
void gcs_cloud_view_visible(gcs_cloud_view_t *view, bool visible);
void gcs_cloud_view_input(gcs_cloud_view_t *view, const uint16_t *channels, uint64_t sample);
void gcs_cloud_view_set_live(gcs_cloud_view_t *view, bool available, bool fresh,
                            const gcs_live_cloud_frame_t *update, uint64_t sequence);
gcs_cloud_t *gcs_cloud_view_data(gcs_cloud_view_t *view);
lv_obj_t *gcs_cloud_view_control(gcs_cloud_view_t *view, gcs_cloud_control_t id);
lv_obj_t *gcs_cloud_view_canvas(gcs_cloud_view_t *view);
#endif
