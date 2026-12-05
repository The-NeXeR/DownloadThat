#include "ytdlp_runner.h"
#include "url_parser.h"
#include "windows_platform.h"

#include <cJSON.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int find_substr_ci(const char *hay, const char *needle) {
    if (!hay || !needle) return 0;
    size_t nlen = strlen(needle);
    if (nlen == 0) return 1;
    for (; *hay; ++hay) {
        size_t i = 0;
        while (i < nlen && hay[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

void build_proxy_uri(const char *url,
                               const char *user,
                               const char *pass,
                               char *out,
                               size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!url || url[0] == '\0') return;

    const char *sep = strstr(url, "://");
    if (!user || user[0] == '\0' || !sep || strchr(sep + 3, '@') != NULL) {
        snprintf(out, cap, "%s", url);
        return;
    }

    size_t scheme_len = (size_t)((sep + 3) - url);
    if (pass && pass[0]) {
        snprintf(out, cap, "%.*s%s:%s@%s",
                 (int)scheme_len, url, user, pass, sep + 3);
    } else {
        snprintf(out, cap, "%.*s%s@%s",
                 (int)scheme_len, url, user, sep + 3);
    }
}

void merge_job_opts(const DtSettings *settings,
                               const DtSiteRule *rule,
                               DtPreset job_preset,
                               DtEffectiveOpts *out_opts) {
    memset(out_opts, 0, sizeof(*out_opts));
    if (!settings) return;

    if (job_preset != DT_PRESET_INHERIT) {
        out_opts->preset = job_preset;
    } else if (rule && rule->preset != DT_PRESET_INHERIT) {
        out_opts->preset = rule->preset;
    } else {
        out_opts->preset = settings->default_preset;
    }
    if (out_opts->preset == DT_PRESET_INHERIT) {
        out_opts->preset = DT_PRESET_BEST;
    }

    if (rule && rule->proxy_mode == DT_PROXY_DIRECT) {
        out_opts->proxy_arg[0] = '\0';
    } else if (rule && rule->proxy_mode == DT_PROXY_CUSTOM) {
        build_proxy_uri(rule->proxy_url, rule->proxy_user, rule->proxy_pass,
                                  out_opts->proxy_arg, sizeof(out_opts->proxy_arg));
    } else if (settings->proxy_url[0]) {
        build_proxy_uri(settings->proxy_url, settings->proxy_user, settings->proxy_pass,
                                  out_opts->proxy_arg, sizeof(out_opts->proxy_arg));
    }

    if (rule && rule->cookie_mode != DT_COOKIE_INHERIT) {
        out_opts->cookie_mode = rule->cookie_mode;
        snprintf(out_opts->cookie_value, sizeof(out_opts->cookie_value), "%s", rule->cookie_value);
    } else {
        out_opts->cookie_mode = settings->cookie_mode;
        snprintf(out_opts->cookie_value, sizeof(out_opts->cookie_value), "%s", settings->cookie_value);
    }

    out_opts->embed_metadata = settings->embed_metadata;
    out_opts->download_subs = settings->download_subs;
    snprintf(out_opts->sub_langs, sizeof(out_opts->sub_langs), "%s",
             settings->sub_langs[0] ? settings->sub_langs : "en");
    out_opts->sponsorblock_remove = settings->sponsorblock_remove;
}

void free_meta(DtResolvedMeta *meta) {
    if (!meta) return;
    free(meta->entries);
    memset(meta, 0, sizeof(*meta));
}

static void json_get_str(const cJSON *obj, const char *key, char *out, size_t cap) {
    if (!obj || !out || cap == 0) return;
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(item) && item->valuestring) {
        snprintf(out, cap, "%s", item->valuestring);
    }
}

bool parse_ytdlp_meta(const char *json_str,
                              const char *fallback_url,
                              DtResolvedMeta *out_meta) {
    if (!json_str || !out_meta) return false;
    memset(out_meta, 0, sizeof(*out_meta));

    cJSON *root = cJSON_Parse(json_str);
    if (!root) return false;

    json_get_str(root, "extractor_key", out_meta->extractor_key, sizeof(out_meta->extractor_key));
    if (!out_meta->extractor_key[0]) {
        json_get_str(root, "extractor", out_meta->extractor_key, sizeof(out_meta->extractor_key));
    }
    json_get_str(root, "id", out_meta->id, sizeof(out_meta->id));
    json_get_str(root, "title", out_meta->title, sizeof(out_meta->title));

    char type_str[32] = {0};
    json_get_str(root, "_type", type_str, sizeof(type_str));
    const cJSON *entries = cJSON_GetObjectItemCaseSensitive(root, "entries");

    if (strcmp(type_str, "playlist") == 0 && cJSON_IsArray(entries)) {
        int n = cJSON_GetArraySize(entries);
        if (n > 0) {
            out_meta->is_playlist = true;
            out_meta->entries = (DtPlaylistEntry *)calloc((size_t)n, sizeof(DtPlaylistEntry));
            if (out_meta->entries) {
                for (int i = 0; i < n; ++i) {
                    const cJSON *e = cJSON_GetArrayItem(entries, i);
                    if (!cJSON_IsObject(e)) continue;
                    DtPlaylistEntry *dst = &out_meta->entries[out_meta->entry_count];
                    json_get_str(e, "webpage_url", dst->url, sizeof(dst->url));
                    if (!dst->url[0]) json_get_str(e, "url", dst->url, sizeof(dst->url));
                    if (!dst->url[0]) continue;
                    json_get_str(e, "title", dst->title, sizeof(dst->title));
                    json_get_str(e, "id", dst->id, sizeof(dst->id));
                    out_meta->entry_count++;
                }
            }
        }
    }

    dt_normalize_site_name(out_meta->extractor_key, fallback_url,
                           out_meta->site_name, sizeof(out_meta->site_name));
    cJSON_Delete(root);
    return true;
}

static bool push_arg(DtArgVec *v, const char *s) {
    char **next = (char **)realloc(v->argv, (size_t)(v->argc + 1) * sizeof(char *));
    if (!next) return false;
    v->argv = next;
    v->argv[v->argc] = _strdup(s ? s : "");
    if (!v->argv[v->argc]) return false;
    v->argc++;
    return true;
}

static void push_auth_args(DtArgVec *v, const char *bin_dir, const DtEffectiveOpts *opts) {
    char deno_path[DT_MAX_PATH];
    snprintf(deno_path, sizeof(deno_path), "%s\\deno.exe", bin_dir);
    if (dt_win32_file_exists(deno_path)) {
        char js_arg[DT_MAX_PATH + 16];
        snprintf(js_arg, sizeof(js_arg), "deno:%s", deno_path);
        push_arg(v, "--js-runtimes");
        push_arg(v, js_arg);
    }

    if (opts && opts->proxy_arg[0]) {
        push_arg(v, "--proxy");
        push_arg(v, opts->proxy_arg);
    }
    if (opts && opts->cookie_mode == DT_COOKIE_FILE && opts->cookie_value[0]) {
        push_arg(v, "--cookies");
        push_arg(v, opts->cookie_value);
    } else if (opts && opts->cookie_mode == DT_COOKIE_BROWSER && opts->cookie_value[0]) {
        push_arg(v, "--cookies-from-browser");
        push_arg(v, opts->cookie_value);
    }
}

bool ytdlp_fetch_meta(const char *bin_dir,
                               const char *url,
                               const DtEffectiveOpts *opts,
                               volatile LONG *cancel_flag,
                               DtResolvedMeta *out_meta,
                               DtErrorKind *out_err_kind,
                               char *out_err_summary,
                               size_t err_cap) {
    if (out_err_kind) *out_err_kind = DT_ERR_NONE;
    if (out_err_summary && err_cap) out_err_summary[0] = '\0';

    char ytdlp_path[DT_MAX_PATH];
    snprintf(ytdlp_path, sizeof(ytdlp_path), "%s\\yt-dlp.exe", bin_dir);
    if (!dt_win32_file_exists(ytdlp_path)) {
        if (out_err_kind) *out_err_kind = DT_ERR_TOOL_MISSING;
        if (out_err_summary && err_cap) snprintf(out_err_summary, err_cap, "yt-dlp.exe is missing");
        return false;
    }

    DtArgVec args = {0};
    push_arg(&args, ytdlp_path);
    push_arg(&args, "--dump-single-json");
    push_arg(&args, "--no-download");
    push_arg(&args, "--flat-playlist");
    push_arg(&args, "--no-warnings");
    push_arg(&args, "--no-colors");
    push_arg(&args, "--encoding");
    push_arg(&args, "utf-8");
    push_auth_args(&args, bin_dir, opts);
    push_arg(&args, url);

    DtProc proc;
    char start_err[256] = {0};
    if (!dt_proc_start((const char *const *)args.argv, args.argc, bin_dir,
                       &proc, start_err, sizeof(start_err))) {
        free_arg_vec(&args);
        if (out_err_kind) *out_err_kind = DT_ERR_UNKNOWN;
        if (out_err_summary && err_cap) snprintf(out_err_summary, err_cap, "%s", start_err);
        return false;
    }
    free_arg_vec(&args);

    char *json_buf = NULL;
    size_t json_len = 0;
    bool read_ok = dt_proc_read_stdout_all(&proc, &json_buf, &json_len, 16ULL * 1024ULL * 1024ULL, cancel_flag);

    if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
        dt_proc_kill(&proc);
    }

    DWORD exit_code = 1;
    char stderr_tail[DT_PROC_STDERR_CAP] = {0};
    dt_proc_wait_and_close(&proc, &exit_code, stderr_tail, sizeof(stderr_tail));

    if (!read_ok || exit_code != 0 || !json_buf || json_len == 0) {
        free(json_buf);
        DtErrorKind ek = DT_ERR_UNKNOWN;
        char summary[DT_MAX_ERR] = {0};
        ytdlp_classify_err(stderr_tail, &ek, summary, sizeof(summary));
        if (out_err_kind) *out_err_kind = ek;
        if (out_err_summary && err_cap) snprintf(out_err_summary, err_cap, "%s", summary);
        return false;
    }

    bool ok = parse_ytdlp_meta(json_buf, url, out_meta);
    free(json_buf);
    if (!ok) {
        if (out_err_kind) *out_err_kind = DT_ERR_UNKNOWN;
        if (out_err_summary && err_cap) snprintf(out_err_summary, err_cap, "Failed to parse metadata JSON");
        return false;
    }
    return true;
}

