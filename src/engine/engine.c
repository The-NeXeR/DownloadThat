#include "engine_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static DtBatchIntakeResult add_urls_internal(DtEngine *e,
                                             const char *text,
                                             DtPreset preset_override,
                                             bool media_only);

static int str_ieq_cmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        ++a;
        ++b;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static DtRuntimeJob *find_job(DtEngine *e, int64_t job_id) {
    for (size_t i = 0; i < e->job_count; ++i) {
        if (e->jobs[i].rec.view.id == job_id) {
            return &e->jobs[i];
        }
    }
    return NULL;
}

static const DtSiteRule *find_site_rule(const DtEngine *e, const char *site_name) {
    if (!site_name || !site_name[0]) return NULL;
    for (size_t i = 0; i < e->site_rule_count; ++i) {
        if (str_ieq_cmp(e->site_rules[i].site_name, site_name) == 0) {
            return &e->site_rules[i];
        }
    }
    return NULL;
}

static bool push_job(DtEngine *e, const DtJobRecord *rec) {
    if (e->job_count == e->job_cap) {
        size_t next = e->job_cap ? e->job_cap * 2 : 32;
        DtRuntimeJob *arr = (DtRuntimeJob *)realloc(e->jobs, next * sizeof(DtRuntimeJob));
        if (!arr) return false;
        e->jobs = arr;
        e->job_cap = next;
    }
    DtRuntimeJob *rj = &e->jobs[e->job_count++];
    memset(rj, 0, sizeof(*rj));
    rj->rec = *rec;
    rj->active_slot = -1;
    return true;
}

static bool is_job_running(DtJobState s) {
    return s == DT_JOB_RESOLVING || s == DT_JOB_DOWNLOADING || s == DT_JOB_MUXING;
}

static void check_disk_space(DtEngine *e) {
    uint64_t free_b = 0, total_b = 0;
    const char *dir = e->settings.downloads_dir[0] ? e->settings.downloads_dir : e->downloads_dir;
    if (win_disk_free(dir, &free_b, &total_b)) {
        e->disk.free_bytes = free_b;
        e->disk.total_bytes = total_b;
        uint64_t min_bytes = e->settings.min_free_disk_mb * 1024ULL * 1024ULL;
        e->disk.low_space_paused = (e->settings.min_free_disk_mb > 0 && free_b < min_bytes);
    }
}

static void append_log_line(char *dst, size_t cap, const char *line) {
    if (!dst || cap == 0 || !line || !line[0]) return;
    char clean[1024];
    dt_redact_credentials(line, clean, sizeof(clean));

    size_t cur_len = strlen(dst);
    size_t add_len = strlen(clean);
    if (cur_len + add_len + 2 >= cap) {
        size_t half = cap / 2;
        if (cur_len > half) {
            memmove(dst, dst + (cur_len - half), half + 1);
            cur_len = strlen(dst);
        }
        if (cur_len + add_len + 2 >= cap) {
            dst[0] = '\0';
            cur_len = 0;
        }
    }
    if (cur_len > 0 && cur_len + 1 < cap) {
        dst[cur_len++] = '\n';
        dst[cur_len] = '\0';
    }
    snprintf(dst + cur_len, cap - cur_len, "%s", clean);
}

static int count_running_jobs(const DtEngine *e) {
    int n = 0;
    for (int i = 0; i < DT_MAX_WORKER_SLOTS; ++i) {
        if (e->workers[i].busy) ++n;
    }
    return n;
}

static int count_site_running(const DtEngine *e, const char *site_name) {
    int n = 0;
    for (size_t i = 0; i < e->job_count; ++i) {
        if (e->jobs[i].active_slot >= 0 &&
            str_ieq_cmp(e->jobs[i].rec.view.site_name, site_name) == 0) {
            ++n;
        }
    }
    return n;
}

static int pop_done_workers(DtEngine *e, HANDLE *out_handles) {
    int count = 0;
    for (int i = 0; i < DT_MAX_WORKER_SLOTS; ++i) {
        DtWorkerSlot *ws = &e->workers[i];
        if (!ws->busy && ws->thread != NULL) {
            out_handles[count++] = ws->thread;
            ws->thread = NULL;
        }
    }
    return count;
}

static void join_threads(HANDLE *handles, int count) {
    for (int i = 0; i < count; ++i) {
        WaitForSingleObject(handles[i], INFINITE);
        CloseHandle(handles[i]);
    }
}

static void finish_job(DtEngine *e, int64_t job_id, DtJobState target_state,
                                DtErrorKind err_kind, const char *err_summary,
                                const char *output_path, int32_t retry_count,
                                int64_t next_retry_at) {
    int64_t completed_at = (target_state == DT_JOB_COMPLETED) ? (int64_t)time(NULL) : 0;
    char last_log_copy[DT_MAX_LOG] = {0};

    EnterCriticalSection(&e->lock);
    DtRuntimeJob *rj = find_job(e, job_id);
    if (rj) {
        rj->rec.view.state = target_state;
        rj->rec.view.error_kind = err_kind;
        rj->rec.view.speed_bps = 0.0;
        rj->rec.view.eta_seconds = -1;
        rj->rec.view.retry_count = retry_count;
        rj->rec.view.completed_at = completed_at;
        rj->next_retry_at = next_retry_at;
        if (target_state == DT_JOB_COMPLETED) {
            rj->rec.view.progress_01 = 1.0f;
            rj->bypass_archive = false;
            e->batch_completed_count++;
        } else if (target_state == DT_JOB_FAILED) {
            e->batch_failed_count++;
        } else if (target_state == DT_JOB_SKIPPED) {
            e->batch_skipped_count++;
        }

        if (err_summary) {
            snprintf(rj->rec.view.error_summary, sizeof(rj->rec.view.error_summary),
                     "%s", err_summary);
        } else {
            rj->rec.view.error_summary[0] = '\0';
        }
        if (output_path && output_path[0]) {
            snprintf(rj->rec.view.output_path, sizeof(rj->rec.view.output_path),
                     "%s", output_path);
        }
        snprintf(last_log_copy, sizeof(last_log_copy), "%s", rj->rec.view.last_log);
        dt_db_update_job_state(e->db, job_id, target_state, err_kind,
                               rj->rec.view.error_summary, last_log_copy,
                               rj->rec.view.output_path, retry_count, completed_at);
        dt_db_update_job_progress(e->db, job_id, rj->rec.view.progress_01,
                                  rj->rec.view.downloaded_bytes, rj->rec.view.total_bytes);
    }
    LeaveCriticalSection(&e->lock);
}

static uint32_t calc_speed_cap_kbps(const DtSettings *s, bool *out_sched_active) {
    if (out_sched_active) *out_sched_active = false;
    if (!s) return 0;

    bool sched_hit = false;
    if (s->schedule_enabled && s->schedule_limit_kbps > 0) {
        time_t now_t = time(NULL);
        struct tm lt = {0};
        if (localtime_s(&lt, &now_t) == 0) {
            int h = lt.tm_hour;
            int st = s->schedule_start_hour;
            int en = s->schedule_end_hour;
            if (st < en) {
                sched_hit = (h >= st && h < en);
            } else if (st > en) {
                sched_hit = (h >= st || h < en);
            }
        }
    }
    if (out_sched_active) *out_sched_active = sched_hit;

    uint32_t cap = s->bandwidth_limit_kbps;
    if (s->quick_limit_active && s->quick_limit_kbps > 0) {
        if (cap == 0 || s->quick_limit_kbps < cap) cap = s->quick_limit_kbps;
    }
    if (sched_hit && s->schedule_limit_kbps > 0) {
        if (cap == 0 || s->schedule_limit_kbps < cap) cap = s->schedule_limit_kbps;
    }
    return cap;
}

static void build_job_opts(DtEngine *e,
                                       const DtSettings *settings,
                                       const char *site_name,
                                       DtPreset job_preset,
                                       DtEffectiveOpts *out_opts) {
    const DtSiteRule *rule = find_site_rule(e, site_name);
    merge_job_opts(settings, rule, job_preset, out_opts);

    bool site_overrides_proxy = (rule && (rule->proxy_mode == DT_PROXY_DIRECT ||
                                          rule->proxy_mode == DT_PROXY_CUSTOM));
    if (!site_overrides_proxy && settings->proxy_pool_strategy != DT_PROXY_POOL_OFF) {
        int64_t picked_id = 0;
        char purl[DT_MAX_URL] = {0};
        char puser[DT_MAX_PROXY_USER] = {0};
        char ppass[DT_MAX_PROXY_PASS] = {0};
        if (dt_proxy_pool_pick(&e->proxy_pool, settings->proxy_pool_strategy,
                               (int64_t)time(NULL), &picked_id,
                               purl, sizeof(purl), puser, sizeof(puser),
                               ppass, sizeof(ppass))) {
            out_opts->pool_proxy_id = picked_id;
            build_proxy_uri(purl, puser, ppass,
                                      out_opts->proxy_arg, sizeof(out_opts->proxy_arg));
        }
    }

    uint32_t eff_bw = calc_speed_cap_kbps(settings, NULL);
    if (eff_bw > 0) {
        int active = count_running_jobs(e);
        if (active < 1) active = 1;
        uint32_t per_worker = eff_bw / (uint32_t)active;
        if (per_worker < 16) per_worker = 16;
        out_opts->rate_limit_kbps = per_worker;
    } else {
        out_opts->rate_limit_kbps = 0;
    }
}

static bool should_retry_job(DtEngine *e,
                                        const DtSettings *settings,
                                        const DtEffectiveOpts *eff_opts,
                                        DtErrorKind err_kind,
                                        int32_t cur_retry,
                                        int32_t *out_next_retry,
                                        int64_t *out_delay_sec) {
    int64_t now = (int64_t)time(NULL);
    bool transient = (err_kind == DT_ERR_NETWORK || err_kind == DT_ERR_RATE_LIMITED);
    bool proxy_fail = (eff_opts->pool_proxy_id > 0 &&
                       (transient || err_kind == DT_ERR_AUTH_REQUIRED));

    if (proxy_fail) {
        int64_t cooldown = (err_kind == DT_ERR_RATE_LIMITED) ? 60 : 30;
        EnterCriticalSection(&e->lock);
        dt_proxy_pool_report_failure(&e->proxy_pool, eff_opts->pool_proxy_id, now, cooldown);
        bool has_alt = dt_proxy_pool_has_alternative(&e->proxy_pool, eff_opts->pool_proxy_id, now);
        LeaveCriticalSection(&e->lock);

        if (has_alt && cur_retry < settings->max_retries + 3) {
            *out_next_retry = cur_retry + 1;
            *out_delay_sec = 1;
            return true;
        }
    }

    if (transient && cur_retry < settings->max_retries) {
        *out_next_retry = cur_retry + 1;
        *out_delay_sec = (*out_next_retry == 1) ? 3 : 8;
        return true;
    }
    return false;
}

