#include "gcs_model.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

void gcs_model_init(gcs_model_t *m)
{
    memset(m, 0, sizeof(*m));
    snprintf(m->simulated_mode, sizeof(m->simulated_mode), "定点悬停");
}

void gcs_model_notice(gcs_model_t *m, const char *text)
{
    unsigned count = m->notice_count < GCS_NOTICE_COUNT ? m->notice_count : GCS_NOTICE_COUNT - 1;
    memmove(m->notices[1], m->notices[0], count * sizeof(m->notices[0]));
    snprintf(m->notices[0], sizeof(m->notices[0]), "%s", text);
    if (m->notice_count < GCS_NOTICE_COUNT) m->notice_count++;
    m->notice_revision++;
}

static void simulate_sample(gcs_model_t *m, uint64_t now)
{
    gcs_sample_t *s = &m->sample;
    s->sequence = ++m->sequence;
    s->valid = 255;
    s->per_field_expiry = s->local_coordinates = s->test_source = false;
    s->altitude_m = 24.0f;
    s->speed_mps = strcmp(m->simulated_mode, "巡检演练") == 0 ? 2.4f : 0.1f;
    s->vertical_mps = 0.0f;
    s->distance_m = 86.4f;
    s->heading_deg = 127.0f;
    s->battery_pct = 82;
    s->satellites = 18;
    snprintf(s->mode, sizeof(s->mode), "%s", m->simulated_mode);
    m->has_sample = true;
    m->received_ms = m->simulated_ms = now;
}

void gcs_model_start_simulation(gcs_model_t *m, uint64_t now)
{
    m->source = GCS_SIMULATION;
    m->connected = true;
    m->paused = false;
    m->pending = GCS_ACTION_NONE;
    m->sequence = 0;
    snprintf(m->simulated_mode, sizeof(m->simulated_mode), "定点悬停");
    simulate_sample(m, now);
    gcs_model_notice(m, "已开始模拟演示，所有飞行操作仅本地演练。");
}

void gcs_model_stop(gcs_model_t *m)
{
    m->source = GCS_OFFLINE;
    m->connected = m->paused = m->has_sample = false;
    m->pending = GCS_ACTION_NONE;
    memset(&m->sample, 0, sizeof(m->sample));
    gcs_model_notice(m, "已退出模拟，等待正式通信接入。");
}

void gcs_model_sim_connection(gcs_model_t *m, bool connected, uint64_t now)
{
    if (m->source != GCS_SIMULATION) return;
    m->connected = connected;
    m->pending = GCS_ACTION_NONE;
    if (connected) {
        m->paused = false;
        simulate_sample(m, now);
    }
    gcs_model_notice(m, connected ? "模拟链路已恢复。" : "模拟已断开，保留最后样本并锁定操作。");
}

void gcs_model_pause(gcs_model_t *m, bool paused)
{
    if (m->source != GCS_SIMULATION || !m->connected) return;
    m->paused = paused;
    m->pending = GCS_ACTION_NONE;
    gcs_model_notice(m, paused ? "已暂停样本，超过 1.5 秒后标记过期。" : "模拟样本已恢复。");
}

void gcs_model_external_connection(gcs_model_t *m, uint64_t epoch, bool connected)
{
    if (m->source == GCS_EXTERNAL && epoch < m->epoch) return;
    if (m->source != GCS_EXTERNAL || epoch != m->epoch) {
        m->has_sample = false;
        m->sequence = 0;
        memset(&m->sample, 0, sizeof(m->sample));
    }
    m->epoch = epoch;
    m->source = GCS_EXTERNAL;
    m->connected = connected;
    m->pending = GCS_ACTION_NONE;
    m->paused = false;
}

