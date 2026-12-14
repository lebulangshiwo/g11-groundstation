#define _POSIX_C_SOURCE 200809L
#include "g11_platform.h"
#include "hal_rc_tuner.h"
#include "hal_wireless.h"
#include "hal_wifi.h"
#include "hal_videoplayer.h"
#include "yunzhuo_main.h"
#include "async_worker.h"
#include "gcs_netbridge_loader.h"
#include <linux/input.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static gcs_model_t model;
static gcs_ui_t *ui;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t last_poll_ms;
static void schedule_poll(uint64_t now);
static void schedule_stick(uint64_t now);
static uint64_t last_stick_ms;
static struct {
    gcs_local_status_t local;
    uint64_t local_ms, epoch, received_ms, last_sequence;
    bool connection_dirty, connected, sample_dirty, has_sequence;
    gcs_sample_t latest;
    uint16_t stick[GCS_STICK_CHANNELS];
    uint64_t stick_ms;
    bool stick_valid;
    gcs_live_cloud_frame_t cloud;
    uint64_t cloud_ms,cloud_sequence;
    int cloud_status;
} mailbox;

enum { G11_TOUCH_SLOTS=16 };
static struct {
    struct {
        lv_point_t point;
        bool active, has_x, has_y;
        int tracking_id;
    } contacts[G11_TOUCH_SLOTS];
    int slot, first, second, primary, primary_id;
    bool pinching, suppress, cancel_pointer, dropped, has_primary;
} touch;

static void finish_touch_report(void)
{
    int pair[2];
    unsigned count=0;
    for (int i=0;i<G11_TOUCH_SLOTS;i++) {
        if (!touch.contacts[i].active) continue;
        if (count<2) pair[count]=i;
        count++;
    }
    if (!count) {
        touch.suppress=false;
        touch.has_primary=false;
    }
    if (count && !touch.suppress && ui && lv_scr_act()==gcs_ui_screen(ui)) {
        int tracking_id=touch.contacts[pair[0]].tracking_id;
        bool handoff=touch.has_primary && (touch.primary!=pair[0] || touch.primary_id!=tracking_id);
        if (count>=2 || handoff) {
            touch.suppress=true;
            touch.cancel_pointer=true;
        } else {
            touch.has_primary=true;
            touch.primary=pair[0];
            touch.primary_id=tracking_id;
        }
    }
    if (count!=2 || !touch.suppress) {
        touch.pinching=false;
        return;
    }
    int first=pair[0], second=pair[1];
    if (!touch.contacts[first].has_x || !touch.contacts[first].has_y ||
        !touch.contacts[second].has_x || !touch.contacts[second].has_y) return;

    lv_point_t points[]={touch.contacts[first].point,touch.contacts[second].point};
    bool starting=!touch.pinching || touch.first!=first || touch.second!=second;
    touch.pinching=gcs_ui_pinch(ui,points,starting);
    touch.first=first;
    touch.second=second;
}

void gcs_g11_touch_event(const struct input_event *event)
{
    if (event->type==EV_SYN && event->code==SYN_DROPPED) {
        /* Discard an incomplete contact sequence and wait for the next release. */
        memset(&touch,0,sizeof(touch));
        touch.suppress=touch.cancel_pointer=touch.dropped=true;
    }
    if (touch.dropped) {
        if (event->type==EV_KEY && event->code==BTN_TOUCH && event->value==0)
            touch.dropped=false;
        return;
    }
    if (event->type==EV_SYN && event->code==SYN_REPORT) {
        finish_touch_report();
        return;
    }
    if (event->type!=EV_ABS) return;
    if (event->code==ABS_MT_SLOT) {
        touch.slot=event->value;
        return;
    }
    int slot=touch.slot;
    if (slot<0 || slot>=G11_TOUCH_SLOTS) return;
    switch (event->code) {
    case ABS_MT_TRACKING_ID:
        touch.contacts[slot].active=event->value>=0;
        touch.contacts[slot].tracking_id=event->value;
        break;
    case ABS_MT_POSITION_X:
        touch.contacts[slot].point.x=event->value;
        touch.contacts[slot].has_x=true;
        break;
    case ABS_MT_POSITION_Y:
        touch.contacts[slot].point.y=event->value;
        touch.contacts[slot].has_y=true;
        break;
    }
}

