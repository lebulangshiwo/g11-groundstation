#ifndef GCS_MODEL_H
#define GCS_MODEL_H

#include <stdbool.h>
#include <stdint.h>

#define GCS_STALE_MS 1500u
#define GCS_NOTICE_COUNT 16
#define GCS_MODE_BYTES 64
#define GCS_FIELD_COUNT 12

typedef enum { GCS_OFFLINE, GCS_SIMULATION, GCS_EXTERNAL } gcs_source_t;
typedef enum { GCS_ACTION_NONE, GCS_TAKEOFF, GCS_INSPECT, GCS_HOLD, GCS_RETURN, GCS_LAND } gcs_action_t;
enum {
    GCS_ALTITUDE = 1u, GCS_SPEED = 2u, GCS_VERTICAL = 4u, GCS_DISTANCE = 8u,
    GCS_HEADING = 16u, GCS_BATTERY = 32u, GCS_SATELLITES = 64u, GCS_MODE = 128u,
    GCS_VOLTAGE = 256u, GCS_POSITION = 512u, GCS_GPS = 1024u, GCS_MODULES = 2048u
};
typedef struct {
    uint64_t sequence;
    uint32_t valid;
    float altitude_m, speed_mps, vertical_mps, distance_m, heading_deg;
    int battery_pct, satellites;
    char mode[GCS_MODE_BYTES];
    /* A projected SDK view may update while an individual source has expired.
     * Remaining lifetimes are measured at projection, never a new source sample. */
    bool per_field_expiry, local_coordinates, test_source;
    uint32_t valid_for_ms[GCS_FIELD_COUNT];
    float battery_voltage_v, position_m[3];
    double latitude_deg, longitude_deg, altitude_wgs84_m;
    int gps_fix;
    unsigned modules_known, modules_healthy, modules_degraded, modules_dead, modules_unknown;
    char position_frame[64];
} gcs_sample_t;

typedef struct {
    gcs_source_t source;
    bool connected, paused, has_sample;
    uint64_t epoch, received_ms, sequence, simulated_ms;
    gcs_sample_t sample;
    gcs_action_t pending;
    unsigned simulated_actions;
    char simulated_mode[GCS_MODE_BYTES];
    char notices[GCS_NOTICE_COUNT][160];
    unsigned notice_count;
    uint64_t notice_revision;
} gcs_model_t;

void gcs_model_init(gcs_model_t *model);
void gcs_model_notice(gcs_model_t *model, const char *message);
void gcs_model_start_simulation(gcs_model_t *model, uint64_t now_ms);
void gcs_model_stop(gcs_model_t *model);
void gcs_model_sim_connection(gcs_model_t *model, bool connected, uint64_t now_ms);
void gcs_model_pause(gcs_model_t *model, bool paused);
void gcs_model_external_connection(gcs_model_t *model, uint64_t epoch, bool connected);
bool gcs_model_receive(gcs_model_t *model, uint64_t epoch, const gcs_sample_t *sample, uint64_t received_ms);
void gcs_model_tick(gcs_model_t *model, uint64_t now_ms);
int64_t gcs_model_age(const gcs_model_t *model, uint64_t now_ms);
bool gcs_model_fresh(const gcs_model_t *model, uint64_t now_ms);
bool gcs_model_field_valid(const gcs_model_t *model, uint32_t bit, uint64_t now_ms);
bool gcs_model_can_rehearse(const gcs_model_t *model, uint64_t now_ms);
bool gcs_model_request(gcs_model_t *model, gcs_action_t action, uint64_t now_ms);
bool gcs_model_confirm(gcs_model_t *model, unsigned slider_percent, uint64_t now_ms);
void gcs_model_cancel(gcs_model_t *model);
const char *gcs_action_name(gcs_action_t action);
const char *gcs_model_state(const gcs_model_t *model, uint64_t now_ms);

#endif