static DWORD WINAPI worker_thread(LPVOID param) {
    DtWorkerSlot *slot = (DtWorkerSlot *)param;
    DtEngine *e = slot->engine;
    int64_t job_id = slot->job_id;
    int slot_idx = slot->slot_idx;

    DtJobRecord job_copy = {0};
    DtSettings settings_copy = {0};
    DtEffectiveOpts eff_opts = {0};
    char bin_dir[DT_MAX_PATH] = {0};
    bool bypass_archive = false;

    EnterCriticalSection(&e->lock);
    DtRuntimeJob *rj = find_job(e, job_id);
    if (!rj) {
        slot->busy = false;
        WakeAllConditionVariable(&e->sched_cv);
        LeaveCriticalSection(&e->lock);
        return 0;
    }
    job_copy = rj->rec;
    bypass_archive = rj->bypass_archive;
    settings_copy = e->settings;
    snprintf(bin_dir, sizeof(bin_dir), "%s", e->bin_dir);
    build_job_opts(e, &settings_copy, job_copy.view.site_name,
                               job_copy.view.preset, &eff_opts);
    snprintf(eff_opts.format_id, sizeof(eff_opts.format_id), "%s", job_copy.view.format_id);

    rj->rec.view.state = DT_JOB_RESOLVING;
    rj->rec.view.error_kind = DT_ERR_NONE;
    rj->rec.view.error_summary[0] = '\0';
    dt_db_update_job_state(e->db, job_id, DT_JOB_RESOLVING, DT_ERR_NONE, "",
                           rj->rec.view.last_log, rj->rec.view.output_path,
                           rj->rec.view.retry_count, 0);
    LeaveCriticalSection(&e->lock);

    DtResolvedMeta meta = {0};
    DtErrorKind err_kind = DT_ERR_NONE;
    char err_summary[DT_MAX_ERR] = {0};

    if (!ytdlp_fetch_meta(bin_dir, job_copy.view.url, &eff_opts,
                                   &slot->cancel_flag, &meta,
                                   &err_kind, err_summary, sizeof(err_summary))) {
        free_meta(&meta);

        if (InterlockedCompareExchange(&slot->cancel_flag, 0, 0) != 0) {
            finish_job(e, job_id, slot->cancel_target_state, DT_ERR_NONE, "", NULL,
                                job_copy.view.retry_count, 0);
        } else {
            int32_t next_retry = 0;
            int64_t delay = 0;
            if (should_retry_job(e, &settings_copy, &eff_opts, err_kind,
                                            job_copy.view.retry_count, &next_retry, &delay)) {
                finish_job(e, job_id, DT_JOB_QUEUED, err_kind, err_summary, NULL,
                                    next_retry, (int64_t)time(NULL) + delay);
            } else {
                finish_job(e, job_id, DT_JOB_FAILED, err_kind, err_summary, NULL,
                                    job_copy.view.retry_count, 0);
            }
        }
        goto worker_done;
    }

    EnterCriticalSection(&e->lock);
    rj = find_job(e, job_id);
    if (rj) {
        if (meta.title[0]) {
            snprintf(rj->rec.view.title, sizeof(rj->rec.view.title), "%s", meta.title);
        }
        if (meta.site_name[0]) {
            snprintf(rj->rec.view.site_name, sizeof(rj->rec.view.site_name), "%s", meta.site_name);
        }
        if (meta.id[0]) {
            snprintf(rj->rec.video_id, sizeof(rj->rec.video_id), "%s", meta.id);
        }
        rj->rec.view.playlist_count = (int32_t)meta.entry_count;
        dt_db_update_job_metadata(e->db, job_id, rj->rec.view.title,
                                  rj->rec.view.site_name, rj->rec.video_id,
                                  rj->rec.view.playlist_title, rj->rec.view.playlist_count);
        job_copy = rj->rec;

        int64_t prev_pool_id = eff_opts.pool_proxy_id;
        char prev_proxy[sizeof(eff_opts.proxy_arg)];
        snprintf(prev_proxy, sizeof(prev_proxy), "%s", eff_opts.proxy_arg);
        build_job_opts(e, &settings_copy, job_copy.view.site_name,
                                   job_copy.view.preset, &eff_opts);
        snprintf(eff_opts.format_id, sizeof(eff_opts.format_id), "%s", job_copy.view.format_id);
        if (prev_pool_id > 0 && eff_opts.pool_proxy_id > 0) {
            eff_opts.pool_proxy_id = prev_pool_id;
            snprintf(eff_opts.proxy_arg, sizeof(eff_opts.proxy_arg), "%s", prev_proxy);
        }
    }
    LeaveCriticalSection(&e->lock);

    if (meta.is_playlist && meta.entry_count > 1) {
        if (job_copy.view.playlist_mode == DT_PLAYLIST_ASK) {
            free_meta(&meta);
            finish_job(e, job_id, DT_JOB_AWAITING_PLAYLIST, DT_ERR_NONE, "", NULL,
                                job_copy.view.retry_count, 0);
            goto worker_done;
        }
        if (job_copy.view.playlist_mode == DT_PLAYLIST_EXPAND) {
            char pl_folder[DT_MAX_TITLE] = {0};
            if (meta.title[0]) {
                dt_sanitize_folder_name(meta.title, pl_folder, sizeof(pl_folder), 80);
            } else {
                snprintf(pl_folder, sizeof(pl_folder), "Playlist");
            }

            int added_items = 0;
            EnterCriticalSection(&e->lock);
            dt_db_begin(e->db);
            for (size_t i = 0; i < meta.entry_count; ++i) {
                char norm[DT_MAX_URL];
                if (!dt_normalize_url(meta.entries[i].url, norm, sizeof(norm))) continue;

                bool dup_active = false, dup_archive = false;
                dt_db_active_url_exists(e->db, norm, &dup_active);
                dt_db_archive_contains(e->db, job_copy.view.site_name, meta.entries[i].id, norm, &dup_archive);
                if (dup_active || dup_archive) continue;

                DtJobRecord child = {0};
                snprintf(child.view.url, sizeof(child.view.url), "%s", norm);
                snprintf(child.norm_url, sizeof(child.norm_url), "%s", norm);
                snprintf(child.video_id, sizeof(child.video_id), "%s", meta.entries[i].id);
                snprintf(child.view.title, sizeof(child.view.title), "%s",
                         meta.entries[i].title[0] ? meta.entries[i].title : norm);
                snprintf(child.view.site_name, sizeof(child.view.site_name), "%s", job_copy.view.site_name);
                snprintf(child.view.playlist_title, sizeof(child.view.playlist_title), "%s", pl_folder);
                child.view.state = DT_JOB_QUEUED;
                child.view.preset = job_copy.view.preset;
                child.view.playlist_mode = DT_PLAYLIST_SINGLE;
                child.view.eta_seconds = -1;
                child.view.created_at = (int64_t)time(NULL);

                if (dt_db_insert_job(e->db, &child)) {
                    push_job(e, &child);
                    added_items++;
                }
            }
            dt_db_commit(e->db);
            LeaveCriticalSection(&e->lock);
            free_meta(&meta);

            char summary[DT_MAX_ERR];
            snprintf(summary, sizeof(summary), "Expanded playlist into %d queued item(s)", added_items);
            finish_job(e, job_id, DT_JOB_COMPLETED, DT_ERR_NONE, summary, NULL,
                                job_copy.view.retry_count, 0);
            goto worker_done;
        }
    }

    bool in_archive = false;
    if (!bypass_archive) {
        EnterCriticalSection(&e->lock);
        dt_db_archive_contains(e->db, job_copy.view.site_name, job_copy.video_id,
                               job_copy.norm_url, &in_archive);
        LeaveCriticalSection(&e->lock);
    }

    free_meta(&meta);

    if (in_archive) {
        finish_job(e, job_id, DT_JOB_SKIPPED, DT_ERR_NONE,
                            "Already downloaded previously (archive match)", NULL,
                            job_copy.view.retry_count, 0);
        goto worker_done;
    }

    const char *pl_sub = (settings_copy.playlist_subfolders && job_copy.view.playlist_title[0])
                             ? job_copy.view.playlist_title
                             : NULL;
    char target_dir[DT_MAX_PATH];
    if (pl_sub) {
        snprintf(target_dir, sizeof(target_dir), "%s\\%s\\%s",
                 settings_copy.downloads_dir, job_copy.view.site_name, pl_sub);
    } else {
        snprintf(target_dir, sizeof(target_dir), "%s\\%s",
                 settings_copy.downloads_dir, job_copy.view.site_name);
    }
    if (!win_mkdirs(target_dir)) {
        finish_job(e, job_id, DT_JOB_FAILED, DT_ERR_DISK_FULL,
                            "Failed to create site download folder", NULL,
                            job_copy.view.retry_count, 0);
        goto worker_done;
    }

    DtArgVec args = {0};
    ytdlp_make_dl_args(bin_dir, settings_copy.downloads_dir,
                                 job_copy.view.site_name, pl_sub,
                                 job_copy.view.url, job_copy.view.playlist_mode,
                                 &eff_opts, &args);

    DtProc proc;
    char start_err[DT_MAX_ERR] = {0};
    if (!dt_proc_start((const char *const *)args.argv, args.argc, target_dir,
                       &proc, start_err, sizeof(start_err))) {
        free_arg_vec(&args);
        finish_job(e, job_id, DT_JOB_FAILED, DT_ERR_UNKNOWN, start_err, NULL,
                            job_copy.view.retry_count, 0);
        goto worker_done;
    }
    free_arg_vec(&args);

    EnterCriticalSection(&e->lock);
    dt_speed_slot_begin(&e->speed, slot_idx);
    rj = find_job(e, job_id);
    if (rj) {
        rj->rec.view.state = DT_JOB_DOWNLOADING;
        dt_db_update_job_state(e->db, job_id, DT_JOB_DOWNLOADING, DT_ERR_NONE, "",
                               rj->rec.view.last_log, rj->rec.view.output_path,
                               rj->rec.view.retry_count, 0);
    }
    LeaveCriticalSection(&e->lock);

    char line[8192];
    char final_output_path[DT_MAX_PATH] = {0};
    while (dt_proc_read_stdout_line(&proc, line, sizeof(line), &slot->cancel_flag) > 0) {
        DtParsedLine parsed;
        DtLineKind lk = ytdlp_parse_output(line, &parsed);

        if (lk == DT_LINE_PROGRESS) {
            EnterCriticalSection(&e->lock);
            dt_speed_slot_report_bytes(&e->speed, slot_idx, parsed.downloaded_bytes);
            rj = find_job(e, job_id);
            if (rj) {
                rj->rec.view.downloaded_bytes = parsed.downloaded_bytes;
                if (parsed.total_bytes > 0) {
                    rj->rec.view.total_bytes = parsed.total_bytes;
                    float p = (float)((double)parsed.downloaded_bytes / (double)parsed.total_bytes);
                    if (p > 1.0f) p = 1.0f;
                    if (p < 0.0f) p = 0.0f;
                    rj->rec.view.progress_01 = p;
                } else if (parsed.fragment_count > 0 && parsed.fragment_index > 0) {
                    float p = (float)parsed.fragment_index / (float)parsed.fragment_count;
                    if (p > 1.0f) p = 1.0f;
                    if (p < 0.0f) p = 0.0f;
                    rj->rec.view.progress_01 = p;
                }
                if (strcmp(parsed.status, "finished") == 0 && rj->rec.view.progress_01 < 1.0f) {
                    rj->rec.view.progress_01 = 1.0f;
                }
                rj->rec.view.speed_bps = parsed.speed_bps;
                rj->rec.view.eta_seconds = parsed.eta_seconds;

                uint64_t now_ms = GetTickCount64();
                if (now_ms - rj->last_db_progress_ms >= 1000) {
                    rj->last_db_progress_ms = now_ms;
                    dt_db_update_job_progress(e->db, job_id, rj->rec.view.progress_01,
                                              rj->rec.view.downloaded_bytes,
                                              rj->rec.view.total_bytes);
                }
            }
            LeaveCriticalSection(&e->lock);
        } else if (lk == DT_LINE_POSTPROCESS) {
            EnterCriticalSection(&e->lock);
            rj = find_job(e, job_id);
            if (rj && strcmp(parsed.status, "started") == 0) {
                rj->rec.view.state = DT_JOB_MUXING;
                rj->rec.view.speed_bps = 0.0;
                rj->rec.view.eta_seconds = 0;
                rj->rec.view.progress_01 = 0.99f;
            }
            LeaveCriticalSection(&e->lock);
        } else if (lk == DT_LINE_FINAL_PATH) {
            snprintf(final_output_path, sizeof(final_output_path), "%s", parsed.final_path);
        } else {
            EnterCriticalSection(&e->lock);
            rj = find_job(e, job_id);
            if (rj) {
                append_log_line(rj->rec.view.last_log, sizeof(rj->rec.view.last_log), line);
            }
            LeaveCriticalSection(&e->lock);
        }
    }

    bool was_cancelled = (InterlockedCompareExchange(&slot->cancel_flag, 0, 0) != 0);
    if (was_cancelled) {
        dt_proc_kill(&proc);
    }

    DWORD exit_code = 1;
    char stderr_tail[DT_PROC_STDERR_CAP] = {0};
    dt_proc_wait_and_close(&proc, &exit_code, stderr_tail, sizeof(stderr_tail));

    EnterCriticalSection(&e->lock);
    dt_speed_slot_end(&e->speed, slot_idx);
    rj = find_job(e, job_id);
    if (rj && stderr_tail[0]) {
        append_log_line(rj->rec.view.last_log, sizeof(rj->rec.view.last_log), stderr_tail);
    }
    LeaveCriticalSection(&e->lock);

    if (was_cancelled) {
        finish_job(e, job_id, slot->cancel_target_state, DT_ERR_NONE, "",
                            final_output_path, job_copy.view.retry_count, 0);
    } else if (exit_code == 0) {
        EnterCriticalSection(&e->lock);
        if (eff_opts.pool_proxy_id > 0) {
            dt_proxy_pool_report_success(&e->proxy_pool, eff_opts.pool_proxy_id);
        }
        dt_db_archive_add(e->db, job_copy.view.site_name, job_copy.video_id,
                          job_copy.norm_url, job_copy.view.title);
        LeaveCriticalSection(&e->lock);
        finish_job(e, job_id, DT_JOB_COMPLETED, DT_ERR_NONE, "",
                            final_output_path, job_copy.view.retry_count, 0);
    } else {
        ytdlp_classify_err(stderr_tail, &err_kind, err_summary, sizeof(err_summary));
        int32_t next_retry = 0;
        int64_t delay = 0;
        if (should_retry_job(e, &settings_copy, &eff_opts, err_kind,
                                        job_copy.view.retry_count, &next_retry, &delay)) {
            finish_job(e, job_id, DT_JOB_QUEUED, err_kind, err_summary,
                                final_output_path, next_retry, (int64_t)time(NULL) + delay);
        } else {
            finish_job(e, job_id, DT_JOB_FAILED, err_kind, err_summary,
                                final_output_path, job_copy.view.retry_count, 0);
        }
    }

worker_done:
    EnterCriticalSection(&e->lock);
    rj = find_job(e, job_id);
    if (rj) {
        rj->active_slot = -1;
    }
    slot->busy = false;
    slot->job_id = 0;
    WakeAllConditionVariable(&e->sched_cv);
    LeaveCriticalSection(&e->lock);
    return 0;
}