void gcs_g11_touch_filter(lv_indev_data_t *data)
{
    /* Cancel the original press, then swallow pointer events until both fingers lift. */
    if (touch.cancel_pointer) lv_indev_wait_release(lv_indev_get_act());
    if (touch.suppress || touch.cancel_pointer) data->state=LV_INDEV_STATE_REL;
    touch.cancel_pointer=false;
}

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

void gcs_g11_external_connection(uint64_t epoch, bool connected)
{
    pthread_mutex_lock(&lock);
    if (epoch >= mailbox.epoch) {
        if (epoch != mailbox.epoch) mailbox.has_sequence = false;
        mailbox.epoch = epoch;
        mailbox.connected = connected;
        mailbox.connection_dirty = true;
        mailbox.sample_dirty = false;
    }
    pthread_mutex_unlock(&lock);
}

bool gcs_g11_submit_sample(uint64_t epoch, const gcs_sample_t *sample)
{
    if (!sample) return false;
    bool accepted = false;
    pthread_mutex_lock(&lock);
    if (mailbox.connected && epoch == mailbox.epoch && (!mailbox.has_sequence || sample->sequence > mailbox.last_sequence)) {
        mailbox.latest = *sample;
        mailbox.received_ms = monotonic_ms();
        mailbox.last_sequence = sample->sequence;
        mailbox.has_sequence = mailbox.sample_dirty = true;
        accepted = true;
    }
    pthread_mutex_unlock(&lock);
    return accepted;
}

static void submit_cloud(int status, const gcs_live_cloud_frame_t *frame)
{
    pthread_mutex_lock(&lock);
    mailbox.cloud_status=status;
    mailbox.cloud_ms=monotonic_ms();
    if (status==2 && frame) {
        mailbox.cloud=*frame;
        ++mailbox.cloud_sequence;
    }
    pthread_mutex_unlock(&lock);
}

static void consume(gcs_model_t *m, gcs_local_status_t *local)
{
    uint64_t now = monotonic_ms();
    schedule_poll(now);
    schedule_stick(now);
    pthread_mutex_lock(&lock);
    if (mailbox.local_ms && now - mailbox.local_ms < 2500) *local = mailbox.local;
    else *local = (gcs_local_status_t){0};
    local->joystick_valid=mailbox.stick_valid && now-mailbox.stick_ms<350;
    memcpy(local->joystick,mailbox.stick,sizeof(local->joystick));
    local->joystick_sample=mailbox.stick_ms;
    if (mailbox.connection_dirty) {
        gcs_model_external_connection(m, mailbox.epoch, mailbox.connected);
        mailbox.connection_dirty = false;
    }
    if (mailbox.sample_dirty) {
        gcs_model_receive(m, mailbox.epoch, &mailbox.latest, mailbox.received_ms);
        mailbox.sample_dirty = false;
    }
    if (ui) {
        bool ready=mailbox.cloud_ms && now-mailbox.cloud_ms<1000 && mailbox.cloud_status>=0;
        gcs_cloud_view_set_live(gcs_ui_cloud(ui),ready,ready && mailbox.cloud_status>0,
            &mailbox.cloud,mailbox.cloud_sequence);
    }
    pthread_mutex_unlock(&lock);
}

typedef struct {
    gcs_local_status_t status;
    uint64_t remote_ms, radio_ms, wifi_ms, video_ms;
} poll_job_t;

/* Share the vendor work queue with its video/settings actions. No second player
 * client/daemon or UART owner; HAL calls never run on the LVGL thread. */
static void poll_execute(void *data, int *result)
{
        poll_job_t *job = data;
        gcs_local_status_t *status = &job->status;
        hal_mcu_status_t remote = {0};
        hal_freqinfo_t radio = {0};
        StatusPayload_t video = {0};
        if (hal_get_mcu_status(&remote) == 0 && remote.vbat > 0 && remote.bat_duty <= 100) {
            status->remote_valid = true; status->remote_pct = remote.bat_duty;
        }
        job->remote_ms = monotonic_ms();
        if (hal_wireless_get_freq(&radio) == 0) {
            status->radio_valid = true; status->radio_rssi = radio.rssi;
        }
        job->radio_ms = monotonic_ms();
        int wifi = hal_wifi_get_rssi();
        if (wifi != -999 && wifi < 0 && wifi >= -127) { status->wifi_valid = true; status->wifi_rssi = wifi; }
        job->wifi_ms = monotonic_ms();
        if (hal_videoplayer_get_stream_status(&video) == 0) {
            status->video_valid = true;
            status->video_active = video.stream_active != 0 &&
                (video.current_mode == PLAY_MODE_RTSP || video.current_mode == PLAY_MODE_UDP);
        }
        job->video_ms = monotonic_ms();
        *result = 0;
}

