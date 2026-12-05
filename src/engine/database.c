#include "database.h"

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct DtDb {
    sqlite3 *conn;
};

static bool db_run_sql(sqlite3 *conn, const char *sql, char *err_buf, size_t err_cap) {
    char *errmsg = NULL;
    int rc = sqlite3_exec(conn, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        if (err_buf && err_cap) {
            snprintf(err_buf, err_cap, "SQLite error: %s", errmsg ? errmsg : sqlite3_errmsg(conn));
        }
        sqlite3_free(errmsg);
        return false;
    }
    return true;
}

static void col_str(sqlite3_stmt *st, int col, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    const unsigned char *txt = sqlite3_column_text(st, col);
    if (!txt) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, cap, "%s", (const char *)txt);
}

static bool has_column(sqlite3 *conn, const char *table, const char *col) {
    char sql[128];
    snprintf(sql, sizeof(sql), "PRAGMA table_info(%s);", table);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    bool found = false;
    while (sqlite3_step(st) == SQLITE_ROW) {
        const unsigned char *name = sqlite3_column_text(st, 1);
        if (name && strcmp((const char *)name, col) == 0) {
            found = true;
            break;
        }
    }
    sqlite3_finalize(st);
    return found;
}

static bool add_column_if_missing(sqlite3 *conn, const char *table, const char *col,
                             const char *col_def, char *err_buf, size_t err_cap) {
    if (has_column(conn, table, col)) return true;
    char sql[256];
    snprintf(sql, sizeof(sql), "ALTER TABLE %s ADD COLUMN %s %s;", table, col, col_def);
    return db_run_sql(conn, sql, err_buf, err_cap);
}

static bool db_migrate(sqlite3 *conn, char *err_buf, size_t err_cap) {
    static const char *k_base_schema =
        "CREATE TABLE IF NOT EXISTS schema_meta ("
        "  key TEXT PRIMARY KEY,"
        "  value TEXT NOT NULL"
        ");"
        "INSERT OR IGNORE INTO schema_meta(key, value) VALUES('version', '2');"

        "CREATE TABLE IF NOT EXISTS settings ("
        "  id INTEGER PRIMARY KEY CHECK (id = 1),"
        "  downloads_dir TEXT NOT NULL,"
        "  max_concurrent_global INTEGER NOT NULL,"
        "  max_concurrent_per_site INTEGER NOT NULL,"
        "  default_preset INTEGER NOT NULL,"
        "  default_playlist_mode INTEGER NOT NULL,"
        "  max_retries INTEGER NOT NULL,"
        "  min_free_disk_mb INTEGER NOT NULL,"
        "  bandwidth_limit_kbps INTEGER NOT NULL DEFAULT 0,"
        "  proxy_url TEXT NOT NULL,"
        "  proxy_user TEXT NOT NULL,"
        "  proxy_pass TEXT NOT NULL,"
        "  proxy_pool_strategy INTEGER NOT NULL DEFAULT 0,"
        "  cookie_mode INTEGER NOT NULL,"
        "  cookie_value TEXT NOT NULL,"
        "  clipboard_watcher_enabled INTEGER NOT NULL DEFAULT 0,"
        "  playlist_subfolders INTEGER NOT NULL DEFAULT 1,"
        "  post_batch_action INTEGER NOT NULL DEFAULT 0,"
        "  quick_limit_kbps INTEGER NOT NULL DEFAULT 5000,"
        "  quick_limit_active INTEGER NOT NULL DEFAULT 0,"
        "  schedule_enabled INTEGER NOT NULL DEFAULT 0,"
        "  schedule_start_hour INTEGER NOT NULL DEFAULT 9,"
        "  schedule_end_hour INTEGER NOT NULL DEFAULT 18,"
        "  schedule_limit_kbps INTEGER NOT NULL DEFAULT 2000,"
        "  minimize_to_tray INTEGER NOT NULL DEFAULT 1,"
        "  auto_check_updates INTEGER NOT NULL DEFAULT 1,"
        "  embed_metadata INTEGER NOT NULL DEFAULT 0,"
        "  download_subs INTEGER NOT NULL DEFAULT 0,"
        "  sub_langs TEXT NOT NULL DEFAULT 'en',"
        "  sponsorblock_remove INTEGER NOT NULL DEFAULT 0"
        ");"

        "CREATE TABLE IF NOT EXISTS site_rules ("
        "  site_name TEXT PRIMARY KEY,"
        "  preset INTEGER NOT NULL,"
        "  proxy_mode INTEGER NOT NULL,"
        "  proxy_url TEXT NOT NULL,"
        "  proxy_user TEXT NOT NULL,"
        "  proxy_pass TEXT NOT NULL,"
        "  cookie_mode INTEGER NOT NULL,"
        "  cookie_value TEXT NOT NULL,"
        "  max_concurrent INTEGER NOT NULL"
        ");"

        "CREATE TABLE IF NOT EXISTS proxy_pool ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  url TEXT NOT NULL,"
        "  user TEXT NOT NULL DEFAULT '',"
        "  pass TEXT NOT NULL DEFAULT '',"
        "  enabled INTEGER NOT NULL DEFAULT 1,"
        "  last_latency_ms INTEGER NOT NULL DEFAULT -1"
        ");"

        "CREATE TABLE IF NOT EXISTS jobs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  url TEXT NOT NULL,"
        "  norm_url TEXT NOT NULL,"
        "  video_id TEXT NOT NULL DEFAULT '',"
        "  title TEXT NOT NULL DEFAULT '',"
        "  site_name TEXT NOT NULL DEFAULT 'Other',"
        "  playlist_title TEXT NOT NULL DEFAULT '',"
        "  output_path TEXT NOT NULL DEFAULT '',"
        "  state INTEGER NOT NULL,"
        "  error_kind INTEGER NOT NULL DEFAULT 0,"
        "  error_summary TEXT NOT NULL DEFAULT '',"
        "  last_log TEXT NOT NULL DEFAULT '',"
        "  preset INTEGER NOT NULL,"
        "  playlist_mode INTEGER NOT NULL,"
        "  playlist_count INTEGER NOT NULL DEFAULT 0,"
        "  progress_01 REAL NOT NULL DEFAULT 0.0,"
        "  downloaded_bytes INTEGER NOT NULL DEFAULT 0,"
        "  total_bytes INTEGER NOT NULL DEFAULT 0,"
        "  retry_count INTEGER NOT NULL DEFAULT 0,"
        "  created_at INTEGER NOT NULL,"
        "  completed_at INTEGER NOT NULL DEFAULT 0,"
        "  priority INTEGER NOT NULL DEFAULT 0,"
        "  format_id TEXT NOT NULL DEFAULT ''"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_jobs_state ON jobs(state);"
        "CREATE INDEX IF NOT EXISTS idx_jobs_norm_url ON jobs(norm_url);"

        "CREATE TABLE IF NOT EXISTS archive ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  site_name TEXT NOT NULL,"
        "  video_id TEXT NOT NULL DEFAULT '',"
        "  norm_url TEXT NOT NULL,"
        "  title TEXT NOT NULL DEFAULT '',"
        "  downloaded_at INTEGER NOT NULL,"
        "  UNIQUE(site_name, video_id, norm_url)"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_archive_lookup ON archive(site_name, video_id);"
        "CREATE INDEX IF NOT EXISTS idx_archive_url ON archive(norm_url);"

        "CREATE TABLE IF NOT EXISTS releases_cache ("
        "  tag TEXT PRIMARY KEY,"
        "  version TEXT NOT NULL,"
        "  title TEXT NOT NULL DEFAULT '',"
        "  published_at TEXT NOT NULL DEFAULT '',"
        "  body TEXT NOT NULL DEFAULT '',"
        "  html_url TEXT NOT NULL DEFAULT '',"
        "  asset_url TEXT NOT NULL DEFAULT '',"
        "  sha256 TEXT NOT NULL DEFAULT '',"
        "  sort_order INTEGER NOT NULL DEFAULT 0"
        ");";

    if (!db_run_sql(conn, k_base_schema, err_buf, err_cap)) return false;

    if (!add_column_if_missing(conn, "settings", "bandwidth_limit_kbps", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "proxy_pool_strategy", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "clipboard_watcher_enabled", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "playlist_subfolders", "INTEGER NOT NULL DEFAULT 1", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "post_batch_action", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "quick_limit_kbps", "INTEGER NOT NULL DEFAULT 5000", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "quick_limit_active", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "schedule_enabled", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "schedule_start_hour", "INTEGER NOT NULL DEFAULT 9", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "schedule_end_hour", "INTEGER NOT NULL DEFAULT 18", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "schedule_limit_kbps", "INTEGER NOT NULL DEFAULT 2000", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "minimize_to_tray", "INTEGER NOT NULL DEFAULT 1", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "auto_check_updates", "INTEGER NOT NULL DEFAULT 1", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "embed_metadata", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "download_subs", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "sub_langs", "TEXT NOT NULL DEFAULT 'en'", err_buf, err_cap) ||
        !add_column_if_missing(conn, "settings", "sponsorblock_remove", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "jobs", "playlist_title", "TEXT NOT NULL DEFAULT ''", err_buf, err_cap) ||
        !add_column_if_missing(conn, "jobs", "priority", "INTEGER NOT NULL DEFAULT 0", err_buf, err_cap) ||
        !add_column_if_missing(conn, "jobs", "format_id", "TEXT NOT NULL DEFAULT ''", err_buf, err_cap)) {
        return false;
    }

    return db_run_sql(conn, "INSERT OR REPLACE INTO schema_meta(key, value) VALUES('version', '5');",
                      err_buf, err_cap);
}

