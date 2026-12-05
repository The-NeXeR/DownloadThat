#define _CRTDBG_MAP_ALLOC
#ifdef _DEBUG
#include <crtdbg.h>
#endif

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

#include <sqlite3.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int g_tests_run = 0;
static int g_tests_failed = 0;

#define DT_ASSERT(cond)                                                        \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "  [FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond);\
            return 1;                                                          \
        }                                                                      \
    } while (0)

#define DT_ASSERT_STR_EQ(a, b)                                                 \
    do {                                                                       \
        const char *_a = (a);                                                  \
        const char *_b = (b);                                                  \
        if (strcmp(_a, _b) != 0) {                                             \
            fprintf(stderr, "  [FAIL] %s:%d: \"%s\" != \"%s\"\n",              \
                    __FILE__, __LINE__, _a, _b);                               \
            return 1;                                                          \
        }                                                                      \
    } while (0)

#define RUN_TEST(fn)                                                           \
    do {                                                                       \
        g_tests_run++;                                                         \
        printf("[RUN ] %s\n", #fn);                                            \
        if (fn() == 0) {                                                       \
            printf("[PASS] %s\n", #fn);                                        \
        } else {                                                               \
            g_tests_failed++;                                                  \
            printf("[FAIL] %s\n", #fn);                                        \
        }                                                                      \
    } while (0)

static void make_temp_test_dir(const char *suffix, char *out, size_t cap) {
    char tmp[MAX_PATH] = {0};
    GetTempPathA(sizeof(tmp), tmp);
    snprintf(out, cap, "%s\\dt_test_%s_%lu", tmp, suffix, (unsigned long)GetCurrentProcessId());
    win_rmtree(out);
    win_mkdirs(out);
}

static bool stage_mock_tools(const char *bin_dir) {
    char exe_dir[DT_MAX_PATH];
    if (!dt_win32_get_exe_dir(exe_dir, sizeof(exe_dir))) return false;
    char mock_src[DT_MAX_PATH];
    snprintf(mock_src, sizeof(mock_src), "%s\\mock_ytdlp.exe", exe_dir);
    if (!dt_win32_file_exists(mock_src)) return false;

    win_mkdirs(bin_dir);
    char ytdlp_dst[DT_MAX_PATH], ffmpeg_dst[DT_MAX_PATH], deno_dst[DT_MAX_PATH];
    snprintf(ytdlp_dst, sizeof(ytdlp_dst), "%s\\yt-dlp.exe", bin_dir);
    snprintf(ffmpeg_dst, sizeof(ffmpeg_dst), "%s\\ffmpeg.exe", bin_dir);
    snprintf(deno_dst, sizeof(deno_dst), "%s\\deno.exe", bin_dir);

    wchar_t *wsrc = dt_utf8_to_wide(mock_src);
    wchar_t *wy = dt_utf8_to_wide(ytdlp_dst);
    wchar_t *wf = dt_utf8_to_wide(ffmpeg_dst);
    wchar_t *wd = dt_utf8_to_wide(deno_dst);
    bool ok = (wsrc && wy && wf && wd &&
               CopyFileW(wsrc, wy, FALSE) &&
               CopyFileW(wsrc, wf, FALSE) &&
               CopyFileW(wsrc, wd, FALSE));
    free(wsrc);
    free(wy);
    free(wf);
    free(wd);
    return ok;
}

static bool wait_for_condition(DtEngine *eng, int timeout_ms,
                               bool (*pred)(const DtSnapshot *snap, void *ctx), void *ctx) {
    ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < (ULONGLONG)timeout_ms) {
        DtSnapshot *snap = dt_snapshot(eng);
        bool done = pred(snap, ctx);
        dt_snapshot_free(snap);
        if (done) return true;
        Sleep(30);
    }
    return false;
}

static int test_batch_url_extraction_60_links(void) {
    size_t cap = 16384;
    char *text = (char *)calloc(1, cap);
    DT_ASSERT(text != NULL);

    size_t pos = 0;
    for (int i = 0; i < 60; ++i) {
        int n = snprintf(text + pos, cap - pos,
                         "Video #%d: (https://WWW.YouTube.com/watch?v=vid%02d&utm_source=x&si=abc%d), \n",
                         i, i, i);
        DT_ASSERT(n > 0);
        pos += (size_t)n;
    }
    for (int i = 0; i < 5; ++i) {
        pos += (size_t)snprintf(text + pos, cap - pos,
                                "Dup %d -> https://www.youtube.com/watch?v=vid%02d&feature=share.\n",
                                i, i);
    }

    DtExtractedUrls ext = dt_extract_urls_from_text(text);
    free(text);

    DT_ASSERT(ext.count == 60);
    DT_ASSERT(ext.duplicates_in_batch == 5);
    DT_ASSERT_STR_EQ(ext.urls[0], "https://www.youtube.com/watch?v=vid00");
    DT_ASSERT_STR_EQ(ext.urls[59], "https://www.youtube.com/watch?v=vid59");

    dt_free_extracted_urls(&ext);
    return 0;
}

static int test_playlist_site_names_escaping_and_redaction(void) {
    DT_ASSERT(dt_detect_playlist_url("https://www.youtube.com/playlist?list=PL12345"));
    DT_ASSERT(dt_detect_playlist_url("https://www.youtube.com/watch?v=abc&list=PL12345"));
    DT_ASSERT(dt_detect_playlist_url("https://www.youtube.com/@SomeCreator"));
    DT_ASSERT(!dt_detect_playlist_url("https://www.youtube.com/watch?v=dQw4w9WgXcQ"));

    char site[DT_MAX_SITE];
    dt_normalize_site_name("YoutubeTab", "https://youtu.be/abc", site, sizeof(site));
    DT_ASSERT_STR_EQ(site, "YouTube");
    dt_normalize_site_name(NULL, "https://m.youtube.com/watch?v=1", site, sizeof(site));
    DT_ASSERT_STR_EQ(site, "YouTube");
    dt_normalize_site_name("Twitter", "https://x.com/user/status/1", site, sizeof(site));
    DT_ASSERT_STR_EQ(site, "X");
    dt_normalize_site_name("CON", NULL, site, sizeof(site));
    DT_ASSERT_STR_EQ(site, "Other");

    char pl_folder[DT_MAX_TITLE];
    dt_sanitize_folder_name("Big Mix: Special*Folder?..", pl_folder, sizeof(pl_folder), 80);
    DT_ASSERT_STR_EQ(pl_folder, "Big Mix_ Special_Folder_");

    char esc[256];
    dt_escape_percent("C:\\100% Media\\YouTube", esc, sizeof(esc));
    DT_ASSERT_STR_EQ(esc, "C:\\100%% Media\\YouTube");

    char redacted[512];
    dt_redact_credentials("Proxy error via http://alice:supersecret@10.0.0.1:8080/test",
                          redacted, sizeof(redacted));
    DT_ASSERT_STR_EQ(redacted, "Proxy error via http://***:***@10.0.0.1:8080/test");

    DT_ASSERT(dt_is_media_url("https://www.youtube.com/watch?v=dQw4w9WgXcQ"));
    DT_ASSERT(dt_is_media_url("https://youtube.com/shorts/abc123"));
    DT_ASSERT(dt_is_media_url("https://youtu.be/dQw4w9WgXcQ"));
    DT_ASSERT(dt_is_media_url("https://www.tiktok.com/@creator/video/123456"));
    DT_ASSERT(dt_is_media_url("https://x.com/user/status/123456789"));
    DT_ASSERT(dt_is_media_url("https://www.instagram.com/reel/abc123/"));
    DT_ASSERT(dt_is_media_url("https://www.twitch.tv/videos/98765"));
    DT_ASSERT(dt_is_media_url("https://soundcloud.com/artist/track"));
    DT_ASSERT(dt_is_media_url("https://artist.bandcamp.com/track/song"));
    DT_ASSERT(dt_is_media_url("https://cdn.example.net/video/stream.mp4?token=1"));
    DT_ASSERT(dt_is_media_url("https://cdn.example.net/live/master.m3u8"));

    DT_ASSERT(!dt_is_media_url("https://github.com/The-NeXeR/DownloadThat.git"));
    DT_ASSERT(!dt_is_media_url("https://github.com/The-NeXeR/DownloadThat"));
    DT_ASSERT(!dt_is_media_url("https://www.google.com/search?q=downloadthat"));
    DT_ASSERT(!dt_is_media_url("http://localhost:8080/api/status"));
    DT_ASSERT(!dt_is_media_url("https://www.youtube.com/"));
    DT_ASSERT(!dt_is_media_url("https://x.com/home"));
    DT_ASSERT(!dt_is_media_url("https://example.com/docs/manual.pdf"));
    DT_ASSERT(!dt_is_media_url("https://example.com/blog/my-post"));
    return 0;
}

static int test_ytdlp_parsers_args_and_errors(void) {
    DtParsedLine pl;
    DT_ASSERT(ytdlp_parse_output("DT_PROG|downloading|1048576|4194304|NA|524288.0|6", &pl) == DT_LINE_PROGRESS);
    DT_ASSERT_STR_EQ(pl.status, "downloading");
    DT_ASSERT(pl.downloaded_bytes == 1048576);
    DT_ASSERT(pl.total_bytes == 4194304);
    DT_ASSERT(fabs(pl.speed_bps - 524288.0) < 1.0);
    DT_ASSERT(pl.eta_seconds == 6);

    DT_ASSERT(ytdlp_parse_output("DT_PROG|finished|NA|NA|2000|None|NA", &pl) == DT_LINE_PROGRESS);
    DT_ASSERT(pl.downloaded_bytes == 0);
    DT_ASSERT(pl.total_bytes == 2000);
    DT_ASSERT(pl.eta_seconds == -1);
    DT_ASSERT(pl.fragment_index == 0);
    DT_ASSERT(pl.fragment_count == 0);

    DT_ASSERT(ytdlp_parse_output("DT_PROG|downloading|512000|NA|NA|102400.0|4|3|10", &pl) == DT_LINE_PROGRESS);
    DT_ASSERT(pl.downloaded_bytes == 512000);
    DT_ASSERT(pl.total_bytes == 0);
    DT_ASSERT(fabs(pl.speed_bps - 102400.0) < 1.0);
    DT_ASSERT(pl.eta_seconds == 4);
    DT_ASSERT(pl.fragment_index == 3);
    DT_ASSERT(pl.fragment_count == 10);

    DT_ASSERT(ytdlp_parse_output("DT_POST|started|Merger", &pl) == DT_LINE_POSTPROCESS);
    DT_ASSERT_STR_EQ(pl.status, "started");
    DT_ASSERT_STR_EQ(pl.postprocessor, "Merger");

    DT_ASSERT(ytdlp_parse_output("DT_FINAL|C:\\Downloads\\YouTube\\Test.mp4", &pl) == DT_LINE_FINAL_PATH);
    DT_ASSERT_STR_EQ(pl.final_path, "C:\\Downloads\\YouTube\\Test.mp4");

    DtErrorKind ek;
    char sum[DT_MAX_ERR];
    ytdlp_classify_err("ERROR: Video unavailable (even with cookies)", &ek, sum, sizeof(sum));
    DT_ASSERT(ek == DT_ERR_UNAVAILABLE);

    ytdlp_classify_err("ERROR: [youtube] xyz: Video unavailable. This video is not available in your country", &ek, sum, sizeof(sum));
    DT_ASSERT(ek == DT_ERR_GEO_BLOCKED);

    ytdlp_classify_err("ERROR: HTTP Error 429: Too Many Requests", &ek, sum, sizeof(sum));
    DT_ASSERT(ek == DT_ERR_RATE_LIMITED);

    ytdlp_classify_err("ERROR: Sign in to confirm you're not a bot", &ek, sum, sizeof(sum));
    DT_ASSERT(ek == DT_ERR_AUTH_REQUIRED);

    DtSettings gs;
    settings_defaults(&gs, "C:\\100%Downloads");
    snprintf(gs.proxy_url, sizeof(gs.proxy_url), "http://127.0.0.1:8080");
    gs.cookie_mode = DT_COOKIE_BROWSER;
    snprintf(gs.cookie_value, sizeof(gs.cookie_value), "chrome");

    DtSiteRule rule = {0};
    snprintf(rule.site_name, sizeof(rule.site_name), "YouTube");
    rule.preset = DT_PRESET_1080P_MP4;
    rule.proxy_mode = DT_PROXY_DIRECT;
    rule.cookie_mode = DT_COOKIE_INHERIT;

    DtEffectiveOpts eff;
    merge_job_opts(&gs, &rule, DT_PRESET_INHERIT, &eff);
    DT_ASSERT(eff.preset == DT_PRESET_1080P_MP4);
    DT_ASSERT_STR_EQ(eff.proxy_arg, "");
    DT_ASSERT(eff.cookie_mode == DT_COOKIE_BROWSER);
    DT_ASSERT_STR_EQ(eff.cookie_value, "chrome");
    eff.rate_limit_kbps = 1500;

    DtArgVec args = {0};
    DT_ASSERT(ytdlp_make_dl_args("C:\\bin", "C:\\100%DL", "YouTube", "My Mix",
                                           "https://www.youtube.com/watch?v=1",
                                           DT_PLAYLIST_SINGLE, &eff, &args));
    bool saw_rate = false, saw_escaped_out = false, saw_no_quiet = false, saw_progress = false, saw_utf8 = false;
    for (int i = 0; i < args.argc; ++i) {
        if (strcmp(args.argv[i], "--no-quiet") == 0) saw_no_quiet = true;
        if (strcmp(args.argv[i], "--progress") == 0) saw_progress = true;
        if (i + 1 < args.argc) {
            if (strcmp(args.argv[i], "--encoding") == 0 && strcmp(args.argv[i + 1], "utf-8") == 0) {
                saw_utf8 = true;
            }
            if (strcmp(args.argv[i], "--limit-rate") == 0 && strcmp(args.argv[i + 1], "1500K") == 0) {
                saw_rate = true;
            }
            if (strcmp(args.argv[i], "-o") == 0 &&
                strstr(args.argv[i + 1], "100%%DL\\YouTube\\My Mix\\%(title)s") != NULL) {
                saw_escaped_out = true;
            }
        }
    }
    DT_ASSERT(saw_no_quiet);
    DT_ASSERT(saw_progress);
    DT_ASSERT(saw_utf8);
    DT_ASSERT(saw_rate);
    DT_ASSERT(saw_escaped_out);
    free_arg_vec(&args);

    gs.embed_metadata = true;
    gs.download_subs = true;
    snprintf(gs.sub_langs, sizeof(gs.sub_langs), "en,de");
    gs.sponsorblock_remove = true;
    merge_job_opts(&gs, &rule, DT_PRESET_INHERIT, &eff);
    DtArgVec media_args = {0};
    DT_ASSERT(ytdlp_make_dl_args("C:\\bin", "C:\\DL", "YouTube", NULL,
                                 "https://www.youtube.com/watch?v=1",
                                 DT_PLAYLIST_SINGLE, &eff, &media_args));
    bool saw_embed_meta = false, saw_embed_thumb = false, saw_write_subs = false, saw_sub_langs = false, saw_sponsor = false;
    for (int i = 0; i < media_args.argc; ++i) {
        if (strcmp(media_args.argv[i], "--embed-metadata") == 0) saw_embed_meta = true;
        if (strcmp(media_args.argv[i], "--embed-thumbnail") == 0) saw_embed_thumb = true;
        if (strcmp(media_args.argv[i], "--write-subs") == 0) saw_write_subs = true;
        if (i + 1 < media_args.argc && strcmp(media_args.argv[i], "--sub-langs") == 0 &&
            strcmp(media_args.argv[i + 1], "en,de") == 0) saw_sub_langs = true;
        if (i + 1 < media_args.argc && strcmp(media_args.argv[i], "--sponsorblock-remove") == 0 &&
            strcmp(media_args.argv[i + 1], "sponsor") == 0) saw_sponsor = true;
    }
    DT_ASSERT(saw_embed_meta);
    DT_ASSERT(saw_embed_thumb);
    DT_ASSERT(saw_write_subs);
    DT_ASSERT(saw_sub_langs);
    DT_ASSERT(saw_sponsor);
    free_arg_vec(&media_args);
    return 0;
}

static int test_speed_and_proxy_pool(void) {
    DtSpeedTracker st;
    dt_speed_init(&st);
    dt_speed_slot_begin(&st, 0);
    dt_speed_slot_report_bytes(&st, 0, 100000);
    dt_speed_slot_report_bytes(&st, 0, 250000);
    dt_speed_slot_report_bytes(&st, 0, 50000);
    dt_speed_tick(&st, 1.0);
    DT_ASSERT(st.session_bytes == 300000);
    DT_ASSERT(fabs(st.raw_bps - 300000.0) < 1.0);

    for (int i = 1; i <= 140; ++i) {
        dt_speed_slot_report_bytes(&st, 0, 50000ULL + (uint64_t)i * 1000ULL);
        dt_speed_tick(&st, 1.0);
    }
    DtSpeedTelemetry tel;
    dt_speed_export(&st, &tel);
    DT_ASSERT(tel.history_count == DT_SPEED_HISTORY_LEN);

    DtProxyPool pool;
    dt_proxy_pool_init(&pool);
    DtProxyPoolEntry e1 = { .id = 1, .url = "http://127.0.0.1:1111", .enabled = true, .healthy = true };
    DtProxyPoolEntry e2 = { .id = 2, .url = "http://127.0.0.1:2222", .enabled = true, .healthy = true };
    DT_ASSERT(dt_proxy_pool_append(&pool, &e1));
    DT_ASSERT(dt_proxy_pool_append(&pool, &e2));

    int64_t picked = 0;
    char url[128], usr[64], pwd[64];
    int64_t now = 1000;
    DT_ASSERT(dt_proxy_pool_pick(&pool, DT_PROXY_POOL_ROUND_ROBIN, now, &picked, url, sizeof(url), usr, sizeof(usr), pwd, sizeof(pwd)));
    DT_ASSERT(picked == 1);
    DT_ASSERT(dt_proxy_pool_pick(&pool, DT_PROXY_POOL_ROUND_ROBIN, now, &picked, url, sizeof(url), usr, sizeof(usr), pwd, sizeof(pwd)));
    DT_ASSERT(picked == 2);

    dt_proxy_pool_report_failure(&pool, 1, now, 60);
    DT_ASSERT(dt_proxy_pool_has_alternative(&pool, 1, now));
    DT_ASSERT(dt_proxy_pool_pick(&pool, DT_PROXY_POOL_FAILOVER, now + 5, &picked, url, sizeof(url), usr, sizeof(usr), pwd, sizeof(pwd)));
    DT_ASSERT(picked == 2);

    DT_ASSERT(dt_proxy_pool_pick(&pool, DT_PROXY_POOL_FAILOVER, now + 61, &picked, url, sizeof(url), usr, sizeof(usr), pwd, sizeof(pwd)));
    DT_ASSERT(picked == 1);
    dt_proxy_pool_report_success(&pool, 1);
    DT_ASSERT(pool.entries[0].healthy && pool.entries[0].fail_count == 0);

    dt_proxy_pool_free(&pool);
    return 0;
}

static int test_sqlite_migration_and_crash_recovery(void) {
    char tmp_dir[MAX_PATH];
    make_temp_test_dir("dbmig", tmp_dir, sizeof(tmp_dir));

    char db_path[MAX_PATH];
    snprintf(db_path, sizeof(db_path), "%s\\v1.db", tmp_dir);

    sqlite3 *raw = NULL;
    DT_ASSERT(sqlite3_open(db_path, &raw) == SQLITE_OK);
    const char *v1_sql =
        "CREATE TABLE settings (id INTEGER PRIMARY KEY, downloads_dir TEXT, max_concurrent_global INTEGER,"
        " max_concurrent_per_site INTEGER, default_preset INTEGER, default_playlist_mode INTEGER,"
        " max_retries INTEGER, min_free_disk_mb INTEGER, proxy_url TEXT, proxy_user TEXT, proxy_pass TEXT,"
        " cookie_mode INTEGER, cookie_value TEXT);"
        "INSERT INTO settings VALUES(1,'C:\\\\DL',4,2,1,0,2,512,'','','',0,'');"
        "CREATE TABLE jobs (id INTEGER PRIMARY KEY AUTOINCREMENT, url TEXT, norm_url TEXT, video_id TEXT,"
        " title TEXT, site_name TEXT, output_path TEXT, state INTEGER, error_kind INTEGER,"
        " error_summary TEXT, last_log TEXT, preset INTEGER, playlist_mode INTEGER,"
        " playlist_count INTEGER, progress_01 REAL, downloaded_bytes INTEGER, total_bytes INTEGER,"
        " retry_count INTEGER, created_at INTEGER, completed_at INTEGER);"
        "INSERT INTO jobs VALUES(1,'https://youtube.com/watch?v=x','https://youtube.com/watch?v=x','x','T','YouTube','',3,0,'','',1,0,0,0.5,10,20,0,100,0);";
    DT_ASSERT(sqlite3_exec(raw, v1_sql, NULL, NULL, NULL) == SQLITE_OK);
    sqlite3_close(raw);

    DtDb *db = NULL;
    char err[256] = {0};
    DT_ASSERT(dt_db_open(db_path, &db, err, sizeof(err)));
    DT_ASSERT(db_reset_stuck_jobs(db));

    DtSettings s;
    DT_ASSERT(dt_db_load_settings(db, &s, "C:\\DL"));
    DT_ASSERT(s.bandwidth_limit_kbps == 0);
    DT_ASSERT(s.playlist_subfolders == true);
    DT_ASSERT(s.embed_metadata == false);
    DT_ASSERT(s.download_subs == false);
    DT_ASSERT_STR_EQ(s.sub_langs, "en");
    DT_ASSERT(s.sponsorblock_remove == false);

    s.embed_metadata = true;
    s.download_subs = true;
    snprintf(s.sub_langs, sizeof(s.sub_langs), "en,ja");
    s.sponsorblock_remove = true;
    DT_ASSERT(dt_db_save_settings(db, &s));
    DtSettings s2;
    DT_ASSERT(dt_db_load_settings(db, &s2, "C:\\DL"));
    DT_ASSERT(s2.embed_metadata == true);
    DT_ASSERT(s2.download_subs == true);
    DT_ASSERT_STR_EQ(s2.sub_langs, "en,ja");
    DT_ASSERT(s2.sponsorblock_remove == true);

    DtJobRecord *jobs = NULL;
    size_t jcount = 0;
    DT_ASSERT(dt_db_load_all_jobs(db, &jobs, &jcount));
    DT_ASSERT(jcount == 1);
    DT_ASSERT(jobs[0].view.state == DT_JOB_QUEUED);
    free(jobs);

    dt_db_close(db);
    win_rmtree(tmp_dir);
    return 0;
}

static int test_win32_job_object_and_large_stdout(void) {
    const char *utf8_sample = "Video_\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E_\xF0\x9F\x9A\x80";
    wchar_t *w = dt_utf8_to_wide(utf8_sample);
    DT_ASSERT(w != NULL);
    char *back = dt_wide_to_utf8(w);
    DT_ASSERT(back != NULL);
    DT_ASSERT_STR_EQ(back, utf8_sample);
    free(w);
    free(back);

    const char *argv_q[3] = { "yt-dlp.exe", "hello \"world\"\\", "C:\\My Folder\\" };
    char *cmd = win_join_argv(argv_q, 3);
    DT_ASSERT(cmd != NULL);
    DT_ASSERT_STR_EQ(cmd, "yt-dlp.exe \"hello \\\"world\\\"\\\\\" \"C:\\My Folder\\\\\"");
    free(cmd);

    const char *proc_argv[3] = { "cmd.exe", "/c", "ping -n 30 127.0.0.1 >nul" };
    DtProc proc;
    char err[256] = {0};
    DT_ASSERT(dt_proc_start(proc_argv, 3, NULL, &proc, err, sizeof(err)));
    Sleep(150);
    ULONGLONG t0 = GetTickCount64();
    dt_proc_kill(&proc);
    DWORD code = 0;
    DT_ASSERT(dt_proc_wait_and_close(&proc, &code, NULL, 0));
    DT_ASSERT(GetTickCount64() - t0 < 3000);

    char exe_dir[DT_MAX_PATH], mock_exe[DT_MAX_PATH];
    DT_ASSERT(dt_win32_get_exe_dir(exe_dir, sizeof(exe_dir)));
    snprintf(mock_exe, sizeof(mock_exe), "%s\\mock_ytdlp.exe", exe_dir);
    if (dt_win32_file_exists(mock_exe)) {
        const char *jargv[3] = { mock_exe, "--dump-single-json", "https://www.youtube.com/playlist?list=bigplaylist" };
        DtProc jproc;
        DT_ASSERT(dt_proc_start(jargv, 3, NULL, &jproc, err, sizeof(err)));
        char *raw_json = NULL;
        size_t raw_len = 0;
        volatile LONG nc = 0;
        DT_ASSERT(dt_proc_read_stdout_all(&jproc, &raw_json, &raw_len, 4 * 1024 * 1024, &nc));
        DT_ASSERT(raw_len > 24000);
        dt_proc_wait_and_close(&jproc, &code, NULL, 0);
        DT_ASSERT(code == 0);

        DtResolvedMeta meta = {0};
        DT_ASSERT(parse_ytdlp_meta(raw_json, jargv[2], &meta));
        DT_ASSERT(meta.is_playlist && meta.entry_count == 12);
        free_meta(&meta);
        free(raw_json);
    }
    return 0;
}

static bool pred_all_jobs_finished(const DtSnapshot *snap, void *ctx) {
    size_t expected = *(size_t *)ctx;
    if (snap->job_count < expected) return false;
    return snap->counts.active == 0 && snap->counts.queued == 0;
}

static bool pred_job_state_is(const DtSnapshot *snap, void *ctx) {
    int64_t *pair = (int64_t *)ctx;
    for (size_t i = 0; i < snap->job_count; ++i) {
        if (snap->jobs[i].id == pair[0]) {
            return (int64_t)snap->jobs[i].state == pair[1];
        }
    }
    return false;
}

static int test_e2e_downloads_archive_playlist_bandlimit_failover(void) {
    char tmp_dir[MAX_PATH];
    make_temp_test_dir("e2e", tmp_dir, sizeof(tmp_dir));

    DtEngineConfig cfg = {0};
    snprintf(cfg.base_dir, sizeof(cfg.base_dir), "%s", tmp_dir);
    cfg.auto_bootstrap_tools = false;
    cfg.dry_run_os_actions = true;

    char bin_dir[DT_MAX_PATH];
    snprintf(bin_dir, sizeof(bin_dir), "%s\\bin", tmp_dir);
    DT_ASSERT(stage_mock_tools(bin_dir));

    DtEngine *eng = dt_init(&cfg);
    DT_ASSERT(eng != NULL);

    DtSnapshot *snap = dt_snapshot(eng);
    DtSettings s = snap->settings;
    dt_snapshot_free(snap);

    s.bandwidth_limit_kbps = 2000;
    s.playlist_subfolders = true;
    s.proxy_pool_strategy = DT_PROXY_POOL_FAILOVER;
    s.post_batch_action = DT_POST_ACTION_SHUTDOWN;
    s.max_retries = 1;
    DT_ASSERT(dt_save_settings(eng, &s));

    DtSiteRule tik_rule = {0};
    snprintf(tik_rule.site_name, sizeof(tik_rule.site_name), "TikTok");
    tik_rule.preset = DT_PRESET_AUDIO_MP3;
    tik_rule.proxy_mode = DT_PROXY_DIRECT;
    DT_ASSERT(dt_save_site_rule(eng, &tik_rule));

    int64_t p1 = dt_pool_add(eng, "http://127.0.0.1:1111", "", "");
    int64_t p2 = dt_pool_add(eng, "http://127.0.0.1:2222", "", "");
    DT_ASSERT(p1 > 0 && p2 > 0);

    DtBatchIntakeResult r = dt_add_urls(eng,
        "https://www.youtube.com/watch?v=require_rate_limit_1\n"
        "https://www.youtube.com/watch?v=fail_proxy_1\n"
        "https://www.youtube.com/playlist?list=bigplaylist\n",
        DT_PRESET_INHERIT);
    DT_ASSERT(r.added == 3);

    snap = dt_snapshot(eng);
    int64_t pl_job_id = snap->jobs[2].id;
    dt_snapshot_free(snap);

    int64_t wait_pl[2] = { pl_job_id, (int64_t)DT_JOB_AWAITING_PLAYLIST };
    DT_ASSERT(wait_for_condition(eng, 8000, pred_job_state_is, wait_pl));

    DT_ASSERT(dt_resolve_playlist(eng, pl_job_id, true));

    size_t expected_total = 15;
    DT_ASSERT(wait_for_condition(eng, 15000, pred_all_jobs_finished, &expected_total));

    snap = dt_snapshot(eng);
    DT_ASSERT(snap->job_count == 15);
    DT_ASSERT(snap->counts.failed == 0);
    DT_ASSERT(snap->counts.completed == 15);
    DT_ASSERT(snap->speed.session_bytes > 0);
    DT_ASSERT(snap->post_action_triggered_count >= 1);
    DT_ASSERT(strstr(snap->last_post_action_msg, "[Dry-Run] Shutdown") != NULL);

    bool saw_pl_subfolder_file = false;
    for (size_t i = 0; i < snap->job_count; ++i) {
        if (strstr(snap->jobs[i].output_path, "Big Mix_ Special_Folder_") != NULL &&
            dt_win32_file_exists(snap->jobs[i].output_path)) {
            saw_pl_subfolder_file = true;
            break;
        }
    }
    DT_ASSERT(saw_pl_subfolder_file);
    int64_t first_job_id = snap->jobs[0].id;
    dt_snapshot_free(snap);

    DtBatchIntakeResult r_dup = dt_add_urls(eng,
        "https://www.youtube.com/watch?v=require_rate_limit_1\n", DT_PRESET_INHERIT);
    DT_ASSERT(r_dup.duplicates_skipped == 1);

    DtBatchIntakeResult r_slow = dt_add_urls(eng,
        "https://www.youtube.com/watch?v=slow_cancel\n", DT_PRESET_INHERIT);
    DT_ASSERT(r_slow.added == 1);
    snap = dt_snapshot(eng);
    int64_t slow_id = snap->jobs[snap->job_count - 1].id;
    dt_snapshot_free(snap);

    int64_t wait_dl[2] = { slow_id, (int64_t)DT_JOB_DOWNLOADING };
    DT_ASSERT(wait_for_condition(eng, 5000, pred_job_state_is, wait_dl));

    DT_ASSERT(dt_pause_job(eng, slow_id));
    int64_t wait_paused[2] = { slow_id, (int64_t)DT_JOB_PAUSED };
    DT_ASSERT(wait_for_condition(eng, 4000, pred_job_state_is, wait_paused));

    DT_ASSERT(dt_cancel_job(eng, slow_id));
    int64_t wait_canc[2] = { slow_id, (int64_t)DT_JOB_CANCELLED };
    DT_ASSERT(wait_for_condition(eng, 2000, pred_job_state_is, wait_canc));

    DT_ASSERT(dt_set_clip_watch(eng, true));
    DT_ASSERT(dt_set_clip_watch(eng, false));
    (void)first_job_id;

    ULONGLONG td0 = GetTickCount64();
    dt_shutdown(eng);
    DT_ASSERT(GetTickCount64() - td0 < 1000);

    win_rmtree(tmp_dir);
    return 0;
}

static int run_one_stress_cycle(const char *dir) {
    DtEngineConfig cfg = {0};
    snprintf(cfg.base_dir, sizeof(cfg.base_dir), "%s", dir);
    cfg.auto_bootstrap_tools = false;
    cfg.dry_run_os_actions = true;

    DtEngine *eng = dt_init(&cfg);
    if (!eng) return 1;

    dt_add_urls(eng,
        "https://www.youtube.com/watch?v=stress_1\n"
        "https://www.tiktok.com/@u/video/2\n"
        "https://x.com/u/status/3\n", DT_PRESET_INHERIT);

    DtSiteRule sr = {0};
    snprintf(sr.site_name, sizeof(sr.site_name), "YouTube");
    sr.preset = DT_PRESET_1080P_MP4;
    dt_save_site_rule(eng, &sr);
    int64_t pid = dt_pool_add(eng, "http://127.0.0.1:8080", "u", "p");
    dt_pool_remove(eng, pid);

    for (int i = 0; i < 40; ++i) {
        DtSnapshot *snap = dt_snapshot(eng);
        dt_snapshot_free(snap);
    }

    dt_shutdown(eng);
    return 0;
}

static int test_memory_and_handle_leaks(void) {
    char tmp_dir[MAX_PATH];
    make_temp_test_dir("leak", tmp_dir, sizeof(tmp_dir));

    DT_ASSERT(run_one_stress_cycle(tmp_dir) == 0);
    win_rmtree(tmp_dir);
    make_temp_test_dir("leak", tmp_dir, sizeof(tmp_dir));

    DWORD handles_before = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles_before);

#ifdef _DEBUG
    _CrtMemState s1, s2, sdiff;
    _CrtMemCheckpoint(&s1);
#endif

    for (int cycle = 0; cycle < 5; ++cycle) {
        DT_ASSERT(run_one_stress_cycle(tmp_dir) == 0);
    }

#ifdef _DEBUG
    _CrtMemCheckpoint(&s2);
    if (_CrtMemDifference(&sdiff, &s1, &s2)) {
        fprintf(stderr, "  [FAIL] Debug CRT detected heap memory leak!\n");
        _CrtMemDumpStatistics(&sdiff);
        _CrtMemDumpAllObjectsSince(&s1);
        return 1;
    }
#endif

    DWORD handles_after = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles_after);
    printf("  [INFO] Process handles before=%lu, after 5 cycles=%lu\n",
           (unsigned long)handles_before, (unsigned long)handles_after);
    DT_ASSERT(handles_after <= handles_before + 4);

    win_rmtree(tmp_dir);
    return 0;
}

