#include "app_updater.h"
#include "windows_platform.h"

#include <cJSON.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool contains_icase(const char *hay, size_t hay_len, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0 || hay_len < nlen) return false;
    for (size_t i = 0; i <= hay_len - nlen; ++i) {
        size_t j = 0;
        while (j < nlen &&
               tolower((unsigned char)hay[i + j]) == tolower((unsigned char)needle[j])) {
            ++j;
        }
        if (j == nlen) return true;
    }
    return false;
}

static bool is_hex_ch(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

static bool find_hex64_in_span(const char *span, size_t len, char out_hex[65]) {
    size_t i = 0;
    while (i < len) {
        if (!is_hex_ch(span[i])) {
            ++i;
            continue;
        }
        size_t start = i;
        while (i < len && is_hex_ch(span[i])) {
            ++i;
        }
        if (i - start == 64) {
            bool left_ok = (start == 0 || !isalnum((unsigned char)span[start - 1]));
            bool right_ok = (i == len || !isalnum((unsigned char)span[i]));
            if (left_ok && right_ok) {
                for (size_t k = 0; k < 64; ++k) {
                    out_hex[k] = (char)tolower((unsigned char)span[start + k]);
                }
                out_hex[64] = '\0';
                return true;
            }
        }
    }
    return false;
}

typedef struct DtSemver {
    int  major;
    int  minor;
    int  patch;
    char pre[64];
} DtSemver;

static void parse_semver(const char *s, DtSemver *out) {
    memset(out, 0, sizeof(*out));
    if (!s) return;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == 'v' || *s == 'V') ++s;

    int parts[3] = { 0, 0, 0 };
    for (int idx = 0; idx < 3 && *s >= '0' && *s <= '9'; ++idx) {
        long val = 0;
        while (*s >= '0' && *s <= '9') {
            val = val * 10 + (*s - '0');
            if (val > 999999) val = 999999;
            ++s;
        }
        parts[idx] = (int)val;
        if (*s == '.') ++s;
        else break;
    }
    out->major = parts[0];
    out->minor = parts[1];
    out->patch = parts[2];

    if (*s == '-') {
        ++s;
        size_t pos = 0;
        while (*s && *s != '+' && *s != ' ' && pos + 1 < sizeof(out->pre)) {
            out->pre[pos++] = *s++;
        }
        out->pre[pos] = '\0';
    }
}

int dt_semver_cmp(const char *a, const char *b) {
    DtSemver va, vb;
    parse_semver(a, &va);
    parse_semver(b, &vb);
    if (va.major != vb.major) return va.major < vb.major ? -1 : 1;
    if (va.minor != vb.minor) return va.minor < vb.minor ? -1 : 1;
    if (va.patch != vb.patch) return va.patch < vb.patch ? -1 : 1;

    bool a_pre = (va.pre[0] != '\0');
    bool b_pre = (vb.pre[0] != '\0');
    if (!a_pre && !b_pre) return 0;
    if (!a_pre && b_pre) return 1;
    if (a_pre && !b_pre) return -1;
    int c = strcmp(va.pre, vb.pre);
    return (c < 0) ? -1 : (c > 0 ? 1 : 0);
}

bool dt_extract_sha256(const char *text, char out_hex[65]) {
    if (out_hex) out_hex[0] = '\0';
    if (!text || !out_hex) return false;

    int best_score = -1;
    char best_hex[65] = { 0 };

    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char cand[65];
        if (find_hex64_in_span(p, len, cand)) {
            int score = 0;
            if (contains_icase(p, len, "sha256") || contains_icase(p, len, "sha-256")) {
                score += 2;
            }
            if (contains_icase(p, len, "downloadthat.exe")) {
                score += 1;
            }
            if (score > best_score) {
                best_score = score;
                memcpy(best_hex, cand, 65);
            }
        }
        if (!nl) break;
        p = nl + 1;
    }

    if (best_score >= 0) {
        memcpy(out_hex, best_hex, 65);
        return true;
    }
    return false;
}

void dt_clean_release_body(const char *raw_body, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    out_buf[0] = '\0';
    if (!raw_body || !raw_body[0]) return;

    size_t pos = 0;
    bool prev_blank = true;
    bool in_fence = false;
    size_t fence_start_pos = 0;

    const char *p = raw_body;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && p[len - 1] == '\r') {
            --len;
        }
        size_t tlen = len;
        while (tlen > 0 && (p[tlen - 1] == ' ' || p[tlen - 1] == '\t')) {
            --tlen;
        }

        char dummy[65];
        bool is_sha_line = contains_icase(p, tlen, "sha256") ||
                           contains_icase(p, tlen, "sha-256") ||
                           contains_icase(p, tlen, "checksum") ||
                           find_hex64_in_span(p, tlen, dummy);

        if (!is_sha_line) {
            bool is_fence = (tlen >= 3 && p[0] == '`' && p[1] == '`' && p[2] == '`');
            if (is_fence) {
                if (!in_fence) {
                    in_fence = true;
                    fence_start_pos = pos;
                } else {
                    in_fence = false;
                    if (pos == fence_start_pos) {
                        if (!nl) break;
                        p = nl + 1;
                        continue;
                    }
                    if (!nl) break;
                    p = nl + 1;
                    continue;
                }
            } else if (tlen == 0) {
                if (!prev_blank && pos + 1 < out_cap) {
                    out_buf[pos++] = '\n';
                    prev_blank = true;
                }
            } else {
                size_t copy_len = tlen;
                if (pos + copy_len + 2 >= out_cap) {
                    copy_len = (out_cap - 2 > pos) ? (out_cap - 2 - pos) : 0;
                }
                if (copy_len > 0) {
                    memcpy(out_buf + pos, p, copy_len);
                    pos += copy_len;
                    out_buf[pos++] = '\n';
                    prev_blank = false;
                }
            }
        }

        if (!nl) break;
        p = nl + 1;
    }

    while (pos > 0 && (out_buf[pos - 1] == '\n' || out_buf[pos - 1] == ' ' || out_buf[pos - 1] == '\t')) {
        --pos;
    }
    out_buf[pos] = '\0';
}

