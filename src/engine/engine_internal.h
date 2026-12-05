#ifndef ENGINE_INTERNAL_H
#define ENGINE_INTERNAL_H

#include "app_updater.h"
#include "database.h"
#include "download_engine.h"
#include "post_actions.h"
#include "proxy_pool.h"
#include "speed_monitor.h"
#include "tool_manager.h"
#include "url_parser.h"
#include "windows_platform.h"
#include "ytdlp_runner.h"

#include <windows.h>

typedef struct DtRuntimeJob {
    DtJobRecord rec;
    int         active_slot;
    int64_t     next_retry_at;
    uint64_t    last_db_progress_ms;
    bool        bypass_archive;
} DtRuntimeJob;

typedef struct DtWorkerSlot {
    bool             busy;
    int              slot_idx;
    int64_t          job_id;
    HANDLE           thread;
    volatile LONG    cancel_flag;
    DtJobState       cancel_target_state;
    struct DtEngine *engine;
} DtWorkerSlot;

struct DtEngine {
    CRITICAL_SECTION   lock;
    CONDITION_VARIABLE sched_cv;
    HANDLE             shutdown_event;
    volatile LONG      shutting_down;

    char base_dir[DT_MAX_PATH];
    char downloads_dir[DT_MAX_PATH];
    char db_path[DT_MAX_PATH];
    char bin_dir[DT_MAX_PATH];
    bool dry_run_os_actions;

    DtDb *db;

    DtSettings         settings;
    DtSiteRule        *site_rules;
    size_t             site_rule_count;
    DtProxyPool        proxy_pool;
    DtClipboardWatcher clipboard;
    int32_t            clipboard_captured_count;

    DtRuntimeJob      *jobs;
    size_t             job_count;
    size_t             job_cap;

    DtToolsStatus      tools;
    DtSpeedTracker     speed;
    DtDiskInfo         disk;
    DtProxyTestResult  proxy_test;

    bool               batch_was_running;
    int32_t            batch_completed_count;
    int32_t            batch_failed_count;
    int32_t            batch_skipped_count;
    int32_t            post_action_triggered_count;
    char               last_post_action_msg[DT_MAX_ERR];

    DtWorkerSlot       workers[DT_MAX_WORKER_SLOTS];

    HANDLE sched_thread;
    HANDLE tick_thread;

    HANDLE          tools_thread;
    volatile LONG   tools_thread_running;
    volatile LONG   tools_cancel_flag;
    DtHttpAbortCtrl http_abort;

    HANDLE          proxy_thread;
    volatile LONG   proxy_thread_running;

    DtFormatProbeView format_probe;
    HANDLE            format_thread;
    volatile LONG     format_thread_running;

    DtUpdateInfo      update;
    HANDLE            update_thread;
    volatile LONG     update_thread_running;
    volatile LONG     update_cancel_flag;
    DtHttpAbortCtrl   update_http_abort;

    HANDLE            releases_thread;
    volatile LONG     releases_thread_running;
    DtHttpAbortCtrl   releases_http_abort;
};

#endif
