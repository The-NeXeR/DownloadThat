#include "tool_manager.h"
#include "ytdlp_runner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DT_YTDLP_URL  "https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe"
#define DT_FFMPEG_URL "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip"
#define DT_DENO_URL   "https://github.com/denoland/deno/releases/latest/download/deno-x86_64-pc-windows-msvc.zip"

typedef struct DtToolDlCtx {
    DtToolsStatus   *status;
    DtToolInfo      *tool;
    DtToolsStatusCb  cb;
    void            *user_data;
    const char      *label;
} DtToolDlCtx;

static void notify_tools_state(DtToolsStatus *s, DtToolsStatusCb cb, void *user_data) {
    s->all_ready = (s->ytdlp.state == DT_TOOL_READY &&
                    s->ffmpeg.state == DT_TOOL_READY &&
                    s->deno.state == DT_TOOL_READY);
    if (cb) cb(s, user_data);
}

static void on_tool_dl_chunk(uint64_t downloaded, uint64_t total, void *user_data) {
    DtToolDlCtx *ctx = (DtToolDlCtx *)user_data;
    if (!ctx || !ctx->tool) return;
    if (total > 0) {
        ctx->tool->progress_01 = (float)((double)downloaded / (double)total);
        if (ctx->tool->progress_01 > 1.0f) ctx->tool->progress_01 = 1.0f;
    }
    snprintf(ctx->status->status_text, sizeof(ctx->status->status_text),
             "Downloading %s (%.1f%%)...",
             ctx->label, (double)(ctx->tool->progress_01 * 100.0f));
    notify_tools_state(ctx->status, ctx->cb, ctx->user_data);
}

/* Runs "<exe> --version" and captures the first stdout line while honoring cancellation */
static bool read_exe_version(const char *exe_path,
                                      volatile LONG *cancel_flag,
                                      char *out_ver,
                                      size_t out_cap) {
    if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) return false;
    if (!dt_win32_file_exists(exe_path)) return false;
    const char *argv[2] = { exe_path, "--version" };
    DtProc proc;
    char err[256] = {0};
    if (!dt_proc_start(argv, 2, NULL, &proc, err, sizeof(err))) return false;

    char line[256] = {0};
    int rc = dt_proc_read_stdout_line(&proc, line, sizeof(line), cancel_flag);
    if (rc < 0 || (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0)) {
        dt_proc_kill(&proc);
    }
    DWORD exit_code = 1;
    dt_proc_wait_and_close(&proc, &exit_code, NULL, 0);

    if (rc > 0 && exit_code == 0 && line[0]) {
        snprintf(out_ver, out_cap, "%s", line);
        return true;
    }
    return false;
}

static bool unzip_with_tar(const char *zip_path, const char *dest_dir, char *err_buf, size_t err_cap) {
    if (!win_mkdirs(dest_dir)) {
        snprintf(err_buf, err_cap, "Failed to create extraction directory");
        return false;
    }
    const char *argv[5] = { "tar.exe", "-xf", zip_path, "-C", dest_dir };
    DtProc proc;
    if (!dt_proc_start(argv, 5, NULL, &proc, err_buf, err_cap)) {
        return false;
    }
    volatile LONG no_cancel = 0;
    char line[512];
    while (dt_proc_read_stdout_line(&proc, line, sizeof(line), &no_cancel) > 0) {}

    DWORD exit_code = 1;
    char stderr_tail[512] = {0};
    dt_proc_wait_and_close(&proc, &exit_code, stderr_tail, sizeof(stderr_tail));
    if (exit_code != 0) {
        snprintf(err_buf, err_cap, "tar extraction failed (%lu): %s",
                 (unsigned long)exit_code, stderr_tail);
        return false;
    }
    return true;
}