static void extract_release_date(const char *published_at, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    out_buf[0] = '\0';
    if (!published_at || !published_at[0]) return;
    size_t len = strlen(published_at);
    if (len >= 10 && published_at[4] == '-' && published_at[7] == '-') {
        snprintf(out_buf, out_cap, "%.10s", published_at);
    } else {
        snprintf(out_buf, out_cap, "%s", published_at);
    }
}

static bool parse_release_obj(const cJSON *obj, DtReleaseNote *out_note) {
    if (!cJSON_IsObject(obj) || !out_note) return false;
    const cJSON *draft = cJSON_GetObjectItemCaseSensitive(obj, "draft");
    if (cJSON_IsBool(draft) && cJSON_IsTrue(draft)) return false;

    const cJSON *tag = cJSON_GetObjectItemCaseSensitive(obj, "tag_name");
    if (!cJSON_IsString(tag) || !tag->valuestring || !tag->valuestring[0]) return false;

    memset(out_note, 0, sizeof(*out_note));
    snprintf(out_note->tag, sizeof(out_note->tag), "%s", tag->valuestring);
    const char *ver_src = tag->valuestring;
    if (ver_src[0] == 'v' || ver_src[0] == 'V') ++ver_src;
    snprintf(out_note->version, sizeof(out_note->version), "%s", ver_src);

    const cJSON *name = cJSON_GetObjectItemCaseSensitive(obj, "name");
    if (cJSON_IsString(name) && name->valuestring && name->valuestring[0]) {
        snprintf(out_note->title, sizeof(out_note->title), "%s", name->valuestring);
    } else {
        snprintf(out_note->title, sizeof(out_note->title), "%s", out_note->tag);
    }

    const cJSON *pub = cJSON_GetObjectItemCaseSensitive(obj, "published_at");
    if (cJSON_IsString(pub) && pub->valuestring) {
        extract_release_date(pub->valuestring, out_note->published_at, sizeof(out_note->published_at));
    }

    const cJSON *html = cJSON_GetObjectItemCaseSensitive(obj, "html_url");
    if (cJSON_IsString(html) && html->valuestring) {
        snprintf(out_note->html_url, sizeof(out_note->html_url), "%s", html->valuestring);
    }

    const cJSON *body = cJSON_GetObjectItemCaseSensitive(obj, "body");
    if (cJSON_IsString(body) && body->valuestring) {
        dt_extract_sha256(body->valuestring, out_note->sha256);
        dt_clean_release_body(body->valuestring, out_note->body, sizeof(out_note->body));
    }

    const cJSON *assets = cJSON_GetObjectItemCaseSensitive(obj, "assets");
    if (cJSON_IsArray(assets)) {
        const cJSON *fallback_exe = NULL;
        const cJSON *item = NULL;
        cJSON_ArrayForEach(item, assets) {
            const cJSON *aname = cJSON_GetObjectItemCaseSensitive(item, "name");
            const cJSON *aurl = cJSON_GetObjectItemCaseSensitive(item, "browser_download_url");
            if (!cJSON_IsString(aname) || !cJSON_IsString(aurl) || !aurl->valuestring) continue;
            if (contains_icase(aname->valuestring, strlen(aname->valuestring), "downloadthat.exe")) {
                snprintf(out_note->asset_url, sizeof(out_note->asset_url), "%s", aurl->valuestring);
                fallback_exe = item;
                break;
            }
            size_t nlen = strlen(aname->valuestring);
            if (!fallback_exe && nlen > 4 &&
                contains_icase(aname->valuestring + nlen - 4, 4, ".exe")) {
                fallback_exe = item;
                snprintf(out_note->asset_url, sizeof(out_note->asset_url), "%s", aurl->valuestring);
            }
        }
        (void)fallback_exe;
    }

    return true;
}

bool dt_parse_github_release_json(const char *json, DtReleaseNote *out_note) {
    if (!json || !out_note) return false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    bool ok = parse_release_obj(root, out_note);
    cJSON_Delete(root);
    return ok;
}