bool dt_db_open(const char *db_path_utf8, DtDb **out_db, char *err_buf, size_t err_cap) {
    if (!db_path_utf8 || !out_db) return false;
    *out_db = NULL;

    sqlite3 *conn = NULL;
    int rc = sqlite3_open_v2(
        db_path_utf8, &conn,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
        NULL);
    if (rc != SQLITE_OK || !conn) {
        if (err_buf && err_cap) {
            snprintf(err_buf, err_cap, "sqlite3_open_v2 failed: %s",
                     conn ? sqlite3_errmsg(conn) : "out of memory");
        }
        if (conn) sqlite3_close(conn);
        return false;
    }

    sqlite3_busy_timeout(conn, 5000);
    if (!db_run_sql(conn, "PRAGMA journal_mode=WAL;", err_buf, err_cap) ||
        !db_run_sql(conn, "PRAGMA synchronous=NORMAL;", err_buf, err_cap) ||
        !db_migrate(conn, err_buf, err_cap)) {
        sqlite3_close(conn);
        return false;
    }

    DtDb *db = (DtDb *)calloc(1, sizeof(DtDb));
    if (!db) {
        sqlite3_close(conn);
        return false;
    }
    db->conn = conn;
    *out_db = db;
    return true;
}

void dt_db_close(DtDb *db) {
    if (!db) return;
    if (db->conn) {
        sqlite3_close(db->conn);
        db->conn = NULL;
    }
    free(db);
}

bool dt_db_begin(DtDb *db) {
    return db && db->conn && db_run_sql(db->conn, "BEGIN IMMEDIATE;", NULL, 0);
}

bool dt_db_commit(DtDb *db) {
    return db && db->conn && db_run_sql(db->conn, "COMMIT;", NULL, 0);
}

bool dt_db_rollback(DtDb *db) {
    return db && db->conn && db_run_sql(db->conn, "ROLLBACK;", NULL, 0);
}

