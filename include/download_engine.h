#ifndef DOWNLOAD_ENGINE_H
#define DOWNLOAD_ENGINE_H

/*
 * DownloadThat Core Engine Public API
 * ==================================
 * Architectural Rule:
 *   This header MUST remain 100% pure standard C (no <windows.h>, no <raylib.h>).
 *   All strings across this boundary are UTF-8 encoded.
 *
 * UI Thread Pattern (Immediate Mode / Clay + Raylib):
 *   1. Once per frame, call `dt_snapshot(engine)`.
 *   2. Render your Clay + Raylib UI directly from `snap` (read-only, zero locks).
 *   3. Trigger user actions with non-blocking engine calls (`dt_add_urls`, etc.).
 *   4. Call `dt_snapshot_free(snap)` at the end of the frame.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Fixed Bounds & Constants
 * ========================================================================= */

#define DT_SPEED_HISTORY_LEN 120 /* 2 minutes of 1 Hz samples */
#define DT_MAX_URL           2048
#define DT_MAX_PATH          1024
#define DT_MAX_TITLE         512
#define DT_MAX_SITE          64
#define DT_MAX_ERR           512
#define DT_MAX_LOG           4096
#define DT_MAX_VERSION       64
#define DT_MAX_PROXY_USER    128
#define DT_MAX_PROXY_PASS    128
#define DT_MAX_COOKIE_VAL    512

/* ============================================================================
 * Enumerations
 * ========================================================================= */

typedef enum DtJobState {
    DT_JOB_QUEUED = 0,
    DT_JOB_RESOLVING,         /* Fetching metadata / checking playlist & archive */
    DT_JOB_AWAITING_PLAYLIST, /* Detected multi-item playlist; waiting user choice */
    DT_JOB_DOWNLOADING,       /* Active yt-dlp download */
    DT_JOB_MUXING,            /* Post-processing / ffmpeg muxing */
    DT_JOB_PAUSED,            /* Paused by user or disk-space safeguard */
    DT_JOB_COMPLETED,
    DT_JOB_FAILED,
    DT_JOB_SKIPPED,           /* Already present in archive history */
    DT_JOB_CANCELLED
} DtJobState;

typedef enum DtErrorKind {
    DT_ERR_NONE = 0,
    DT_ERR_GEO_BLOCKED,
    DT_ERR_AUTH_REQUIRED,
    DT_ERR_RATE_LIMITED,
    DT_ERR_UNAVAILABLE,
    DT_ERR_UNSUPPORTED_URL,
    DT_ERR_NETWORK,
    DT_ERR_DISK_FULL,
    DT_ERR_TOOL_MISSING,
    DT_ERR_UNKNOWN
} DtErrorKind;

typedef enum DtPreset {
    DT_PRESET_INHERIT = 0, /* Valid for DtJobView / DtSiteRule; falls back down chain */
    DT_PRESET_BEST,
    DT_PRESET_1080P_MP4,
    DT_PRESET_720P_MP4,
    DT_PRESET_AUDIO_MP3,
    DT_PRESET_AUDIO_OPUS
} DtPreset;

typedef enum DtPlaylistMode {
    DT_PLAYLIST_ASK = 0,
    DT_PLAYLIST_SINGLE,
    DT_PLAYLIST_EXPAND
} DtPlaylistMode;

typedef enum DtProxyMode {
    DT_PROXY_INHERIT = 0, /* Valid for DtSiteRule only */
    DT_PROXY_DIRECT,
    DT_PROXY_CUSTOM
} DtProxyMode;

typedef enum DtProxyPoolStrategy {
    DT_PROXY_POOL_OFF = 0,
    DT_PROXY_POOL_ROUND_ROBIN,
    DT_PROXY_POOL_FAILOVER
} DtProxyPoolStrategy;

typedef enum DtCookieMode {
    DT_COOKIE_INHERIT = 0, /* Valid for DtSiteRule only */
    DT_COOKIE_NONE,
    DT_COOKIE_FILE,        /* Path to Netscape cookies.txt */
    DT_COOKIE_BROWSER      /* Browser name e.g. "chrome", "firefox", "edge" */
} DtCookieMode;

typedef enum DtPostBatchAction {
    DT_POST_ACTION_NONE = 0,
    DT_POST_ACTION_SOUND,
    DT_POST_ACTION_TOAST,
    DT_POST_ACTION_SLEEP,
    DT_POST_ACTION_SHUTDOWN
} DtPostBatchAction;

