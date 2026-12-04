#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *extract_id_from_url(const char *url, char *buf, size_t cap) {
    const char *eq = strrchr(url, '=');
    const char *sl = strrchr(url, '/');
    const char *src = eq ? (eq + 1) : (sl ? (sl + 1) : "vid1");
    size_t i = 0;
    while (src[i] && src[i] != '&' && src[i] != '?' && i + 1 < cap) {
        char c = src[i];
        buf[i] = (c == ':' || c == '*' || c == '?' || c == '/' || c == '\\') ? '_' : c;
        ++i;
    }
    buf[i] = '\0';
    if (!buf[0]) snprintf(buf, cap, "vid1");
    return buf;
}

static void unescape_and_resolve_out(const char *tmpl, const char *title,
                                      const char *id, char *out, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; tmpl[i] && j + 1 < cap; ++i) {
        if (tmpl[i] == '%' && tmpl[i + 1] == '%') {
            out[j++] = '%';
            ++i;
        } else if (strncmp(&tmpl[i], "%(title)s", 9) == 0) {
            size_t n = strlen(title);
            if (j + n >= cap) n = cap - 1 - j;
            memcpy(out + j, title, n);
            j += n;
            i += 8;
        } else if (strncmp(&tmpl[i], "%(id)s", 6) == 0) {
            size_t n = strlen(id);
            if (j + n >= cap) n = cap - 1 - j;
            memcpy(out + j, id, n);
            j += n;
            i += 5;
        } else if (strncmp(&tmpl[i], "%(ext)s", 7) == 0) {
            const char *ext = "mp4";
            size_t n = 3;
            if (j + n >= cap) n = cap - 1 - j;
            memcpy(out + j, ext, n);
            j += n;
            i += 6;
        } else {
            out[j++] = tmpl[i];
        }
    }
    out[j] = '\0';
}

int main(int argc, char **argv) {
    bool is_version = false;
    bool is_dump_json = false;
    const char *out_tmpl = NULL;
    const char *proxy = NULL;
    const char *rate_limit = NULL;
    const char *url = "";

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--version") == 0) {
            is_version = true;
        } else if (strcmp(argv[i], "--dump-single-json") == 0) {
            is_dump_json = true;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_tmpl = argv[++i];
        } else if (strcmp(argv[i], "--proxy") == 0 && i + 1 < argc) {
            proxy = argv[++i];
        } else if (strcmp(argv[i], "--limit-rate") == 0 && i + 1 < argc) {
            rate_limit = argv[++i];
        } else if (strcmp(argv[i], "--encoding") == 0 && i + 1 < argc) {
            ++i;
        } else if (argv[i][0] != '-') {
            url = argv[i];
        }
    }

    if (is_version) {
        printf("2026.12.01-mock\n");
        return 0;
    }

    char vid[64];
    extract_id_from_url(url, vid, sizeof(vid));

    if (is_dump_json) {
        if (strstr(url, "geo_fail") != NULL) {
            fprintf(stderr, "ERROR: [youtube] %s: Video unavailable. This video is not available in your country\n", vid);
            return 1;
        }
        if (strstr(url, "bigplaylist") != NULL) {
            /* Emit a >28 KB JSON payload to test raw non-line-corrupted stdout reading */
            char pad[2200];
            memset(pad, 'A', sizeof(pad) - 1);
            pad[sizeof(pad) - 1] = '\0';

            printf("{\"_type\":\"playlist\",\"extractor_key\":\"YoutubeTab\",\"id\":\"PL_BIG\","
                   "\"title\":\"Big Mix: Special*Folder?\",\"description\":\"%s\",\"entries\":[", pad);
            for (int i = 0; i < 12; ++i) {
                printf("%s{\"url\":\"https://www.youtube.com/watch?v=pl_item_%02d\","
                       "\"title\":\"Playlist Item %02d\",\"id\":\"pl_item_%02d\",\"note\":\"%s\"}",
                       i > 0 ? "," : "", i, i, i, pad);
            }
            printf("]}\n");
            fflush(stdout);
            return 0;
        }
        if (strstr(url, "playlist_ask") != NULL) {
            printf("{\"_type\":\"playlist\",\"extractor_key\":\"YoutubeTab\",\"id\":\"PL_ASK\","
                   "\"title\":\"Ask Mix\",\"entries\":["
                   "{\"url\":\"https://www.youtube.com/watch?v=ask_1\",\"title\":\"Ask 1\",\"id\":\"ask_1\"},"
                   "{\"url\":\"https://www.youtube.com/watch?v=ask_2\",\"title\":\"Ask 2\",\"id\":\"ask_2\"},"
                   "{\"url\":\"https://www.youtube.com/watch?v=ask_3\",\"title\":\"Ask 3\",\"id\":\"ask_3\"}"
                   "]}\n");
            fflush(stdout);
            return 0;
        }

        const char *ext = "Youtube";
        if (strstr(url, "tiktok.com") != NULL) ext = "TikTok";
        else if (strstr(url, "x.com") != NULL) ext = "Twitter";

        printf("{\"extractor_key\":\"%s\",\"id\":\"%s\",\"title\":\"Mock Title %s\"}\n",
               ext, vid, vid);
        fflush(stdout);
        return 0;
    }

    /* Download mode */
    if (strstr(url, "require_rate_limit") != NULL && (!rate_limit || !rate_limit[0])) {
        fprintf(stderr, "ERROR: Missing --limit-rate argument\n");
        return 1;
    }

    if (strstr(url, "fail_proxy_1") != NULL) {
        if (!proxy || strstr(proxy, "1111") != NULL) {
            fprintf(stderr, "ERROR: HTTP Error 429: Too Many Requests\n");
            return 1;
        }
        if (strstr(proxy, "2222") == NULL) {
            fprintf(stderr, "ERROR: ProxyError: unexpected proxy %s\n", proxy);
            return 1;
        }
    }

    if (strstr(url, "slow_cancel") != NULL) {
        for (int i = 0; i < 200; ++i) {
            printf("DT_PROG|downloading|%d|102400|NA|20480.0|99\n", (i + 1) * 512);
            fflush(stdout);
            Sleep(50);
        }
    }

    printf("DT_PROG|downloading|50000|200000|NA|100000.0|2\n");
    fflush(stdout);
    Sleep(30);
    printf("DT_PROG|downloading|200000|200000|NA|200000.0|0\n");
    fflush(stdout);
    /* Simulate audio stream reset */
    printf("DT_PROG|downloading|40000|40000|NA|150000.0|0\n");
    fflush(stdout);
    printf("DT_POST|started|Merger\n");
    fflush(stdout);

    char out_path[1024] = "mock_output.mp4";
    if (out_tmpl) {
        char title[128];
        snprintf(title, sizeof(title), "Mock Title %s", vid);
        unescape_and_resolve_out(out_tmpl, title, vid, out_path, sizeof(out_path));
    }

    FILE *f = fopen(out_path, "wb");
    if (f) {
        fwrite("MOCK_VIDEO_DATA", 1, 15, f);
        fclose(f);
    }

    printf("DT_FINAL|%s\n", out_path);
    fflush(stdout);
    return 0;
}