bool db_reset_stuck_jobs(DtDb *db) {
    if (!db || !db->conn) return false;
    char sql[256];
    snprintf(sql, sizeof(sql),
             "UPDATE jobs SET state=%d WHERE state IN (%d, %d, %d);",
             (int)DT_JOB_QUEUED,
             (int)DT_JOB_RESOLVING,
             (int)DT_JOB_DOWNLOADING,
             (int)DT_JOB_MUXING);
    return db_run_sql(db->conn, sql, NULL, 0);
}

void settings_defaults(DtSettings *s, const char *default_downloads_dir) {
    memset(s, 0, sizeof(*s));
    if (default_downloads_dir) {
        snprintf(s->downloads_dir, sizeof(s->downloads_dir), "%s", default_downloads_dir);
    }
    s->max_concurrent_global = 4;
    s->max_concurrent_per_site = 2;
    s->default_preset = DT_PRESET_BEST;
    s->default_playlist_mode = DT_PLAYLIST_ASK;
    s->max_retries = 2;
    s->min_free_disk_mb = 512;
    s->bandwidth_limit_kbps = 0;
    s->proxy_pool_strategy = DT_PROXY_POOL_OFF;
    s->cookie_mode = DT_COOKIE_NONE;
    s->clipboard_watcher_enabled = false;
    s->playlist_subfolders = true;
    s->post_batch_action = DT_POST_ACTION_NONE;
    s->quick_limit_kbps = 5000;
    s->quick_limit_active = false;
    s->schedule_enabled = false;
    s->schedule_start_hour = 9;
    s->schedule_end_hour = 18;
    s->schedule_limit_kbps = 2000;
    s->minimize_to_tray = true;
    s->auto_check_updates = true;
    s->embed_metadata = false;
    s->download_subs = false;
    snprintf(s->sub_langs, sizeof(s->sub_langs), "en");
    s->sponsorblock_remove = false;
}

bool dt_db_load_settings(DtDb *db, DtSettings *s, const char *default_downloads_dir) {
    if (!db || !s) return false;
    settings_defaults(s, default_downloads_dir);

    const char *sql =
        "SELECT downloads_dir, max_concurrent_global, max_concurrent_per_site, "
        "default_preset, default_playlist_mode, max_retries, min_free_disk_mb, "
        "bandwidth_limit_kbps, proxy_url, proxy_user, proxy_pass, proxy_pool_strategy, "
        "cookie_mode, cookie_value, clipboard_watcher_enabled, playlist_subfolders, "
        "post_batch_action, quick_limit_kbps, quick_limit_active, schedule_enabled, "
        "schedule_start_hour, schedule_end_hour, schedule_limit_kbps, minimize_to_tray, "
        "auto_check_updates, embed_metadata, download_subs, sub_langs, sponsorblock_remove "
        "FROM settings WHERE id = 1;";

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        found = true;
        col_str(st, 0, s->downloads_dir, sizeof(s->downloads_dir));
        s->max_concurrent_global = sqlite3_column_int(st, 1);
        s->max_concurrent_per_site = sqlite3_column_int(st, 2);
        s->default_preset = (DtPreset)sqlite3_column_int(st, 3);
        s->default_playlist_mode = (DtPlaylistMode)sqlite3_column_int(st, 4);
        s->max_retries = sqlite3_column_int(st, 5);
        s->min_free_disk_mb = (uint64_t)sqlite3_column_int64(st, 6);
        s->bandwidth_limit_kbps = (uint32_t)sqlite3_column_int(st, 7);
        col_str(st, 8, s->proxy_url, sizeof(s->proxy_url));
        col_str(st, 9, s->proxy_user, sizeof(s->proxy_user));
        col_str(st, 10, s->proxy_pass, sizeof(s->proxy_pass));
        s->proxy_pool_strategy = (DtProxyPoolStrategy)sqlite3_column_int(st, 11);
        s->cookie_mode = (DtCookieMode)sqlite3_column_int(st, 12);
        col_str(st, 13, s->cookie_value, sizeof(s->cookie_value));
        s->clipboard_watcher_enabled = (sqlite3_column_int(st, 14) != 0);
        s->playlist_subfolders = (sqlite3_column_int(st, 15) != 0);
        s->post_batch_action = (DtPostBatchAction)sqlite3_column_int(st, 16);
        s->quick_limit_kbps = (uint32_t)sqlite3_column_int(st, 17);
        s->quick_limit_active = (sqlite3_column_int(st, 18) != 0);
        s->schedule_enabled = (sqlite3_column_int(st, 19) != 0);
        s->schedule_start_hour = sqlite3_column_int(st, 20);
        s->schedule_end_hour = sqlite3_column_int(st, 21);
        s->schedule_limit_kbps = (uint32_t)sqlite3_column_int(st, 22);
        s->minimize_to_tray = (sqlite3_column_int(st, 23) != 0);
        s->auto_check_updates = (sqlite3_column_int(st, 24) != 0);
        s->embed_metadata = (sqlite3_column_int(st, 25) != 0);
        s->download_subs = (sqlite3_column_int(st, 26) != 0);
        col_str(st, 27, s->sub_langs, sizeof(s->sub_langs));
        if (!s->sub_langs[0]) snprintf(s->sub_langs, sizeof(s->sub_langs), "en");
        s->sponsorblock_remove = (sqlite3_column_int(st, 28) != 0);
    }
    sqlite3_finalize(st);

    if (!found) {
        dt_db_save_settings(db, s);
    }
    return true;
}

