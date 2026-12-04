#include "url_parser.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int dt_strnicmp_ascii(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        unsigned char ca = (unsigned char)tolower((unsigned char)a[i]);
        unsigned char cb = (unsigned char)tolower((unsigned char)b[i]);
        if (ca != cb) return (int)ca - (int)cb;
        if (ca == 0) return 0;
    }
    return 0;
}

static int dt_stricmp_ascii(const char *a, const char *b) {
    while (*a && *b) {
        unsigned char ca = (unsigned char)tolower((unsigned char)*a);
        unsigned char cb = (unsigned char)tolower((unsigned char)*b);
        if (ca != cb) return (int)ca - (int)cb;
        ++a;
        ++b;
    }
    return (int)(unsigned char)tolower((unsigned char)*a) -
           (int)(unsigned char)tolower((unsigned char)*b);
}

static bool dt_is_url_char(unsigned char c) {
    if (c <= 0x20 || c >= 0x7F) return false;
    switch (c) {
        case '<': case '>': case '"': case '`':
        case '{': case '}': case '|': case '\\':
        case '^': case '[': case ']':
            return false;
        default:
            return true;
    }
}

static bool dt_is_tracking_param(const char *key, size_t key_len) {
    if (key_len >= 4 && dt_strnicmp_ascii(key, "utm_", 4) == 0) return true;
    static const char *const k_tracking[] = {
        "si", "fbclid", "gclid", "igshid", "feature", "pp", "ref_src", "ref_url", "mc_cid", "mc_eid"
    };
    for (size_t i = 0; i < sizeof(k_tracking) / sizeof(k_tracking[0]); ++i) {
        if (strlen(k_tracking[i]) == key_len &&
            dt_strnicmp_ascii(key, k_tracking[i], key_len) == 0) {
            return true;
        }
    }
    return false;
}

bool dt_normalize_url(const char *raw_url, char *out_buf, size_t out_cap) {
    if (!raw_url || !out_buf || out_cap < 16) return false;
    out_buf[0] = '\0';

    const char *p = raw_url;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;

    bool is_https = false;
    if (dt_strnicmp_ascii(p, "https://", 8) == 0) {
        is_https = true;
        p += 8;
    } else if (dt_strnicmp_ascii(p, "http://", 7) == 0) {
        is_https = false;
        p += 7;
    } else {
        return false;
    }

    const char *auth_end = p;
    while (*auth_end && *auth_end != '/' && *auth_end != '?' && *auth_end != '#') {
        ++auth_end;
    }
    if (auth_end == p) return false;

    bool has_dot = false;
    for (const char *c = p; c < auth_end; ++c) {
        if (*c == '.') {
            has_dot = true;
            break;
        }
    }
    if (!has_dot && dt_strnicmp_ascii(p, "localhost", 9) != 0) {
        return false;
    }

    size_t pos = 0;
    const char *scheme = is_https ? "https://" : "http://";
    size_t slen = strlen(scheme);
    if (pos + slen >= out_cap) return false;
    memcpy(out_buf + pos, scheme, slen);
    pos += slen;

    for (const char *c = p; c < auth_end; ++c) {
        if (pos + 1 >= out_cap) return false;
        out_buf[pos++] = (char)tolower((unsigned char)*c);
    }

    const char *path_start = auth_end;
    const char *query_start = NULL;
    const char *path_end = path_start;
    while (*path_end && *path_end != '?' && *path_end != '#') {
        ++path_end;
    }
    if (*path_end == '?') {
        query_start = path_end + 1;
    }

    size_t path_len = (size_t)(path_end - path_start);
    if (path_len == 0) {
        if (pos + 1 >= out_cap) return false;
        out_buf[pos++] = '/';
    } else {
        while (path_len > 1 && path_start[path_len - 1] == '/') {
            --path_len;
        }
        if (pos + path_len >= out_cap) return false;
        memcpy(out_buf + pos, path_start, path_len);
        pos += path_len;
    }

    if (query_start) {
        const char *q_end = query_start;
        while (*q_end && *q_end != '#') ++q_end;

        bool first_param = true;
        const char *cur = query_start;
        while (cur < q_end) {
            const char *amp = cur;
            while (amp < q_end && *amp != '&') ++amp;
            size_t tok_len = (size_t)(amp - cur);
            if (tok_len > 0) {
                const char *eq = NULL;
                for (const char *c = cur; c < amp; ++c) {
                    if (*c == '=') { eq = c; break; }
                }
                size_t key_len = eq ? (size_t)(eq - cur) : tok_len;
                if (!dt_is_tracking_param(cur, key_len)) {
                    if (pos + 1 + tok_len >= out_cap) break;
                    out_buf[pos++] = first_param ? '?' : '&';
                    memcpy(out_buf + pos, cur, tok_len);
                    pos += tok_len;
                    first_param = false;
                }
            }
            cur = (amp < q_end) ? (amp + 1) : amp;
        }
    }

    out_buf[pos] = '\0';
    return true;
}