/* Checks runtime tool presence on disk in <1 ms without spawning child processes */
void tools_check_files(const char *bin_dir, DtToolsStatus *out_status) {
    if (!out_status) return;
    memset(out_status, 0, sizeof(*out_status));
    if (!bin_dir || bin_dir[0] == '\0') return;

    char ytdlp_path[DT_MAX_PATH];
    char ffmpeg_path[DT_MAX_PATH];
    char deno_path[DT_MAX_PATH];

    snprintf(ytdlp_path, sizeof(ytdlp_path), "%s\\yt-dlp.exe", bin_dir);
    snprintf(ffmpeg_path, sizeof(ffmpeg_path), "%s\\ffmpeg.exe", bin_dir);
    snprintf(deno_path, sizeof(deno_path), "%s\\deno.exe", bin_dir);

    if (dt_win32_file_exists(ytdlp_path)) {
        out_status->ytdlp.state = DT_TOOL_READY;
        out_status->ytdlp.progress_01 = 1.0f;
    } else {
        out_status->ytdlp.state = DT_TOOL_MISSING;
    }

    if (dt_win32_file_exists(ffmpeg_path)) {
        out_status->ffmpeg.state = DT_TOOL_READY;
        out_status->ffmpeg.progress_01 = 1.0f;
        snprintf(out_status->ffmpeg.version, sizeof(out_status->ffmpeg.version), "installed");
    } else {
        out_status->ffmpeg.state = DT_TOOL_MISSING;
    }

    if (dt_win32_file_exists(deno_path)) {
        out_status->deno.state = DT_TOOL_READY;
        out_status->deno.progress_01 = 1.0f;
    } else {
        out_status->deno.state = DT_TOOL_MISSING;
    }

    out_status->all_ready = (out_status->ytdlp.state == DT_TOOL_READY &&
                             out_status->ffmpeg.state == DT_TOOL_READY &&
                             out_status->deno.state == DT_TOOL_READY);
    if (out_status->all_ready) {
        snprintf(out_status->status_text, sizeof(out_status->status_text), "All tools ready");
    } else {
        snprintf(out_status->status_text, sizeof(out_status->status_text), "Runtime tools missing");
    }
}

/* Populates version strings for installed yt-dlp and deno binaries via subprocess queries */
void tools_read_versions(const char *bin_dir, volatile LONG *cancel_flag, DtToolsStatus *io_status) {
    if (!bin_dir || !bin_dir[0] || !io_status) return;

    if (io_status->ytdlp.state == DT_TOOL_READY) {
        char ytdlp_path[DT_MAX_PATH];
        snprintf(ytdlp_path, sizeof(ytdlp_path), "%s\\yt-dlp.exe", bin_dir);
        if (!read_exe_version(ytdlp_path, cancel_flag, io_status->ytdlp.version,
                                       sizeof(io_status->ytdlp.version))) {
            if (!cancel_flag || InterlockedCompareExchange(cancel_flag, 0, 0) == 0) {
                snprintf(io_status->ytdlp.version, sizeof(io_status->ytdlp.version), "installed");
            }
        }
    }

    if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) return;

    if (io_status->deno.state == DT_TOOL_READY) {
        char deno_path[DT_MAX_PATH];
        snprintf(deno_path, sizeof(deno_path), "%s\\deno.exe", bin_dir);
        if (!read_exe_version(deno_path, cancel_flag, io_status->deno.version,
                                       sizeof(io_status->deno.version))) {
            if (!cancel_flag || InterlockedCompareExchange(cancel_flag, 0, 0) == 0) {
                snprintf(io_status->deno.version, sizeof(io_status->deno.version), "installed");
            }
        }
    }
}

/* Performs full synchronous tool presence and version probe */
void tools_probe_all(const char *bin_dir, DtToolsStatus *out_status) {
    if (!out_status) return;
    tools_check_files(bin_dir, out_status);
    tools_read_versions(bin_dir, NULL, out_status);
}

