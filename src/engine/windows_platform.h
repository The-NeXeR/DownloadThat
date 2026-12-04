#ifndef WINDOWS_PLATFORM_H
#define WINDOWS_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <windows.h>
#include <winhttp.h>

/* ============================================================================
 * UTF-8 <-> UTF-16 Boundary Helpers
 * ========================================================================= */

wchar_t *dt_utf8_to_wide(const char *utf8);
char    *dt_wide_to_utf8(const wchar_t *wide);

bool dt_utf8_to_wide_buf(const char *utf8, wchar_t *out, size_t out_cap);
bool dt_wide_to_utf8_buf(const wchar_t *wide, char *out, size_t out_cap);

/* ============================================================================
 * Filesystem, Paths, Disk & Shell Helpers
 * ========================================================================= */

bool dt_win32_get_exe_dir(char *out_utf8, size_t out_cap);
bool win_mkdirs(const char *dir_utf8);
bool dt_win32_file_exists(const char *path_utf8);
bool dt_win32_dir_exists(const char *path_utf8);
bool dt_win32_file_size(const char *path_utf8, uint64_t *out_bytes);
bool dt_win32_move_replace(const char *src_utf8, const char *dst_utf8);
bool dt_win32_delete_file(const char *path_utf8);
bool win_rmtree(const char *dir_utf8);
bool win_slurp_file(const char *path_utf8, char **out_buf, size_t *out_len);
bool win_find_in_tree(const char *root_dir_utf8,
                                  const char *filename_utf8,
                                  char *out_path_utf8,
                                  size_t out_cap);
bool win_disk_free(const char *path_utf8,
                             uint64_t *out_free_bytes,
                             uint64_t *out_total_bytes);

bool win_find_media_file(const char *path_utf8, char *out_utf8, size_t out_cap);
bool win_open_file(const char *path_utf8);
bool win_show_in_explorer(const char *path_utf8);

/* Clipboard & OS Post-Batch Helpers */
uint32_t dt_win32_get_clipboard_sequence(void);
char    *dt_win32_read_clipboard_text(void); /* Caller must free() */
void     dt_win32_play_notify_sound(void);
bool     dt_win32_show_toast(const char *title_utf8, const char *body_utf8);
bool     dt_win32_sleep_system(void);
bool     dt_win32_schedule_shutdown(int delay_seconds, const char *reason_utf8);

/* ============================================================================
 * Command Line Quoting (Matches CommandLineToArgvW Rules)
 * ========================================================================= */

char *win_join_argv(const char *const *argv, int argc);

/* ============================================================================
 * Child Process Management (Job Objects + Deadlock-Free Pipes)
 * ========================================================================= */

#define DT_PROC_STDERR_CAP 16384

typedef struct DtProc {
    HANDLE job;
    HANDLE process;
    HANDLE thread;
    HANDLE stdout_read;
    HANDLE stderr_read;
    HANDLE stderr_thread;
    DWORD  pid;
    bool   in_job;

    char   stderr_buf[DT_PROC_STDERR_CAP];
    size_t stderr_len;
    CRITICAL_SECTION stderr_lock;

    char   line_accum[8192];
    size_t line_len;
    bool   stdout_eof;
} DtProc;

bool dt_proc_start(const char *const *argv,
                   int argc,
                   const char *work_dir_utf8,
                   DtProc *out_proc,
                   char *err_buf,
                   size_t err_cap);

int dt_proc_read_stdout_line(DtProc *proc,
                             char *line_buf,
                             size_t line_cap,
                             volatile LONG *cancel_flag);

/* Reads entire stdout stream as raw bytes (for large JSON payloads). Caller frees *out_buf. */
bool dt_proc_read_stdout_all(DtProc *proc,
                             char **out_buf,
                             size_t *out_len,
                             size_t max_bytes,
                             volatile LONG *cancel_flag);

void dt_proc_kill(DtProc *proc);

bool dt_proc_wait_and_close(DtProc *proc,
                            DWORD *out_exit_code,
                            char *stderr_out,
                            size_t stderr_cap);

/* ============================================================================
 * HTTP Download (with Safe Abort Controller) & Proxy Testing
 * ========================================================================= */

typedef struct DtHttpAbortCtrl {
    CRITICAL_SECTION lock;
    HINTERNET        active_session;
    bool             aborted;
} DtHttpAbortCtrl;

void dt_http_abort_init(DtHttpAbortCtrl *ctrl);
void dt_http_abort_trigger(DtHttpAbortCtrl *ctrl);
void dt_http_abort_reset(DtHttpAbortCtrl *ctrl);
void dt_http_abort_destroy(DtHttpAbortCtrl *ctrl);

typedef void (*DtHttpProgressFn)(uint64_t downloaded, uint64_t total, void *user_data);

bool dt_http_download_file(const char *url_utf8,
                           const char *dest_path_utf8,
                           const char *proxy_url,
                           const char *proxy_user,
                           const char *proxy_pass,
                           DtHttpProgressFn progress_cb,
                           void *user_data,
                           volatile LONG *cancel_flag,
                           DtHttpAbortCtrl *abort_ctrl,
                           char *err_buf,
                           size_t err_cap);

bool dt_proxy_test_sync(const char *proxy_url,
                        const char *proxy_user,
                        const char *proxy_pass,
                        int32_t *out_latency_ms,
                        char *msg_buf,
                        size_t msg_cap);

#endif /* WINDOWS_PLATFORM_H */