typedef struct DtFmtSortKey {
    DtFormatOption opt;
    int            height;
} DtFmtSortKey;

static int cmp_formats(const void *a, const void *b) {
    const DtFormatOption *fa = (const DtFormatOption *)a;
    const DtFormatOption *fb = (const DtFormatOption *)b;
    int ga = (fa->has_video && fa->has_audio) ? 2 : (fa->has_video ? 1 : 0);
    int gb = (fb->has_video && fb->has_audio) ? 2 : (fb->has_video ? 1 : 0);
    if (ga != gb) return (gb > ga) ? 1 : -1;

    int ha = 0, hb = 0;
    const char *xa = strchr(fa->resolution, 'x');
    const char *xb = strchr(fb->resolution, 'x');
    if (xa) ha = atoi(xa + 1);
    if (xb) hb = atoi(xb + 1);
    if (ha != hb) return (hb > ha) ? 1 : -1;
    if (fa->fps != fb->fps) return (fb->fps > fa->fps) ? 1 : -1;
    if (fa->filesize != fb->filesize) return (fb->filesize > fa->filesize) ? 1 : -1;
    return strcmp(fa->format_id, fb->format_id);
}

bool parse_ytdlp_formats(const char *json_str,
                                 char *out_title,
                                 size_t title_cap,
                                 DtFormatOption **out_formats,
                                 size_t *out_count) {
    if (!json_str || !out_formats || !out_count) return false;
    *out_formats = NULL;
    *out_count = 0;
    if (out_title && title_cap > 0) out_title[0] = '\0';

    cJSON *root = cJSON_Parse(json_str);
    if (!root) return false;

    if (out_title && title_cap > 0) {
        json_get_str(root, "title", out_title, title_cap);
    }

    const cJSON *formats = cJSON_GetObjectItemCaseSensitive(root, "formats");
    if (!cJSON_IsArray(formats)) {
        cJSON_Delete(root);
        return false;
    }

    int arr_n = cJSON_GetArraySize(formats);
    if (arr_n <= 0) {
        cJSON_Delete(root);
        return true;
    }

    DtFormatOption *list = (DtFormatOption *)calloc((size_t)arr_n, sizeof(DtFormatOption));
    if (!list) {
        cJSON_Delete(root);
        return false;
    }

    size_t count = 0;
    for (int i = 0; i < arr_n; ++i) {
        const cJSON *f = cJSON_GetArrayItem(formats, i);
        if (!cJSON_IsObject(f)) continue;

        char fmt_id[64] = {0};
        char ext[16] = {0};
        char vcodec[32] = {0};
        char acodec[32] = {0};
        json_get_str(f, "format_id", fmt_id, sizeof(fmt_id));
        json_get_str(f, "ext", ext, sizeof(ext));
        json_get_str(f, "vcodec", vcodec, sizeof(vcodec));
        json_get_str(f, "acodec", acodec, sizeof(acodec));
        if (!fmt_id[0] || strcmp(ext, "mhtml") == 0) continue;

        bool has_v = (vcodec[0] && strcmp(vcodec, "none") != 0);
        bool has_a = (acodec[0] && strcmp(acodec, "none") != 0);
        if (!has_v && !has_a) continue;

        DtFormatOption *dst = &list[count++];
        snprintf(dst->format_id, sizeof(dst->format_id), "%s", fmt_id);
        snprintf(dst->ext, sizeof(dst->ext), "%s", ext);
        snprintf(dst->vcodec, sizeof(dst->vcodec), "%s", has_v ? vcodec : "none");
        snprintf(dst->acodec, sizeof(dst->acodec), "%s", has_a ? acodec : "none");
        dst->has_video = has_v;
        dst->has_audio = has_a;

        json_get_str(f, "resolution", dst->resolution, sizeof(dst->resolution));
        if (!dst->resolution[0]) {
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(f, "width");
            const cJSON *h = cJSON_GetObjectItemCaseSensitive(f, "height");
            if (cJSON_IsNumber(w) && cJSON_IsNumber(h) && w->valueint > 0 && h->valueint > 0) {
                snprintf(dst->resolution, sizeof(dst->resolution), "%dx%d", w->valueint, h->valueint);
            } else {
                snprintf(dst->resolution, sizeof(dst->resolution), "%s", has_v ? "video" : "audio only");
            }
        }
        json_get_str(f, "format_note", dst->note, sizeof(dst->note));

        const cJSON *fps = cJSON_GetObjectItemCaseSensitive(f, "fps");
        if (cJSON_IsNumber(fps) && fps->valuedouble > 0.0) {
            dst->fps = (int32_t)(fps->valuedouble + 0.5);
        }

        const cJSON *fs = cJSON_GetObjectItemCaseSensitive(f, "filesize");
        if (!cJSON_IsNumber(fs) || fs->valuedouble <= 0.0) {
            fs = cJSON_GetObjectItemCaseSensitive(f, "filesize_approx");
        }
        if (cJSON_IsNumber(fs) && fs->valuedouble > 0.0) {
            dst->filesize = (uint64_t)fs->valuedouble;
        }
    }

    cJSON_Delete(root);
    if (count > 1) {
        qsort(list, count, sizeof(DtFormatOption), cmp_formats);
    }
    *out_formats = list;
    *out_count = count;
    return true;
}