bool tools_install_missing(const char *bin_dir,
                     const char *proxy_url,
                     const char *proxy_user,
                     const char *proxy_pass,
                     volatile LONG *cancel_flag,
                     DtHttpAbortCtrl *abort_ctrl,
                     DtToolsStatusCb status_cb,
                     void *user_data,
                     DtToolsStatus *out_status) {
    DtToolsStatus status;
    tools_probe_all(bin_dir, &status);
    notify_tools_state(&status, status_cb, user_data);

    if (!win_mkdirs(bin_dir)) {
        snprintf(status.status_text, sizeof(status.status_text), "Failed to create bin directory");
        notify_tools_state(&status, status_cb, user_data);
        if (out_status) *out_status = status;
        return false;
    }

    char tmp_dir[DT_MAX_PATH];
    snprintf(tmp_dir, sizeof(tmp_dir), "%s\\_tmp", bin_dir);

    /* 1. yt-dlp.exe */
    if (status.ytdlp.state != DT_TOOL_READY) {
        char dst[DT_MAX_PATH];
        snprintf(dst, sizeof(dst), "%s\\yt-dlp.exe", bin_dir);

        status.ytdlp.state = DT_TOOL_DOWNLOADING;
        status.ytdlp.progress_01 = 0.0f;
        status.ytdlp.error[0] = '\0';
        DtToolDlCtx ctx = { &status, &status.ytdlp, status_cb, user_data, "yt-dlp.exe" };
        notify_tools_state(&status, status_cb, user_data);

        if (dt_http_download_file(DT_YTDLP_URL, dst, proxy_url, proxy_user, proxy_pass,
                                  on_tool_dl_chunk, &ctx, cancel_flag, abort_ctrl,
                                  status.ytdlp.error, sizeof(status.ytdlp.error))) {
            status.ytdlp.state = DT_TOOL_READY;
            status.ytdlp.progress_01 = 1.0f;
            if (!read_exe_version(dst, cancel_flag, status.ytdlp.version, sizeof(status.ytdlp.version))) {
                snprintf(status.ytdlp.version, sizeof(status.ytdlp.version), "installed");
            }
        } else {
            status.ytdlp.state = DT_TOOL_ERROR;
        }
        notify_tools_state(&status, status_cb, user_data);
    }

    if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
        if (out_status) *out_status = status;
        return false;
    }

    /* 2. ffmpeg.exe + ffprobe.exe */
    if (status.ffmpeg.state != DT_TOOL_READY) {
        char zip_path[DT_MAX_PATH];
        char ext_dir[DT_MAX_PATH];
        snprintf(zip_path, sizeof(zip_path), "%s\\ffmpeg.zip", tmp_dir);
        snprintf(ext_dir, sizeof(ext_dir), "%s\\ffmpeg_extract", tmp_dir);
        win_mkdirs(tmp_dir);
        win_rmtree(ext_dir);

        status.ffmpeg.state = DT_TOOL_DOWNLOADING;
        status.ffmpeg.progress_01 = 0.0f;
        status.ffmpeg.error[0] = '\0';
        DtToolDlCtx ctx = { &status, &status.ffmpeg, status_cb, user_data, "ffmpeg" };
        notify_tools_state(&status, status_cb, user_data);

        if (dt_http_download_file(DT_FFMPEG_URL, zip_path, proxy_url, proxy_user, proxy_pass,
                                  on_tool_dl_chunk, &ctx, cancel_flag, abort_ctrl,
                                  status.ffmpeg.error, sizeof(status.ffmpeg.error))) {
            status.ffmpeg.state = DT_TOOL_EXTRACTING;
            snprintf(status.status_text, sizeof(status.status_text), "Extracting ffmpeg...");
            notify_tools_state(&status, status_cb, user_data);

            if (unzip_with_tar(zip_path, ext_dir, status.ffmpeg.error, sizeof(status.ffmpeg.error))) {
                char found_ffmpeg[DT_MAX_PATH] = {0};
                char found_ffprobe[DT_MAX_PATH] = {0};
                char dst_ffmpeg[DT_MAX_PATH];
                char dst_ffprobe[DT_MAX_PATH];
                snprintf(dst_ffmpeg, sizeof(dst_ffmpeg), "%s\\ffmpeg.exe", bin_dir);
                snprintf(dst_ffprobe, sizeof(dst_ffprobe), "%s\\ffprobe.exe", bin_dir);

                if (win_find_in_tree(ext_dir, "ffmpeg.exe", found_ffmpeg, sizeof(found_ffmpeg)) &&
                    dt_win32_move_replace(found_ffmpeg, dst_ffmpeg)) {
                    if (win_find_in_tree(ext_dir, "ffprobe.exe", found_ffprobe, sizeof(found_ffprobe))) {
                        dt_win32_move_replace(found_ffprobe, dst_ffprobe);
                    }
                    status.ffmpeg.state = DT_TOOL_READY;
                    status.ffmpeg.progress_01 = 1.0f;
                    snprintf(status.ffmpeg.version, sizeof(status.ffmpeg.version), "installed");
                } else {
                    status.ffmpeg.state = DT_TOOL_ERROR;
                    snprintf(status.ffmpeg.error, sizeof(status.ffmpeg.error), "ffmpeg.exe not found in archive");
                }
            } else {
                status.ffmpeg.state = DT_TOOL_ERROR;
            }
        } else {
            status.ffmpeg.state = DT_TOOL_ERROR;
        }
        win_rmtree(tmp_dir);
        notify_tools_state(&status, status_cb, user_data);
    }

    if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
        if (out_status) *out_status = status;
        return false;
    }

    /* 3. deno.exe */
    if (status.deno.state != DT_TOOL_READY) {
        char zip_path[DT_MAX_PATH];
        char ext_dir[DT_MAX_PATH];
        snprintf(zip_path, sizeof(zip_path), "%s\\deno.zip", tmp_dir);
        snprintf(ext_dir, sizeof(ext_dir), "%s\\deno_extract", tmp_dir);
        win_mkdirs(tmp_dir);
        win_rmtree(ext_dir);

        status.deno.state = DT_TOOL_DOWNLOADING;
        status.deno.progress_01 = 0.0f;
        status.deno.error[0] = '\0';
        DtToolDlCtx ctx = { &status, &status.deno, status_cb, user_data, "deno.exe" };
        notify_tools_state(&status, status_cb, user_data);

        if (dt_http_download_file(DT_DENO_URL, zip_path, proxy_url, proxy_user, proxy_pass,
                                  on_tool_dl_chunk, &ctx, cancel_flag, abort_ctrl,
                                  status.deno.error, sizeof(status.deno.error))) {
            status.deno.state = DT_TOOL_EXTRACTING;
            snprintf(status.status_text, sizeof(status.status_text), "Extracting deno...");
            notify_tools_state(&status, status_cb, user_data);

            if (unzip_with_tar(zip_path, ext_dir, status.deno.error, sizeof(status.deno.error))) {
                char found_deno[DT_MAX_PATH] = {0};
                char dst_deno[DT_MAX_PATH];
                snprintf(dst_deno, sizeof(dst_deno), "%s\\deno.exe", bin_dir);

                if (win_find_in_tree(ext_dir, "deno.exe", found_deno, sizeof(found_deno)) &&
                    dt_win32_move_replace(found_deno, dst_deno)) {
                    status.deno.state = DT_TOOL_READY;
                    status.deno.progress_01 = 1.0f;
                    if (!read_exe_version(dst_deno, cancel_flag, status.deno.version, sizeof(status.deno.version))) {
                        snprintf(status.deno.version, sizeof(status.deno.version), "installed");
                    }
                } else {
                    status.deno.state = DT_TOOL_ERROR;
                    snprintf(status.deno.error, sizeof(status.deno.error), "deno.exe not found in archive");
                }
            } else {
                status.deno.state = DT_TOOL_ERROR;
            }
        } else {
            status.deno.state = DT_TOOL_ERROR;
        }
        win_rmtree(tmp_dir);
        notify_tools_state(&status, status_cb, user_data);
    }

    if (status.ytdlp.state == DT_TOOL_READY &&
        status.ffmpeg.state == DT_TOOL_READY &&
        status.deno.state == DT_TOOL_READY) {
        snprintf(status.status_text, sizeof(status.status_text), "All tools ready");
    } else {
        snprintf(status.status_text, sizeof(status.status_text), "One or more tools failed to install");
    }
    notify_tools_state(&status, status_cb, user_data);

    if (out_status) *out_status = status;
    return status.all_ready;
}