DtExtractedUrls dt_extract_urls_from_text(const char *text) {
    DtExtractedUrls res = {0};
    if (!text) return res;

    size_t cap = 0;
    const char *p = text;

    while (*p) {
        if ((dt_strnicmp_ascii(p, "https://", 8) == 0 ||
             dt_strnicmp_ascii(p, "http://", 7) == 0) &&
            (p == text || !isalnum((unsigned char)p[-1]))) {

            const char *start = p;
            while (*p && dt_is_url_char((unsigned char)*p)) {
                ++p;
            }
            size_t raw_len = (size_t)(p - start);

            while (raw_len > 0) {
                char last = start[raw_len - 1];
                if (last == '.' || last == ',' || last == ';' || last == ':' ||
                    last == '!' || last == '?' || last == '\'' || last == ')') {
                    if (last == ')') {
                        int open = 0, close = 0;
                        for (size_t i = 0; i < raw_len; ++i) {
                            if (start[i] == '(') ++open;
                            else if (start[i] == ')') ++close;
                        }
                        if (open >= close) break;
                    }
                    --raw_len;
                } else {
                    break;
                }
            }

            if (raw_len > 8 && raw_len < 2048) {
                char raw[2048];
                memcpy(raw, start, raw_len);
                raw[raw_len] = '\0';

                char norm[2048];
                if (dt_normalize_url(raw, norm, sizeof(norm))) {
                    bool dup = false;
                    for (size_t i = 0; i < res.count; ++i) {
                        if (strcmp(res.urls[i], norm) == 0) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) {
                        res.duplicates_in_batch++;
                    } else {
                        if (res.count == cap) {
                            size_t next = cap ? cap * 2 : 16;
                            char **arr = (char **)realloc(res.urls, next * sizeof(char *));
                            if (!arr) break;
                            res.urls = arr;
                            cap = next;
                        }
                        res.urls[res.count] = _strdup(norm);
                        if (res.urls[res.count]) {
                            res.count++;
                        }
                    }
                }
            }
        } else {
            ++p;
        }
    }

    return res;
}

void dt_free_extracted_urls(DtExtractedUrls *res) {
    if (!res) return;
    for (size_t i = 0; i < res->count; ++i) {
        free(res->urls[i]);
    }
    free(res->urls);
    res->urls = NULL;
    res->count = 0;
}

static bool dt_strcasestr_ascii(const char *hay, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0) return true;
    for (; *hay; ++hay) {
        if (dt_strnicmp_ascii(hay, needle, nlen) == 0) return true;
    }
    return false;
}

bool dt_detect_playlist_url(const char *url) {
    if (!url) return false;
    if (dt_strcasestr_ascii(url, "/playlist?")) return true;
    if (dt_strcasestr_ascii(url, "&list=")) return true;
    if (dt_strcasestr_ascii(url, "?list=")) return true;
    if (dt_strcasestr_ascii(url, "/channel/")) return true;
    if (dt_strcasestr_ascii(url, "/videos")) return true;
    if (dt_strcasestr_ascii(url, "/sets/")) return true;
    if (dt_strcasestr_ascii(url, "/album/")) return true;
    if (dt_strcasestr_ascii(url, "/collections/")) return true;
    if (dt_strcasestr_ascii(url, "youtube.com/@")) return true;
    return false;
}