bool dt_db_save_settings(DtDb *db, const DtSettings *s) {
    if (!db || !s) return false;
    const char *sql =
        "INSERT INTO settings ("
        "  id, downloads_dir, max_concurrent_global, max_concurrent_per_site,"
        "  default_preset, default_playlist_mode, max_retries, min_free_disk_mb,"
        "  bandwidth_limit_kbps, proxy_url, proxy_user, proxy_pass, proxy_pool_strategy,"
        "  cookie_mode, cookie_value, clipboard_watcher_enabled, playlist_subfolders,"
        "  post_batch_action, quick_limit_kbps, quick_limit_active, schedule_enabled,"
        "  schedule_start_hour, schedule_end_hour, schedule_limit_kbps, minimize_to_tray,"
        "  auto_check_updates, embed_metadata, download_subs, sub_langs, sponsorblock_remove"
        ") VALUES (1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET "
        "  downloads_dir=excluded.downloads_dir,"
        "  max_concurrent_global=excluded.max_concurrent_global,"
        "  max_concurrent_per_site=excluded.max_concurrent_per_site,"
        "  default_preset=excluded.default_preset,"
        "  default_playlist_mode=excluded.default_playlist_mode,"
        "  max_retries=excluded.max_retries,"
        "  min_free_disk_mb=excluded.min_free_disk_mb,"
        "  bandwidth_limit_kbps=excluded.bandwidth_limit_kbps,"
        "  proxy_url=excluded.proxy_url,"
        "  proxy_user=excluded.proxy_user,"
        "  proxy_pass=excluded.proxy_pass,"
        "  proxy_pool_strategy=excluded.proxy_pool_strategy,"
        "  cookie_mode=excluded.cookie_mode,"
        "  cookie_value=excluded.cookie_value,"
        "  clipboard_watcher_enabled=excluded.clipboard_watcher_enabled,"
        "  playlist_subfolders=excluded.playlist_subfolders,"
        "  post_batch_action=excluded.post_batch_action,"
        "  quick_limit_kbps=excluded.quick_limit_kbps,"
        "  quick_limit_active=excluded.quick_limit_active,"
        "  schedule_enabled=excluded.schedule_enabled,"
        "  schedule_start_hour=excluded.schedule_start_hour,"
        "  schedule_end_hour=excluded.schedule_end_hour,"
        "  schedule_limit_kbps=excluded.schedule_limit_kbps,"
        "  minimize_to_tray=excluded.minimize_to_tray,"
        "  auto_check_updates=excluded.auto_check_updates,"
        "  embed_metadata=excluded.embed_metadata,"
        "  download_subs=excluded.download_subs,"
        "  sub_langs=excluded.sub_langs,"
        "  sponsorblock_remove=excluded.sponsorblock_remove;";

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_text(st, 1, s->downloads_dir, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, s->max_concurrent_global);
    sqlite3_bind_int(st, 3, s->max_concurrent_per_site);
    sqlite3_bind_int(st, 4, (int)s->default_preset);
    sqlite3_bind_int(st, 5, (int)s->default_playlist_mode);
    sqlite3_bind_int(st, 6, s->max_retries);
    sqlite3_bind_int64(st, 7, (sqlite3_int64)s->min_free_disk_mb);
    sqlite3_bind_int(st, 8, (int)s->bandwidth_limit_kbps);
    sqlite3_bind_text(st, 9, s->proxy_url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 10, s->proxy_user, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 11, s->proxy_pass, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 12, (int)s->proxy_pool_strategy);
    sqlite3_bind_int(st, 13, (int)s->cookie_mode);
    sqlite3_bind_text(st, 14, s->cookie_value, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 15, s->clipboard_watcher_enabled ? 1 : 0);
    sqlite3_bind_int(st, 16, s->playlist_subfolders ? 1 : 0);
    sqlite3_bind_int(st, 17, (int)s->post_batch_action);
    sqlite3_bind_int(st, 18, (int)s->quick_limit_kbps);
    sqlite3_bind_int(st, 19, s->quick_limit_active ? 1 : 0);
    sqlite3_bind_int(st, 20, s->schedule_enabled ? 1 : 0);
    sqlite3_bind_int(st, 21, s->schedule_start_hour);
    sqlite3_bind_int(st, 22, s->schedule_end_hour);
    sqlite3_bind_int(st, 23, (int)s->schedule_limit_kbps);
    sqlite3_bind_int(st, 24, s->minimize_to_tray ? 1 : 0);
    sqlite3_bind_int(st, 25, s->auto_check_updates ? 1 : 0);
    sqlite3_bind_int(st, 26, s->embed_metadata ? 1 : 0);
    sqlite3_bind_int(st, 27, s->download_subs ? 1 : 0);
    sqlite3_bind_text(st, 28, s->sub_langs[0] ? s->sub_langs : "en", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 29, s->sponsorblock_remove ? 1 : 0);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_load_site_rules(DtDb *db, DtSiteRule **out_rules, size_t *out_count) {
    if (!db || !out_rules || !out_count) return false;
    *out_rules = NULL;
    *out_count = 0;

    const char *sql =
        "SELECT site_name, preset, proxy_mode, proxy_url, proxy_user, proxy_pass, "
        "cookie_mode, cookie_value, max_concurrent "
        "FROM site_rules ORDER BY site_name COLLATE NOCASE ASC;";

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    size_t cap = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (*out_count == cap) {
            size_t next = cap ? cap * 2 : 8;
            DtSiteRule *arr = (DtSiteRule *)realloc(*out_rules, next * sizeof(DtSiteRule));
            if (!arr) {
                free(*out_rules);
                *out_rules = NULL;
                *out_count = 0;
                sqlite3_finalize(st);
                return false;
            }
            *out_rules = arr;
            cap = next;
        }
        DtSiteRule *r = &(*out_rules)[*out_count];
        memset(r, 0, sizeof(*r));
        col_str(st, 0, r->site_name, sizeof(r->site_name));
        r->preset = (DtPreset)sqlite3_column_int(st, 1);
        r->proxy_mode = (DtProxyMode)sqlite3_column_int(st, 2);
        col_str(st, 3, r->proxy_url, sizeof(r->proxy_url));
        col_str(st, 4, r->proxy_user, sizeof(r->proxy_user));
        col_str(st, 5, r->proxy_pass, sizeof(r->proxy_pass));
        r->cookie_mode = (DtCookieMode)sqlite3_column_int(st, 6);
        col_str(st, 7, r->cookie_value, sizeof(r->cookie_value));
        r->max_concurrent = sqlite3_column_int(st, 8);
        (*out_count)++;
    }

    sqlite3_finalize(st);
    return true;
}

