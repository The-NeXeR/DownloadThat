#ifndef SPEED_MONITOR_H
#define SPEED_MONITOR_H

#include "download_engine.h"
#include <stdbool.h>
#include <stdint.h>

#define DT_MAX_WORKER_SLOTS 16

typedef struct DtSpeedSlot {
    bool     active;
    uint64_t last_downloaded_bytes;
} DtSpeedSlot;

typedef struct DtSpeedTracker {
    DtSpeedSlot slots[DT_MAX_WORKER_SLOTS];
    uint64_t    pending_bytes;
    uint64_t    session_bytes;
    double      raw_bps;
    double      ema_bps;
    double      peak_bps;
    double      ring[DT_SPEED_HISTORY_LEN];
    int32_t     ring_head;
    int32_t     ring_count;
} DtSpeedTracker;

void dt_speed_init(DtSpeedTracker *t);
void dt_speed_slot_begin(DtSpeedTracker *t, int slot_idx);
void dt_speed_slot_report_bytes(DtSpeedTracker *t, int slot_idx, uint64_t downloaded_bytes);
void dt_speed_slot_end(DtSpeedTracker *t, int slot_idx);

void dt_speed_tick(DtSpeedTracker *t, double elapsed_sec);
void dt_speed_export(const DtSpeedTracker *t, DtSpeedTelemetry *out);

#endif /* SPEED_MONITOR_H */