bool ytdlp_list_formats(const char *bin_dir,
                            const char *url,
                            const DtEffectiveOpts *opts,
                            volatile LONG *cancel_flag,
                            char *out_title,
                            size_t title_cap,
                            DtFormatOption **out_formats,
                            size_t *out_count,
                            char *out_err,
                            size_t err_cap) {
    if (out_formats) *out_formats = NULL;
    if (out_count) *out_count = 0;
    if (out_err && err_cap) out_err[0] = '\0';

    char ytdlp_path[DT_MAX_PATH];
    snprintf(ytdlp_path, sizeof(ytdlp_path), "%s\\yt-dlp.exe", bin_dir);
    if (!dt_win32_file_exists(ytdlp_path)) {
        if (out_err && err_cap) snprintf(out_err, err_cap, "yt-dlp.exe is missing");
        return false;
    }

    DtArgVec args = {0};
    push_arg(&args, ytdlp_path);
    push_arg(&args, "--dump-single-json");
    push_arg(&args, "--no-download");
    push_arg(&args, "--no-playlist");
    push_arg(&args, "--no-warnings");
    push_arg(&args, "--no-colors");
    push_arg(&args, "--encoding");
    push_arg(&args, "utf-8");
    push_auth_args(&args, bin_dir, opts);
    push_arg(&args, url);

    DtProc proc;
    char start_err[256] = {0};
    if (!dt_proc_start((const char *const *)args.argv, args.argc, bin_dir,
                       &proc, start_err, sizeof(start_err))) {
        free_arg_vec(&args);
        if (out_err && err_cap) snprintf(out_err, err_cap, "%s", start_err);
        return false;
    }
    free_arg_vec(&args);

    char *json_buf = NULL;
    size_t json_len = 0;
    bool read_ok = dt_proc_read_stdout_all(&proc, &json_buf, &json_len, 16ULL * 1024ULL * 1024ULL, cancel_flag);
    if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
        dt_proc_kill(&proc);
    }

    DWORD exit_code = 1;
    char stderr_tail[DT_PROC_STDERR_CAP] = {0};
    dt_proc_wait_and_close(&proc, &exit_code, stderr_tail, sizeof(stderr_tail));

    if (!read_ok || exit_code != 0 || !json_buf || json_len == 0) {
        free(json_buf);
        DtErrorKind ek = DT_ERR_UNKNOWN;
        ytdlp_classify_err(stderr_tail, &ek, out_err, err_cap);
        return false;
    }

    bool ok = parse_ytdlp_formats(json_buf, out_title, title_cap, out_formats, out_count);
    free(json_buf);
    if (!ok && out_err && err_cap) {
        snprintf(out_err, err_cap, "Failed to parse available formats");
    }
    return ok;
}

