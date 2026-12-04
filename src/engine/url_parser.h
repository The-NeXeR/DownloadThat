#ifndef URL_PARSER_H
#define URL_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct DtExtractedUrls {
    char  **urls;
    size_t  count;
    int32_t duplicates_in_batch;
} DtExtractedUrls;

DtExtractedUrls dt_extract_urls_from_text(const char *text);
void            dt_free_extracted_urls(DtExtractedUrls *res);

bool dt_normalize_url(const char *raw_url, char *out_buf, size_t out_cap);
bool dt_detect_playlist_url(const char *url);

void dt_sanitize_folder_name(const char *in, char *out, size_t out_cap, size_t max_chars);

void dt_normalize_site_name(const char *extractor_key,
                            const char *url_fallback,
                            char *out_buf,
                            size_t out_cap);

/* Escapes literal '%' into '%%' for yt-dlp -o output templates. */
void dt_escape_percent(const char *in, char *out_buf, size_t out_cap);

void dt_redact_credentials(const char *input, char *out_buf, size_t out_cap);

#endif /* URL_PARSER_H */