static void poll_complete(int result, void *data)
{
    poll_job_t *job = data;
    uint64_t now = monotonic_ms();
    if (now - job->remote_ms >= 2500) job->status.remote_valid = false;
    if (now - job->radio_ms >= 2500) job->status.radio_valid = false;
    if (now - job->wifi_ms >= 2500) job->status.wifi_valid = false;
    if (now - job->video_ms >= 2500) job->status.video_valid = false;
    pthread_mutex_lock(&lock);
    mailbox.local = result == 0 ? job->status : (gcs_local_status_t){0};
    mailbox.local_ms = now;
    pthread_mutex_unlock(&lock);
    free(job);
}

static void schedule_poll(uint64_t now)
{
    /* At most one waiting poll plus the worker's current job. If the vendor drops
     * a result notification, a later poll can still recover without a stuck busy flag. */
    if (now - last_poll_ms < 500 || async_worker_queue_count() != 0) return;
    last_poll_ms = now;
    poll_job_t *job = calloc(1, sizeof(*job));
    if (job) {
        if (!async_worker_post(TASK_GET_STREAM_STATUS, poll_execute, poll_complete, job)) {
            free(job);
        }
    }
}

typedef struct { hal_joystickcfg_t channels; uint64_t received; } stick_job_t;
static void stick_execute(void *data,int *result)
{
    static FILE *trace;
    static bool trace_checked;
    static unsigned trace_samples;
    stick_job_t *job=data;
    *result=hal_rc_tuner_get_rudder(&job->channels);
    job->received=monotonic_ms();
    if (!trace_checked) {
        const char *path=getenv("GCS_STICK_TRACE");
        trace_checked=true;
        if (path && *path) trace=fopen(path,"w");
    }
    if (trace && *result==0) {
        char row[160];
        int offset=snprintf(row,sizeof(row),"%llu",(unsigned long long)job->received);
        for (unsigned i=0;i<GCS_STICK_CHANNELS;i++) {
            offset+=snprintf(row+offset,sizeof(row)-(size_t)offset,",%u",
                (unsigned)job->channels.rudder[i].value);
        }
        fprintf(trace,"%s\n",row);
        fflush(trace);
        if (++trace_samples>=1200) { fclose(trace); trace=NULL; }
    }
}
static void stick_complete(int result,void *data)
{
    stick_job_t *job=data;
    pthread_mutex_lock(&lock);
    mailbox.stick_valid=result==0;
    for (unsigned i=0;i<GCS_STICK_CHANNELS;i++) mailbox.stick[i]=job->channels.rudder[i].value;
    mailbox.stick_ms=job->received;
    pthread_mutex_unlock(&lock);free(job);
}
static void schedule_stick(uint64_t now)
{
    if(!gcs_ui_wants_sticks(ui) ||
        now-last_stick_ms<100 || async_worker_queue_count()!=0) return;
    last_stick_ms=now;
    stick_job_t *job=calloc(1,sizeof(*job));
    if(job && !async_worker_post(TASK_NONE,stick_execute,stick_complete,job)) free(job);
}

lv_obj_t *gcs_g11_screen_create(void)
{
    if (ui) return gcs_ui_screen(ui);
    gcs_model_init(&model);
    gcs_model_notice(&model, "G11 原生界面已加载，等待正式通信接入。");
    const gcs_ui_hooks_t hooks = {monotonic_ms, consume, ui_show_menu_screen};
    ui = gcs_ui_create(&model, &hooks);
    if (!ui) return NULL;
    gcs_netbridge_start(gcs_g11_external_connection,gcs_g11_submit_sample,submit_cloud);
    return gcs_ui_screen(ui);
}