typedef enum DtToolState {
    DT_TOOL_UNKNOWN = 0,
    DT_TOOL_MISSING,
    DT_TOOL_DOWNLOADING,
    DT_TOOL_EXTRACTING,
    DT_TOOL_UPDATING,
    DT_TOOL_READY,
    DT_TOOL_ERROR
} DtToolState;

typedef enum DtProxyTestState {
    DT_PROXY_TEST_IDLE = 0,
    DT_PROXY_TEST_RUNNING,
    DT_PROXY_TEST_OK,
    DT_PROXY_TEST_FAILED
} DtProxyTestState;

typedef enum DtFormatProbeState {
    DT_FMT_PROBE_IDLE = 0,
    DT_FMT_PROBE_LOADING,
    DT_FMT_PROBE_READY,
    DT_FMT_PROBE_ERROR
} DtFormatProbeState;

/* ============================================================================
 * Configuration & Domain Structs
 * ========================================================================= */

typedef struct DtEngineConfig {
    char base_dir[DT_MAX_PATH];      /* Empty = directory containing executable */
    char downloads_dir[DT_MAX_PATH]; /* Empty = <base_dir>/Downloads */
    char db_path[DT_MAX_PATH];       /* Empty = <base_dir>/data/downloadthat.db */
    char bin_dir[DT_MAX_PATH];       /* Empty = <base_dir>/bin */
    bool auto_bootstrap_tools;       /* If true, downloads missing yt-dlp/ffmpeg/deno on start */
    bool dry_run_os_actions;         /* If true (e.g. tests), simulates sleep/shutdown/toast safely */
} DtEngineConfig;

typedef struct DtSettings {
    char                downloads_dir[DT_MAX_PATH];
    int32_t             max_concurrent_global;    /* Default: 4 (clamped 1..16) */
    int32_t             max_concurrent_per_site;  /* Default: 2 (clamped 1..16) */
    DtPreset            default_preset;           /* Default: DT_PRESET_BEST */
    DtPlaylistMode      default_playlist_mode;    /* Default: DT_PLAYLIST_ASK */
    int32_t             max_retries;              /* Default: 2 (clamped 0..10) */
    uint64_t            min_free_disk_mb;         /* Default: 512 MB */
    uint32_t            bandwidth_limit_kbps;     /* 0 = unlimited; global cap split across active workers */
    char                proxy_url[DT_MAX_URL];    /* e.g. "http://127.0.0.1:8080" or "socks5://127.0.0.1:1080" */
    char                proxy_user[DT_MAX_PROXY_USER];
    char                proxy_pass[DT_MAX_PROXY_PASS];
    DtProxyPoolStrategy proxy_pool_strategy;      /* OFF / ROUND_ROBIN / FAILOVER */
    DtCookieMode        cookie_mode;              /* Global cookie source */
    char                cookie_value[DT_MAX_COOKIE_VAL];
    bool                clipboard_watcher_enabled;
    bool                playlist_subfolders;      /* Default: true -> Downloads/<Site>/<Playlist>/ */
    DtPostBatchAction   post_batch_action;        /* Action when an active batch finishes */
    uint32_t            quick_limit_kbps;         /* Default: 5000 KB/s (status bar 1-click cap) */
    bool                quick_limit_active;       /* Default: false */
    bool                schedule_enabled;         /* Quiet-hours bandwidth schedule */
    int32_t             schedule_start_hour;      /* Default: 9 (0..23) */
    int32_t             schedule_end_hour;        /* Default: 18 (0..23) */
    uint32_t            schedule_limit_kbps;      /* Default: 2000 KB/s */
    bool                minimize_to_tray;         /* Default: true */
} DtSettings;

typedef struct DtSiteRule {
    char         site_name[DT_MAX_SITE];    /* Canonical name, e.g. "YouTube", "TikTok", "X" */
    DtPreset     preset;                    /* DT_PRESET_INHERIT uses global */
    DtProxyMode  proxy_mode;                /* INHERIT / DIRECT / CUSTOM */
    char         proxy_url[DT_MAX_URL];
    char         proxy_user[DT_MAX_PROXY_USER];
    char         proxy_pass[DT_MAX_PROXY_PASS];
    DtCookieMode cookie_mode;               /* INHERIT / NONE / FILE / BROWSER */
    char         cookie_value[DT_MAX_COOKIE_VAL];
    int32_t      max_concurrent;            /* 0 = inherit global per-site cap */
} DtSiteRule;