bool ytdlp_make_dl_args(const char *bin_dir,
                                  const char *downloads_dir,
                                  const char *site_name,
                                  const char *playlist_subfolder,
                                  const char *url,
                                  DtPlaylistMode playlist_mode,
                                  const DtEffectiveOpts *opts,
                                  DtArgVec *out_args) {
    memset(out_args, 0, sizeof(*out_args));

    char ytdlp_path[DT_MAX_PATH];
    snprintf(ytdlp_path, sizeof(ytdlp_path), "%s\\yt-dlp.exe", bin_dir);

    char esc_dl[DT_MAX_PATH * 2];
    char esc_site[DT_MAX_SITE * 2];
    char esc_pl[DT_MAX_TITLE * 2];
    dt_escape_percent(downloads_dir ? downloads_dir : ".", esc_dl, sizeof(esc_dl));
    dt_escape_percent((site_name && site_name[0]) ? site_name : "Other", esc_site, sizeof(esc_site));

    char out_tmpl[DT_MAX_PATH * 2];
    if (playlist_subfolder && playlist_subfolder[0]) {
        dt_escape_percent(playlist_subfolder, esc_pl, sizeof(esc_pl));
        snprintf(out_tmpl, sizeof(out_tmpl), "%s\\%s\\%s\\%%(title)s [%%(id)s].%%(ext)s",
                 esc_dl, esc_site, esc_pl);
    } else {
        snprintf(out_tmpl, sizeof(out_tmpl), "%s\\%s\\%%(title)s [%%(id)s].%%(ext)s",
                 esc_dl, esc_site);
    }

    push_arg(out_args, ytdlp_path);
    push_arg(out_args, "--no-quiet");
    push_arg(out_args, "--progress");
    push_arg(out_args, "--progress-delta");
    push_arg(out_args, "0.2");
    push_arg(out_args, "--newline");
    push_arg(out_args, "--no-colors");
    push_arg(out_args, "--encoding");
    push_arg(out_args, "utf-8");
    push_arg(out_args, "--windows-filenames");
    push_arg(out_args, "--trim-filenames");
    push_arg(out_args, "180");
    push_arg(out_args, "--continue");
    push_arg(out_args, "--no-overwrites");
    push_arg(out_args, "--ffmpeg-location");
    push_arg(out_args, bin_dir);
    push_arg(out_args, "-o");
    push_arg(out_args, out_tmpl);

    push_arg(out_args, "--progress-template");
    push_arg(out_args,
        "download:DT_PROG|%(progress.status)s|%(progress.downloaded_bytes)s|"
        "%(progress.total_bytes)s|%(progress.total_bytes_estimate)s|"
        "%(progress.speed)s|%(progress.eta)s|"
        "%(progress.fragment_index)s|%(progress.fragment_count)s");

    push_arg(out_args, "--progress-template");
    push_arg(out_args,
        "postprocess:DT_POST|%(progress.status)s|%(progress.postprocessor)s");

    push_arg(out_args, "--print");
    push_arg(out_args, "after_move:DT_FINAL|%(filepath)s");

    if (playlist_mode != DT_PLAYLIST_EXPAND) {
        push_arg(out_args, "--no-playlist");
    }

    if (opts && opts->rate_limit_kbps > 0) {
        char rate_str[32];
        snprintf(rate_str, sizeof(rate_str), "%uK", (unsigned)opts->rate_limit_kbps);
        push_arg(out_args, "--limit-rate");
        push_arg(out_args, rate_str);
    }

    if (opts && opts->format_id[0]) {
        push_arg(out_args, "-f");
        push_arg(out_args, opts->format_id);
    } else {
        DtPreset preset = opts ? opts->preset : DT_PRESET_BEST;
        switch (preset) {
            case DT_PRESET_1080P_MP4:
                push_arg(out_args, "-f");
                push_arg(out_args, "bv*[height<=1080][ext=mp4]+ba[ext=m4a]/bv*[height<=1080]+ba/b[height<=1080]/b");
                push_arg(out_args, "--merge-output-format");
                push_arg(out_args, "mp4");
                break;
            case DT_PRESET_720P_MP4:
                push_arg(out_args, "-f");
                push_arg(out_args, "bv*[height<=720][ext=mp4]+ba[ext=m4a]/bv*[height<=720]+ba/b[height<=720]/b");
                push_arg(out_args, "--merge-output-format");
                push_arg(out_args, "mp4");
                break;
            case DT_PRESET_AUDIO_MP3:
                push_arg(out_args, "-x");
                push_arg(out_args, "--audio-format");
                push_arg(out_args, "mp3");
                push_arg(out_args, "--audio-quality");
                push_arg(out_args, "0");
                break;
            case DT_PRESET_AUDIO_OPUS:
                push_arg(out_args, "-x");
                push_arg(out_args, "--audio-format");
                push_arg(out_args, "opus");
                break;
            case DT_PRESET_BEST:
            case DT_PRESET_INHERIT:
            default:
                push_arg(out_args, "-f");
                push_arg(out_args, "bv*+ba/b");
                break;
        }
    }

    if (opts && opts->embed_metadata) {
        push_arg(out_args, "--embed-metadata");
        push_arg(out_args, "--embed-thumbnail");
        push_arg(out_args, "--convert-thumbnails");
        push_arg(out_args, "jpg");
    }
    if (opts && opts->download_subs) {
        push_arg(out_args, "--write-subs");
        push_arg(out_args, "--sub-langs");
        push_arg(out_args, opts->sub_langs[0] ? opts->sub_langs : "en");
        push_arg(out_args, "--embed-subs");
    }
    if (opts && opts->sponsorblock_remove) {
        push_arg(out_args, "--sponsorblock-remove");
        push_arg(out_args, "sponsor");
    }

    push_auth_args(out_args, bin_dir, opts);
    push_arg(out_args, url);
    return true;
}