bool dt_db_upsert_site_rule(DtDb *db, const DtSiteRule *rule) {
    if (!db || !rule || rule->site_name[0] == '\0') return false;
    const char *sql =
        "INSERT INTO site_rules ("
        "  site_name, preset, proxy_mode, proxy_url, proxy_user, proxy_pass,"
        "  cookie_mode, cookie_value, max_concurrent"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(site_name) DO UPDATE SET "
        "  preset=excluded.preset,"
        "  proxy_mode=excluded.proxy_mode,"
        "  proxy_url=excluded.proxy_url,"
        "  proxy_user=excluded.proxy_user,"
        "  proxy_pass=excluded.proxy_pass,"
        "  cookie_mode=excluded.cookie_mode,"
        "  cookie_value=excluded.cookie_value,"
        "  max_concurrent=excluded.max_concurrent;";

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_text(st, 1, rule->site_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, (int)rule->preset);
    sqlite3_bind_int(st, 3, (int)rule->proxy_mode);
    sqlite3_bind_text(st, 4, rule->proxy_url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, rule->proxy_user, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, rule->proxy_pass, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 7, (int)rule->cookie_mode);
    sqlite3_bind_text(st, 8, rule->cookie_value, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 9, rule->max_concurrent);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_delete_site_rule(DtDb *db, const char *site_name) {
    if (!db || !site_name) return false;
    const char *sql = "DELETE FROM site_rules WHERE site_name = ? COLLATE NOCASE;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, site_name, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_load_proxy_pool(DtDb *db, DtProxyPoolEntry **out_entries, size_t *out_count) {
    if (!db || !out_entries || !out_count) return false;
    *out_entries = NULL;
    *out_count = 0;

    const char *sql =
        "SELECT id, url, user, pass, enabled, last_latency_ms FROM proxy_pool ORDER BY id ASC;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    size_t cap = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (*out_count == cap) {
            size_t next = cap ? cap * 2 : 8;
            DtProxyPoolEntry *arr = (DtProxyPoolEntry *)realloc(*out_entries, next * sizeof(DtProxyPoolEntry));
            if (!arr) {
                free(*out_entries);
                *out_entries = NULL;
                *out_count = 0;
                sqlite3_finalize(st);
                return false;
            }
            *out_entries = arr;
            cap = next;
        }
        DtProxyPoolEntry *e = &(*out_entries)[*out_count];
        memset(e, 0, sizeof(*e));
        e->id = sqlite3_column_int64(st, 0);
        col_str(st, 1, e->url, sizeof(e->url));
        col_str(st, 2, e->user, sizeof(e->user));
        col_str(st, 3, e->pass, sizeof(e->pass));
        e->enabled = (sqlite3_column_int(st, 4) != 0);
        e->last_latency_ms = sqlite3_column_int(st, 5);
        e->healthy = true;
        (*out_count)++;
    }

    sqlite3_finalize(st);
    return true;
}

bool dt_db_insert_proxy_pool_entry(DtDb *db, DtProxyPoolEntry *entry) {
    if (!db || !entry || !entry->url[0]) return false;
    const char *sql =
        "INSERT INTO proxy_pool (url, user, pass, enabled, last_latency_ms) "
        "VALUES (?, ?, ?, ?, ?);";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_text(st, 1, entry->url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, entry->user, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, entry->pass, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 4, entry->enabled ? 1 : 0);
    sqlite3_bind_int(st, 5, entry->last_latency_ms);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return false;
    entry->id = sqlite3_last_insert_rowid(db->conn);
    return true;
}