typedef struct DtProxyPoolEntry {
    int64_t id;
    char    url[DT_MAX_URL];
    char    user[DT_MAX_PROXY_USER];
    char    pass[DT_MAX_PROXY_PASS];
    bool    enabled;
    bool    healthy;
    int32_t fail_count;
    int64_t cooldown_until;  /* Unix timestamp until eligible again */
    int32_t last_latency_ms; /* -1 if untested or failed */
} DtProxyPoolEntry;

typedef struct DtJobView {
    int64_t        id;
    char           url[DT_MAX_URL];
    char           title[DT_MAX_TITLE];
    char           site_name[DT_MAX_SITE];
    char           playlist_title[DT_MAX_TITLE];
    char           output_path[DT_MAX_PATH];
    DtJobState     state;
    DtErrorKind    error_kind;
    char           error_summary[DT_MAX_ERR];
    char           last_log[DT_MAX_LOG];
    DtPreset       preset;
    DtPlaylistMode playlist_mode;
    int32_t        playlist_count;
    float          progress_01;      /* 0.0f .. 1.0f */
    uint64_t       downloaded_bytes;
    uint64_t       total_bytes;
    double         speed_bps;
    int32_t        eta_seconds;      /* -1 if unknown */
    int32_t        retry_count;
    int64_t        created_at;       /* Unix timestamp (seconds) */
    int64_t        completed_at;     /* Unix timestamp (seconds), 0 if incomplete */
    int32_t        priority;         /* Higher runs first; default 0 */
    char           format_id[64];    /* Empty = preset, else explicit yt-dlp -f selector */
} DtJobView;

typedef struct DtToolInfo {
    DtToolState state;
    char        version[DT_MAX_VERSION];
    float       progress_01;
    char        error[DT_MAX_ERR];
} DtToolInfo;

typedef struct DtToolsStatus {
    DtToolInfo ytdlp;
    DtToolInfo ffmpeg;
    DtToolInfo deno;
    bool       all_ready;
    char       status_text[DT_MAX_ERR];
} DtToolsStatus;

typedef struct DtSpeedTelemetry {
    double   current_bps;                         /* EMA-smoothed aggregate speed */
    double   raw_bps;                             /* Instantaneous 1s aggregate speed */
    double   peak_bps;
    uint64_t session_bytes;
    double   history_bps[DT_SPEED_HISTORY_LEN];   /* Oldest [0] .. Newest [history_count-1] */
    int32_t  history_count;
} DtSpeedTelemetry;

typedef struct DtDiskInfo {
    uint64_t free_bytes;
    uint64_t total_bytes;
    bool     low_space_paused;
} DtDiskInfo;

typedef struct DtQueueCounts {
    int32_t queued;
    int32_t active;           /* RESOLVING + DOWNLOADING + MUXING */
    int32_t awaiting_playlist;
    int32_t paused;
    int32_t completed;
    int32_t failed;
    int32_t skipped;
    int32_t cancelled;
    int32_t total;
} DtQueueCounts;

typedef struct DtBatchIntakeResult {
    int32_t urls_found;
    int32_t added;
    int32_t duplicates_skipped;
    int32_t invalid_ignored;
    int32_t playlists_detected;
} DtBatchIntakeResult;

typedef struct DtProxyTestResult {
    DtProxyTestState state;
    int32_t          latency_ms;
    char             message[DT_MAX_ERR];
} DtProxyTestResult;

typedef struct DtFormatOption {
    char     format_id[64];
    char     ext[16];
    char     resolution[32];
    char     vcodec[32];
    char     acodec[32];
    char     note[64];
    int32_t  fps;
    uint64_t filesize;
    bool     has_video;
    bool     has_audio;
} DtFormatOption;

typedef struct DtFormatProbeView {
    int64_t            job_id;
    DtFormatProbeState state;
    char               title[DT_MAX_TITLE];
    char               error[DT_MAX_ERR];
    DtFormatOption    *formats;
    size_t             format_count;
} DtFormatProbeView;

typedef struct DtArchiveEntry {
    int64_t id;
    char    site_name[DT_MAX_SITE];
    char    video_id[128];
    char    norm_url[DT_MAX_URL];
    char    title[DT_MAX_TITLE];
    int64_t downloaded_at;
} DtArchiveEntry;

/*
 * Immutable per-frame state snapshot for the UI.
 * Acquired via `dt_snapshot`, freed via `dt_snapshot_free`.
 */
