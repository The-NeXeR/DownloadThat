#include "speed_monitor.h"
#include <string.h>

#define DT_SPEED_EMA_ALPHA 0.35

void dt_speed_init(DtSpeedTracker *t) {
    if (!t) return;
    memset(t, 0, sizeof(*t));
}

void dt_speed_slot_begin(DtSpeedTracker *t, int slot_idx) {
    if (!t || slot_idx < 0 || slot_idx >= DT_MAX_WORKER_SLOTS) return;
    t->slots[slot_idx].active = true;
    t->slots[slot_idx].last_downloaded_bytes = 0;
}

void dt_speed_slot_report_bytes(DtSpeedTracker *t, int slot_idx, uint64_t downloaded_bytes) {
    if (!t || slot_idx < 0 || slot_idx >= DT_MAX_WORKER_SLOTS) return;
    DtSpeedSlot *s = &t->slots[slot_idx];
    if (!s->active) {
        s->active = true;
        s->last_downloaded_bytes = downloaded_bytes;
        return;
    }

    if (downloaded_bytes >= s->last_downloaded_bytes) {
        uint64_t delta = downloaded_bytes - s->last_downloaded_bytes;
        t->pending_bytes += delta;
        t->session_bytes += delta;
    } else {
        t->pending_bytes += downloaded_bytes;
        t->session_bytes += downloaded_bytes;
    }
    s->last_downloaded_bytes = downloaded_bytes;
}

void dt_speed_slot_end(DtSpeedTracker *t, int slot_idx) {
    if (!t || slot_idx < 0 || slot_idx >= DT_MAX_WORKER_SLOTS) return;
    t->slots[slot_idx].active = false;
    t->slots[slot_idx].last_downloaded_bytes = 0;
}

void dt_speed_tick(DtSpeedTracker *t, double elapsed_sec) {
    if (!t) return;
    if (elapsed_sec <= 0.05) elapsed_sec = 1.0;

    double inst_bps = (double)t->pending_bytes / elapsed_sec;
    t->pending_bytes = 0;
    t->raw_bps = inst_bps;

    if (t->ring_count == 0 && inst_bps > 0.0) {
        t->ema_bps = inst_bps;
    } else {
        t->ema_bps = DT_SPEED_EMA_ALPHA * inst_bps + (1.0 - DT_SPEED_EMA_ALPHA) * t->ema_bps;
        if (inst_bps == 0.0 && t->ema_bps < 1.0) {
            t->ema_bps = 0.0;
        }
    }

    if (t->ema_bps > t->peak_bps) {
        t->peak_bps = t->ema_bps;
    }

    t->ring[t->ring_head] = t->ema_bps;
    t->ring_head = (t->ring_head + 1) % DT_SPEED_HISTORY_LEN;
    if (t->ring_count < DT_SPEED_HISTORY_LEN) {
        t->ring_count++;
    }
}

void dt_speed_export(const DtSpeedTracker *t, DtSpeedTelemetry *out) {
    if (!t || !out) return;
    memset(out, 0, sizeof(*out));
    out->current_bps = t->ema_bps;
    out->raw_bps = t->raw_bps;
    out->peak_bps = t->peak_bps;
    out->session_bytes = t->session_bytes;
    out->history_count = t->ring_count;

    if (t->ring_count == 0) return;

    int32_t oldest = (t->ring_count < DT_SPEED_HISTORY_LEN) ? 0 : t->ring_head;
    for (int32_t i = 0; i < t->ring_count; ++i) {
        int32_t idx = (oldest + i) % DT_SPEED_HISTORY_LEN;
        out->history_bps[i] = t->ring[idx];
    }
}