bool dt_db_update_proxy_pool_entry(DtDb *db, const DtProxyPoolEntry *entry) {
    if (!db || !entry) return false;
    const char *sql =
        "UPDATE proxy_pool SET enabled=?, last_latency_ms=? WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_int(st, 1, entry->enabled ? 1 : 0);
    sqlite3_bind_int(st, 2, entry->last_latency_ms);
    sqlite3_bind_int64(st, 3, entry->id);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_delete_proxy_pool_entry(DtDb *db, int64_t entry_id) {
    if (!db) return false;
    const char *sql = "DELETE FROM proxy_pool WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, entry_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_load_all_jobs(DtDb *db, DtJobRecord **out_jobs, size_t *out_count) {
    if (!db || !out_jobs || !out_count) return false;
    *out_jobs = NULL;
    *out_count = 0;

    const char *sql =
        "SELECT id, url, norm_url, video_id, title, site_name, playlist_title, "
        "output_path, state, error_kind, error_summary, last_log, preset, "
        "playlist_mode, playlist_count, progress_01, downloaded_bytes, total_bytes, "
        "retry_count, created_at, completed_at, priority, format_id "
        "FROM jobs ORDER BY id ASC;";

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    size_t cap = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (*out_count == cap) {
            size_t next = cap ? cap * 2 : 32;
            DtJobRecord *arr = (DtJobRecord *)realloc(*out_jobs, next * sizeof(DtJobRecord));
            if (!arr) {
                free(*out_jobs);
                *out_jobs = NULL;
                *out_count = 0;
                sqlite3_finalize(st);
                return false;
            }
            *out_jobs = arr;
            cap = next;
        }
        DtJobRecord *rec = &(*out_jobs)[*out_count];
        memset(rec, 0, sizeof(*rec));
        rec->view.id = sqlite3_column_int64(st, 0);
        col_str(st, 1, rec->view.url, sizeof(rec->view.url));
        col_str(st, 2, rec->norm_url, sizeof(rec->norm_url));
        col_str(st, 3, rec->video_id, sizeof(rec->video_id));
        col_str(st, 4, rec->view.title, sizeof(rec->view.title));
        col_str(st, 5, rec->view.site_name, sizeof(rec->view.site_name));
        col_str(st, 6, rec->view.playlist_title, sizeof(rec->view.playlist_title));
        col_str(st, 7, rec->view.output_path, sizeof(rec->view.output_path));
        rec->view.state = (DtJobState)sqlite3_column_int(st, 8);
        rec->view.error_kind = (DtErrorKind)sqlite3_column_int(st, 9);
        col_str(st, 10, rec->view.error_summary, sizeof(rec->view.error_summary));
        col_str(st, 11, rec->view.last_log, sizeof(rec->view.last_log));
        rec->view.preset = (DtPreset)sqlite3_column_int(st, 12);
        rec->view.playlist_mode = (DtPlaylistMode)sqlite3_column_int(st, 13);
        rec->view.playlist_count = sqlite3_column_int(st, 14);
        rec->view.progress_01 = (float)sqlite3_column_double(st, 15);
        rec->view.downloaded_bytes = (uint64_t)sqlite3_column_int64(st, 16);
        rec->view.total_bytes = (uint64_t)sqlite3_column_int64(st, 17);
        rec->view.eta_seconds = -1;
        rec->view.retry_count = sqlite3_column_int(st, 18);
        rec->view.created_at = sqlite3_column_int64(st, 19);
        rec->view.completed_at = sqlite3_column_int64(st, 20);
        rec->view.priority = sqlite3_column_int(st, 21);
        col_str(st, 22, rec->view.format_id, sizeof(rec->view.format_id));
        (*out_count)++;
    }

    sqlite3_finalize(st);
    return true;
}

