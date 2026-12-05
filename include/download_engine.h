#ifndef DOWNLOAD_ENGINE_H
#define DOWNLOAD_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DT_APP_VERSION       "1.2.1"
#define DT_GITHUB_REPO       "The-NeXeR/DownloadThat"
#define DT_SPEED_HISTORY_LEN 120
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
#define DT_MAX_SUB_LANGS     64
#define DT_MAX_RELEASE_NAME  128
#define DT_MAX_RELEASE_DATE  32
#define DT_MAX_RELEASE_BODY  8192

typedef enum DtJobState {
    DT_JOB_QUEUED = 0,
    DT_JOB_RESOLVING,
    DT_JOB_AWAITING_PLAYLIST,
    DT_JOB_DOWNLOADING,
    DT_JOB_MUXING,
    DT_JOB_PAUSED,
    DT_JOB_COMPLETED,
    DT_JOB_FAILED,
    DT_JOB_SKIPPED,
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
    DT_PRESET_INHERIT = 0,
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
    DT_PROXY_INHERIT = 0,
    DT_PROXY_DIRECT,
    DT_PROXY_CUSTOM
} DtProxyMode;

typedef enum DtProxyPoolStrategy {
    DT_PROXY_POOL_OFF = 0,
    DT_PROXY_POOL_ROUND_ROBIN,
    DT_PROXY_POOL_FAILOVER
} DtProxyPoolStrategy;

