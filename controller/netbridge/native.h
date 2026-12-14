#ifndef GCS_NETBRIDGE_NATIVE_H
#define GCS_NETBRIDGE_NATIVE_H
#include "gcs_model.h"
#include "gcs_live_cloud.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Local UI ABI v1, NOT an air/ground protocol. One A-only TelemetryClient.
 * All functions run on the adapter thread. No flight/action methods exist. */
unsigned gcs_netbridge_abi(void);
unsigned gcs_netbridge_sample_size(void);
const char *gcs_netbridge_sdk_version(void);
unsigned gcs_netbridge_cloud_size(void);
void *gcs_netbridge_open(const char *transport_path, char *error, unsigned error_size);
int gcs_netbridge_poll(void *client, gcs_sample_t *sample, bool *router_connected);
/* -1 unsupported, 0 no fresh frame, 1 unchanged fresh frame, 2 new frame copied. */
int gcs_netbridge_poll_cloud(void *client, gcs_live_cloud_frame_t *frame);
void gcs_netbridge_close(void *client);
#ifdef __cplusplus
}
#endif
#endif
