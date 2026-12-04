#ifndef TOOL_MANAGER_H
#define TOOL_MANAGER_H

#include "download_engine.h"
#include "windows_platform.h"
#include <stdbool.h>

typedef void (*DtToolsStatusCb)(const DtToolsStatus *status, void *user_data);

/* Checks executable presence on disk immediately without spawning child processes */
void tools_check_files(const char *bin_dir, DtToolsStatus *out_status);

/* Queries yt-dlp and deno version strings via subprocesses; honors cancel_flag */
void tools_read_versions(const char *bin_dir, volatile LONG *cancel_flag, DtToolsStatus *io_status);

/* Performs both fast existence probe and synchronous version queries */
void tools_probe_all(const char *bin_dir, DtToolsStatus *out_status);

bool tools_install_missing(const char *bin_dir,
                     const char *proxy_url,
                     const char *proxy_user,
                     const char *proxy_pass,
                     volatile LONG *cancel_flag,
                     DtHttpAbortCtrl *abort_ctrl,
                     DtToolsStatusCb status_cb,
                     void *user_data,
                     DtToolsStatus *out_status);

bool tools_self_update_ytdlp(const char *bin_dir,
                           const char *proxy_url,
                           const char *proxy_user,
                           const char *proxy_pass,
                           volatile LONG *cancel_flag,
                           DtHttpAbortCtrl *abort_ctrl,
                           DtToolsStatusCb status_cb,
                           void *user_data,
                           DtToolsStatus *out_status);

#endif /* TOOL_MANAGER_H */