static DWORD WINAPI scheduler_thread(LPVOID param) {
    DtEngine *e = (DtEngine *)param;

    EnterCriticalSection(&e->lock);
    while (InterlockedCompareExchange(&e->shutting_down, 0, 0) == 0) {
        HANDLE finished_handles[DT_MAX_WORKER_SLOTS];
        int nfinished = pop_done_workers(e, finished_handles);
        if (nfinished > 0) {
            LeaveCriticalSection(&e->lock);
            join_threads(finished_handles, nfinished);
            EnterCriticalSection(&e->lock);
        }

        if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) break;

        check_disk_space(e);

        bool can_schedule = e->tools.all_ready && !e->disk.low_space_paused;
        int max_global = e->settings.max_concurrent_global;
        if (max_global < 1) max_global = 1;
        if (max_global > DT_MAX_WORKER_SLOTS) max_global = DT_MAX_WORKER_SLOTS;

        if (can_schedule) {
            int active_total = count_running_jobs(e);
            int64_t now = (int64_t)time(NULL);

            while (active_total < max_global) {
                DtRuntimeJob *best = NULL;
                for (size_t i = 0; i < e->job_count; ++i) {
                    DtRuntimeJob *rj = &e->jobs[i];
                    if (rj->rec.view.state != DT_JOB_QUEUED || rj->active_slot >= 0) {
                        continue;
                    }
                    if (rj->next_retry_at > now) {
                        continue;
                    }

                    const DtSiteRule *rule = find_site_rule(e, rj->rec.view.site_name);
                    int site_cap = (rule && rule->max_concurrent > 0)
                                       ? rule->max_concurrent
                                       : e->settings.max_concurrent_per_site;
                    if (site_cap < 1) site_cap = 1;

                    if (count_site_running(e, rj->rec.view.site_name) >= site_cap) {
                        continue;
                    }

                    if (!best || rj->rec.view.priority > best->rec.view.priority ||
                        (rj->rec.view.priority == best->rec.view.priority && rj->rec.view.id < best->rec.view.id)) {
                        best = rj;
                    }
                }
                if (!best) break;

                int free_slot = -1;
                for (int s = 0; s < DT_MAX_WORKER_SLOTS; ++s) {
                    if (!e->workers[s].busy && e->workers[s].thread == NULL) {
                        free_slot = s;
                        break;
                    }
                }
                if (free_slot < 0) break;

                DtWorkerSlot *ws = &e->workers[free_slot];
                ws->busy = true;
                ws->slot_idx = free_slot;
                ws->job_id = best->rec.view.id;
                ws->cancel_flag = 0;
                ws->cancel_target_state = DT_JOB_PAUSED;
                ws->engine = e;

                best->active_slot = free_slot;
                best->rec.view.state = DT_JOB_RESOLVING;

                if (!e->batch_was_running) {
                    e->batch_was_running = true;
                    e->batch_completed_count = 0;
                    e->batch_failed_count = 0;
                    e->batch_skipped_count = 0;
                }

                ws->thread = CreateThread(NULL, 0, worker_thread, ws, 0, NULL);
                if (!ws->thread) {
                    ws->busy = false;
                    best->active_slot = -1;
                    best->rec.view.state = DT_JOB_QUEUED;
                    break;
                } else {
                    active_total++;
                }
            }
        }

        if (e->batch_was_running && count_running_jobs(e) == 0) {
            bool any_pending = false;
            for (size_t i = 0; i < e->job_count; ++i) {
                DtJobState st = e->jobs[i].rec.view.state;
                if (st == DT_JOB_QUEUED || is_job_running(st) ||
                    st == DT_JOB_AWAITING_PLAYLIST) {
                    any_pending = true;
                    break;
                }
            }
            if (!any_pending && InterlockedCompareExchange(&e->shutting_down, 0, 0) == 0) {
                DtPostBatchAction action = e->settings.post_batch_action;
                int32_t c_done = e->batch_completed_count;
                int32_t c_fail = e->batch_failed_count;
                int32_t c_skip = e->batch_skipped_count;
                bool dry_run = e->dry_run_os_actions;
                e->batch_was_running = false;

                if (action != DT_POST_ACTION_NONE && (c_done + c_fail + c_skip) > 0) {
                    char msg[DT_MAX_ERR] = {0};
                    LeaveCriticalSection(&e->lock);
                    dt_post_action_execute(action, c_done, c_fail, c_skip, dry_run, msg, sizeof(msg));
                    EnterCriticalSection(&e->lock);
                    e->post_action_triggered_count++;
                    snprintf(e->last_post_action_msg, sizeof(e->last_post_action_msg), "%s", msg);
                }
            }
        }

        SleepConditionVariableCS(&e->sched_cv, &e->lock, 250);
    }
    LeaveCriticalSection(&e->lock);
    return 0;
}

static DWORD WINAPI tick_thread(LPVOID param) {
    DtEngine *e = (DtEngine *)param;
    uint64_t last_speed_ms = GetTickCount64();

    while (WaitForSingleObject(e->shutdown_event, 250) == WAIT_TIMEOUT) {
        if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) break;

        bool cw_enabled = false;
        char *clip_text = NULL;
        EnterCriticalSection(&e->lock);
        cw_enabled = e->clipboard.enabled;
        if (cw_enabled) {
            clip_text = dt_clipboard_watcher_poll(&e->clipboard);
        }
        LeaveCriticalSection(&e->lock);

        if (clip_text) {
            DtBatchIntakeResult r = add_urls_internal(e, clip_text, DT_PRESET_INHERIT, true);
            free(clip_text);
            if (r.added > 0) {
                EnterCriticalSection(&e->lock);
                e->clipboard_captured_count += r.added;
                LeaveCriticalSection(&e->lock);
            }
        }

        uint64_t now_ms = GetTickCount64();
        if (now_ms - last_speed_ms >= 1000) {
            double elapsed = (double)(now_ms - last_speed_ms) / 1000.0;
            last_speed_ms = now_ms;

            EnterCriticalSection(&e->lock);
            dt_speed_tick(&e->speed, elapsed);
            check_disk_space(e);
            LeaveCriticalSection(&e->lock);
        }
    }
    return 0;
}

static void on_tool_progress(const DtToolsStatus *status, void *user_data) {
    DtEngine *e = (DtEngine *)user_data;
    EnterCriticalSection(&e->lock);
    e->tools = *status;
    if (e->tools.all_ready) {
        WakeAllConditionVariable(&e->sched_cv);
    }
    LeaveCriticalSection(&e->lock);
}

typedef enum DtToolsTaskKind {
    DT_TOOLS_TASK_ENSURE = 0,
    DT_TOOLS_TASK_UPDATE,
    DT_TOOLS_TASK_PROBE_VERSIONS
} DtToolsTaskKind;

typedef struct DtToolsTaskArg {
    DtEngine       *engine;
    DtToolsTaskKind kind;
} DtToolsTaskArg;

static DWORD WINAPI tools_thread(LPVOID param) {
    DtToolsTaskArg *arg = (DtToolsTaskArg *)param;
    DtEngine *e = arg->engine;
    DtToolsTaskKind kind = arg->kind;
    free(arg);

    char bin_dir[DT_MAX_PATH];
    char px_url[DT_MAX_URL];
    char px_user[DT_MAX_PROXY_USER];
    char px_pass[DT_MAX_PROXY_PASS];
    DtToolsStatus initial_status = {0};

    EnterCriticalSection(&e->lock);
    snprintf(bin_dir, sizeof(bin_dir), "%s", e->bin_dir);
    snprintf(px_url, sizeof(px_url), "%s", e->settings.proxy_url);
    snprintf(px_user, sizeof(px_user), "%s", e->settings.proxy_user);
    snprintf(px_pass, sizeof(px_pass), "%s", e->settings.proxy_pass);
    initial_status = e->tools;
    LeaveCriticalSection(&e->lock);

    if (kind == DT_TOOLS_TASK_PROBE_VERSIONS) {
        tools_read_versions(bin_dir, &e->tools_cancel_flag, &initial_status);
        EnterCriticalSection(&e->lock);
        if (InterlockedCompareExchange(&e->shutting_down, 0, 0) == 0 &&
            InterlockedCompareExchange(&e->tools_cancel_flag, 0, 0) == 0) {
            if (e->tools.ytdlp.state == DT_TOOL_READY && initial_status.ytdlp.version[0]) {
                snprintf(e->tools.ytdlp.version, sizeof(e->tools.ytdlp.version),
                         "%s", initial_status.ytdlp.version);
            }
            if (e->tools.deno.state == DT_TOOL_READY && initial_status.deno.version[0]) {
                snprintf(e->tools.deno.version, sizeof(e->tools.deno.version),
                         "%s", initial_status.deno.version);
            }
        }
        InterlockedExchange(&e->tools_thread_running, 0);
        WakeAllConditionVariable(&e->sched_cv);
        LeaveCriticalSection(&e->lock);
        return 0;
    }

    DtToolsStatus final_status = {0};
    if (kind == DT_TOOLS_TASK_UPDATE) {
        tools_self_update_ytdlp(bin_dir, px_url, px_user, px_pass,
                              &e->tools_cancel_flag, &e->http_abort,
                              on_tool_progress, e, &final_status);
    } else {
        tools_install_missing(bin_dir, px_url, px_user, px_pass,
                        &e->tools_cancel_flag, &e->http_abort,
                        on_tool_progress, e, &final_status);
    }

    EnterCriticalSection(&e->lock);
    e->tools = final_status;
    InterlockedExchange(&e->tools_thread_running, 0);
    WakeAllConditionVariable(&e->sched_cv);
    LeaveCriticalSection(&e->lock);
    return 0;
}