static int test_v3_formats_priority_speed_export_archive(void) {
    static const char *k_fmt_json =
        "{"
        "  \"title\": \"Sample Format Video\","
        "  \"formats\": ["
        "    {\"format_id\":\"sb0\",\"ext\":\"mhtml\",\"vcodec\":\"none\",\"acodec\":\"none\"},"
        "    {\"format_id\":\"251\",\"ext\":\"webm\",\"vcodec\":\"none\",\"acodec\":\"opus\",\"filesize\":2048000},"
        "    {\"format_id\":\"137\",\"ext\":\"mp4\",\"width\":1920,\"height\":1080,\"fps\":60,\"vcodec\":\"avc1\",\"acodec\":\"none\",\"filesize\":50000000},"
        "    {\"format_id\":\"18\",\"ext\":\"mp4\",\"resolution\":\"640x360\",\"fps\":30,\"vcodec\":\"avc1\",\"acodec\":\"mp4a\",\"filesize\":8000000}"
        "  ]"
        "}";
    char title[DT_MAX_TITLE] = {0};
    DtFormatOption *fmts = NULL;
    size_t fmt_n = 0;
    DT_ASSERT(parse_ytdlp_formats(k_fmt_json, title, sizeof(title), &fmts, &fmt_n));
    DT_ASSERT_STR_EQ(title, "Sample Format Video");
    DT_ASSERT(fmt_n == 3);
    DT_ASSERT_STR_EQ(fmts[0].format_id, "18");
    DT_ASSERT(fmts[1].has_video && !fmts[1].has_audio);
    DT_ASSERT(!fmts[2].has_video && fmts[2].has_audio);
    free(fmts);

    DtEffectiveOpts eff = {0};
    snprintf(eff.format_id, sizeof(eff.format_id), "137+ba/b");
    DtArgVec args = {0};
    DT_ASSERT(ytdlp_make_dl_args("C:\\bin", "C:\\DL", "YouTube", NULL,
                                           "https://www.youtube.com/watch?v=1",
                                           DT_PLAYLIST_SINGLE, &eff, &args));
    bool saw_custom_fmt = false;
    for (int i = 0; i + 1 < args.argc; ++i) {
        if (strcmp(args.argv[i], "-f") == 0 && strcmp(args.argv[i + 1], "137+ba/b") == 0) {
            saw_custom_fmt = true;
        }
    }
    DT_ASSERT(saw_custom_fmt);
    free_arg_vec(&args);

    char tmp_dir[MAX_PATH];
    make_temp_test_dir("v3", tmp_dir, sizeof(tmp_dir));

    DtEngineConfig cfg = {0};
    snprintf(cfg.base_dir, sizeof(cfg.base_dir), "%s", tmp_dir);
    cfg.auto_bootstrap_tools = false;
    cfg.dry_run_os_actions = true;

    DtEngine *eng = dt_init(&cfg);
    DT_ASSERT(eng != NULL);

    DtBatchIntakeResult r = dt_add_urls(eng,
        "https://www.youtube.com/watch?v=first_job\n"
        "https://www.youtube.com/watch?v=second_job\n",
        DT_PRESET_INHERIT);
    DT_ASSERT(r.added == 2);

    DtSnapshot *snap = dt_snapshot(eng);
    DT_ASSERT(snap->job_count == 2);
    int64_t second_id = snap->jobs[1].id;
    DT_ASSERT(snap->effective_bandwidth_limit_kbps == 0);
    dt_snapshot_free(snap);

    DT_ASSERT(dt_bump_job(eng, second_id));
    DT_ASSERT(dt_set_job_format(eng, second_id, "137+ba/b"));
    DT_ASSERT(dt_toggle_speed_cap(eng));

    snap = dt_snapshot(eng);
    DT_ASSERT(snap->jobs[1].priority == 1);
    DT_ASSERT_STR_EQ(snap->jobs[1].format_id, "137+ba/b");
    DT_ASSERT(snap->settings.quick_limit_active == true);
    DT_ASSERT(snap->effective_bandwidth_limit_kbps == 5000);
    dt_snapshot_free(snap);

    snap = dt_snapshot(eng);
    DtSettings sched_s = snap->settings;
    dt_snapshot_free(snap);
    time_t now_t = time(NULL);
    struct tm lt = {0};
    localtime_s(&lt, &now_t);
    sched_s.schedule_enabled = true;
    sched_s.schedule_start_hour = lt.tm_hour;
    sched_s.schedule_end_hour = (lt.tm_hour + 1) % 24;
    sched_s.schedule_limit_kbps = 1500;
    DT_ASSERT(dt_save_settings(eng, &sched_s));

    snap = dt_snapshot(eng);
    DT_ASSERT(snap->schedule_limit_active == true);
    DT_ASSERT(snap->effective_bandwidth_limit_kbps == 1500);
    dt_snapshot_free(snap);

    char exp_path[MAX_PATH];
    snprintf(exp_path, sizeof(exp_path), "%s\\exported.txt", tmp_dir);
    DT_ASSERT(dt_export_urls(eng, 0, exp_path) == 2);
    char *exp_txt = NULL;
    size_t exp_len = 0;
    DT_ASSERT(win_slurp_file(exp_path, &exp_txt, &exp_len));
    DT_ASSERT(strstr(exp_txt, "second_job") != NULL);
    free(exp_txt);

    dt_shutdown(eng);

    char db_path[MAX_PATH];
    snprintf(db_path, sizeof(db_path), "%s\\data\\downloadthat.db", tmp_dir);
    DtDb *db = NULL;
    DT_ASSERT(dt_db_open(db_path, &db, NULL, 0));
    DT_ASSERT(dt_db_archive_add(db, "YouTube", "abc123", "https://www.youtube.com/watch?v=abc123", "Copper Test"));
    DtArchiveEntry *arch = NULL;
    size_t arch_n = 0;
    DT_ASSERT(dt_db_archive_query(db, "Copper", &arch, &arch_n));
    DT_ASSERT(arch_n == 1);
    DT_ASSERT(dt_db_archive_delete(db, arch[0].id));
    dt_free_history(arch);
    DT_ASSERT(dt_db_archive_query(db, "Copper", &arch, &arch_n));
    DT_ASSERT(arch_n == 0);
    dt_free_history(arch);
    dt_db_close(db);

    char tmp_bin[MAX_PATH];
    snprintf(tmp_bin, sizeof(tmp_bin), "%s\\bin", tmp_dir);
    DT_ASSERT(stage_mock_tools(tmp_bin));
    DtToolsStatus fast_st = {0};
    tools_check_files(tmp_bin, &fast_st);
    DT_ASSERT(fast_st.all_ready == true);
    DT_ASSERT(fast_st.ytdlp.state == DT_TOOL_READY);

    char real_media[MAX_PATH];
    char mangled_media[MAX_PATH];
    char resolved_media[DT_MAX_PATH] = {0};
    snprintf(real_media, sizeof(real_media), "%s\\Test \xEF\xBD\x9C Clip [abc123XYZ].webm", tmp_dir);
    snprintf(mangled_media, sizeof(mangled_media), "%s\\Test  Clip [abc123XYZ].webm", tmp_dir);
    wchar_t *w_real = dt_utf8_to_wide(real_media);
    DT_ASSERT(w_real != NULL);
    HANDLE hf = CreateFileW(w_real, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DT_ASSERT(hf != INVALID_HANDLE_VALUE);
    CloseHandle(hf);
    free(w_real);
    DT_ASSERT(win_find_media_file(mangled_media, resolved_media, sizeof(resolved_media)));
    DT_ASSERT(strstr(resolved_media, "[abc123XYZ].webm") != NULL);

    win_rmtree(tmp_dir);
    return 0;
}

static int test_app_updater_and_releases(void) {
    DT_ASSERT(dt_semver_cmp("1.1.0", "1.2.0") < 0);
    DT_ASSERT(dt_semver_cmp("v1.2.0", "1.2.0") == 0);
    DT_ASSERT(dt_semver_cmp("1.10.0", "1.2.0") > 0);
    DT_ASSERT(dt_semver_cmp("1.2.0-rc1", "1.2.0") < 0);
    DT_ASSERT(dt_semver_cmp("2.0", "1.9.9") > 0);

    char hex[65] = { 0 };
    const char *rel_body =
        "### What's New\r\n"
        "- Built-in font loading\r\n"
        "- Startup toggle\r\n\r\n"
        "**DownloadThat.exe SHA-256:**\r\n"
        "```\r\n"
        "A1DBE14766F82F91776E870486219E966DC49699855A34AC4EBB427BE238C067\r\n"
        "```\r\n";
    DT_ASSERT(dt_extract_sha256(rel_body, hex));
    DT_ASSERT_STR_EQ(hex, "a1dbe14766f82f91776e870486219e966dc49699855a34ac4ebb427be238c067");
    DT_ASSERT(!dt_extract_sha256("No digest here", hex));

    char cleaned[2048] = { 0 };
    dt_clean_release_body(rel_body, cleaned, sizeof(cleaned));
    DT_ASSERT(strstr(cleaned, "### What's New") != NULL);
    DT_ASSERT(strstr(cleaned, "- Built-in font loading") != NULL);
    DT_ASSERT(strstr(cleaned, "a1dbe147") == NULL);
    DT_ASSERT(strstr(cleaned, "A1DBE147") == NULL);
    DT_ASSERT(strstr(cleaned, "SHA-256") == NULL);

    const char *single_json =
        "{"
        "  \"tag_name\": \"v9.9.9\","
        "  \"name\": \"v9.9.9 Test Release\","
        "  \"draft\": false,"
        "  \"published_at\": \"2026-12-05T14:15:35Z\","
        "  \"html_url\": \"https://github.com/The-NeXeR/DownloadThat/releases/tag/v9.9.9\","
        "  \"body\": \"### Bug Fixes\\r\\n- Fixed update flow\\r\\n\\r\\nSHA-256: A1DBE14766F82F91776E870486219E966DC49699855A34AC4EBB427BE238C067\","
        "  \"assets\": ["
        "    {\"name\": \"DownloadThat.exe\", \"browser_download_url\": \"https://example.com/DownloadThat.exe\"}"
        "  ]"
        "}";
    DtReleaseNote single = { 0 };
    DT_ASSERT(dt_parse_github_release_json(single_json, &single));
    DT_ASSERT_STR_EQ(single.version, "9.9.9");
    DT_ASSERT_STR_EQ(single.tag, "v9.9.9");
    DT_ASSERT_STR_EQ(single.title, "v9.9.9 Test Release");
    DT_ASSERT_STR_EQ(single.published_at, "2026-12-05");
    DT_ASSERT_STR_EQ(single.asset_url, "https://example.com/DownloadThat.exe");
    DT_ASSERT_STR_EQ(single.sha256, "a1dbe14766f82f91776e870486219e966dc49699855a34ac4ebb427be238c067");
    DT_ASSERT(strstr(single.body, "Fixed update flow") != NULL);
    DT_ASSERT(strstr(single.body, "A1DBE147") == NULL);

    const char *arr_json =
        "["
        "  {\"tag_name\":\"v9.9.9\",\"name\":\"Newest\",\"draft\":false,\"published_at\":\"2026-12-05T00:00:00Z\",\"body\":\"- New\",\"assets\":[]},"
        "  {\"tag_name\":\"v9.9.8-draft\",\"name\":\"Draft\",\"draft\":true,\"published_at\":\"2026-12-04T00:00:00Z\",\"body\":\"- Skip\",\"assets\":[]},"
        "  {\"tag_name\":\"v1.1.0\",\"name\":\"Older\",\"draft\":false,\"published_at\":\"2026-12-04T14:15:35Z\",\"body\":\"- Old\",\"assets\":[]}"
        "]";
    DtReleaseNote *parsed_arr = NULL;
    size_t parsed_n = 0;
    DT_ASSERT(dt_parse_github_releases_array(arr_json, &parsed_arr, &parsed_n));
    DT_ASSERT(parsed_n == 2);
    DT_ASSERT_STR_EQ(parsed_arr[0].version, "9.9.9");
    DT_ASSERT_STR_EQ(parsed_arr[1].version, "1.1.0");
    dt_free_releases(parsed_arr);

    char tmp_dir[MAX_PATH];
    make_temp_test_dir("updater", tmp_dir, sizeof(tmp_dir));

    char abc_path[MAX_PATH];
    snprintf(abc_path, sizeof(abc_path), "%s\\abc.bin", tmp_dir);
    FILE *fp = fopen(abc_path, "wb");
    DT_ASSERT(fp != NULL);
    fwrite("abc", 1, 3, fp);
    fclose(fp);
    char abc_sha[65] = { 0 };
    char err[DT_MAX_ERR] = { 0 };
    DT_ASSERT(dt_sha256_file(abc_path, abc_sha, err, sizeof(err)));
    DT_ASSERT_STR_EQ(abc_sha, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    DT_ASSERT(!dt_verify_staged_exe(abc_path, abc_sha, err, sizeof(err)));

    char pe_path[MAX_PATH];
    snprintf(pe_path, sizeof(pe_path), "%s\\staged.exe", tmp_dir);
    uint8_t pe[128] = { 0 };
    pe[0] = 'M'; pe[1] = 'Z';
    pe[0x3C] = 0x40;
    pe[0x40] = 'P'; pe[0x41] = 'E'; pe[0x42] = 0; pe[0x43] = 0;
    fp = fopen(pe_path, "wb");
    DT_ASSERT(fp != NULL);
    fwrite(pe, 1, sizeof(pe), fp);
    fclose(fp);

    char pe_sha[65] = { 0 };
    DT_ASSERT(dt_sha256_file(pe_path, pe_sha, err, sizeof(err)));
    DT_ASSERT(dt_verify_staged_exe(pe_path, pe_sha, err, sizeof(err)));
    DT_ASSERT(!dt_verify_staged_exe(pe_path, "0000000000000000000000000000000000000000000000000000000000000000", err, sizeof(err)));

    char cur_path[MAX_PATH], bak_path[MAX_PATH];
    snprintf(cur_path, sizeof(cur_path), "%s\\app.exe", tmp_dir);
    snprintf(bak_path, sizeof(bak_path), "%s\\app.exe.old", tmp_dir);
    fp = fopen(cur_path, "wb");
    DT_ASSERT(fp != NULL);
    fwrite("OLDEXE", 1, 6, fp);
    fclose(fp);
    DT_ASSERT(dt_swap_exe_files(cur_path, pe_path, bak_path, err, sizeof(err)));
    DT_ASSERT(dt_win32_file_exists(cur_path));
    DT_ASSERT(dt_win32_file_exists(bak_path));
    DT_ASSERT(!dt_win32_file_exists(pe_path));
    DT_ASSERT(dt_sha256_file(cur_path, abc_sha, err, sizeof(err)));
    DT_ASSERT_STR_EQ(abc_sha, pe_sha);

    DtEngineConfig cfg = { 0 };
    snprintf(cfg.base_dir, sizeof(cfg.base_dir), "%s\\eng", tmp_dir);
    cfg.auto_bootstrap_tools = false;
    cfg.auto_check_updates = false;
    cfg.dry_run_os_actions = true;
    DtEngine *eng = dt_init(&cfg);
    DT_ASSERT(eng != NULL);

    DtSnapshot *snap = dt_snapshot(eng);
    DT_ASSERT(snap->settings.auto_check_updates == true);
    DT_ASSERT_STR_EQ(snap->update.current_version, DT_APP_VERSION);
    DtSettings mod = snap->settings;
    dt_snapshot_free(snap);

    mod.auto_check_updates = false;
    DT_ASSERT(dt_save_settings(eng, &mod));
    snap = dt_snapshot(eng);
    DT_ASSERT(snap->settings.auto_check_updates == false);
    dt_snapshot_free(snap);

    DtReleaseNote wn = { 0 };
    DT_ASSERT(!dt_get_whats_new(eng, false, &wn));
    DT_ASSERT(dt_get_whats_new(eng, true, &wn));
    DT_ASSERT(wn.body[0] != '\0');
    dt_shutdown(eng);

    char db_path[MAX_PATH];
    snprintf(db_path, sizeof(db_path), "%s\\eng\\data\\downloadthat.db", tmp_dir);
    DtDb *db = NULL;
    DT_ASSERT(dt_db_open(db_path, &db, err, sizeof(err)));
    DT_ASSERT(dt_db_meta_set(db, "last_seen_version", "1.0.0"));
    DtReleaseNote recs[2] = { single, single };
    snprintf(recs[1].tag, sizeof(recs[1].tag), "v1.1.0");
    snprintf(recs[1].version, sizeof(recs[1].version), "1.1.0");
    DT_ASSERT(dt_db_save_releases(db, recs, 2));
    DtReleaseNote *loaded_r = NULL;
    size_t loaded_n = 0;
    DT_ASSERT(dt_db_load_releases(db, &loaded_r, &loaded_n));
    DT_ASSERT(loaded_n == 2);
    dt_free_releases(loaded_r);
    dt_db_close(db);

    eng = dt_init(&cfg);
    DT_ASSERT(eng != NULL);
    DT_ASSERT(dt_get_whats_new(eng, false, &wn));
    DT_ASSERT(!dt_get_whats_new(eng, false, &wn));
    dt_shutdown(eng);

    win_rmtree(tmp_dir);
    return 0;
}

int main(void) {
    printf("=== DownloadThat Engine Comprehensive Test Suite ===\n");
    RUN_TEST(test_batch_url_extraction_60_links);
    RUN_TEST(test_playlist_site_names_escaping_and_redaction);
    RUN_TEST(test_ytdlp_parsers_args_and_errors);
    RUN_TEST(test_speed_and_proxy_pool);
    RUN_TEST(test_sqlite_migration_and_crash_recovery);
    RUN_TEST(test_win32_job_object_and_large_stdout);
    RUN_TEST(test_e2e_downloads_archive_playlist_bandlimit_failover);
    RUN_TEST(test_v3_formats_priority_speed_export_archive);
    RUN_TEST(test_app_updater_and_releases);
    RUN_TEST(test_memory_and_handle_leaks);

    printf("\nSummary: %d/%d tests passed.\n", g_tests_run - g_tests_failed, g_tests_run);
    return g_tests_failed == 0 ? 0 : 1;
}