static bool dt_is_windows_reserved_name(const char *name) {
    static const char *const k_res[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    for (size_t i = 0; i < sizeof(k_res) / sizeof(k_res[0]); ++i) {
        if (dt_stricmp_ascii(name, k_res[i]) == 0) return true;
    }
    return false;
}

void dt_sanitize_folder_name(const char *in, char *out, size_t out_cap, size_t max_chars) {
    if (!out || out_cap == 0) return;
    size_t limit = out_cap - 1;
    if (max_chars > 0 && max_chars < limit) {
        limit = max_chars;
    }

    size_t j = 0;
    for (size_t i = 0; in && in[i] && j < limit; ++i) {
        unsigned char c = (unsigned char)in[i];
        /* Avoid splitting a multi-byte UTF-8 sequence at the truncation boundary */
        if (c >= 0x80) {
            size_t seq_len = 1;
            if ((c & 0xE0) == 0xC0) seq_len = 2;
            else if ((c & 0xF0) == 0xE0) seq_len = 3;
            else if ((c & 0xF8) == 0xF0) seq_len = 4;
            if (j + seq_len > limit) break;
        }
        if (c < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
            out[j++] = '_';
        } else {
            out[j++] = (char)c;
        }
    }
    out[j] = '\0';

    while (j > 0 && (out[j - 1] == ' ' || out[j - 1] == '.')) {
        out[--j] = '\0';
    }
    if (j == 0 || dt_is_windows_reserved_name(out)) {
        snprintf(out, out_cap, "Other");
    }
}

void dt_normalize_site_name(const char *extractor_key,
                            const char *url_fallback,
                            char *out_buf,
                            size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    out_buf[0] = '\0';

    if (extractor_key && extractor_key[0]) {
        typedef struct { const char *prefix; const char *canon; } MapEntry;
        static const MapEntry k_map[] = {
            { "Youtube",      "YouTube" },
            { "Twitter",      "X" },
            { "X",            "X" },
            { "TikTok",       "TikTok" },
            { "Instagram",    "Instagram" },
            { "Reddit",       "Reddit" },
            { "Twitch",       "Twitch" },
            { "Soundcloud",   "SoundCloud" },
            { "Vimeo",        "Vimeo" },
            { "BiliBili",     "BiliBili" },
            { "Facebook",     "Facebook" },
            { "Kick",         "Kick" },
            { "Dailymotion",  "Dailymotion" },
            { "Rumble",       "Rumble" },
            { "Odysee",       "Odysee" },
            { "Bandcamp",     "Bandcamp" },
            { "VK",           "VK" },
            { "Pinterest",    "Pinterest" },
            { "Threads",      "Threads" },
            { "Bluesky",      "Bluesky" }
        };

        for (size_t i = 0; i < sizeof(k_map) / sizeof(k_map[0]); ++i) {
            size_t plen = strlen(k_map[i].prefix);
            if (dt_strnicmp_ascii(extractor_key, k_map[i].prefix, plen) == 0) {
                if (strcmp(k_map[i].prefix, "X") == 0 && extractor_key[1] != '\0') {
                    continue;
                }
                snprintf(out_buf, out_cap, "%s", k_map[i].canon);
                return;
            }
        }

        if (dt_stricmp_ascii(extractor_key, "generic") != 0) {
            dt_sanitize_folder_name(extractor_key, out_buf, out_cap, 48);
            return;
        }
    }

    if (url_fallback && url_fallback[0]) {
        const char *p = strstr(url_fallback, "://");
        p = p ? (p + 3) : url_fallback;
        const char *at = strchr(p, '@');
        const char *slash = strchr(p, '/');
        if (at && (!slash || at < slash)) p = at + 1;

        if (dt_strnicmp_ascii(p, "www.", 4) == 0) p += 4;
        else if (dt_strnicmp_ascii(p, "m.", 2) == 0) p += 2;
        else if (dt_strnicmp_ascii(p, "mobile.", 7) == 0) p += 7;

        char host[128];
        size_t i = 0;
        while (p[i] && p[i] != '/' && p[i] != ':' && p[i] != '?' && i + 1 < sizeof(host)) {
            host[i] = p[i];
            ++i;
        }
        host[i] = '\0';

        if (dt_stricmp_ascii(host, "youtu.be") == 0 ||
            dt_stricmp_ascii(host, "youtube.com") == 0 ||
            dt_stricmp_ascii(host, "music.youtube.com") == 0) {
            snprintf(out_buf, out_cap, "YouTube");
            return;
        }
        if (dt_stricmp_ascii(host, "x.com") == 0 ||
            dt_stricmp_ascii(host, "twitter.com") == 0) {
            snprintf(out_buf, out_cap, "X");
            return;
        }

        if (host[0]) {
            dt_sanitize_folder_name(host, out_buf, out_cap, 48);
            return;
        }
    }

    snprintf(out_buf, out_cap, "Other");
}

void dt_escape_percent(const char *in, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    size_t j = 0;
    for (size_t i = 0; in && in[i] && j + 1 < out_cap; ++i) {
        if (in[i] == '%') {
            if (j + 2 >= out_cap) break;
            out_buf[j++] = '%';
            out_buf[j++] = '%';
        } else {
            out_buf[j++] = in[i];
        }
    }
    out_buf[j] = '\0';
}

void dt_redact_credentials(const char *input, char *out_buf, size_t out_cap) {
    if (!out_buf || out_cap == 0) return;
    out_buf[0] = '\0';
    if (!input) return;

    const char *p = input;
    size_t pos = 0;

    while (*p && pos + 1 < out_cap) {
        const char *scheme = strstr(p, "://");
        if (!scheme) {
            size_t rem = strlen(p);
            size_t copy = rem < (out_cap - 1 - pos) ? rem : (out_cap - 1 - pos);
            memcpy(out_buf + pos, p, copy);
            pos += copy;
            break;
        }

        size_t prefix = (size_t)((scheme + 3) - p);
        size_t copy = prefix < (out_cap - 1 - pos) ? prefix : (out_cap - 1 - pos);
        memcpy(out_buf + pos, p, copy);
        pos += copy;
        p = scheme + 3;

        const char *at = NULL;
        const char *scan = p;
        while (*scan && *scan != '/' && *scan != ' ' && *scan != '\t' &&
               *scan != '"' && *scan != '\'' && *scan != '\n' && *scan != '\r') {
            if (*scan == '@') {
                at = scan;
                break;
            }
            ++scan;
        }

        if (at) {
            const char *mask = "***:***@";
            size_t mlen = strlen(mask);
            if (pos + mlen < out_cap) {
                memcpy(out_buf + pos, mask, mlen);
                pos += mlen;
            }
            p = at + 1;
        }
    }

    out_buf[pos] = '\0';
}
