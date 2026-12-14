#ifndef GCS_NETBRIDGE_LOADER_H
#define GCS_NETBRIDGE_LOADER_H
#include "gcs_model.h"
#include "gcs_live_cloud.h"
/* Optional native runtime. Starts only when both GCS_NETBRIDGE_LIBRARY and
 * GCS_NETBRIDGE_CONFIG are explicitly configured. Never loads Python/Qt/ROS. */
void gcs_netbridge_start(void (*connection)(uint64_t, bool),
                         bool (*submit)(uint64_t, const gcs_sample_t *),
                         void (*cloud)(int, const gcs_live_cloud_frame_t *));
#endif