bool dt_parse_github_releases_array(const char *json, DtReleaseNote **out_notes, size_t *out_count) {
    if (out_notes) *out_notes = NULL;
    if (out_count) *out_count = 0;
    if (!json || !out_notes || !out_count) return false;

    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsArray(root)) {
        if (root) cJSON_Delete(root);
        return false;
    }

    int arr_n = cJSON_GetArraySize(root);
    if (arr_n <= 0) {
        cJSON_Delete(root);
        return true;
    }

    size_t max_n = (size_t)arr_n;
    if (max_n > 20) max_n = 20;
    DtReleaseNote *notes = (DtReleaseNote *)calloc(max_n, sizeof(DtReleaseNote));
    if (!notes) {
        cJSON_Delete(root);
        return false;
    }

    size_t count = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, root) {
        if (count >= max_n) break;
        if (parse_release_obj(item, &notes[count])) {
            count++;
        }
    }
    cJSON_Delete(root);

    *out_notes = notes;
    *out_count = count;
    return true;
}

bool dt_verify_staged_exe(const char *path_utf8, const char *expected_sha256, char *err_buf, size_t err_cap) {
    if (!path_utf8 || !path_utf8[0]) return false;

    wchar_t *wpath = dt_utf8_to_wide(path_utf8);
    if (!wpath) return false;

    HANDLE h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(wpath);
    if (h == INVALID_HANDLE_VALUE) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Staged update file not found");
        return false;
    }

    LARGE_INTEGER fsz = { 0 };
    uint8_t dos[64] = { 0 };
    DWORD nread = 0;
    bool pe_ok = false;

    if (GetFileSizeEx(h, &fsz) && fsz.QuadPart >= 68 &&
        ReadFile(h, dos, sizeof(dos), &nread, NULL) && nread == sizeof(dos) &&
        dos[0] == 'M' && dos[1] == 'Z') {
        uint32_t pe_off = (uint32_t)dos[0x3C] |
                          ((uint32_t)dos[0x3D] << 8) |
                          ((uint32_t)dos[0x3E] << 16) |
                          ((uint32_t)dos[0x3F] << 24);
        if (pe_off >= 0x40 && (int64_t)pe_off <= fsz.QuadPart - 4) {
            LARGE_INTEGER off = { 0 };
            off.QuadPart = (LONGLONG)pe_off;
            uint8_t sig[4] = { 0 };
            DWORD sig_read = 0;
            if (SetFilePointerEx(h, off, NULL, FILE_BEGIN) &&
                ReadFile(h, sig, sizeof(sig), &sig_read, NULL) && sig_read == 4 &&
                sig[0] == 'P' && sig[1] == 'E' && sig[2] == 0 && sig[3] == 0) {
                pe_ok = true;
            }
        }
    }
    CloseHandle(h);

    if (!pe_ok) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Downloaded file is not a valid Windows executable");
        return false;
    }

    if (expected_sha256 && expected_sha256[0]) {
        char actual[65] = { 0 };
        if (!dt_sha256_file(path_utf8, actual, err_buf, err_cap)) {
            return false;
        }
        if (_stricmp(actual, expected_sha256) != 0) {
            if (err_buf && err_cap) {
                snprintf(err_buf, err_cap, "Checksum mismatch on downloaded update");
            }
            return false;
        }
    }

    return true;
}

bool dt_swap_exe_files(const char *current_exe, const char *staged_exe, const char *backup_exe, char *err_buf, size_t err_cap) {
    if (!current_exe || !staged_exe || !backup_exe) return false;
    if (!dt_win32_move_replace(current_exe, backup_exe)) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Failed to move existing executable out of the way");
        return false;
    }
    if (!dt_win32_move_replace(staged_exe, current_exe)) {
        (void)dt_win32_move_replace(backup_exe, current_exe);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Failed to move new executable into place");
        return false;
    }
    return true;
}

void dt_fill_builtin_whats_new(DtReleaseNote *out_note) {
    if (!out_note) return;
    memset(out_note, 0, sizeof(*out_note));
    snprintf(out_note->version, sizeof(out_note->version), "%s", DT_APP_VERSION);
    snprintf(out_note->tag, sizeof(out_note->tag), "v%s", DT_APP_VERSION);
    snprintf(out_note->title, sizeof(out_note->title), "DownloadThat v%s", DT_APP_VERSION);
    snprintf(out_note->published_at, sizeof(out_note->published_at), "2026-12-05");
    snprintf(out_note->html_url, sizeof(out_note->html_url),
             "https://github.com/%s/releases/tag/v%s", DT_GITHUB_REPO, DT_APP_VERSION);
    snprintf(out_note->body, sizeof(out_note->body),
             "### What's New\n"
             "- Built-in Auto-Updater: checks GitHub Releases automatically and shows an update pill at the bottom-left when a new version is available.\n"
             "- One-Click In-Place Update: downloads, verifies PE integrity and SHA-256 checksum, replaces the executable cleanly without leaving duplicate EXEs, and relaunches automatically.\n"
             "- Post-Update What's New Window: highlights new features and fixes immediately after updating.\n"
             "- Patch Notes & Release History: browse all previous releases and changelogs directly from Settings.");
}
