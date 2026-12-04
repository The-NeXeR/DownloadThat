#ifndef POST_ACTIONS_H
#define POST_ACTIONS_H

#include "download_engine.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct DtClipboardWatcher {
    bool     enabled;
    uint32_t last_seq;
} DtClipboardWatcher;

void dt_clipboard_watcher_init(DtClipboardWatcher *cw);
void dt_clipboard_watcher_set_enabled(DtClipboardWatcher *cw, bool enabled);

/*
 * Polls `GetClipboardSequenceNumber()`. If clipboard changed and contains text
 * with URLs, returns a heap-allocated UTF-8 string (caller must free()), else NULL.
 */
char *dt_clipboard_watcher_poll(DtClipboardWatcher *cw);

bool dt_post_action_execute(DtPostBatchAction action,
                            int32_t completed_count,
                            int32_t failed_count,
                            int32_t skipped_count,
                            bool dry_run,
                            char *out_msg,
                            size_t out_cap);

#endif /* POST_ACTIONS_H */
