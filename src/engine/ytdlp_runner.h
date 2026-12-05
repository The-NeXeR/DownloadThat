#ifndef YTDLP_RUNNER_H
#define YTDLP_RUNNER_H

#include "download_engine.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <windows.h>

typedef struct DtEffectiveOpts {
    DtPreset     preset;
    char         format_id[64];
    char         proxy_arg[DT_MAX_URL + DT_MAX_PROXY_USER + DT_MAX_PROXY_PASS + 16];
    int64_t      pool_proxy_id;
    DtCookieMode cookie_mode;
    char         cookie_value[DT_MAX_COOKIE_VAL];
    uint32_t     rate_limit_kbps;
    bool         embed_metadata;
    bool         download_subs;
    char         sub_langs[DT_MAX_SUB_LANGS];
    bool         sponsorblock_remove;
} DtEffectiveOpts;

void build_proxy_uri(const char *url,
                               const char *user,
                               const char *pass,
                               char *out,
                               size_t cap);

void merge_job_opts(const DtSettings *settings,
                               const DtSiteRule *rule,
                               DtPreset job_preset,
                               DtEffectiveOpts *out_opts);

typedef struct DtPlaylistEntry {
    char url[DT_MAX_URL];
    char title[DT_MAX_TITLE];
    char id[128];
} DtPlaylistEntry;

typedef struct DtResolvedMeta {
    bool             is_playlist;
    char             extractor_key[64];
    char             site_name[DT_MAX_SITE];
    char             id[128];
    char             title[DT_MAX_TITLE];
    DtPlaylistEntry *entries;
    size_t           entry_count;
} DtResolvedMeta;

void free_meta(DtResolvedMeta *meta);

bool parse_ytdlp_meta(const char *json_str,
                              const char *fallback_url,
                              DtResolvedMeta *out_meta);

bool ytdlp_fetch_meta(const char *bin_dir,
                               const char *url,
                               const DtEffectiveOpts *opts,
                               volatile LONG *cancel_flag,
                               DtResolvedMeta *out_meta,
                               DtErrorKind *out_err_kind,
                               char *out_err_summary,
                               size_t err_cap);

bool parse_ytdlp_formats(const char *json_str,
                                 char *out_title,
                                 size_t title_cap,
                                 DtFormatOption **out_formats,
                                 size_t *out_count);

bool ytdlp_list_formats(const char *bin_dir,
                            const char *url,
                            const DtEffectiveOpts *opts,
                            volatile LONG *cancel_flag,
                            char *out_title,
                            size_t title_cap,
                            DtFormatOption **out_formats,
                            size_t *out_count,
                            char *out_err,
                            size_t err_cap);

typedef struct DtArgVec {
    char **argv;
    int    argc;
} DtArgVec;

bool ytdlp_make_dl_args(const char *bin_dir,
                                  const char *downloads_dir,
                                  const char *site_name,
                                  const char *playlist_subfolder,
                                  const char *url,
                                  DtPlaylistMode playlist_mode,
                                  const DtEffectiveOpts *opts,
                                  DtArgVec *out_args);
void free_arg_vec(DtArgVec *args);

typedef enum DtLineKind {
    DT_LINE_OTHER = 0,
    DT_LINE_PROGRESS,
    DT_LINE_POSTPROCESS,
    DT_LINE_FINAL_PATH
} DtLineKind;

typedef struct DtParsedLine {
    DtLineKind kind;
    char       status[32];
    char       postprocessor[64];
    uint64_t   downloaded_bytes;
    uint64_t   total_bytes;
    double     speed_bps;
    int32_t    eta_seconds;
    int32_t    fragment_index;
    int32_t    fragment_count;
    char       final_path[DT_MAX_PATH];
} DtParsedLine;

DtLineKind ytdlp_parse_output(const char *line, DtParsedLine *out);

void ytdlp_classify_err(const char *stderr_text,
                             DtErrorKind *out_kind,
                             char *out_summary,
                             size_t summary_cap);

#endif
