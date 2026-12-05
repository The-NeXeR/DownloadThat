#ifndef DATABASE_H
#define DATABASE_H

#include "download_engine.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct DtDb DtDb;

typedef struct DtJobRecord {
    DtJobView view;
    char      norm_url[DT_MAX_URL];
    char      video_id[128];
} DtJobRecord;

bool dt_db_open(const char *db_path_utf8, DtDb **out_db, char *err_buf, size_t err_cap);
void dt_db_close(DtDb *db);

bool dt_db_begin(DtDb *db);
bool dt_db_commit(DtDb *db);
bool dt_db_rollback(DtDb *db);

bool db_reset_stuck_jobs(DtDb *db);

void settings_defaults(DtSettings *s, const char *default_downloads_dir);
bool dt_db_load_settings(DtDb *db, DtSettings *s, const char *default_downloads_dir);
bool dt_db_save_settings(DtDb *db, const DtSettings *s);

bool dt_db_load_site_rules(DtDb *db, DtSiteRule **out_rules, size_t *out_count);
bool dt_db_upsert_site_rule(DtDb *db, const DtSiteRule *rule);
bool dt_db_delete_site_rule(DtDb *db, const char *site_name);

bool dt_db_load_proxy_pool(DtDb *db, DtProxyPoolEntry **out_entries, size_t *out_count);
bool dt_db_insert_proxy_pool_entry(DtDb *db, DtProxyPoolEntry *entry);
bool dt_db_update_proxy_pool_entry(DtDb *db, const DtProxyPoolEntry *entry);
bool dt_db_delete_proxy_pool_entry(DtDb *db, int64_t entry_id);

bool dt_db_load_all_jobs(DtDb *db, DtJobRecord **out_jobs, size_t *out_count);
bool dt_db_insert_job(DtDb *db, DtJobRecord *job);
bool dt_db_update_job_metadata(DtDb *db,
                               int64_t job_id,
                               const char *title,
                               const char *site_name,
                               const char *video_id,
                               const char *playlist_title,
                               int32_t playlist_count);
bool dt_db_update_job_state(DtDb *db,
                            int64_t job_id,
                            DtJobState state,
                            DtErrorKind err_kind,
                            const char *err_summary,
                            const char *last_log,
                            const char *output_path,
                            int32_t retry_count,
                            int64_t completed_at);
bool dt_db_update_job_progress(DtDb *db,
                               int64_t job_id,
                               float progress_01,
                               uint64_t downloaded_bytes,
                               uint64_t total_bytes);
bool dt_db_update_job_playlist_mode(DtDb *db, int64_t job_id, DtPlaylistMode mode);
bool dt_db_update_job_priority(DtDb *db, int64_t job_id, int32_t priority);
bool dt_db_update_job_format_id(DtDb *db, int64_t job_id, const char *format_id);
bool dt_db_delete_job(DtDb *db, int64_t job_id);
bool db_prune_done_jobs(DtDb *db);

bool dt_db_active_url_exists(DtDb *db, const char *norm_url, bool *out_exists);
bool dt_db_archive_contains(DtDb *db,
                            const char *site_name,
                            const char *video_id,
                            const char *norm_url,
                            bool *out_exists);
bool dt_db_archive_add(DtDb *db,
                       const char *site_name,
                       const char *video_id,
                       const char *norm_url,
                       const char *title);
bool dt_db_archive_query(DtDb *db,
                         const char *search_utf8,
                         DtArchiveEntry **out_entries,
                         size_t *out_count);
bool dt_db_archive_delete(DtDb *db, int64_t archive_id);
bool dt_db_archive_clear(DtDb *db);

bool dt_db_meta_get(DtDb *db, const char *key, char *out_buf, size_t out_cap);
bool dt_db_meta_set(DtDb *db, const char *key, const char *val);
bool dt_db_save_releases(DtDb *db, const DtReleaseNote *notes, size_t count);
bool dt_db_upsert_release(DtDb *db, const DtReleaseNote *note);
bool dt_db_load_releases(DtDb *db, DtReleaseNote **out_notes, size_t *out_count);
bool dt_db_find_release_by_version(DtDb *db, const char *version, DtReleaseNote *out_note);

#endif