bool dt_db_insert_job(DtDb *db, DtJobRecord *job) {
    if (!db || !job) return false;
    const char *sql =
        "INSERT INTO jobs ("
        "  url, norm_url, video_id, title, site_name, playlist_title, output_path,"
        "  state, error_kind, error_summary, last_log, preset, playlist_mode,"
        "  playlist_count, progress_01, downloaded_bytes, total_bytes,"
        "  retry_count, created_at, completed_at, priority, format_id"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_text(st, 1, job->view.url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, job->norm_url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, job->video_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, job->view.title, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, job->view.site_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, job->view.playlist_title, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 7, job->view.output_path, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 8, (int)job->view.state);
    sqlite3_bind_int(st, 9, (int)job->view.error_kind);
    sqlite3_bind_text(st, 10, job->view.error_summary, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 11, job->view.last_log, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 12, (int)job->view.preset);
    sqlite3_bind_int(st, 13, (int)job->view.playlist_mode);
    sqlite3_bind_int(st, 14, job->view.playlist_count);
    sqlite3_bind_double(st, 15, (double)job->view.progress_01);
    sqlite3_bind_int64(st, 16, (sqlite3_int64)job->view.downloaded_bytes);
    sqlite3_bind_int64(st, 17, (sqlite3_int64)job->view.total_bytes);
    sqlite3_bind_int(st, 18, job->view.retry_count);
    sqlite3_bind_int64(st, 19, job->view.created_at);
    sqlite3_bind_int64(st, 20, job->view.completed_at);
    sqlite3_bind_int(st, 21, job->view.priority);
    sqlite3_bind_text(st, 22, job->view.format_id, -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return false;
    job->view.id = sqlite3_last_insert_rowid(db->conn);
    return true;
}

bool dt_db_update_job_metadata(DtDb *db,
                               int64_t job_id,
                               const char *title,
                               const char *site_name,
                               const char *video_id,
                               const char *playlist_title,
                               int32_t playlist_count) {
    if (!db) return false;
    const char *sql =
        "UPDATE jobs SET title=?, site_name=?, video_id=?, playlist_title=?, playlist_count=? WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_text(st, 1, title ? title : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, site_name ? site_name : "Other", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, video_id ? video_id : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, playlist_title ? playlist_title : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 5, playlist_count);
    sqlite3_bind_int64(st, 6, job_id);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_update_job_state(DtDb *db,
                            int64_t job_id,
                            DtJobState state,
                            DtErrorKind err_kind,
                            const char *err_summary,
                            const char *last_log,
                            const char *output_path,
                            int32_t retry_count,
                            int64_t completed_at) {
    if (!db) return false;
    const char *sql =
        "UPDATE jobs SET state=?, error_kind=?, error_summary=?, last_log=?, "
        "output_path=?, retry_count=?, completed_at=? WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_int(st, 1, (int)state);
    sqlite3_bind_int(st, 2, (int)err_kind);
    sqlite3_bind_text(st, 3, err_summary ? err_summary : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, last_log ? last_log : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, output_path ? output_path : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 6, retry_count);
    sqlite3_bind_int64(st, 7, completed_at);
    sqlite3_bind_int64(st, 8, job_id);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_update_job_progress(DtDb *db,
                               int64_t job_id,
                               float progress_01,
                               uint64_t downloaded_bytes,
                               uint64_t total_bytes) {
    if (!db) return false;
    const char *sql =
        "UPDATE jobs SET progress_01=?, downloaded_bytes=?, total_bytes=? WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_double(st, 1, (double)progress_01);
    sqlite3_bind_int64(st, 2, (sqlite3_int64)downloaded_bytes);
    sqlite3_bind_int64(st, 3, (sqlite3_int64)total_bytes);
    sqlite3_bind_int64(st, 4, job_id);

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_update_job_playlist_mode(DtDb *db, int64_t job_id, DtPlaylistMode mode) {
    if (!db) return false;
    const char *sql = "UPDATE jobs SET playlist_mode=? WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_int(st, 1, (int)mode);
    sqlite3_bind_int64(st, 2, job_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_update_job_priority(DtDb *db, int64_t job_id, int32_t priority) {
    if (!db) return false;
    const char *sql = "UPDATE jobs SET priority=? WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int(st, 1, priority);
    sqlite3_bind_int64(st, 2, job_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_update_job_format_id(DtDb *db, int64_t job_id, const char *format_id) {
    if (!db) return false;
    const char *sql = "UPDATE jobs SET format_id=? WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, format_id ? format_id : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 2, job_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_delete_job(DtDb *db, int64_t job_id) {
    if (!db) return false;
    const char *sql = "DELETE FROM jobs WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, job_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool db_prune_done_jobs(DtDb *db) {
    if (!db || !db->conn) return false;
    char sql[256];
    snprintf(sql, sizeof(sql),
             "DELETE FROM jobs WHERE state IN (%d, %d, %d);",
             (int)DT_JOB_COMPLETED,
             (int)DT_JOB_SKIPPED,
             (int)DT_JOB_CANCELLED);
    return db_run_sql(db->conn, sql, NULL, 0);
}

bool dt_db_active_url_exists(DtDb *db, const char *norm_url, bool *out_exists) {
    if (!db || !norm_url || !out_exists) return false;
    *out_exists = false;
    const char *sql =
        "SELECT 1 FROM jobs WHERE norm_url=? AND state NOT IN (?, ?, ?) LIMIT 1;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_text(st, 1, norm_url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, (int)DT_JOB_CANCELLED);
    sqlite3_bind_int(st, 3, (int)DT_JOB_FAILED);
    sqlite3_bind_int(st, 4, (int)DT_JOB_SKIPPED);

    *out_exists = (sqlite3_step(st) == SQLITE_ROW);
    sqlite3_finalize(st);
    return true;
}

bool dt_db_archive_contains(DtDb *db,
                            const char *site_name,
                            const char *video_id,
                            const char *norm_url,
                            bool *out_exists) {
    if (!db || !out_exists) return false;
    *out_exists = false;

    sqlite3_stmt *st = NULL;
    if (site_name && site_name[0] && video_id && video_id[0]) {
        const char *sql =
            "SELECT 1 FROM archive WHERE (site_name=? AND video_id=?) OR norm_url=? LIMIT 1;";
        if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
        sqlite3_bind_text(st, 1, site_name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, video_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, norm_url ? norm_url : "", -1, SQLITE_TRANSIENT);
    } else {
        const char *sql = "SELECT 1 FROM archive WHERE norm_url=? LIMIT 1;";
        if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
        sqlite3_bind_text(st, 1, norm_url ? norm_url : "", -1, SQLITE_TRANSIENT);
    }

    *out_exists = (sqlite3_step(st) == SQLITE_ROW);
    sqlite3_finalize(st);
    return true;
}

bool dt_db_archive_add(DtDb *db,
                       const char *site_name,
                       const char *video_id,
                       const char *norm_url,
                       const char *title) {
    if (!db || !norm_url) return false;
    const char *sql =
        "INSERT OR IGNORE INTO archive (site_name, video_id, norm_url, title, downloaded_at) "
        "VALUES (?, ?, ?, ?, ?);";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    sqlite3_bind_text(st, 1, site_name ? site_name : "Other", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, video_id ? video_id : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, norm_url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, title ? title : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 5, (sqlite3_int64)time(NULL));

    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_archive_query(DtDb *db,
                         const char *search_utf8,
                         DtArchiveEntry **out_entries,
                         size_t *out_count) {
    if (!db || !out_entries || !out_count) return false;
    *out_entries = NULL;
    *out_count = 0;

    bool has_q = (search_utf8 && search_utf8[0] != '\0');
    sqlite3_stmt *st = NULL;
    if (has_q) {
        const char *sql =
            "SELECT id, site_name, video_id, norm_url, title, downloaded_at "
            "FROM archive "
            "WHERE title LIKE ? ESCAPE '\\' OR site_name LIKE ? ESCAPE '\\' OR norm_url LIKE ? ESCAPE '\\' "
            "ORDER BY downloaded_at DESC, id DESC LIMIT 500;";
        if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

        char pat[512];
        size_t pos = 0;
        pat[pos++] = '%';
        for (const char *p = search_utf8; *p && pos + 4 < sizeof(pat); ++p) {
            if (*p == '%' || *p == '_' || *p == '\\') {
                pat[pos++] = '\\';
            }
            pat[pos++] = *p;
        }
        pat[pos++] = '%';
        pat[pos] = '\0';

        sqlite3_bind_text(st, 1, pat, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, pat, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, pat, -1, SQLITE_TRANSIENT);
    } else {
        const char *sql =
            "SELECT id, site_name, video_id, norm_url, title, downloaded_at "
            "FROM archive ORDER BY downloaded_at DESC, id DESC LIMIT 500;";
        if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    }

    size_t cap = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (*out_count == cap) {
            size_t next = cap ? cap * 2 : 32;
            DtArchiveEntry *arr = (DtArchiveEntry *)realloc(*out_entries, next * sizeof(DtArchiveEntry));
            if (!arr) {
                free(*out_entries);
                *out_entries = NULL;
                *out_count = 0;
                sqlite3_finalize(st);
                return false;
            }
            *out_entries = arr;
            cap = next;
        }
        DtArchiveEntry *e = &(*out_entries)[*out_count];
        memset(e, 0, sizeof(*e));
        e->id = sqlite3_column_int64(st, 0);
        col_str(st, 1, e->site_name, sizeof(e->site_name));
        col_str(st, 2, e->video_id, sizeof(e->video_id));
        col_str(st, 3, e->norm_url, sizeof(e->norm_url));
        col_str(st, 4, e->title, sizeof(e->title));
        e->downloaded_at = sqlite3_column_int64(st, 5);
        (*out_count)++;
    }

    sqlite3_finalize(st);
    return true;
}

bool dt_db_archive_delete(DtDb *db, int64_t archive_id) {
    if (!db) return false;
    const char *sql = "DELETE FROM archive WHERE id=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, archive_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

bool dt_db_archive_clear(DtDb *db) {
    if (!db || !db->conn) return false;
    return db_run_sql(db->conn, "DELETE FROM archive;", NULL, 0);
}

static void read_release_row(sqlite3_stmt *st, DtReleaseNote *r) {
    memset(r, 0, sizeof(*r));
    col_str(st, 0, r->tag, sizeof(r->tag));
    col_str(st, 1, r->version, sizeof(r->version));
    col_str(st, 2, r->title, sizeof(r->title));
    col_str(st, 3, r->published_at, sizeof(r->published_at));
    col_str(st, 4, r->body, sizeof(r->body));
    col_str(st, 5, r->html_url, sizeof(r->html_url));
    col_str(st, 6, r->asset_url, sizeof(r->asset_url));
    col_str(st, 7, r->sha256, sizeof(r->sha256));
}

bool dt_db_meta_get(DtDb *db, const char *key, char *out_buf, size_t out_cap) {
    if (out_buf && out_cap > 0) out_buf[0] = '\0';
    if (!db || !db->conn || !key || !key[0] || !out_buf || out_cap == 0) return false;

    const char *sql = "SELECT value FROM schema_meta WHERE key=?;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_TRANSIENT);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        col_str(st, 0, out_buf, out_cap);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}

bool dt_db_meta_set(DtDb *db, const char *key, const char *val) {
    if (!db || !db->conn || !key || !key[0]) return false;
    const char *sql = "INSERT OR REPLACE INTO schema_meta(key, value) VALUES(?, ?);";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, val ? val : "", -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}

static bool insert_release_stmt(sqlite3_stmt *st, const DtReleaseNote *r, int order) {
    sqlite3_reset(st);
    sqlite3_clear_bindings(st);
    sqlite3_bind_text(st, 1, r->tag[0] ? r->tag : r->version, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, r->version, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, r->title, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, r->published_at, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, r->body, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, r->html_url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 7, r->asset_url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 8, r->sha256, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 9, order);
    return sqlite3_step(st) == SQLITE_DONE;
}

bool dt_db_save_releases(DtDb *db, const DtReleaseNote *notes, size_t count) {
    if (!db || !db->conn) return false;
    if (!dt_db_begin(db)) return false;
    if (!db_run_sql(db->conn, "DELETE FROM releases_cache;", NULL, 0)) {
        dt_db_rollback(db);
        return false;
    }

    const char *sql =
        "INSERT OR REPLACE INTO releases_cache "
        "(tag, version, title, published_at, body, html_url, asset_url, sha256, sort_order) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) {
        dt_db_rollback(db);
        return false;
    }

    bool ok = true;
    for (size_t i = 0; i < count; ++i) {
        if (!insert_release_stmt(st, &notes[i], (int)i)) {
            ok = false;
            break;
        }
    }
    sqlite3_finalize(st);

    if (!ok) {
        dt_db_rollback(db);
        return false;
    }
    return dt_db_commit(db);
}

bool dt_db_upsert_release(DtDb *db, const DtReleaseNote *note) {
    if (!db || !db->conn || !note || !note->version[0]) return false;
    const char *sql =
        "INSERT OR REPLACE INTO releases_cache "
        "(tag, version, title, published_at, body, html_url, asset_url, sha256, sort_order) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, -1);";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    bool ok = insert_release_stmt(st, note, -1);
    sqlite3_finalize(st);
    return ok;
}

bool dt_db_load_releases(DtDb *db, DtReleaseNote **out_notes, size_t *out_count) {
    if (!db || !db->conn || !out_notes || !out_count) return false;
    *out_notes = NULL;
    *out_count = 0;

    const char *sql =
        "SELECT tag, version, title, published_at, body, html_url, asset_url, sha256 "
        "FROM releases_cache ORDER BY sort_order ASC;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;

    size_t cap = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (*out_count == cap) {
            size_t next = cap ? cap * 2 : 8;
            DtReleaseNote *arr = (DtReleaseNote *)realloc(*out_notes, next * sizeof(DtReleaseNote));
            if (!arr) {
                free(*out_notes);
                *out_notes = NULL;
                *out_count = 0;
                sqlite3_finalize(st);
                return false;
            }
            *out_notes = arr;
            cap = next;
        }
        read_release_row(st, &(*out_notes)[(*out_count)++]);
    }
    sqlite3_finalize(st);
    return true;
}

bool dt_db_find_release_by_version(DtDb *db, const char *version, DtReleaseNote *out_note) {
    if (!db || !db->conn || !version || !version[0] || !out_note) return false;
    const char *sql =
        "SELECT tag, version, title, published_at, body, html_url, asset_url, sha256 "
        "FROM releases_cache WHERE version=? OR tag=? LIMIT 1;";
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->conn, sql, -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, version, -1, SQLITE_TRANSIENT);
    char vtag[DT_MAX_VERSION];
    snprintf(vtag, sizeof(vtag), "v%s", version);
    sqlite3_bind_text(st, 2, vtag, -1, SQLITE_TRANSIENT);
    bool found = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        read_release_row(st, out_note);
        found = true;
    }
    sqlite3_finalize(st);
    return found;
}