static void spawn_tools_job(DtEngine *e, DtToolsTaskKind kind) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->tools_thread_running, 1, 0) != 0) {
        LeaveCriticalSection(&e->lock);
        return;
    }
    HANDLE prev = e->tools_thread;
    e->tools_thread = NULL;
    LeaveCriticalSection(&e->lock);

    if (prev) {
        WaitForSingleObject(prev, INFINITE);
        CloseHandle(prev);
    }

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) {
        InterlockedExchange(&e->tools_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }
    InterlockedExchange(&e->tools_cancel_flag, 0);
    dt_http_abort_reset(&e->http_abort);
    DtToolsTaskArg *arg = (DtToolsTaskArg *)malloc(sizeof(DtToolsTaskArg));
    if (!arg) {
        InterlockedExchange(&e->tools_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }
    arg->engine = e;
    arg->kind = kind;
    e->tools_thread = CreateThread(NULL, 0, tools_thread, arg, 0, NULL);
    if (!e->tools_thread) {
        free(arg);
        InterlockedExchange(&e->tools_thread_running, 0);
    }
    LeaveCriticalSection(&e->lock);
}

typedef struct DtProxyTaskArg {
    DtEngine *engine;
    bool      test_pool;
    char      url[DT_MAX_URL];
    char      user[DT_MAX_PROXY_USER];
    char      pass[DT_MAX_PROXY_PASS];
} DtProxyTaskArg;

static DWORD WINAPI proxy_test_thread(LPVOID param) {
    DtProxyTaskArg *arg = (DtProxyTaskArg *)param;
    DtEngine *e = arg->engine;

    if (arg->test_pool) {
        DtProxyPoolEntry *copy = NULL;
        size_t count = 0;

        EnterCriticalSection(&e->lock);
        if (e->proxy_pool.count > 0) {
            count = e->proxy_pool.count;
            copy = (DtProxyPoolEntry *)malloc(count * sizeof(DtProxyPoolEntry));
            if (copy) memcpy(copy, e->proxy_pool.entries, count * sizeof(DtProxyPoolEntry));
        }
        LeaveCriticalSection(&e->lock);

        int ok_count = 0;
        int tested = 0;
        for (size_t i = 0; i < count && copy; ++i) {
            if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) break;
            if (!copy[i].enabled) continue;
            tested++;
            int32_t ms = -1;
            char msg[DT_MAX_ERR] = {0};
            bool ok = dt_proxy_test_sync(copy[i].url, copy[i].user, copy[i].pass, &ms, msg, sizeof(msg));
            if (ok) ok_count++;

            EnterCriticalSection(&e->lock);
            for (size_t k = 0; k < e->proxy_pool.count; ++k) {
                if (e->proxy_pool.entries[k].id == copy[i].id) {
                    e->proxy_pool.entries[k].healthy = ok;
                    e->proxy_pool.entries[k].last_latency_ms = ok ? ms : -1;
                    if (ok) {
                        e->proxy_pool.entries[k].fail_count = 0;
                        e->proxy_pool.entries[k].cooldown_until = 0;
                    } else {
                        e->proxy_pool.entries[k].fail_count++;
                    }
                    dt_db_update_proxy_pool_entry(e->db, &e->proxy_pool.entries[k]);
                    break;
                }
            }
            LeaveCriticalSection(&e->lock);
        }
        free(copy);

        EnterCriticalSection(&e->lock);
        e->proxy_test.state = (ok_count > 0 || tested == 0) ? DT_PROXY_TEST_OK : DT_PROXY_TEST_FAILED;
        e->proxy_test.latency_ms = -1;
        snprintf(e->proxy_test.message, sizeof(e->proxy_test.message),
                 "Pool test: %d/%d enabled proxies healthy", ok_count, tested);
        InterlockedExchange(&e->proxy_thread_running, 0);
        LeaveCriticalSection(&e->lock);
    } else {
        int32_t ms = -1;
        char msg[DT_MAX_ERR] = {0};
        bool ok = dt_proxy_test_sync(arg->url, arg->user, arg->pass, &ms, msg, sizeof(msg));

        EnterCriticalSection(&e->lock);
        e->proxy_test.state = ok ? DT_PROXY_TEST_OK : DT_PROXY_TEST_FAILED;
        e->proxy_test.latency_ms = ms;
        snprintf(e->proxy_test.message, sizeof(e->proxy_test.message), "%s", msg);
        InterlockedExchange(&e->proxy_thread_running, 0);
        LeaveCriticalSection(&e->lock);
    }

    free(arg);
    return 0;
}

typedef struct DtUpdateTaskArg {
    DtEngine *engine;
    bool      download;
    bool      user_initiated;
} DtUpdateTaskArg;

static void update_download_progress(uint64_t downloaded, uint64_t total, void *user_data) {
    DtEngine *e = (DtEngine *)user_data;
    if (!e) return;
    EnterCriticalSection(&e->lock);
    e->update.downloaded_bytes = downloaded;
    e->update.total_bytes = total;
    e->update.progress_01 = (total > 0) ? ((float)downloaded / (float)total) : 0.0f;
    if (e->update.progress_01 > 1.0f) e->update.progress_01 = 1.0f;
    LeaveCriticalSection(&e->lock);
}

static DWORD WINAPI update_worker_thread(LPVOID param) {
    DtUpdateTaskArg *arg = (DtUpdateTaskArg *)param;
    DtEngine *e = arg->engine;
    bool do_download = arg->download;
    bool user_init = arg->user_initiated;
    free(arg);

    char proxy_url[DT_MAX_URL] = { 0 };
    char proxy_user[DT_MAX_PROXY_USER] = { 0 };
    char proxy_pass[DT_MAX_PROXY_PASS] = { 0 };
    char asset_url[DT_MAX_URL] = { 0 };
    char expected_sha[65] = { 0 };

    EnterCriticalSection(&e->lock);
    snprintf(proxy_url, sizeof(proxy_url), "%s", e->settings.proxy_url);
    snprintf(proxy_user, sizeof(proxy_user), "%s", e->settings.proxy_user);
    snprintf(proxy_pass, sizeof(proxy_pass), "%s", e->settings.proxy_pass);
    snprintf(asset_url, sizeof(asset_url), "%s", e->update.asset_url);
    snprintf(expected_sha, sizeof(expected_sha), "%s", e->update.expected_sha256);
    LeaveCriticalSection(&e->lock);

    if (!do_download) {
        char url[DT_MAX_URL];
        snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases/latest", DT_GITHUB_REPO);
        char *body = NULL;
        size_t body_len = 0;
        char err[DT_MAX_ERR] = { 0 };

        bool ok = dt_http_get_text(url, proxy_url, proxy_user, proxy_pass,
                                   2u * 1024u * 1024u, &e->update_cancel_flag,
                                   &e->update_http_abort, &body, &body_len,
                                   err, sizeof(err));
        DtReleaseNote note = { 0 };
        if (ok && (!dt_parse_github_release_json(body, &note) || !note.version[0])) {
            snprintf(err, sizeof(err), "Invalid release metadata from GitHub");
            ok = false;
        }
        free(body);

        char exe_dir[DT_MAX_PATH] = { 0 };
        bool writable = dt_win32_get_exe_dir(exe_dir, sizeof(exe_dir)) && dt_win32_dir_writable(exe_dir);

        EnterCriticalSection(&e->lock);
        if (InterlockedCompareExchange(&e->shutting_down, 0, 0) == 0) {
            if (!ok) {
                if (user_init) {
                    e->update.state = DT_UPDATE_ERROR;
                    snprintf(e->update.error, sizeof(e->update.error), "%s",
                             err[0] ? err : "Failed to check for updates");
                } else {
                    e->update.state = DT_UPDATE_IDLE;
                    e->update.error[0] = '\0';
                }
            } else if (dt_semver_cmp(note.version, DT_APP_VERSION) > 0 && note.asset_url[0]) {
                e->update.state = DT_UPDATE_AVAILABLE;
                snprintf(e->update.latest_version, sizeof(e->update.latest_version), "%s", note.version);
                snprintf(e->update.release_title, sizeof(e->update.release_title), "%s", note.title);
                snprintf(e->update.published_at, sizeof(e->update.published_at), "%s", note.published_at);
                snprintf(e->update.release_notes, sizeof(e->update.release_notes), "%s", note.body);
                snprintf(e->update.release_url, sizeof(e->update.release_url), "%s", note.html_url);
                snprintf(e->update.asset_url, sizeof(e->update.asset_url), "%s", note.asset_url);
                snprintf(e->update.expected_sha256, sizeof(e->update.expected_sha256), "%s", note.sha256);
                e->update.read_only_dir = !writable;
                e->update.error[0] = '\0';
            } else {
                e->update.state = DT_UPDATE_UP_TO_DATE;
                snprintf(e->update.latest_version, sizeof(e->update.latest_version), "%s",
                         note.version[0] ? note.version : DT_APP_VERSION);
                e->update.error[0] = '\0';
            }
        }
        InterlockedExchange(&e->update_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return 0;
    }

    char exe_path[DT_MAX_PATH] = { 0 };
    char exe_dir[DT_MAX_PATH] = { 0 };
    if (!dt_win32_get_exe_path(exe_path, sizeof(exe_path)) ||
        !dt_win32_get_exe_dir(exe_dir, sizeof(exe_dir))) {
        EnterCriticalSection(&e->lock);
        e->update.state = DT_UPDATE_ERROR;
        snprintf(e->update.error, sizeof(e->update.error), "Could not resolve executable path");
        InterlockedExchange(&e->update_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return 0;
    }

    if (!dt_win32_dir_writable(exe_dir)) {
        EnterCriticalSection(&e->lock);
        e->update.read_only_dir = true;
        e->update.state = DT_UPDATE_ERROR;
        snprintf(e->update.error, sizeof(e->update.error),
                 "Application folder is read-only; open release page manually");
        InterlockedExchange(&e->update_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return 0;
    }

    char staged_path[DT_MAX_PATH] = { 0 };
    snprintf(staged_path, sizeof(staged_path), "%s.new", exe_path);

    char err[DT_MAX_ERR] = { 0 };
    bool dl_ok = dt_http_download_file(
        asset_url, staged_path, proxy_url, proxy_user, proxy_pass,
        update_download_progress, e, &e->update_cancel_flag, &e->update_http_abort,
        err, sizeof(err));

    if (dl_ok) {
        if (!dt_verify_staged_exe(staged_path, expected_sha, err, sizeof(err))) {
            dt_win32_delete_file(staged_path);
            dl_ok = false;
        }
    }

    bool cancelled = (InterlockedCompareExchange(&e->update_cancel_flag, 0, 0) != 0);
    if (!dl_ok) {
        dt_win32_delete_file(staged_path);
    }

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->shutting_down, 0, 0) == 0) {
        if (!dl_ok) {
            if (cancelled) {
                e->update.state = DT_UPDATE_AVAILABLE;
                e->update.progress_01 = 0.0f;
                e->update.downloaded_bytes = 0;
                e->update.total_bytes = 0;
                e->update.error[0] = '\0';
            } else {
                e->update.state = DT_UPDATE_ERROR;
                snprintf(e->update.error, sizeof(e->update.error), "%s",
                         err[0] ? err : "Update download failed");
            }
        } else {
            dt_db_meta_set(e->db, "pending_update_version", e->update.latest_version);
            dt_db_meta_set(e->db, "pending_update_title", e->update.release_title);
            dt_db_meta_set(e->db, "pending_update_date", e->update.published_at);
            dt_db_meta_set(e->db, "pending_update_body", e->update.release_notes);
            dt_db_meta_set(e->db, "pending_update_url", e->update.release_url);

            DtReleaseNote cached = { 0 };
            snprintf(cached.version, sizeof(cached.version), "%s", e->update.latest_version);
            snprintf(cached.tag, sizeof(cached.tag), "v%s", e->update.latest_version);
            snprintf(cached.title, sizeof(cached.title), "%s", e->update.release_title);
            snprintf(cached.published_at, sizeof(cached.published_at), "%s", e->update.published_at);
            snprintf(cached.body, sizeof(cached.body), "%s", e->update.release_notes);
            snprintf(cached.html_url, sizeof(cached.html_url), "%s", e->update.release_url);
            snprintf(cached.asset_url, sizeof(cached.asset_url), "%s", e->update.asset_url);
            snprintf(cached.sha256, sizeof(cached.sha256), "%s", e->update.expected_sha256);
            dt_db_upsert_release(e->db, &cached);

            snprintf(e->update.staged_path, sizeof(e->update.staged_path), "%s", staged_path);
            e->update.progress_01 = 1.0f;
            e->update.error[0] = '\0';
            e->update.state = DT_UPDATE_READY_TO_INSTALL;
        }
    }
    InterlockedExchange(&e->update_thread_running, 0);
    LeaveCriticalSection(&e->lock);
    return 0;
}

static DWORD WINAPI releases_worker_thread(LPVOID param) {
    DtEngine *e = (DtEngine *)param;

    char proxy_url[DT_MAX_URL] = { 0 };
    char proxy_user[DT_MAX_PROXY_USER] = { 0 };
    char proxy_pass[DT_MAX_PROXY_PASS] = { 0 };
    EnterCriticalSection(&e->lock);
    snprintf(proxy_url, sizeof(proxy_url), "%s", e->settings.proxy_url);
    snprintf(proxy_user, sizeof(proxy_user), "%s", e->settings.proxy_user);
    snprintf(proxy_pass, sizeof(proxy_pass), "%s", e->settings.proxy_pass);
    LeaveCriticalSection(&e->lock);

    char url[DT_MAX_URL];
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases?per_page=20", DT_GITHUB_REPO);
    char *body = NULL;
    size_t body_len = 0;
    char err[DT_MAX_ERR] = { 0 };

    bool ok = dt_http_get_text(url, proxy_url, proxy_user, proxy_pass,
                               4u * 1024u * 1024u, NULL,
                               &e->releases_http_abort, &body, &body_len,
                               err, sizeof(err));
    DtReleaseNote *notes = NULL;
    size_t count = 0;
    if (ok && !dt_parse_github_releases_array(body, &notes, &count)) {
        snprintf(err, sizeof(err), "Failed to parse release history");
        ok = false;
    }
    free(body);

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->shutting_down, 0, 0) == 0) {
        if (ok) {
            if (count > 0) {
                dt_db_save_releases(e->db, notes, count);
            }
            e->update.releases_rev++;
            e->update.releases_error[0] = '\0';
        } else {
            snprintf(e->update.releases_error, sizeof(e->update.releases_error), "%s",
                     err[0] ? err : "Failed to load patch notes");
        }
        e->update.releases_loading = false;
    }
    InterlockedExchange(&e->releases_thread_running, 0);
    LeaveCriticalSection(&e->lock);
    free(notes);
    return 0;
}

