#ifndef GCS_LIVE_CLOUD_H
#define GCS_LIVE_CLOUD_H
#include <stdint.h>
#include <stdbool.h>

#define GCS_LIVE_MAX_POINTS 2048
#define GCS_NETBRIDGE_SDK_VERSION_REQUIRED "0.8.0"

typedef struct {
    uint32_t count;
    uint32_t source_points;
    char frame[129];
    bool simulated;
    float xyz[GCS_LIVE_MAX_POINTS][3];
} gcs_live_cloud_frame_t;
#endif