bool tools_self_update_ytdlp(const char *bin_dir,
                           const char *proxy_url,
                           const char *proxy_user,
                           const char *proxy_pass,
                           volatile LONG *cancel_flag,
                           DtHttpAbortCtrl *abort_ctrl,
                           DtToolsStatusCb status_cb,
                           void *user_data,
                           DtToolsStatus *out_status) {
    DtToolsStatus status;
    tools_probe_all(bin_dir, &status);

    char ytdlp_path[DT_MAX_PATH];
    snprintf(ytdlp_path, sizeof(ytdlp_path), "%s\\yt-dlp.exe", bin_dir);

    if (!dt_win32_file_exists(ytdlp_path)) {
        return tools_install_missing(bin_dir, proxy_url, proxy_user, proxy_pass,
                               cancel_flag, abort_ctrl, status_cb, user_data, out_status);
    }

    status.ytdlp.state = DT_TOOL_UPDATING;
    status.ytdlp.error[0] = '\0';
    snprintf(status.status_text, sizeof(status.status_text), "Updating yt-dlp...");
    notify_tools_state(&status, status_cb, user_data);

    const char *argv[4] = { ytdlp_path, "-U", NULL, NULL };
    int argc = 2;
    char proxy_arg[DT_MAX_URL + DT_MAX_PROXY_USER + DT_MAX_PROXY_PASS + 16] = {0};
    if (proxy_url && proxy_url[0]) {
        build_proxy_uri(proxy_url, proxy_user, proxy_pass, proxy_arg, sizeof(proxy_arg));
        argv[2] = "--proxy";
        argv[3] = proxy_arg;
        argc = 4;
    }

    DtProc proc;
    char err[256] = {0};
    bool ok = false;
    if (dt_proc_start(argv, argc, bin_dir, &proc, err, sizeof(err))) {
        char line[512];
        while (dt_proc_read_stdout_line(&proc, line, sizeof(line), cancel_flag) > 0) {}
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            dt_proc_kill(&proc);
        }
        DWORD exit_code = 1;
        char stderr_tail[512] = {0};
        dt_proc_wait_and_close(&proc, &exit_code, stderr_tail, sizeof(stderr_tail));
        ok = (exit_code == 0);
        if (!ok) {
            snprintf(status.ytdlp.error, sizeof(status.ytdlp.error), "%s",
                     stderr_tail[0] ? stderr_tail : "yt-dlp -U failed");
        }
    } else {
        snprintf(status.ytdlp.error, sizeof(status.ytdlp.error), "%s", err);
    }

    tools_probe_all(bin_dir, &status);
    if (ok) {
        snprintf(status.status_text, sizeof(status.status_text), "yt-dlp updated (%s)", status.ytdlp.version);
    } else if (status.ytdlp.error[0]) {
        snprintf(status.status_text, sizeof(status.status_text), "yt-dlp update failed");
    }
    notify_tools_state(&status, status_cb, user_data);
    if (out_status) *out_status = status;
    return ok;
}