static void spawn_update_task(DtEngine *e, bool download, bool user_initiated) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->update_thread_running, 1, 0) != 0) {
        LeaveCriticalSection(&e->lock);
        return;
    }
    HANDLE prev = e->update_thread;
    e->update_thread = NULL;
    LeaveCriticalSection(&e->lock);

    if (prev) {
        WaitForSingleObject(prev, INFINITE);
        CloseHandle(prev);
    }

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) {
        InterlockedExchange(&e->update_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }

    if (download && !e->update.asset_url[0]) {
        InterlockedExchange(&e->update_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }

    DtUpdateTaskArg *arg = (DtUpdateTaskArg *)calloc(1, sizeof(DtUpdateTaskArg));
    if (!arg) {
        InterlockedExchange(&e->update_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }
    arg->engine = e;
    arg->download = download;
    arg->user_initiated = user_initiated;

    InterlockedExchange(&e->update_cancel_flag, 0);
    dt_http_abort_reset(&e->update_http_abort);
    e->update.user_initiated = user_initiated;
    e->update.error[0] = '\0';
    if (download) {
        e->update.state = DT_UPDATE_DOWNLOADING;
        e->update.progress_01 = 0.0f;
        e->update.downloaded_bytes = 0;
        e->update.total_bytes = 0;
        e->update.staged_path[0] = '\0';
    } else {
        e->update.state = DT_UPDATE_CHECKING;
    }

    e->update_thread = CreateThread(NULL, 0, update_worker_thread, arg, 0, NULL);
    if (!e->update_thread) {
        free(arg);
        InterlockedExchange(&e->update_thread_running, 0);
        e->update.state = user_initiated ? DT_UPDATE_ERROR : DT_UPDATE_IDLE;
        if (user_initiated) {
            snprintf(e->update.error, sizeof(e->update.error), "Failed to spawn update thread");
        }
    }
    LeaveCriticalSection(&e->lock);
}

DtEngine *dt_init(const DtEngineConfig *cfg) {
    (void)_putenv_s("PYTHONUNBUFFERED", "1");
    (void)_putenv_s("PYTHONUTF8", "1");
    (void)_putenv_s("PYTHONIOENCODING", "utf-8");

    DtEngine *e = (DtEngine *)calloc(1, sizeof(DtEngine));
    if (!e) return NULL;

    InitializeCriticalSection(&e->lock);
    InitializeConditionVariable(&e->sched_cv);
    dt_http_abort_init(&e->http_abort);
    dt_http_abort_init(&e->update_http_abort);
    dt_http_abort_init(&e->releases_http_abort);
    dt_speed_init(&e->speed);
    dt_proxy_pool_init(&e->proxy_pool);
    dt_clipboard_watcher_init(&e->clipboard);
    e->update.state = DT_UPDATE_IDLE;
    snprintf(e->update.current_version, sizeof(e->update.current_version), "%s", DT_APP_VERSION);
    e->shutdown_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!e->shutdown_event) {
        dt_http_abort_destroy(&e->releases_http_abort);
        dt_http_abort_destroy(&e->update_http_abort);
        dt_http_abort_destroy(&e->http_abort);
        DeleteCriticalSection(&e->lock);
        free(e);
        return NULL;
    }

    if (cfg) {
        e->dry_run_os_actions = cfg->dry_run_os_actions;
    }

    if (cfg && cfg->base_dir[0]) {
        snprintf(e->base_dir, sizeof(e->base_dir), "%s", cfg->base_dir);
    } else if (!dt_win32_get_exe_dir(e->base_dir, sizeof(e->base_dir))) {
        snprintf(e->base_dir, sizeof(e->base_dir), ".");
    }

    if (cfg && cfg->downloads_dir[0]) {
        snprintf(e->downloads_dir, sizeof(e->downloads_dir), "%s", cfg->downloads_dir);
    } else {
        snprintf(e->downloads_dir, sizeof(e->downloads_dir), "%s\\Downloads", e->base_dir);
    }

    if (cfg && cfg->db_path[0]) {
        snprintf(e->db_path, sizeof(e->db_path), "%s", cfg->db_path);
    } else {
        snprintf(e->db_path, sizeof(e->db_path), "%s\\data\\downloadthat.db", e->base_dir);
    }

    if (cfg && cfg->bin_dir[0]) {
        snprintf(e->bin_dir, sizeof(e->bin_dir), "%s", cfg->bin_dir);
    } else {
        snprintf(e->bin_dir, sizeof(e->bin_dir), "%s\\bin", e->base_dir);
    }

    char db_dir[DT_MAX_PATH];
    snprintf(db_dir, sizeof(db_dir), "%s", e->db_path);
    for (size_t i = strlen(db_dir); i > 0; --i) {
        if (db_dir[i - 1] == '\\' || db_dir[i - 1] == '/') {
            db_dir[i - 1] = '\0';
            win_mkdirs(db_dir);
            break;
        }
    }
    win_mkdirs(e->downloads_dir);
    win_mkdirs(e->bin_dir);

    char db_err[256] = {0};
    if (!dt_db_open(e->db_path, &e->db, db_err, sizeof(db_err))) {
        CloseHandle(e->shutdown_event);
        dt_http_abort_destroy(&e->releases_http_abort);
        dt_http_abort_destroy(&e->update_http_abort);
        dt_http_abort_destroy(&e->http_abort);
        DeleteCriticalSection(&e->lock);
        free(e);
        return NULL;
    }

    db_reset_stuck_jobs(e->db);
    dt_db_load_settings(e->db, &e->settings, e->downloads_dir);
    dt_db_load_site_rules(e->db, &e->site_rules, &e->site_rule_count);

    DtProxyPoolEntry *loaded_pool = NULL;
    size_t pool_count = 0;
    if (dt_db_load_proxy_pool(e->db, &loaded_pool, &pool_count)) {
        dt_proxy_pool_set_all(&e->proxy_pool, loaded_pool, pool_count);
        free(loaded_pool);
    }

    dt_clipboard_watcher_set_enabled(&e->clipboard, e->settings.clipboard_watcher_enabled);

    DtJobRecord *loaded = NULL;
    size_t loaded_count = 0;
    if (dt_db_load_all_jobs(e->db, &loaded, &loaded_count)) {
        for (size_t i = 0; i < loaded_count; ++i) {
            push_job(e, &loaded[i]);
        }
        free(loaded);
    }

    tools_check_files(e->bin_dir, &e->tools);
    check_disk_space(e);

    e->sched_thread = CreateThread(NULL, 0, scheduler_thread, e, 0, NULL);
    e->tick_thread = CreateThread(NULL, 0, tick_thread, e, 0, NULL);

    if (cfg && cfg->auto_bootstrap_tools) {
        if (!e->tools.all_ready) {
            spawn_tools_job(e, DT_TOOLS_TASK_ENSURE);
        } else {
            spawn_tools_job(e, DT_TOOLS_TASK_PROBE_VERSIONS);
        }
    }
    if (cfg && cfg->auto_check_updates && e->settings.auto_check_updates) {
        spawn_update_task(e, false, false);
    }

    return e;
}

void dt_shutdown(DtEngine *e) {
    if (!e) return;

    InterlockedExchange(&e->shutting_down, 1);
    InterlockedExchange(&e->tools_cancel_flag, 1);
    InterlockedExchange(&e->update_cancel_flag, 1);
    SetEvent(e->shutdown_event);
    dt_http_abort_trigger(&e->http_abort);
    dt_http_abort_trigger(&e->update_http_abort);
    dt_http_abort_trigger(&e->releases_http_abort);

    EnterCriticalSection(&e->lock);
    for (int i = 0; i < DT_MAX_WORKER_SLOTS; ++i) {
        if (e->workers[i].busy) {
            e->workers[i].cancel_target_state = DT_JOB_QUEUED;
            InterlockedExchange(&e->workers[i].cancel_flag, 1);
        }
    }
    WakeAllConditionVariable(&e->sched_cv);
    LeaveCriticalSection(&e->lock);

    if (e->sched_thread) {
        WaitForSingleObject(e->sched_thread, INFINITE);
        CloseHandle(e->sched_thread);
    }
    if (e->tick_thread) {
        WaitForSingleObject(e->tick_thread, INFINITE);
        CloseHandle(e->tick_thread);
    }
    if (e->tools_thread) {
        WaitForSingleObject(e->tools_thread, INFINITE);
        CloseHandle(e->tools_thread);
    }
    if (e->proxy_thread) {
        WaitForSingleObject(e->proxy_thread, INFINITE);
        CloseHandle(e->proxy_thread);
    }
    if (e->format_thread) {
        WaitForSingleObject(e->format_thread, INFINITE);
        CloseHandle(e->format_thread);
    }
    if (e->update_thread) {
        WaitForSingleObject(e->update_thread, INFINITE);
        CloseHandle(e->update_thread);
    }
    if (e->releases_thread) {
        WaitForSingleObject(e->releases_thread, INFINITE);
        CloseHandle(e->releases_thread);
    }

    for (int i = 0; i < DT_MAX_WORKER_SLOTS; ++i) {
        if (e->workers[i].thread) {
            WaitForSingleObject(e->workers[i].thread, INFINITE);
            CloseHandle(e->workers[i].thread);
        }
    }

    CloseHandle(e->shutdown_event);
    dt_http_abort_destroy(&e->releases_http_abort);
    dt_http_abort_destroy(&e->update_http_abort);
    dt_http_abort_destroy(&e->http_abort);
    dt_db_close(e->db);
    dt_proxy_pool_free(&e->proxy_pool);
    free(e->jobs);
    free(e->site_rules);
    free(e->format_probe.formats);
    DeleteCriticalSection(&e->lock);
    free(e);
}

DtSnapshot *dt_snapshot(DtEngine *e) {
    if (!e) return NULL;
    DtSnapshot *snap = (DtSnapshot *)calloc(1, sizeof(DtSnapshot));
    if (!snap) return NULL;

    EnterCriticalSection(&e->lock);
    snap->settings = e->settings;
    snap->tools = e->tools;
    snap->update = e->update;
    dt_speed_export(&e->speed, &snap->speed);
    snap->disk = e->disk;
    snap->proxy_test = e->proxy_test;
    snap->effective_bandwidth_limit_kbps =
        calc_speed_cap_kbps(&e->settings, &snap->schedule_limit_active);
    snap->format_probe.job_id = e->format_probe.job_id;
    snap->format_probe.state  = e->format_probe.state;
    snprintf(snap->format_probe.title, sizeof(snap->format_probe.title), "%s", e->format_probe.title);
    snprintf(snap->format_probe.error, sizeof(snap->format_probe.error), "%s", e->format_probe.error);
    if (e->format_probe.format_count > 0 && e->format_probe.formats) {
        size_t fbytes = e->format_probe.format_count * sizeof(DtFormatOption);
        snap->format_probe.formats = (DtFormatOption *)malloc(fbytes);
        if (snap->format_probe.formats) {
            memcpy(snap->format_probe.formats, e->format_probe.formats, fbytes);
            snap->format_probe.format_count = e->format_probe.format_count;
        }
    }
    snap->clipboard_captured_count = e->clipboard_captured_count;
    snap->post_action_triggered_count = e->post_action_triggered_count;
    snprintf(snap->last_post_action_msg, sizeof(snap->last_post_action_msg),
             "%s", e->last_post_action_msg);

    if (e->job_count > 0) {
        snap->jobs = (DtJobView *)malloc(e->job_count * sizeof(DtJobView));
        if (snap->jobs) {
            double active_speed_bps = 0.0;
            snap->job_count = e->job_count;
            for (size_t i = 0; i < e->job_count; ++i) {
                snap->jobs[i] = e->jobs[i].rec.view;
                switch (snap->jobs[i].state) {
                    case DT_JOB_QUEUED:            snap->counts.queued++; break;
                    case DT_JOB_RESOLVING:
                    case DT_JOB_DOWNLOADING:
                    case DT_JOB_MUXING:
                        snap->counts.active++;
                        if (snap->jobs[i].state == DT_JOB_DOWNLOADING && snap->jobs[i].speed_bps > 0.0) {
                            active_speed_bps += snap->jobs[i].speed_bps;
                        }
                        break;
                    case DT_JOB_AWAITING_PLAYLIST: snap->counts.awaiting_playlist++; break;
                    case DT_JOB_PAUSED:            snap->counts.paused++; break;
                    case DT_JOB_COMPLETED:         snap->counts.completed++; break;
                    case DT_JOB_FAILED:            snap->counts.failed++; break;
                    case DT_JOB_SKIPPED:           snap->counts.skipped++; break;
                    case DT_JOB_CANCELLED:         snap->counts.cancelled++; break;
                }
            }
            snap->counts.total = (int32_t)snap->job_count;
            if (snap->speed.current_bps < 1.0 && active_speed_bps > 0.0) {
                snap->speed.current_bps = active_speed_bps;
            }
        }
    }

    if (e->site_rule_count > 0) {
        snap->site_rules = (DtSiteRule *)malloc(e->site_rule_count * sizeof(DtSiteRule));
        if (snap->site_rules) {
            snap->site_rule_count = e->site_rule_count;
            memcpy(snap->site_rules, e->site_rules, e->site_rule_count * sizeof(DtSiteRule));
        }
    }

    if (e->proxy_pool.count > 0) {
        snap->proxy_pool = (DtProxyPoolEntry *)malloc(e->proxy_pool.count * sizeof(DtProxyPoolEntry));
        if (snap->proxy_pool) {
            snap->proxy_pool_count = e->proxy_pool.count;
            memcpy(snap->proxy_pool, e->proxy_pool.entries,
                   e->proxy_pool.count * sizeof(DtProxyPoolEntry));
        }
    }
    LeaveCriticalSection(&e->lock);

    return snap;
}

void dt_snapshot_free(DtSnapshot *snap) {
    if (!snap) return;
    free(snap->jobs);
    free(snap->site_rules);
    free(snap->proxy_pool);
    free(snap->format_probe.formats);
    free(snap);
}

static DtBatchIntakeResult add_urls_internal(DtEngine *e,
                                             const char *text,
                                             DtPreset preset_override,
                                             bool media_only) {
    DtBatchIntakeResult res = {0};
    if (!e || !text || !text[0]) return res;

    DtExtractedUrls ext = dt_extract_urls_from_text(text);
    res.urls_found = (int32_t)ext.count + ext.duplicates_in_batch;
    res.duplicates_skipped += ext.duplicates_in_batch;

    EnterCriticalSection(&e->lock);
    int64_t now = (int64_t)time(NULL);
    dt_db_begin(e->db);

    for (size_t i = 0; i < ext.count; ++i) {
        const char *norm = ext.urls[i];
        if (media_only && !dt_is_media_url(norm)) {
            res.invalid_ignored++;
            continue;
        }

        bool dup_active = false;
        bool dup_archive = false;
        dt_db_active_url_exists(e->db, norm, &dup_active);
        dt_db_archive_contains(e->db, NULL, NULL, norm, &dup_archive);

        if (dup_active || dup_archive) {
            res.duplicates_skipped++;
            continue;
        }

        DtJobRecord rec = {0};
        snprintf(rec.view.url, sizeof(rec.view.url), "%s", norm);
        snprintf(rec.norm_url, sizeof(rec.norm_url), "%s", norm);
        snprintf(rec.view.title, sizeof(rec.view.title), "%s", norm);
        dt_normalize_site_name(NULL, norm, rec.view.site_name, sizeof(rec.view.site_name));

        rec.view.state = DT_JOB_QUEUED;
        rec.view.preset = preset_override;
        rec.view.playlist_mode = e->settings.default_playlist_mode;
        rec.view.eta_seconds = -1;
        rec.view.created_at = now;

        if (dt_detect_playlist_url(norm)) {
            res.playlists_detected++;
        }

        if (dt_db_insert_job(e->db, &rec)) {
            push_job(e, &rec);
            res.added++;
        }
    }

    dt_db_commit(e->db);

    if (res.added > 0) {
        WakeAllConditionVariable(&e->sched_cv);
    }
    LeaveCriticalSection(&e->lock);

    dt_free_extracted_urls(&ext);
    return res;
}

DtBatchIntakeResult dt_add_urls(DtEngine *e,
                                const char *text,
                                DtPreset preset_override) {
    return add_urls_internal(e, text, preset_override, false);
}

DtBatchIntakeResult dt_add_url_file(DtEngine *e,
                                            const char *utf8_file_path,
                                            DtPreset preset_override) {
    DtBatchIntakeResult res = {0};
    if (!e || !utf8_file_path) return res;

    char *buf = NULL;
    size_t len = 0;
    if (!win_slurp_file(utf8_file_path, &buf, &len)) {
        return res;
    }
    res = dt_add_urls(e, buf, preset_override);
    free(buf);
    return res;
}

static bool stop_or_set_job_state(DtEngine *e, int64_t job_id, DtJobState target) {
    DtRuntimeJob *rj = find_job(e, job_id);
    if (!rj) return false;

    if (rj->active_slot >= 0) {
        DtWorkerSlot *ws = &e->workers[rj->active_slot];
        ws->cancel_target_state = target;
        InterlockedExchange(&ws->cancel_flag, 1);
        return true;
    }

    if (rj->rec.view.state == DT_JOB_QUEUED ||
        rj->rec.view.state == DT_JOB_PAUSED ||
        rj->rec.view.state == DT_JOB_AWAITING_PLAYLIST) {
        rj->rec.view.state = target;
        rj->rec.view.speed_bps = 0.0;
        rj->rec.view.eta_seconds = -1;
        dt_db_update_job_state(e->db, job_id, target, rj->rec.view.error_kind,
                               rj->rec.view.error_summary, rj->rec.view.last_log,
                               rj->rec.view.output_path, rj->rec.view.retry_count,
                               rj->rec.view.completed_at);
        return true;
    }
    return false;
}

bool dt_pause_job(DtEngine *e, int64_t job_id) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    bool ok = stop_or_set_job_state(e, job_id, DT_JOB_PAUSED);
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_resume_job(DtEngine *e, int64_t job_id) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    DtRuntimeJob *rj = find_job(e, job_id);
    bool ok = false;
    if (rj && (rj->rec.view.state == DT_JOB_PAUSED ||
               rj->rec.view.state == DT_JOB_FAILED ||
               rj->rec.view.state == DT_JOB_CANCELLED)) {
        rj->rec.view.state = DT_JOB_QUEUED;
        rj->rec.view.error_kind = DT_ERR_NONE;
        rj->rec.view.error_summary[0] = '\0';
        rj->next_retry_at = 0;
        dt_db_update_job_state(e->db, job_id, DT_JOB_QUEUED, DT_ERR_NONE, "",
                               rj->rec.view.last_log, rj->rec.view.output_path,
                               rj->rec.view.retry_count, 0);
        WakeAllConditionVariable(&e->sched_cv);
        ok = true;
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_cancel_job(DtEngine *e, int64_t job_id) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    bool ok = stop_or_set_job_state(e, job_id, DT_JOB_CANCELLED);
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_retry_job(DtEngine *e, int64_t job_id) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    DtRuntimeJob *rj = find_job(e, job_id);
    bool ok = false;
    if (rj && rj->active_slot < 0 && !is_job_running(rj->rec.view.state)) {
        if (rj->rec.view.state == DT_JOB_SKIPPED) {
            rj->bypass_archive = true;
        }
        rj->rec.view.state = DT_JOB_QUEUED;
        rj->rec.view.error_kind = DT_ERR_NONE;
        rj->rec.view.error_summary[0] = '\0';
        rj->rec.view.retry_count = 0;
        rj->next_retry_at = 0;
        dt_db_update_job_state(e->db, job_id, DT_JOB_QUEUED, DT_ERR_NONE, "",
                               rj->rec.view.last_log, rj->rec.view.output_path, 0, 0);
        WakeAllConditionVariable(&e->sched_cv);
        ok = true;
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_remove_job(DtEngine *e, int64_t job_id) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    bool ok = false;
    for (size_t i = 0; i < e->job_count; ++i) {
        if (e->jobs[i].rec.view.id == job_id) {
            if (e->jobs[i].active_slot >= 0) {
                ok = false;
                break;
            }
            dt_db_delete_job(e->db, job_id);
            if (i + 1 < e->job_count) {
                memmove(&e->jobs[i], &e->jobs[i + 1],
                        (e->job_count - i - 1) * sizeof(DtRuntimeJob));
            }
            e->job_count--;
            ok = true;
            break;
        }
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_bump_job(DtEngine *e, int64_t job_id) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    int32_t top_p = 0;
    for (size_t i = 0; i < e->job_count; ++i) {
        if (e->jobs[i].rec.view.priority > top_p) {
            top_p = e->jobs[i].rec.view.priority;
        }
    }
    DtRuntimeJob *rj = find_job(e, job_id);
    bool ok = false;
    if (rj) {
        rj->rec.view.priority = top_p + 1;
        dt_db_update_job_priority(e->db, job_id, rj->rec.view.priority);
        WakeAllConditionVariable(&e->sched_cv);
        ok = true;
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_set_job_format(DtEngine *e, int64_t job_id, const char *format_id) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    DtRuntimeJob *rj = find_job(e, job_id);
    bool ok = false;
    if (rj) {
        snprintf(rj->rec.view.format_id, sizeof(rj->rec.view.format_id),
                 "%s", format_id ? format_id : "");
        dt_db_update_job_format_id(e->db, job_id, rj->rec.view.format_id);
        ok = true;
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

typedef struct DtFormatTaskArg {
    DtEngine       *engine;
    int64_t         job_id;
    char            bin_dir[DT_MAX_PATH];
    char            url[DT_MAX_URL];
    DtEffectiveOpts opts;
} DtFormatTaskArg;

static DWORD WINAPI format_probe_thread(LPVOID param) {
    DtFormatTaskArg *arg = (DtFormatTaskArg *)param;
    DtEngine *e = arg->engine;

    char title[DT_MAX_TITLE] = {0};
    char err[DT_MAX_ERR] = {0};
    DtFormatOption *opts = NULL;
    size_t count = 0;

    bool ok = ytdlp_list_formats(arg->bin_dir, arg->url, &arg->opts, &e->shutting_down,
                                     title, sizeof(title), &opts, &count, err, sizeof(err));

    EnterCriticalSection(&e->lock);
    if (e->format_probe.job_id == arg->job_id) {
        free(e->format_probe.formats);
        e->format_probe.formats = opts;
        e->format_probe.format_count = count;
        if (ok) {
            e->format_probe.state = DT_FMT_PROBE_READY;
            if (title[0]) snprintf(e->format_probe.title, sizeof(e->format_probe.title), "%s", title);
            e->format_probe.error[0] = '\0';
        } else {
            e->format_probe.state = DT_FMT_PROBE_ERROR;
            snprintf(e->format_probe.error, sizeof(e->format_probe.error),
                     "%s", err[0] ? err : "Failed to load formats");
        }
    } else {
        free(opts);
    }
    InterlockedExchange(&e->format_thread_running, 0);
    LeaveCriticalSection(&e->lock);

    free(arg);
    return 0;
}

void dt_fetch_formats(DtEngine *e, int64_t job_id) {
    if (!e || job_id <= 0) return;

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->format_thread_running, 1, 0) != 0) {
        LeaveCriticalSection(&e->lock);
        return;
    }
    HANDLE prev = e->format_thread;
    e->format_thread = NULL;
    LeaveCriticalSection(&e->lock);

    if (prev) {
        WaitForSingleObject(prev, INFINITE);
        CloseHandle(prev);
    }

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) {
        InterlockedExchange(&e->format_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }

    DtRuntimeJob *rj = find_job(e, job_id);
    if (!rj) {
        InterlockedExchange(&e->format_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }

    DtFormatTaskArg *arg = (DtFormatTaskArg *)calloc(1, sizeof(DtFormatTaskArg));
    if (!arg) {
        InterlockedExchange(&e->format_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }
    arg->engine = e;
    arg->job_id = job_id;
    snprintf(arg->bin_dir, sizeof(arg->bin_dir), "%s", e->bin_dir);
    snprintf(arg->url, sizeof(arg->url), "%s", rj->rec.view.url);
    build_job_opts(e, &e->settings, rj->rec.view.site_name,
                               rj->rec.view.preset, &arg->opts);

    free(e->format_probe.formats);
    memset(&e->format_probe, 0, sizeof(e->format_probe));
    e->format_probe.job_id = job_id;
    e->format_probe.state  = DT_FMT_PROBE_LOADING;
    snprintf(e->format_probe.title, sizeof(e->format_probe.title),
             "%s", rj->rec.view.title[0] ? rj->rec.view.title : rj->rec.view.url);

    e->format_thread = CreateThread(NULL, 0, format_probe_thread, arg, 0, NULL);
    if (!e->format_thread) {
        free(arg);
        e->format_probe.state = DT_FMT_PROBE_ERROR;
        snprintf(e->format_probe.error, sizeof(e->format_probe.error), "Failed to spawn format probe thread");
        InterlockedExchange(&e->format_thread_running, 0);
    }
    LeaveCriticalSection(&e->lock);
}

bool dt_resolve_playlist(DtEngine *e, int64_t job_id, bool expand) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    DtRuntimeJob *rj = find_job(e, job_id);
    bool ok = false;
    if (rj && rj->rec.view.state == DT_JOB_AWAITING_PLAYLIST) {
        DtPlaylistMode mode = expand ? DT_PLAYLIST_EXPAND : DT_PLAYLIST_SINGLE;
        rj->rec.view.playlist_mode = mode;
        rj->rec.view.state = DT_JOB_QUEUED;
        dt_db_update_job_playlist_mode(e->db, job_id, mode);
        dt_db_update_job_state(e->db, job_id, DT_JOB_QUEUED, DT_ERR_NONE, "",
                               rj->rec.view.last_log, rj->rec.view.output_path,
                               rj->rec.view.retry_count, 0);
        WakeAllConditionVariable(&e->sched_cv);
        ok = true;
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

void dt_pause_all(DtEngine *e) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    for (size_t i = 0; i < e->job_count; ++i) {
        DtJobState st = e->jobs[i].rec.view.state;
        if (st == DT_JOB_QUEUED || is_job_running(st)) {
            stop_or_set_job_state(e, e->jobs[i].rec.view.id, DT_JOB_PAUSED);
        }
    }
    LeaveCriticalSection(&e->lock);
}

void dt_resume_all(DtEngine *e) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    bool any = false;
    for (size_t i = 0; i < e->job_count; ++i) {
        DtRuntimeJob *rj = &e->jobs[i];
        if (rj->rec.view.state == DT_JOB_PAUSED) {
            rj->rec.view.state = DT_JOB_QUEUED;
            rj->next_retry_at = 0;
            dt_db_update_job_state(e->db, rj->rec.view.id, DT_JOB_QUEUED,
                                   rj->rec.view.error_kind, rj->rec.view.error_summary,
                                   rj->rec.view.last_log, rj->rec.view.output_path,
                                   rj->rec.view.retry_count, 0);
            any = true;
        }
    }
    if (any) WakeAllConditionVariable(&e->sched_cv);
    LeaveCriticalSection(&e->lock);
}

void dt_retry_failed(DtEngine *e) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    bool any = false;
    for (size_t i = 0; i < e->job_count; ++i) {
        DtRuntimeJob *rj = &e->jobs[i];
        if (rj->rec.view.state == DT_JOB_FAILED) {
            rj->rec.view.state = DT_JOB_QUEUED;
            rj->rec.view.error_kind = DT_ERR_NONE;
            rj->rec.view.error_summary[0] = '\0';
            rj->rec.view.retry_count = 0;
            rj->next_retry_at = 0;
            dt_db_update_job_state(e->db, rj->rec.view.id, DT_JOB_QUEUED, DT_ERR_NONE, "",
                                   rj->rec.view.last_log, rj->rec.view.output_path, 0, 0);
            any = true;
        }
    }
    if (any) WakeAllConditionVariable(&e->sched_cv);
    LeaveCriticalSection(&e->lock);
}

void dt_clear_done(DtEngine *e) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    db_prune_done_jobs(e->db);
    size_t write_idx = 0;
    for (size_t i = 0; i < e->job_count; ++i) {
        DtJobState st = e->jobs[i].rec.view.state;
        if (st == DT_JOB_COMPLETED || st == DT_JOB_SKIPPED || st == DT_JOB_CANCELLED) {
            continue;
        }
        if (write_idx != i) {
            e->jobs[write_idx] = e->jobs[i];
        }
        write_idx++;
    }
    e->job_count = write_idx;
    LeaveCriticalSection(&e->lock);
}

size_t dt_copy_failed(DtEngine *e, char *out_buf, size_t out_cap) {
    if (!e) return 0;
    if (out_buf && out_cap > 0) out_buf[0] = '\0';

    size_t count = 0;
    size_t pos = 0;

    EnterCriticalSection(&e->lock);
    for (size_t i = 0; i < e->job_count; ++i) {
        if (e->jobs[i].rec.view.state == DT_JOB_FAILED) {
            const char *u = e->jobs[i].rec.view.url;
            size_t ulen = strlen(u);
            if (out_buf && out_cap > 0) {
                size_t need = (count > 0 ? 1 : 0) + ulen + 1;
                if (pos + need <= out_cap) {
                    if (count > 0) out_buf[pos++] = '\n';
                    memcpy(out_buf + pos, u, ulen);
                    pos += ulen;
                    out_buf[pos] = '\0';
                }
            }
            count++;
        }
    }
    LeaveCriticalSection(&e->lock);
    return count;
}

size_t dt_export_urls(DtEngine *e, int filter_mode, const char *utf8_file_path) {
    if (!e || !utf8_file_path || !utf8_file_path[0]) return 0;

    EnterCriticalSection(&e->lock);
    size_t cap = e->job_count * (DT_MAX_URL + 2) + 16;
    char *buf = (char *)malloc(cap);
    size_t pos = 0;
    size_t count = 0;
    if (buf) {
        for (size_t i = 0; i < e->job_count; ++i) {
            DtJobState st = e->jobs[i].rec.view.state;
            bool match = false;
            if (filter_mode == 0) match = true;
            else if (filter_mode == 1) match = (st == DT_JOB_QUEUED || st == DT_JOB_PAUSED ||
                                                st == DT_JOB_AWAITING_PLAYLIST || is_job_running(st));
            else if (filter_mode == 2) match = (st == DT_JOB_FAILED);
            else if (filter_mode == 3) match = (st == DT_JOB_COMPLETED || st == DT_JOB_SKIPPED || st == DT_JOB_CANCELLED);
            if (!match) continue;

            const char *u = e->jobs[i].rec.view.url;
            size_t ulen = strlen(u);
            if (pos + ulen + 2 < cap) {
                memcpy(buf + pos, u, ulen);
                pos += ulen;
                buf[pos++] = '\n';
                count++;
            }
        }
        buf[pos] = '\0';
    }
    LeaveCriticalSection(&e->lock);

    if (!buf) return 0;
    wchar_t *wpath = dt_utf8_to_wide(utf8_file_path);
    FILE *fp = wpath ? _wfopen(wpath, L"wb") : NULL;
    free(wpath);
    if (!fp) {
        free(buf);
        return 0;
    }
    if (pos > 0) fwrite(buf, 1, pos, fp);
    fclose(fp);
    free(buf);
    return count;
}

bool dt_save_settings(DtEngine *e, const DtSettings *settings) {
    if (!e || !settings) return false;
    DtSettings clamped = *settings;
    if (clamped.max_concurrent_global < 1) clamped.max_concurrent_global = 1;
    if (clamped.max_concurrent_global > DT_MAX_WORKER_SLOTS) clamped.max_concurrent_global = DT_MAX_WORKER_SLOTS;
    if (clamped.max_concurrent_per_site < 1) clamped.max_concurrent_per_site = 1;
    if (clamped.max_concurrent_per_site > DT_MAX_WORKER_SLOTS) clamped.max_concurrent_per_site = DT_MAX_WORKER_SLOTS;
    if (clamped.max_retries < 0) clamped.max_retries = 0;
    if (clamped.max_retries > 10) clamped.max_retries = 10;
    if (clamped.quick_limit_kbps < 100) clamped.quick_limit_kbps = 100;
    if (clamped.schedule_limit_kbps < 100) clamped.schedule_limit_kbps = 100;
    if (clamped.schedule_start_hour < 0) clamped.schedule_start_hour = 0;
    if (clamped.schedule_start_hour > 23) clamped.schedule_start_hour = 23;
    if (clamped.schedule_end_hour < 0) clamped.schedule_end_hour = 0;
    if (clamped.schedule_end_hour > 23) clamped.schedule_end_hour = 23;
    if (!clamped.downloads_dir[0]) {
        snprintf(clamped.downloads_dir, sizeof(clamped.downloads_dir), "%s", e->downloads_dir);
    }

    win_mkdirs(clamped.downloads_dir);

    EnterCriticalSection(&e->lock);
    bool ok = dt_db_save_settings(e->db, &clamped);
    if (ok) {
        bool prev_cw = e->settings.clipboard_watcher_enabled;
        e->settings = clamped;
        if (clamped.clipboard_watcher_enabled != prev_cw) {
            dt_clipboard_watcher_set_enabled(&e->clipboard, clamped.clipboard_watcher_enabled);
        }
        check_disk_space(e);
        WakeAllConditionVariable(&e->sched_cv);
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_toggle_speed_cap(DtEngine *e) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    e->settings.quick_limit_active = !e->settings.quick_limit_active;
    if (e->settings.quick_limit_kbps < 100) e->settings.quick_limit_kbps = 5000;
    bool ok = dt_db_save_settings(e->db, &e->settings);
    LeaveCriticalSection(&e->lock);
    return ok;
}

size_t dt_query_history(DtEngine *e, const char *search_utf8, DtArchiveEntry **out_entries) {
    if (out_entries) *out_entries = NULL;
    if (!e || !out_entries) return 0;
    size_t count = 0;
    EnterCriticalSection(&e->lock);
    dt_db_archive_query(e->db, search_utf8, out_entries, &count);
    LeaveCriticalSection(&e->lock);
    return count;
}

void dt_free_history(DtArchiveEntry *entries) {
    free(entries);
}

bool dt_delete_history(DtEngine *e, int64_t archive_id) {
    if (!e || archive_id <= 0) return false;
    EnterCriticalSection(&e->lock);
    bool ok = dt_db_archive_delete(e->db, archive_id);
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_clear_history(DtEngine *e) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    bool ok = dt_db_archive_clear(e->db);
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_save_site_rule(DtEngine *e, const DtSiteRule *rule) {
    if (!e || !rule || !rule->site_name[0]) return false;

    EnterCriticalSection(&e->lock);
    bool ok = dt_db_upsert_site_rule(e->db, rule);
    if (ok) {
        free(e->site_rules);
        e->site_rules = NULL;
        e->site_rule_count = 0;
        dt_db_load_site_rules(e->db, &e->site_rules, &e->site_rule_count);
        WakeAllConditionVariable(&e->sched_cv);
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_delete_site_rule(DtEngine *e, const char *site_name) {
    if (!e || !site_name || !site_name[0]) return false;

    EnterCriticalSection(&e->lock);
    bool ok = dt_db_delete_site_rule(e->db, site_name);
    if (ok) {
        free(e->site_rules);
        e->site_rules = NULL;
        e->site_rule_count = 0;
        dt_db_load_site_rules(e->db, &e->site_rules, &e->site_rule_count);
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

static void spawn_proxy_test(DtEngine *e, bool test_pool,
                                   const char *proxy_url,
                                   const char *proxy_user,
                                   const char *proxy_pass) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->proxy_thread_running, 1, 0) != 0) {
        LeaveCriticalSection(&e->lock);
        return;
    }
    HANDLE prev = e->proxy_thread;
    e->proxy_thread = NULL;
    LeaveCriticalSection(&e->lock);

    if (prev) {
        WaitForSingleObject(prev, INFINITE);
        CloseHandle(prev);
    }

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) {
        InterlockedExchange(&e->proxy_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }

    DtProxyTaskArg *arg = (DtProxyTaskArg *)calloc(1, sizeof(DtProxyTaskArg));
    if (!arg) {
        InterlockedExchange(&e->proxy_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }
    arg->engine = e;
    arg->test_pool = test_pool;
    if (proxy_url) snprintf(arg->url, sizeof(arg->url), "%s", proxy_url);
    if (proxy_user) snprintf(arg->user, sizeof(arg->user), "%s", proxy_user);
    if (proxy_pass) snprintf(arg->pass, sizeof(arg->pass), "%s", proxy_pass);

    e->proxy_test.state = DT_PROXY_TEST_RUNNING;
    e->proxy_test.latency_ms = -1;
    snprintf(e->proxy_test.message, sizeof(e->proxy_test.message),
             test_pool ? "Testing proxy pool..." : "Testing proxy...");

    e->proxy_thread = CreateThread(NULL, 0, proxy_test_thread, arg, 0, NULL);
    if (!e->proxy_thread) {
        free(arg);
        InterlockedExchange(&e->proxy_thread_running, 0);
        e->proxy_test.state = DT_PROXY_TEST_FAILED;
        snprintf(e->proxy_test.message, sizeof(e->proxy_test.message), "Failed to spawn test thread");
    }
    LeaveCriticalSection(&e->lock);
}

void dt_test_proxy(DtEngine *e,
                                const char *proxy_url,
                                const char *proxy_user,
                                const char *proxy_pass) {
    spawn_proxy_test(e, false, proxy_url, proxy_user, proxy_pass);
}

int64_t dt_pool_add(DtEngine *e,
                                 const char *proxy_url,
                                 const char *proxy_user,
                                 const char *proxy_pass) {
    if (!e || !proxy_url || !proxy_url[0]) return 0;

    DtProxyPoolEntry entry = {0};
    snprintf(entry.url, sizeof(entry.url), "%s", proxy_url);
    if (proxy_user) snprintf(entry.user, sizeof(entry.user), "%s", proxy_user);
    if (proxy_pass) snprintf(entry.pass, sizeof(entry.pass), "%s", proxy_pass);
    entry.enabled = true;
    entry.healthy = true;
    entry.last_latency_ms = -1;

    EnterCriticalSection(&e->lock);
    int64_t id = 0;
    if (dt_db_insert_proxy_pool_entry(e->db, &entry) &&
        dt_proxy_pool_append(&e->proxy_pool, &entry)) {
        id = entry.id;
        WakeAllConditionVariable(&e->sched_cv);
    }
    LeaveCriticalSection(&e->lock);
    return id;
}

bool dt_pool_remove(DtEngine *e, int64_t entry_id) {
    if (!e || entry_id <= 0) return false;
    EnterCriticalSection(&e->lock);
    bool ok = dt_db_delete_proxy_pool_entry(e->db, entry_id) &&
              dt_proxy_pool_remove(&e->proxy_pool, entry_id);
    LeaveCriticalSection(&e->lock);
    return ok;
}

bool dt_pool_toggle(DtEngine *e, int64_t entry_id, bool enabled) {
    if (!e || entry_id <= 0) return false;
    EnterCriticalSection(&e->lock);
    bool ok = dt_proxy_pool_set_enabled(&e->proxy_pool, entry_id, enabled);
    if (ok) {
        for (size_t i = 0; i < e->proxy_pool.count; ++i) {
            if (e->proxy_pool.entries[i].id == entry_id) {
                dt_db_update_proxy_pool_entry(e->db, &e->proxy_pool.entries[i]);
                break;
            }
        }
        WakeAllConditionVariable(&e->sched_cv);
    }
    LeaveCriticalSection(&e->lock);
    return ok;
}

void dt_pool_test_all(DtEngine *e) {
    spawn_proxy_test(e, true, NULL, NULL, NULL);
}

bool dt_set_clip_watch(DtEngine *e, bool enabled) {
    if (!e) return false;
    EnterCriticalSection(&e->lock);
    e->settings.clipboard_watcher_enabled = enabled;
    dt_clipboard_watcher_set_enabled(&e->clipboard, enabled);
    bool ok = dt_db_save_settings(e->db, &e->settings);
    LeaveCriticalSection(&e->lock);
    return ok;
}

void dt_install_tools(DtEngine *e) {
    spawn_tools_job(e, DT_TOOLS_TASK_ENSURE);
}

void dt_update_ytdlp(DtEngine *e) {
    spawn_tools_job(e, DT_TOOLS_TASK_UPDATE);
}

void dt_check_update(DtEngine *e) {
    spawn_update_task(e, false, true);
}

void dt_download_update(DtEngine *e) {
    spawn_update_task(e, true, true);
}

void dt_cancel_update(DtEngine *e) {
    if (!e) return;
    InterlockedExchange(&e->update_cancel_flag, 1);
    dt_http_abort_trigger(&e->update_http_abort);
}

void dt_fetch_releases(DtEngine *e) {
    if (!e) return;
    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->releases_thread_running, 1, 0) != 0) {
        LeaveCriticalSection(&e->lock);
        return;
    }
    HANDLE prev = e->releases_thread;
    e->releases_thread = NULL;
    LeaveCriticalSection(&e->lock);

    if (prev) {
        WaitForSingleObject(prev, INFINITE);
        CloseHandle(prev);
    }

    EnterCriticalSection(&e->lock);
    if (InterlockedCompareExchange(&e->shutting_down, 0, 0) != 0) {
        InterlockedExchange(&e->releases_thread_running, 0);
        LeaveCriticalSection(&e->lock);
        return;
    }
    dt_http_abort_reset(&e->releases_http_abort);
    e->update.releases_loading = true;
    e->update.releases_error[0] = '\0';
    e->releases_thread = CreateThread(NULL, 0, releases_worker_thread, e, 0, NULL);
    if (!e->releases_thread) {
        InterlockedExchange(&e->releases_thread_running, 0);
        e->update.releases_loading = false;
        snprintf(e->update.releases_error, sizeof(e->update.releases_error),
                 "Failed to start release fetch thread");
    }
    LeaveCriticalSection(&e->lock);
}

size_t dt_query_releases(DtEngine *e, DtReleaseNote **out_notes) {
    if (out_notes) *out_notes = NULL;
    if (!e || !out_notes) return 0;
    size_t count = 0;
    EnterCriticalSection(&e->lock);
    dt_db_load_releases(e->db, out_notes, &count);
    LeaveCriticalSection(&e->lock);
    return count;
}

void dt_free_releases(DtReleaseNote *notes) {
    free(notes);
}

bool dt_get_whats_new(DtEngine *e, bool force_show, DtReleaseNote *out_note) {
    if (!e || !out_note) return false;
    memset(out_note, 0, sizeof(*out_note));

    EnterCriticalSection(&e->lock);
    char last_ver[DT_MAX_VERSION] = { 0 };
    dt_db_meta_get(e->db, "last_seen_version", last_ver, sizeof(last_ver));
    bool should_show = force_show ||
                       (last_ver[0] != '\0' && dt_semver_cmp(DT_APP_VERSION, last_ver) != 0);
    dt_db_meta_set(e->db, "last_seen_version", DT_APP_VERSION);

    if (should_show) {
        char pend_ver[DT_MAX_VERSION] = { 0 };
        dt_db_meta_get(e->db, "pending_update_version", pend_ver, sizeof(pend_ver));
        if (pend_ver[0] && dt_semver_cmp(pend_ver, DT_APP_VERSION) == 0) {
            snprintf(out_note->version, sizeof(out_note->version), "%s", pend_ver);
            snprintf(out_note->tag, sizeof(out_note->tag), "v%s", pend_ver);
            dt_db_meta_get(e->db, "pending_update_title", out_note->title, sizeof(out_note->title));
            dt_db_meta_get(e->db, "pending_update_date", out_note->published_at, sizeof(out_note->published_at));
            dt_db_meta_get(e->db, "pending_update_body", out_note->body, sizeof(out_note->body));
            dt_db_meta_get(e->db, "pending_update_url", out_note->html_url, sizeof(out_note->html_url));
            dt_db_meta_set(e->db, "pending_update_version", "");
        } else if (!dt_db_find_release_by_version(e->db, DT_APP_VERSION, out_note)) {
            dt_fill_builtin_whats_new(out_note);
        }
        if (!out_note->body[0]) {
            dt_fill_builtin_whats_new(out_note);
        }
    }
    LeaveCriticalSection(&e->lock);
    return should_show;
}

bool dt_open_url(const char *url_utf8) {
    return win_open_url(url_utf8);
}

bool dt_open_file(const char *utf8_path) {
    return win_open_file(utf8_path);
}

bool dt_open_folder(const char *utf8_path) {
    return win_show_in_explorer(utf8_path);
}

const char *dt_state_str(DtJobState state) {
    switch (state) {
        case DT_JOB_QUEUED:            return "Queued";
        case DT_JOB_RESOLVING:         return "Resolving";
        case DT_JOB_AWAITING_PLAYLIST: return "Playlist?";
        case DT_JOB_DOWNLOADING:       return "Downloading";
        case DT_JOB_MUXING:            return "Muxing";
        case DT_JOB_PAUSED:            return "Paused";
        case DT_JOB_COMPLETED:         return "Completed";
        case DT_JOB_FAILED:            return "Failed";
        case DT_JOB_SKIPPED:           return "Skipped";
        case DT_JOB_CANCELLED:         return "Cancelled";
        default:                       return "Unknown";
    }
}

const char *dt_error_str(DtErrorKind kind) {
    switch (kind) {
        case DT_ERR_NONE:            return "None";
        case DT_ERR_GEO_BLOCKED:     return "Geo-Blocked";
        case DT_ERR_AUTH_REQUIRED:   return "Auth Required";
        case DT_ERR_RATE_LIMITED:    return "Rate Limited";
        case DT_ERR_UNAVAILABLE:     return "Unavailable";
        case DT_ERR_UNSUPPORTED_URL: return "Unsupported URL";
        case DT_ERR_NETWORK:         return "Network Error";
        case DT_ERR_DISK_FULL:       return "Disk Full";
        case DT_ERR_TOOL_MISSING:    return "Tool Missing";
        case DT_ERR_UNKNOWN:
        default:                     return "Error";
    }
}

const char *dt_preset_str(DtPreset preset) {
    switch (preset) {
        case DT_PRESET_INHERIT:    return "Inherit";
        case DT_PRESET_BEST:       return "Best Available";
        case DT_PRESET_1080P_MP4:  return "1080p MP4";
        case DT_PRESET_720P_MP4:   return "720p MP4";
        case DT_PRESET_AUDIO_MP3:  return "Audio MP3";
        case DT_PRESET_AUDIO_OPUS: return "Audio Opus";
        default:                   return "Best Available";
    }
}

const char *dt_post_action_str(DtPostBatchAction action) {
    switch (action) {
        case DT_POST_ACTION_SOUND:    return "Play Sound";
        case DT_POST_ACTION_TOAST:    return "Notification";
        case DT_POST_ACTION_SLEEP:    return "Sleep PC";
        case DT_POST_ACTION_SHUTDOWN: return "Shutdown PC";
        case DT_POST_ACTION_NONE:
        default:                      return "None";
    }
}

void dt_fmt_bytes(uint64_t bytes, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    static const char *const k_units[] = { "B", "KB", "MB", "GB", "TB" };
    double val = (double)bytes;
    int u = 0;
    while (val >= 1024.0 && u < 4) {
        val /= 1024.0;
        u++;
    }
    if (u == 0) {
        snprintf(out_buf, out_cap, "%llu B", (unsigned long long)bytes);
    } else {
        snprintf(out_buf, out_cap, "%.1f %s", val, k_units[u]);
    }
}

void dt_fmt_speed(double bps, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    if (bps <= 0.5) {
        snprintf(out_buf, out_cap, "0 B/s");
        return;
    }
    static const char *const k_units[] = { "B/s", "KB/s", "MB/s", "GB/s" };
    double val = bps;
    int u = 0;
    while (val >= 1024.0 && u < 3) {
        val /= 1024.0;
        u++;
    }
    snprintf(out_buf, out_cap, "%.1f %s", val, k_units[u]);
}

void dt_fmt_eta(int32_t eta_seconds, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    if (eta_seconds < 0) {
        snprintf(out_buf, out_cap, "--:--");
        return;
    }
    int32_t h = eta_seconds / 3600;
    int32_t m = (eta_seconds % 3600) / 60;
    int32_t s = eta_seconds % 60;
    if (h > 0) {
        snprintf(out_buf, out_cap, "%d:%02d:%02d", h, m, s);
    } else {
        snprintf(out_buf, out_cap, "%02d:%02d", m, s);
    }
}
