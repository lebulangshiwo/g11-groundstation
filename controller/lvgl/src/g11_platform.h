#ifndef GCS_G11_PLATFORM_H
#define GCS_G11_PLATFORM_H
#include "gcs_ui.h"
lv_obj_t *gcs_g11_screen_create(void);
struct input_event;
void gcs_g11_touch_event(const struct input_event *event);
void gcs_g11_touch_filter(lv_indev_data_t *data);
/* Native adapter boundary, not a transport protocol. Epoch must increase on reconnect.
 * Callbacks may run on network threads; samples are copied to a single bounded slot.
 * The adapter must supply schema-validated UTF-8 values in the stated SI units. */
void gcs_g11_external_connection(uint64_t epoch, bool connected);
bool gcs_g11_submit_sample(uint64_t epoch, const gcs_sample_t *sample);
#endif