typedef enum DtCookieMode {
    DT_COOKIE_INHERIT = 0,
    DT_COOKIE_NONE,
    DT_COOKIE_FILE,
    DT_COOKIE_BROWSER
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

typedef enum DtUpdateState {
    DT_UPDATE_IDLE = 0,
    DT_UPDATE_CHECKING,
    DT_UPDATE_UP_TO_DATE,
    DT_UPDATE_AVAILABLE,
    DT_UPDATE_DOWNLOADING,
    DT_UPDATE_READY_TO_INSTALL,
    DT_UPDATE_ERROR
} DtUpdateState;

typedef struct DtEngineConfig {
    char base_dir[DT_MAX_PATH];
    char downloads_dir[DT_MAX_PATH];
    char db_path[DT_MAX_PATH];
    char bin_dir[DT_MAX_PATH];
    bool auto_bootstrap_tools;
    bool auto_check_updates;
    bool dry_run_os_actions;
} DtEngineConfig;

typedef struct DtSettings {
    char                downloads_dir[DT_MAX_PATH];
    int32_t             max_concurrent_global;
    int32_t             max_concurrent_per_site;
    DtPreset            default_preset;
    DtPlaylistMode      default_playlist_mode;
    int32_t             max_retries;
    uint64_t            min_free_disk_mb;
    uint32_t            bandwidth_limit_kbps;
    char                proxy_url[DT_MAX_URL];
    char                proxy_user[DT_MAX_PROXY_USER];
    char                proxy_pass[DT_MAX_PROXY_PASS];
    DtProxyPoolStrategy proxy_pool_strategy;
    DtCookieMode        cookie_mode;
    char                cookie_value[DT_MAX_COOKIE_VAL];
    bool                clipboard_watcher_enabled;
    bool                playlist_subfolders;
    DtPostBatchAction   post_batch_action;
    uint32_t            quick_limit_kbps;
    bool                quick_limit_active;
    bool                schedule_enabled;
    int32_t             schedule_start_hour;
    int32_t             schedule_end_hour;
    uint32_t            schedule_limit_kbps;
    bool                minimize_to_tray;
    bool                auto_check_updates;
    bool                embed_metadata;
    bool                download_subs;
    char                sub_langs[DT_MAX_SUB_LANGS];
    bool                sponsorblock_remove;
} DtSettings;

typedef struct DtSiteRule {
    char         site_name[DT_MAX_SITE];
    DtPreset     preset;
    DtProxyMode  proxy_mode;
    char         proxy_url[DT_MAX_URL];
    char         proxy_user[DT_MAX_PROXY_USER];
    char         proxy_pass[DT_MAX_PROXY_PASS];
    DtCookieMode cookie_mode;
    char         cookie_value[DT_MAX_COOKIE_VAL];
    int32_t      max_concurrent;
} DtSiteRule;

typedef struct DtProxyPoolEntry {
    int64_t id;
    char    url[DT_MAX_URL];
    char    user[DT_MAX_PROXY_USER];
    char    pass[DT_MAX_PROXY_PASS];
    bool    enabled;
    bool    healthy;
    int32_t fail_count;
    int64_t cooldown_until;
    int32_t last_latency_ms;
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
    float          progress_01;
    uint64_t       downloaded_bytes;
    uint64_t       total_bytes;
    double         speed_bps;
    int32_t        eta_seconds;
    int32_t        retry_count;
    int64_t        created_at;
    int64_t        completed_at;
    int32_t        priority;
    char           format_id[64];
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
    double   current_bps;
    double   raw_bps;
    double   peak_bps;
    uint64_t session_bytes;
    double   history_bps[DT_SPEED_HISTORY_LEN];
    int32_t  history_count;
} DtSpeedTelemetry;

typedef struct DtDiskInfo {
    uint64_t free_bytes;
    uint64_t total_bytes;
    bool     low_space_paused;
} DtDiskInfo;

typedef struct DtQueueCounts {
    int32_t queued;
    int32_t active;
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

typedef struct DtReleaseNote {
    char version[DT_MAX_VERSION];
    char tag[DT_MAX_VERSION];
    char title[DT_MAX_RELEASE_NAME];
    char published_at[DT_MAX_RELEASE_DATE];
    char body[DT_MAX_RELEASE_BODY];
    char html_url[DT_MAX_URL];
    char asset_url[DT_MAX_URL];
    char sha256[65];
} DtReleaseNote;

typedef struct DtUpdateInfo {
    DtUpdateState state;
    char          current_version[DT_MAX_VERSION];
    char          latest_version[DT_MAX_VERSION];
    char          release_title[DT_MAX_RELEASE_NAME];
    char          published_at[DT_MAX_RELEASE_DATE];
    char          release_notes[DT_MAX_RELEASE_BODY];
    char          release_url[DT_MAX_URL];
    char          asset_url[DT_MAX_URL];
    char          expected_sha256[65];
    char          staged_path[DT_MAX_PATH];
    float         progress_01;
    uint64_t      downloaded_bytes;
    uint64_t      total_bytes;
    char          error[DT_MAX_ERR];
    bool          read_only_dir;
    bool          user_initiated;
    bool          releases_loading;
    char          releases_error[DT_MAX_ERR];
    int32_t       releases_rev;
} DtUpdateInfo;

typedef struct DtSnapshot {
    DtSettings        settings;
    DtToolsStatus     tools;
    DtUpdateInfo      update;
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

DtEngine   *dt_init(const DtEngineConfig *cfg);
void        dt_shutdown(DtEngine *engine);

DtSnapshot *dt_snapshot(DtEngine *engine);
void        dt_snapshot_free(DtSnapshot *snap);

DtBatchIntakeResult dt_add_urls(DtEngine *engine,
                                            const char *text,
                                            DtPreset preset_override);

DtBatchIntakeResult dt_add_url_file(DtEngine *engine,
                                            const char *utf8_file_path,
                                            DtPreset preset_override);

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

void   dt_check_update(DtEngine *engine);
void   dt_download_update(DtEngine *engine);
void   dt_cancel_update(DtEngine *engine);
void   dt_fetch_releases(DtEngine *engine);
size_t dt_query_releases(DtEngine *engine, DtReleaseNote **out_notes);
void   dt_free_releases(DtReleaseNote *notes);
bool   dt_get_whats_new(DtEngine *engine, bool force_show, DtReleaseNote *out_note);
bool   dt_open_url(const char *url_utf8);

bool dt_open_file(const char *utf8_path);
bool dt_open_folder(const char *utf8_path);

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

#endif