void free_arg_vec(DtArgVec *args) {
    if (!args) return;
    for (int i = 0; i < args->argc; ++i) {
        free(args->argv[i]);
    }
    free(args->argv);
    args->argv = NULL;
    args->argc = 0;
}

static uint64_t parse_u64(const char *s) {
    if (!s || s[0] == '\0' || strcmp(s, "NA") == 0 || strcmp(s, "None") == 0) return 0;
    double v = strtod(s, NULL);
    return (v > 0.0) ? (uint64_t)v : 0;
}

static double parse_f64(const char *s) {
    if (!s || s[0] == '\0' || strcmp(s, "NA") == 0 || strcmp(s, "None") == 0) return 0.0;
    double v = strtod(s, NULL);
    return (v > 0.0) ? v : 0.0;
}

static int32_t parse_eta(const char *s) {
    if (!s || s[0] == '\0' || strcmp(s, "NA") == 0 || strcmp(s, "None") == 0) return -1;
    double v = strtod(s, NULL);
    return (v >= 0.0) ? (int32_t)v : -1;
}

DtLineKind ytdlp_parse_output(const char *line, DtParsedLine *out) {
    if (!line || !out) return DT_LINE_OTHER;
    memset(out, 0, sizeof(*out));
    out->eta_seconds = -1;

    if (strncmp(line, "DT_PROG|", 8) == 0) {
        out->kind = DT_LINE_PROGRESS;
        char buf[1024];
        snprintf(buf, sizeof(buf), "%s", line + 8);

        char *fields[8] = {0};
        char *p = buf;
        for (int i = 0; i < 8; ++i) {
            fields[i] = p;
            char *bar = strchr(p, '|');
            if (bar) {
                *bar = '\0';
                p = bar + 1;
            } else {
                p = "";
            }
        }
        snprintf(out->status, sizeof(out->status), "%s", fields[0] ? fields[0] : "");
        out->downloaded_bytes = parse_u64(fields[1]);
        uint64_t total = parse_u64(fields[2]);
        uint64_t est = parse_u64(fields[3]);
        out->total_bytes = total > 0 ? total : est;
        out->speed_bps = parse_f64(fields[4]);
        out->eta_seconds = parse_eta(fields[5]);
        out->fragment_index = (int32_t)parse_u64(fields[6]);
        out->fragment_count = (int32_t)parse_u64(fields[7]);
        return DT_LINE_PROGRESS;
    }

    if (strncmp(line, "DT_POST|", 8) == 0) {
        out->kind = DT_LINE_POSTPROCESS;
        char buf[512];
        snprintf(buf, sizeof(buf), "%s", line + 8);
        char *bar = strchr(buf, '|');
        if (bar) {
            *bar = '\0';
            snprintf(out->status, sizeof(out->status), "%s", buf);
            snprintf(out->postprocessor, sizeof(out->postprocessor), "%s", bar + 1);
        } else {
            snprintf(out->status, sizeof(out->status), "%s", buf);
        }
        return DT_LINE_POSTPROCESS;
    }

    if (strncmp(line, "DT_FINAL|", 9) == 0) {
        out->kind = DT_LINE_FINAL_PATH;
        snprintf(out->final_path, sizeof(out->final_path), "%s", line + 9);
        return DT_LINE_FINAL_PATH;
    }

    return DT_LINE_OTHER;
}

