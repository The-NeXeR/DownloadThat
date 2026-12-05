#ifndef APP_UPDATER_H
#define APP_UPDATER_H

#include "download_engine.h"
#include <stdbool.h>
#include <stddef.h>

int  dt_semver_cmp(const char *a, const char *b);
bool dt_extract_sha256(const char *text, char out_hex[65]);
void dt_clean_release_body(const char *raw_body, char *out_buf, size_t out_cap);
bool dt_parse_github_release_json(const char *json, DtReleaseNote *out_note);
bool dt_parse_github_releases_array(const char *json, DtReleaseNote **out_notes, size_t *out_count);
bool dt_verify_staged_exe(const char *path_utf8, const char *expected_sha256, char *err_buf, size_t err_cap);
bool dt_swap_exe_files(const char *current_exe, const char *staged_exe, const char *backup_exe, char *err_buf, size_t err_cap);
void dt_fill_builtin_whats_new(DtReleaseNote *out_note);

#endif