bool gcs_model_receive(gcs_model_t *m, uint64_t epoch, const gcs_sample_t *s, uint64_t received)
{
    if (!s || m->source != GCS_EXTERNAL || !m->connected || epoch != m->epoch) return false;
    if (m->has_sample && (s->sequence <= m->sequence || received < m->received_ms)) return false;
    m->sample = *s;
    m->sample.mode[sizeof(m->sample.mode) - 1] = 0;
    m->sample.position_frame[sizeof(m->sample.position_frame) - 1] = 0;
    if (!isfinite(s->altitude_m)) m->sample.valid &= ~GCS_ALTITUDE;
    if (!isfinite(s->speed_mps) || s->speed_mps < 0) m->sample.valid &= ~GCS_SPEED;
    if (!isfinite(s->vertical_mps)) m->sample.valid &= ~GCS_VERTICAL;
    if (!isfinite(s->distance_m) || s->distance_m < 0) m->sample.valid &= ~GCS_DISTANCE;
    if (!isfinite(s->heading_deg)) m->sample.valid &= ~GCS_HEADING;
    if (s->battery_pct < 0 || s->battery_pct > 100) m->sample.valid &= ~GCS_BATTERY;
    if (s->satellites < 0 || s->satellites > 255) m->sample.valid &= ~GCS_SATELLITES;
    if (!m->sample.mode[0]) m->sample.valid &= ~GCS_MODE;
    if (!isfinite(s->battery_voltage_v) || s->battery_voltage_v < 0) m->sample.valid &= ~GCS_VOLTAGE;
    for (unsigned i=0; i<3; ++i) if (!isfinite(s->position_m[i])) m->sample.valid &= ~GCS_POSITION;
    if (!isfinite(s->latitude_deg) || !isfinite(s->longitude_deg) || !isfinite(s->altitude_wgs84_m) ||
        s->latitude_deg < -90 || s->latitude_deg > 90 || s->longitude_deg < -180 || s->longitude_deg > 180 ||
        s->gps_fix < 0 || s->gps_fix > 2) m->sample.valid &= ~GCS_GPS;
    m->sequence = s->sequence;
    m->received_ms = received;
    m->has_sample = true;
    return true;
}

int64_t gcs_model_age(const gcs_model_t *m, uint64_t now)
{
    if (!m->has_sample) return -1;
    return now >= m->received_ms ? (int64_t)(now - m->received_ms) : 0;
}

bool gcs_model_fresh(const gcs_model_t *m, uint64_t now)
{
    if (!m->connected || !m->has_sample) return false;
    if (!m->sample.per_field_expiry) return gcs_model_age(m, now) < GCS_STALE_MS;
    for (unsigned i=0; i<GCS_FIELD_COUNT; ++i)
        if (gcs_model_field_valid(m, 1u << i, now)) return true;
    return false;
}

bool gcs_model_field_valid(const gcs_model_t *m, uint32_t bit, uint64_t now)
{
    if (!m->connected || !m->has_sample || !(m->sample.valid & bit)) return false;
    for (unsigned i=0; i<GCS_FIELD_COUNT; ++i) if (bit == (1u << i))
        return gcs_model_age(m, now) < (m->sample.per_field_expiry ? m->sample.valid_for_ms[i] : GCS_STALE_MS);
    return false;
}

bool gcs_model_can_rehearse(const gcs_model_t *m, uint64_t now)
{
    return m->source == GCS_SIMULATION && gcs_model_fresh(m, now);
}

void gcs_model_tick(gcs_model_t *m, uint64_t now)
{
    if (m->source == GCS_SIMULATION && m->connected && !m->paused && now - m->simulated_ms >= 500)
        simulate_sample(m, now);
    if (!gcs_model_fresh(m, now)) m->pending = GCS_ACTION_NONE;
}

const char *gcs_action_name(gcs_action_t action)
{
    static const char *names[] = {"", "起飞", "巡检", "悬停", "返航", "降落"};
    return action >= GCS_ACTION_NONE && action <= GCS_LAND ? names[action] : "";
}

bool gcs_model_request(gcs_model_t *m, gcs_action_t action, uint64_t now)
{
    if (!gcs_model_can_rehearse(m, now) || action <= GCS_ACTION_NONE || action > GCS_LAND) return false;
    m->pending = action;
    return true;
}

void gcs_model_cancel(gcs_model_t *m) { m->pending = GCS_ACTION_NONE; }

bool gcs_model_confirm(gcs_model_t *m, unsigned percent, uint64_t now)
{
    if (!gcs_model_can_rehearse(m, now)) { gcs_model_cancel(m); return false; }
    if (percent < 100 || m->pending == GCS_ACTION_NONE) return false;
    snprintf(m->simulated_mode, sizeof(m->simulated_mode), "%s演练", gcs_action_name(m->pending));
    m->simulated_actions++;
    gcs_model_cancel(m);
    simulate_sample(m, now);
    gcs_model_notice(m, "模拟操作已确认，未向飞机发送指令。");
    return true;
}

const char *gcs_model_state(const gcs_model_t *m, uint64_t now)
{
    if (m->source == GCS_OFFLINE) return "未连接飞机";
    if (!m->connected) return m->source == GCS_SIMULATION ? "模拟已断开" : "数据链路断开";
    if (!m->has_sample) return "等待有效样本";
    if (!gcs_model_fresh(m, now)) return "遥测已过期";
    if (m->source == GCS_SIMULATION) return "模拟链路正常";
    if (m->sample.per_field_expiry) return m->sample.test_source ? "测试遥测可用" : "部分遥测可用";
    return "外部遥测正常";
}