void ytdlp_classify_err(const char *stderr_text,
                             DtErrorKind *out_kind,
                             char *out_summary,
                             size_t summary_cap) {
    DtErrorKind kind = DT_ERR_UNKNOWN;
    const char *msg = "Download failed (see log for details)";

    if (!stderr_text || stderr_text[0] == '\0') {
        if (out_kind) *out_kind = DT_ERR_UNKNOWN;
        if (out_summary && summary_cap) snprintf(out_summary, summary_cap, "%s", msg);
        return;
    }

    if (find_substr_ci(stderr_text, "not available in your country") ||
        find_substr_ci(stderr_text, "geo-restricted") ||
        find_substr_ci(stderr_text, "geo restricted")) {
        kind = DT_ERR_GEO_BLOCKED;
        msg = "Geo-blocked in your region (try configuring a proxy)";
    } else if (find_substr_ci(stderr_text, "HTTP Error 429") ||
               find_substr_ci(stderr_text, "Too Many Requests") ||
               find_substr_ci(stderr_text, "rate-limit")) {
        kind = DT_ERR_RATE_LIMITED;
        msg = "Rate-limited (HTTP 429) - lower per-site concurrency or use proxy";
    } else if (find_substr_ci(stderr_text, "Private video") ||
               find_substr_ci(stderr_text, "has been removed") ||
               find_substr_ci(stderr_text, "Video unavailable") ||
               find_substr_ci(stderr_text, "HTTP Error 404") ||
               find_substr_ci(stderr_text, "HTTP Error 410")) {
        kind = DT_ERR_UNAVAILABLE;
        msg = "Video is unavailable, private, or deleted";
    } else if (find_substr_ci(stderr_text, "Sign in to confirm") ||
               find_substr_ci(stderr_text, "login required") ||
               find_substr_ci(stderr_text, "authentication required") ||
               find_substr_ci(stderr_text, "members-only") ||
               find_substr_ci(stderr_text, "age-restricted") ||
               find_substr_ci(stderr_text, "Use --cookies") ||
               find_substr_ci(stderr_text, "HTTP Error 401") ||
               find_substr_ci(stderr_text, "HTTP Error 403")) {
        kind = DT_ERR_AUTH_REQUIRED;
        msg = "Authentication / cookies required for this video";
    } else if (find_substr_ci(stderr_text, "Unsupported URL")) {
        kind = DT_ERR_UNSUPPORTED_URL;
        msg = "Unsupported URL (no matching yt-dlp extractor)";
    } else if (find_substr_ci(stderr_text, "No space left on device") ||
               find_substr_ci(stderr_text, "There is not enough space on the disk")) {
        kind = DT_ERR_DISK_FULL;
        msg = "Not enough disk space";
    } else if (find_substr_ci(stderr_text, "timed out") ||
               find_substr_ci(stderr_text, "Unable to download webpage") ||
               find_substr_ci(stderr_text, "Connection reset") ||
               find_substr_ci(stderr_text, "Temporary failure in name resolution") ||
               find_substr_ci(stderr_text, "ProxyError") ||
               find_substr_ci(stderr_text, "SOCKS") ||
               find_substr_ci(stderr_text, "SSL")) {
        kind = DT_ERR_NETWORK;
        msg = "Network or proxy connection error";
    }

    if (out_kind) *out_kind = kind;
    if (out_summary && summary_cap) {
        char redacted[DT_MAX_ERR];
        dt_redact_credentials(msg, redacted, sizeof(redacted));
        snprintf(out_summary, summary_cap, "%s", redacted);
    }
}