typedef struct DtSnapshot {
    DtSettings        settings;
    DtToolsStatus     tools;
    DtSpeedTelemetry  speed;
    DtDiskInfo        disk;
    DtQueueCounts     counts;
    DtProxyTestResult proxy_test;

    uint32_t          effective_bandwidth_limit_kbps;
    bool              schedule_limit_active;
    DtFormatProbeView format_probe;

    int32_t           clipboard_captured_count;
    int32_t           post_action_triggered_count;
    char              last_post_action_msg[DT_MAX_ERR];

    DtJobView        *jobs;
    size_t            job_count;

    DtSiteRule       *site_rules;
    size_t            site_rule_count;

    DtProxyPoolEntry *proxy_pool;
    size_t            proxy_pool_count;
} DtSnapshot;

typedef struct DtEngine DtEngine;

/* ============================================================================
 * Lifecycle & Snapshot API
 * ========================================================================= */

DtEngine   *dt_init(const DtEngineConfig *cfg);
void        dt_shutdown(DtEngine *engine);

DtSnapshot *dt_snapshot(DtEngine *engine);
void        dt_snapshot_free(DtSnapshot *snap);

/* ============================================================================
 * Batch & Single URL Intake
 * ========================================================================= */

DtBatchIntakeResult dt_add_urls(DtEngine *engine,
                                            const char *text,
                                            DtPreset preset_override);

DtBatchIntakeResult dt_add_url_file(DtEngine *engine,
                                            const char *utf8_file_path,
                                            DtPreset preset_override);

/* ============================================================================
 * Individual & Bulk Job Controls
 * ========================================================================= */

bool dt_pause_job(DtEngine *engine, int64_t job_id);
bool dt_resume_job(DtEngine *engine, int64_t job_id);
bool dt_cancel_job(DtEngine *engine, int64_t job_id);
bool dt_retry_job(DtEngine *engine, int64_t job_id);
bool dt_remove_job(DtEngine *engine, int64_t job_id);
bool dt_bump_job(DtEngine *engine, int64_t job_id);
bool dt_set_job_format(DtEngine *engine, int64_t job_id, const char *format_id);
void dt_fetch_formats(DtEngine *engine, int64_t job_id);

bool dt_resolve_playlist(DtEngine *engine, int64_t job_id, bool expand);

void dt_pause_all(DtEngine *engine);
void dt_resume_all(DtEngine *engine);
void dt_retry_failed(DtEngine *engine);
void dt_clear_done(DtEngine *engine);

size_t dt_copy_failed(DtEngine *engine, char *out_buf, size_t out_cap);
size_t dt_export_urls(DtEngine *engine, int filter_mode, const char *utf8_file_path);

/* ============================================================================
 * Settings, Site Rules, Proxy Pool, Archive, Speed & Managed Tools
 * ========================================================================= */

bool   dt_save_settings(DtEngine *engine, const DtSettings *settings);
bool   dt_toggle_speed_cap(DtEngine *engine);
bool   dt_save_site_rule(DtEngine *engine, const DtSiteRule *rule);
bool   dt_delete_site_rule(DtEngine *engine, const char *site_name);

size_t dt_query_history(DtEngine *engine, const char *search_utf8, DtArchiveEntry **out_entries);
void   dt_free_history(DtArchiveEntry *entries);
bool   dt_delete_history(DtEngine *engine, int64_t archive_id);
bool   dt_clear_history(DtEngine *engine);

void dt_test_proxy(DtEngine *engine,
                                const char *proxy_url,
                                const char *proxy_user,
                                const char *proxy_pass);

int64_t dt_pool_add(DtEngine *engine,
                                 const char *proxy_url,
                                 const char *proxy_user,
                                 const char *proxy_pass);
bool    dt_pool_remove(DtEngine *engine, int64_t entry_id);
bool    dt_pool_toggle(DtEngine *engine, int64_t entry_id, bool enabled);
void    dt_pool_test_all(DtEngine *engine);

bool dt_set_clip_watch(DtEngine *engine, bool enabled);

void dt_install_tools(DtEngine *engine);
void dt_update_ytdlp(DtEngine *engine);

/* ============================================================================
 * Windows Explorer Helpers
 * ========================================================================= */

bool dt_open_file(const char *utf8_path);
bool dt_open_folder(const char *utf8_path);

/* ============================================================================
 * Formatting & Enum Name Helpers (UI convenience)
 * ========================================================================= */

const char *dt_state_str(DtJobState state);
const char *dt_error_str(DtErrorKind kind);
const char *dt_preset_str(DtPreset preset);
const char *dt_post_action_str(DtPostBatchAction action);
void        dt_fmt_bytes(uint64_t bytes, char *out_buf, size_t out_cap);
void        dt_fmt_speed(double bps, char *out_buf, size_t out_cap);
void        dt_fmt_eta(int32_t eta_seconds, char *out_buf, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* DOWNLOAD_ENGINE_H */
