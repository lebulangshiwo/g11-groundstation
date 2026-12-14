#include "gcs_model.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    gcs_model_t m;
    gcs_model_init(&m);
    assert(!m.has_sample && !gcs_model_can_rehearse(&m, 0));
    assert(!gcs_model_request(&m, GCS_TAKEOFF, 0));
    gcs_model_start_simulation(&m, 0);
    assert(gcs_model_fresh(&m, 0)); /* timestamp zero is a valid first sample */
    assert(gcs_model_request(&m, GCS_TAKEOFF, 0));
    assert(!gcs_model_confirm(&m, 99, 0) && m.pending == GCS_TAKEOFF);
    assert(gcs_model_confirm(&m, 100, 0));
    assert(m.simulated_actions == 1 && !gcs_model_confirm(&m, 100, 0));
    assert(!strcmp(m.sample.mode, "起飞演练"));
    assert(gcs_model_request(&m, GCS_INSPECT, 0));
    gcs_model_pause(&m, true);
    assert(m.pending == GCS_ACTION_NONE);
    assert(gcs_model_fresh(&m, 1499) && !gcs_model_fresh(&m, 1500));
    assert(!gcs_model_confirm(&m, 100, 1500));
    gcs_model_sim_connection(&m, false, 1500);
    assert(gcs_model_age(&m, 3000) == 3000 && !gcs_model_can_rehearse(&m, 3000));
    gcs_model_sim_connection(&m, true, 3000);
    assert(gcs_model_fresh(&m, 3000));
    gcs_model_stop(&m);
    assert(!m.has_sample && gcs_model_age(&m, 4000) == -1);
    gcs_model_external_connection(&m, 10, true);
    assert(!gcs_model_fresh(&m, 4000));
    gcs_sample_t sample = {.sequence=0, .valid=GCS_ALTITUDE | GCS_BATTERY, .altitude_m=27.5f, .battery_pct=76};
    assert(gcs_model_receive(&m, 10, &sample, 4000));
    assert(gcs_model_fresh(&m, 4000) && !gcs_model_can_rehearse(&m, 4000));
    assert(!gcs_model_request(&m, GCS_TAKEOFF, 4000));
    assert(!(m.sample.valid & GCS_SPEED)); /* missing scalar is not a measured zero */
    assert(!gcs_model_receive(&m, 10, &sample, 4500)); /* duplicate does not refresh age */
    assert(m.received_ms == 4000);
    sample.sequence = 2;
    assert(gcs_model_receive(&m, 10, &sample, 4600));
    sample.sequence = 1;
    assert(!gcs_model_receive(&m, 10, &sample, 4700));
    gcs_model_external_connection(&m, 11, true);
    assert(!m.has_sample && !gcs_model_receive(&m, 10, &sample, 4800));
    sample.valid = 255; sample.sequence = 0; sample.altitude_m = NAN; sample.speed_mps = NAN;
    sample.distance_m = -2; sample.battery_pct = 101; sample.satellites = -1;
    assert(gcs_model_receive(&m, 11, &sample, 4900));
    assert(!(m.sample.valid & (GCS_ALTITUDE | GCS_SPEED | GCS_DISTANCE | GCS_BATTERY | GCS_SATELLITES | GCS_MODE)));
    gcs_model_external_connection(&m, 10, false);
    assert(m.epoch == 11 && m.connected);
    gcs_model_external_connection(&m, 11, false);
    sample.sequence = 1;
    assert(!gcs_model_receive(&m, 11, &sample, 5000));
    for (int i=0; i<100; i++) gcs_model_notice(&m, "bounded event");
    assert(m.notice_count == GCS_NOTICE_COUNT);
    puts("PASS: offline, timestamp-zero, half slide, exactly-once, stale boundary, disconnect age, reconnect, unknown fields, epoch/sequence rejection, external command lock, bounded notices");
    return 0;
}
