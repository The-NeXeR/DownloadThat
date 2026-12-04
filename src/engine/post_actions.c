#include "post_actions.h"
#include "windows_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void dt_clipboard_watcher_init(DtClipboardWatcher *cw) {
    if (!cw) return;
    cw->enabled = false;
    cw->last_seq = dt_win32_get_clipboard_sequence();
}

void dt_clipboard_watcher_set_enabled(DtClipboardWatcher *cw, bool enabled) {
    if (!cw) return;
    cw->enabled = enabled;
    if (enabled) {
        /* Capture baseline sequence so stale clipboard content is not ingested. */
        cw->last_seq = dt_win32_get_clipboard_sequence();
    }
}

char *dt_clipboard_watcher_poll(DtClipboardWatcher *cw) {
    if (!cw || !cw->enabled) return NULL;
    uint32_t seq = dt_win32_get_clipboard_sequence();
    if (seq == cw->last_seq) return NULL;
    cw->last_seq = seq;
    return dt_win32_read_clipboard_text();
}

bool dt_post_action_execute(DtPostBatchAction action,
                            int32_t completed_count,
                            int32_t failed_count,
                            int32_t skipped_count,
                            bool dry_run,
                            char *out_msg,
                            size_t out_cap) {
    if (out_msg && out_cap > 0) out_msg[0] = '\0';
    if (action == DT_POST_ACTION_NONE) return true;

    char summary[256];
    snprintf(summary, sizeof(summary),
             "Batch finished: %d completed, %d skipped, %d failed",
             completed_count, skipped_count, failed_count);

    switch (action) {
        case DT_POST_ACTION_SOUND:
            if (!dry_run) dt_win32_play_notify_sound();
            if (out_msg && out_cap) {
                snprintf(out_msg, out_cap, "%s%s", dry_run ? "[Dry-Run] Sound: " : "Sound: ", summary);
            }
            return true;

        case DT_POST_ACTION_TOAST:
            if (!dry_run) dt_win32_show_toast("DownloadThat", summary);
            if (out_msg && out_cap) {
                snprintf(out_msg, out_cap, "%s%s", dry_run ? "[Dry-Run] Toast: " : "Toast: ", summary);
            }
            return true;

        case DT_POST_ACTION_SLEEP:
            if (out_msg && out_cap) {
                snprintf(out_msg, out_cap, "%s%s", dry_run ? "[Dry-Run] Sleep: " : "Sleep: ", summary);
            }
            return dry_run ? true : dt_win32_sleep_system();

        case DT_POST_ACTION_SHUTDOWN:
            if (out_msg && out_cap) {
                snprintf(out_msg, out_cap, "%s%s", dry_run ? "[Dry-Run] Shutdown (60s): " : "Shutdown (60s): ", summary);
            }
            return dry_run ? true : dt_win32_schedule_shutdown(60, summary);

        case DT_POST_ACTION_NONE:
        default:
            return true;
    }
}
