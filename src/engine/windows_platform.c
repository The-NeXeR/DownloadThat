#include "windows_platform.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <winhttp.h>
#include <shellapi.h>
#include <objbase.h>
#include <powrprof.h>
#include <bcrypt.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

wchar_t *dt_utf8_to_wide(const char *utf8) {
    if (!utf8) return NULL;
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (needed <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)needed * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, needed) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

char *dt_wide_to_utf8(const wchar_t *wide) {
    if (!wide) return NULL;
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    if (needed <= 0) return NULL;
    char *u = (char *)malloc((size_t)needed);
    if (!u) return NULL;
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, u, needed, NULL, NULL) <= 0) {
        free(u);
        return NULL;
    }
    return u;
}

bool dt_utf8_to_wide_buf(const char *utf8, wchar_t *out, size_t out_cap) {
    if (!out || out_cap == 0) return false;
    out[0] = L'\0';
    if (!utf8 || utf8[0] == '\0') return true;
    int written = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, (int)out_cap);
    if (written <= 0) {
        out[0] = L'\0';
        return false;
    }
    out[out_cap - 1] = L'\0';
    return true;
}

bool dt_wide_to_utf8_buf(const wchar_t *wide, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return false;
    out[0] = '\0';
    if (!wide || wide[0] == L'\0') return true;
    int written = WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)out_cap, NULL, NULL);
    if (written <= 0) {
        out[0] = L'\0';
        return false;
    }
    out[out_cap - 1] = L'\0';
    return true;
}

static void dt_format_win32_err(DWORD err, char *out, size_t cap) {
    if (!out || cap == 0) return;
    wchar_t wbuf[512];
    DWORD n = FormatMessageW(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        wbuf, (DWORD)(sizeof(wbuf) / sizeof(wbuf[0])), NULL);
    if (n == 0) {
        snprintf(out, cap, "Win32 error %lu", (unsigned long)err);
        return;
    }
    while (n > 0 && (wbuf[n - 1] == L'\r' || wbuf[n - 1] == L'\n' || wbuf[n - 1] == L' ')) {
        wbuf[--n] = L'\0';
    }
    dt_wide_to_utf8_buf(wbuf, out, cap);
}

bool dt_win32_get_exe_dir(char *out_utf8, size_t out_cap) {
    if (!out_utf8 || out_cap == 0) return false;
    wchar_t wpath[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(NULL, wpath, (DWORD)(sizeof(wpath) / sizeof(wpath[0])));
    if (len == 0 || len >= (DWORD)(sizeof(wpath) / sizeof(wpath[0]))) return false;
    for (DWORD i = len; i > 0; --i) {
        if (wpath[i - 1] == L'\\' || wpath[i - 1] == L'/') {
            wpath[i - 1] = L'\0';
            break;
        }
    }
    return dt_wide_to_utf8_buf(wpath, out_utf8, out_cap);
}

bool dt_win32_get_exe_path(char *out_utf8, size_t out_cap) {
    if (!out_utf8 || out_cap == 0) return false;
    wchar_t wpath[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(NULL, wpath, (DWORD)(sizeof(wpath) / sizeof(wpath[0])));
    if (len == 0 || len >= (DWORD)(sizeof(wpath) / sizeof(wpath[0]))) return false;
    return dt_wide_to_utf8_buf(wpath, out_utf8, out_cap);
}

bool dt_win32_dir_writable(const char *dir_utf8) {
    if (!dir_utf8 || dir_utf8[0] == '\0') return false;
    char probe[1200];
    snprintf(probe, sizeof(probe), "%s\\.dt_write_test_%lu.tmp",
             dir_utf8, (unsigned long)GetCurrentProcessId());
    wchar_t *wprobe = dt_utf8_to_wide(probe);
    if (!wprobe) return false;
    HANDLE h = CreateFileW(wprobe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    free(wprobe);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

bool win_mkdirs(const char *dir_utf8) {
    if (!dir_utf8 || dir_utf8[0] == '\0') return false;
    wchar_t *wdir = dt_utf8_to_wide(dir_utf8);
    if (!wdir) return false;

    size_t len = wcslen(wdir);
    for (size_t i = 0; i < len; ++i) {
        if (wdir[i] == L'/') wdir[i] = L'\\';
    }
    while (len > 3 && wdir[len - 1] == L'\\') {
        wdir[--len] = L'\0';
    }

    size_t start = 0;
    if (len >= 2 && wdir[1] == L':') {
        start = 3;
    } else if (len >= 2 && wdir[0] == L'\\' && wdir[1] == L'\\') {
        start = 2;
    }

    bool ok = true;
    for (size_t i = start; i <= len; ++i) {
        if (wdir[i] == L'\\' || wdir[i] == L'\0') {
            wchar_t saved = wdir[i];
            wdir[i] = L'\0';
            if (wdir[0] != L'\0') {
                if (!CreateDirectoryW(wdir, NULL)) {
                    DWORD err = GetLastError();
                    if (err != ERROR_ALREADY_EXISTS) {
                        ok = false;
                        wdir[i] = saved;
                        break;
                    }
                }
            }
            wdir[i] = saved;
        }
    }

    free(wdir);
    return ok;
}

bool dt_win32_file_exists(const char *path_utf8) {
    wchar_t *w = dt_utf8_to_wide(path_utf8);
    if (!w) return false;
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool dt_win32_dir_exists(const char *path_utf8) {
    wchar_t *w = dt_utf8_to_wide(path_utf8);
    if (!w) return false;
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool dt_win32_file_size(const char *path_utf8, uint64_t *out_bytes) {
    if (!out_bytes) return false;
    *out_bytes = 0;
    wchar_t *w = dt_utf8_to_wide(path_utf8);
    if (!w) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    BOOL ok = GetFileAttributesExW(w, GetFileExInfoStandard, &fad);
    free(w);
    if (!ok) return false;
    ULARGE_INTEGER li;
    li.HighPart = fad.nFileSizeHigh;
    li.LowPart = fad.nFileSizeLow;
    *out_bytes = li.QuadPart;
    return true;
}

bool dt_win32_move_replace(const char *src_utf8, const char *dst_utf8) {
    wchar_t *wsrc = dt_utf8_to_wide(src_utf8);
    wchar_t *wdst = dt_utf8_to_wide(dst_utf8);
    if (!wsrc || !wdst) {
        free(wsrc);
        free(wdst);
        return false;
    }
    BOOL ok = MoveFileExW(wsrc, wdst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    free(wsrc);
    free(wdst);
    return ok != FALSE;
}

bool dt_win32_delete_file(const char *path_utf8) {
    wchar_t *w = dt_utf8_to_wide(path_utf8);
    if (!w) return false;
    BOOL ok = DeleteFileW(w);
    DWORD err = GetLastError();
    free(w);
    return ok != FALSE || err == ERROR_FILE_NOT_FOUND;
}

static bool dt_delete_dir_w(const wchar_t *wdir) {
    size_t len = wcslen(wdir);
    wchar_t *pattern = (wchar_t *)malloc((len + 4) * sizeof(wchar_t));
    if (!pattern) return false;
    swprintf(pattern, len + 4, L"%ls\\*", wdir);

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW(pattern, &fd);
    free(pattern);

    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
                continue;
            }
            size_t sub_cap = len + wcslen(fd.cFileName) + 2;
            wchar_t *sub = (wchar_t *)malloc(sub_cap * sizeof(wchar_t));
            if (!sub) continue;
            swprintf(sub, sub_cap, L"%ls\\%ls", wdir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                dt_delete_dir_w(sub);
            } else {
                SetFileAttributesW(sub, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(sub);
            }
            free(sub);
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }

    return RemoveDirectoryW(wdir) != FALSE;
}

bool win_rmtree(const char *dir_utf8) {
    wchar_t *w = dt_utf8_to_wide(dir_utf8);
    if (!w) return false;
    DWORD attr = GetFileAttributesW(w);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        free(w);
        return true;
    }
    bool ok = dt_delete_dir_w(w);
    free(w);
    return ok;
}

bool win_slurp_file(const char *path_utf8, char **out_buf, size_t *out_len) {
    if (!out_buf || !out_len) return false;
    *out_buf = NULL;
    *out_len = 0;

    wchar_t *w = dt_utf8_to_wide(path_utf8);
    if (!w) return false;

    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (64LL * 1024LL * 1024LL)) {
        CloseHandle(h);
        return false;
    }

    size_t total = (size_t)sz.QuadPart;
    char *buf = (char *)malloc(total + 1);
    if (!buf) {
        CloseHandle(h);
        return false;
    }

    size_t read_total = 0;
    while (read_total < total) {
        DWORD chunk = 0;
        DWORD want = (DWORD)((total - read_total) > 65536 ? 65536 : (total - read_total));
        if (!ReadFile(h, buf + read_total, want, &chunk, NULL)) {
            free(buf);
            CloseHandle(h);
            return false;
        }
        if (chunk == 0) break;
        read_total += chunk;
    }
    CloseHandle(h);

    buf[read_total] = '\0';
    *out_buf = buf;
    *out_len = read_total;
    return true;
}

static bool dt_find_file_w(const wchar_t *dir, const wchar_t *target, wchar_t *out, size_t out_cap) {
    size_t len = wcslen(dir);
    wchar_t *pattern = (wchar_t *)malloc((len + 4) * sizeof(wchar_t));
    if (!pattern) return false;
    swprintf(pattern, len + 4, L"%ls\\*", dir);

    WIN32_FIND_DATAW fd;
    HANDLE hFind = FindFirstFileW(pattern, &fd);
    free(pattern);
    if (hFind == INVALID_HANDLE_VALUE) return false;

    bool found = false;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
            continue;
        }
        size_t sub_cap = len + wcslen(fd.cFileName) + 2;
        wchar_t *sub = (wchar_t *)malloc(sub_cap * sizeof(wchar_t));
        if (!sub) continue;
        swprintf(sub, sub_cap, L"%ls\\%ls", dir, fd.cFileName);

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (dt_find_file_w(sub, target, out, out_cap)) {
                found = true;
                free(sub);
                break;
            }
        } else if (_wcsicmp(fd.cFileName, target) == 0) {
            wcsncpy_s(out, out_cap, sub, _TRUNCATE);
            found = true;
            free(sub);
            break;
        }
        free(sub);
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
    return found;
}

bool win_find_in_tree(const char *root_dir_utf8,
                                  const char *filename_utf8,
                                  char *out_path_utf8,
                                  size_t out_cap) {
    wchar_t *wroot = dt_utf8_to_wide(root_dir_utf8);
    wchar_t *wfile = dt_utf8_to_wide(filename_utf8);
    if (!wroot || !wfile) {
        free(wroot);
        free(wfile);
        return false;
    }
    wchar_t wout[MAX_PATH * 4];
    bool ok = dt_find_file_w(wroot, wfile, wout, sizeof(wout) / sizeof(wout[0]));
    free(wroot);
    free(wfile);
    if (!ok) return false;
    return dt_wide_to_utf8_buf(wout, out_path_utf8, out_cap);
}

bool win_disk_free(const char *path_utf8,
                             uint64_t *out_free_bytes,
                             uint64_t *out_total_bytes) {
    if (out_free_bytes) *out_free_bytes = 0;
    if (out_total_bytes) *out_total_bytes = 0;

    wchar_t *wpath = dt_utf8_to_wide(path_utf8);
    if (!wpath) return false;

    ULARGE_INTEGER avail = {0}, total = {0}, free_total = {0};
    BOOL ok = GetDiskFreeSpaceExW(wpath, &avail, &total, &free_total);
    if (!ok && wcslen(wpath) >= 3 && wpath[1] == L':') {
        wchar_t root[4] = { wpath[0], L':', L'\\', L'\0' };
        ok = GetDiskFreeSpaceExW(root, &avail, &total, &free_total);
    }
    free(wpath);
    if (!ok) return false;

    if (out_free_bytes) *out_free_bytes = avail.QuadPart;
    if (out_total_bytes) *out_total_bytes = total.QuadPart;
    return true;
}

static bool is_temp_ext_w(const wchar_t *name) {
    if (!name) return false;
    const wchar_t *dot = wcsrchr(name, L'.');
    if (!dot) return false;
    return (_wcsicmp(dot, L".part") == 0 ||
            _wcsicmp(dot, L".ytdl") == 0 ||
            _wcsicmp(dot, L".temp") == 0);
}

bool win_find_media_file(const char *path_utf8, char *out_utf8, size_t out_cap) {
    if (out_utf8 && out_cap > 0) out_utf8[0] = '\0';
    if (!path_utf8 || !path_utf8[0] || !out_utf8 || out_cap == 0) return false;

    wchar_t *w = dt_utf8_to_wide(path_utf8);
    if (!w) return false;
    for (size_t i = 0; w[i] != L'\0'; ++i) {
        if (w[i] == L'/') w[i] = L'\\';
    }

    DWORD attr = GetFileAttributesW(w);
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        bool ok = dt_wide_to_utf8_buf(w, out_utf8, out_cap);
        free(w);
        return ok;
    }

    const wchar_t *slash = wcsrchr(w, L'\\');
    if (!slash || slash == w) {
        free(w);
        return false;
    }

    size_t dir_len = (size_t)(slash - w);
    const wchar_t *fname = slash + 1;
    const wchar_t *close_b = wcsrchr(fname, L']');
    const wchar_t *open_b = NULL;
    if (close_b) {
        for (const wchar_t *p = close_b; p > fname; --p) {
            if (p[-1] == L'[') {
                open_b = p - 1;
                break;
            }
        }
    }
    if (!open_b || !close_b) {
        free(w);
        return false;
    }

    size_t tag_len = (size_t)(close_b - open_b + 1);
    if (tag_len < 5 || tag_len > 66) {
        free(w);
        return false;
    }

    wchar_t tag[72];
    wmemcpy(tag, open_b, tag_len);
    tag[tag_len] = L'\0';

    wchar_t *pattern = (wchar_t *)malloc((dir_len + 4) * sizeof(wchar_t));
    if (!pattern) {
        free(w);
        return false;
    }
    wmemcpy(pattern, w, dir_len);
    pattern[dir_len] = L'\\';
    pattern[dir_len + 1] = L'*';
    pattern[dir_len + 2] = L'\0';

    WIN32_FIND_DATAW ffd;
    HANDLE hFind = FindFirstFileW(pattern, &ffd);
    free(pattern);
    if (hFind == INVALID_HANDLE_VALUE) {
        free(w);
        return false;
    }

    bool matched = false;
    do {
        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (is_temp_ext_w(ffd.cFileName)) continue;
        if (wcsstr(ffd.cFileName, tag) != NULL) {
            size_t name_len = wcslen(ffd.cFileName);
            wchar_t *full = (wchar_t *)malloc((dir_len + 1 + name_len + 1) * sizeof(wchar_t));
            if (full) {
                wmemcpy(full, w, dir_len);
                full[dir_len] = L'\\';
                wmemcpy(full + dir_len + 1, ffd.cFileName, name_len + 1);
                matched = dt_wide_to_utf8_buf(full, out_utf8, out_cap);
                free(full);
            }
            break;
        }
    } while (FindNextFileW(hFind, &ffd));

    FindClose(hFind);
    free(w);
    return matched;
}

bool win_open_file(const char *path_utf8) {
    char resolved[1024];
    if (!win_find_media_file(path_utf8, resolved, sizeof(resolved))) {
        return false;
    }

    wchar_t *w = dt_utf8_to_wide(resolved);
    if (!w) return false;

    wchar_t *wdir = _wcsdup(w);
    if (wdir) {
        wchar_t *slash = wcsrchr(wdir, L'\\');
        if (slash) *slash = L'\0';
        else {
            free(wdir);
            wdir = NULL;
        }
    }

    HRESULT hr_com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    SHELLEXECUTEINFOW sei = { 0 };
    sei.cbSize = sizeof(sei);
    sei.lpVerb = NULL;
    sei.lpFile = w;
    sei.lpDirectory = wdir;
    sei.nShow = SW_SHOWNORMAL;

    BOOL ok = ShellExecuteExW(&sei);
    if (!ok) {
        sei.lpVerb = L"open";
        ok = ShellExecuteExW(&sei);
    }

    if (SUCCEEDED(hr_com)) {
        CoUninitialize();
    }
    free(wdir);
    free(w);
    return ok != FALSE;
}

bool win_show_in_explorer(const char *path_utf8) {
    if (!path_utf8 || path_utf8[0] == '\0') return false;

    char resolved[1024];
    const char *target = win_find_media_file(path_utf8, resolved, sizeof(resolved))
                             ? resolved
                             : path_utf8;

    wchar_t *w = dt_utf8_to_wide(target);
    if (!w) return false;

    for (size_t i = 0; w[i] != L'\0'; ++i) {
        if (w[i] == L'/') w[i] = L'\\';
    }

    DWORD attr = GetFileAttributesW(w);
    HINSTANCE res;
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        size_t len = wcslen(w);
        wchar_t *param = (wchar_t *)malloc((len + 16) * sizeof(wchar_t));
        if (!param) {
            free(w);
            return false;
        }
        swprintf(param, len + 16, L"/select,\"%ls\"", w);
        res = ShellExecuteW(NULL, L"open", L"explorer.exe", param, NULL, SW_SHOWNORMAL);
        free(param);
    } else {
        if (attr == INVALID_FILE_ATTRIBUTES) {
            wchar_t *slash = wcsrchr(w, L'\\');
            if (slash) *slash = L'\0';
        }
        res = ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL);
    }
    free(w);
    return ((INT_PTR)res) > 32;
}

bool win_open_url(const char *url_utf8) {
    if (!url_utf8) return false;
    if (strncmp(url_utf8, "https://", 8) != 0 && strncmp(url_utf8, "http://", 7) != 0) {
        return false;
    }
    wchar_t *wurl = dt_utf8_to_wide(url_utf8);
    if (!wurl) return false;
    HINSTANCE res = ShellExecuteW(NULL, L"open", wurl, NULL, NULL, SW_SHOWNORMAL);
    free(wurl);
    return ((INT_PTR)res) > 32;
}

uint32_t dt_win32_get_clipboard_sequence(void) {
    return (uint32_t)GetClipboardSequenceNumber();
}

char *dt_win32_read_clipboard_text(void) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return NULL;
    if (!OpenClipboard(NULL)) return NULL;

    char *result = NULL;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t *wtext = (const wchar_t *)GlobalLock(hData);
        if (wtext) {
            result = dt_wide_to_utf8(wtext);
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return result;
}

void dt_win32_play_notify_sound(void) {
    MessageBeep(MB_ICONASTERISK);
}

bool dt_win32_show_toast(const char *title_utf8, const char *body_utf8) {
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"DownloadThatNotify", 0,
                                0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    if (!hwnd) return false;

    NOTIFYICONDATAW nid = {0};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_INFO;
    nid.hIcon = LoadIconW(NULL, (LPCWSTR)(ULONG_PTR)32516);
    nid.dwInfoFlags = NIIF_INFO;
    dt_utf8_to_wide_buf("DownloadThat", nid.szTip, sizeof(nid.szTip) / sizeof(nid.szTip[0]));
    dt_utf8_to_wide_buf(title_utf8 ? title_utf8 : "DownloadThat",
                        nid.szInfoTitle, sizeof(nid.szInfoTitle) / sizeof(nid.szInfoTitle[0]));
    dt_utf8_to_wide_buf(body_utf8 ? body_utf8 : "",
                        nid.szInfo, sizeof(nid.szInfo) / sizeof(nid.szInfo[0]));

    BOOL added = Shell_NotifyIconW(NIM_ADD, &nid);
    if (added) {
        Sleep(150);
        Shell_NotifyIconW(NIM_DELETE, &nid);
    }
    DestroyWindow(hwnd);
    return added != FALSE;
}

bool dt_win32_sleep_system(void) {
    return SetSuspendState(FALSE, FALSE, FALSE) != FALSE;
}

bool dt_win32_schedule_shutdown(int delay_seconds, const char *reason_utf8) {
    if (delay_seconds < 10) delay_seconds = 10;
    char delay_str[16];
    snprintf(delay_str, sizeof(delay_str), "%d", delay_seconds);

    const char *argv[6] = {
        "shutdown.exe", "/s", "/t", delay_str, "/c",
        reason_utf8 ? reason_utf8 : "DownloadThat batch complete"
    };
    DtProc proc;
    char err[128];
    if (!dt_proc_start(argv, 6, NULL, &proc, err, sizeof(err))) return false;
    DWORD exit_code = 1;
    dt_proc_wait_and_close(&proc, &exit_code, NULL, 0);
    return exit_code == 0;
}

typedef struct DtStrBuf {
    char  *data;
    size_t len;
    size_t cap;
} DtStrBuf;

static bool sb_push(DtStrBuf *sb, char c) {
    if (sb->len + 2 > sb->cap) {
        size_t next = sb->cap ? sb->cap * 2 : 256;
        char *p = (char *)realloc(sb->data, next);
        if (!p) return false;
        sb->data = p;
        sb->cap = next;
    }
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
    return true;
}

static bool sb_push_quoted(DtStrBuf *sb, const char *arg) {
    if (!arg) arg = "";
    bool need_quotes = (arg[0] == '\0');
    for (const char *p = arg; *p && !need_quotes; ++p) {
        if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\v' || *p == '"') {
            need_quotes = true;
        }
    }

    if (!need_quotes) {
        for (const char *p = arg; *p; ++p) {
            if (!sb_push(sb, *p)) return false;
        }
        return true;
    }

    if (!sb_push(sb, '"')) return false;
    for (const char *p = arg; ; ++p) {
        size_t backslashes = 0;
        while (*p == '\\') {
            ++backslashes;
            ++p;
        }
        if (*p == '\0') {
            for (size_t i = 0; i < backslashes * 2; ++i) {
                if (!sb_push(sb, '\\')) return false;
            }
            break;
        } else if (*p == '"') {
            for (size_t i = 0; i < backslashes * 2 + 1; ++i) {
                if (!sb_push(sb, '\\')) return false;
            }
            if (!sb_push(sb, '"')) return false;
        } else {
            for (size_t i = 0; i < backslashes; ++i) {
                if (!sb_push(sb, '\\')) return false;
            }
            if (!sb_push(sb, *p)) return false;
        }
    }
    return sb_push(sb, '"');
}

char *win_join_argv(const char *const *argv, int argc) {
    DtStrBuf sb = {0};
    for (int i = 0; i < argc; ++i) {
        if (i > 0 && !sb_push(&sb, ' ')) {
            free(sb.data);
            return NULL;
        }
        if (!sb_push_quoted(&sb, argv[i])) {
            free(sb.data);
            return NULL;
        }
    }
    if (!sb.data) {
        sb.data = (char *)calloc(1, 1);
    }
    return sb.data;
}

static DWORD WINAPI stderr_reader_thread(LPVOID param) {
    DtProc *proc = (DtProc *)param;
    char buf[1024];
    DWORD nread = 0;

    while (ReadFile(proc->stderr_read, buf, sizeof(buf), &nread, NULL) && nread > 0) {
        EnterCriticalSection(&proc->stderr_lock);
        if (proc->stderr_len + nread < DT_PROC_STDERR_CAP) {
            memcpy(proc->stderr_buf + proc->stderr_len, buf, nread);
            proc->stderr_len += nread;
            proc->stderr_buf[proc->stderr_len] = '\0';
        } else {
            size_t keep = DT_PROC_STDERR_CAP / 2;
            if (proc->stderr_len > keep) {
                memmove(proc->stderr_buf, proc->stderr_buf + (proc->stderr_len - keep), keep);
                proc->stderr_len = keep;
            }
            size_t room = DT_PROC_STDERR_CAP - 1 - proc->stderr_len;
            size_t copy = nread < room ? nread : room;
            memcpy(proc->stderr_buf + proc->stderr_len, buf, copy);
            proc->stderr_len += copy;
            proc->stderr_buf[proc->stderr_len] = '\0';
        }
        LeaveCriticalSection(&proc->stderr_lock);
    }
    return 0;
}

bool dt_proc_start(const char *const *argv,
                   int argc,
                   const char *work_dir_utf8,
                   DtProc *out_proc,
                   char *err_buf,
                   size_t err_cap) {
    if (!argv || argc <= 0 || !out_proc) return false;
    memset(out_proc, 0, sizeof(*out_proc));
    InitializeCriticalSection(&out_proc->stderr_lock);

    char *cmdline_utf8 = win_join_argv(argv, argc);
    if (!cmdline_utf8) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Out of memory building command line");
        DeleteCriticalSection(&out_proc->stderr_lock);
        return false;
    }
    wchar_t *wcmd = dt_utf8_to_wide(cmdline_utf8);
    free(cmdline_utf8);
    wchar_t *wwork = (work_dir_utf8 && work_dir_utf8[0]) ? dt_utf8_to_wide(work_dir_utf8) : NULL;
    if (!wcmd) {
        free(wwork);
        DeleteCriticalSection(&out_proc->stderr_lock);
        return false;
    }

    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (!job) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        free(wcmd);
        free(wwork);
        DeleteCriticalSection(&out_proc->stderr_lock);
        return false;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli = {0};
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE stdout_r = NULL, stdout_w = NULL;
    HANDLE stderr_r = NULL, stderr_w = NULL;
    HANDLE nul_in = INVALID_HANDLE_VALUE;

    if (!CreatePipe(&stdout_r, &stdout_w, &sa, 0) ||
        !CreatePipe(&stderr_r, &stderr_w, &sa, 0)) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        if (stdout_r) CloseHandle(stdout_r);
        if (stdout_w) CloseHandle(stdout_w);
        if (stderr_r) CloseHandle(stderr_r);
        if (stderr_w) CloseHandle(stderr_w);
        CloseHandle(job);
        free(wcmd);
        free(wwork);
        DeleteCriticalSection(&out_proc->stderr_lock);
        return false;
    }

    SetHandleInformation(stdout_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(stderr_r, HANDLE_FLAG_INHERIT, 0);

    nul_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

    STARTUPINFOW si = {0};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = (nul_in != INVALID_HANDLE_VALUE) ? nul_in : NULL;
    si.hStdOutput = stdout_w;
    si.hStdError = stderr_w;

    PROCESS_INFORMATION pi = {0};
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT;
    BOOL ok = CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, flags, NULL, wwork, &si, &pi);
    DWORD create_err = GetLastError();

    CloseHandle(stdout_w);
    CloseHandle(stderr_w);
    if (nul_in != INVALID_HANDLE_VALUE) CloseHandle(nul_in);
    free(wcmd);
    free(wwork);

    if (!ok) {
        dt_format_win32_err(create_err, err_buf, err_cap);
        CloseHandle(stdout_r);
        CloseHandle(stderr_r);
        CloseHandle(job);
        DeleteCriticalSection(&out_proc->stderr_lock);
        return false;
    }

    out_proc->in_job = (AssignProcessToJobObject(job, pi.hProcess) != FALSE);
    ResumeThread(pi.hThread);

    out_proc->job = job;
    out_proc->process = pi.hProcess;
    out_proc->thread = pi.hThread;
    out_proc->stdout_read = stdout_r;
    out_proc->stderr_read = stderr_r;
    out_proc->pid = pi.dwProcessId;
    out_proc->stderr_thread = CreateThread(NULL, 0, stderr_reader_thread, out_proc, 0, NULL);

    return true;
}

int dt_proc_read_stdout_line(DtProc *proc,
                             char *line_buf,
                             size_t line_cap,
                             volatile LONG *cancel_flag) {
    if (!proc || !line_buf || line_cap == 0) return -1;

    for (;;) {
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            return -1;
        }

        for (size_t i = 0; i < proc->line_len; ++i) {
            if (proc->line_accum[i] == '\n') {
                size_t copy_len = i;
                if (copy_len > 0 && proc->line_accum[copy_len - 1] == '\r') {
                    --copy_len;
                }
                if (copy_len >= line_cap) copy_len = line_cap - 1;
                memcpy(line_buf, proc->line_accum, copy_len);
                line_buf[copy_len] = '\0';

                size_t rem = proc->line_len - (i + 1);
                memmove(proc->line_accum, proc->line_accum + i + 1, rem);
                proc->line_len = rem;
                return 1;
            }
        }

        if (proc->stdout_eof) {
            if (proc->line_len > 0) {
                size_t copy_len = proc->line_len;
                if (copy_len > 0 && proc->line_accum[copy_len - 1] == '\r') --copy_len;
                if (copy_len >= line_cap) copy_len = line_cap - 1;
                memcpy(line_buf, proc->line_accum, copy_len);
                line_buf[copy_len] = '\0';
                proc->line_len = 0;
                return 1;
            }
            return 0;
        }

        DWORD avail = 0;
        if (!PeekNamedPipe(proc->stdout_read, NULL, 0, NULL, &avail, NULL)) {
            DWORD err = GetLastError();
            if (err == ERROR_BROKEN_PIPE) {
                proc->stdout_eof = true;
                continue;
            }
            return -1;
        }

        if (avail == 0) {
            DWORD wait_rc = WaitForSingleObject(proc->process, 20);
            if (wait_rc == WAIT_OBJECT_0) {
                DWORD avail_after = 0;
                if (!PeekNamedPipe(proc->stdout_read, NULL, 0, NULL, &avail_after, NULL) ||
                    avail_after == 0) {
                    proc->stdout_eof = true;
                    continue;
                }
            }
            continue;
        }

        size_t space = sizeof(proc->line_accum) - proc->line_len;
        if (space == 0) {
            size_t copy_len = proc->line_len < (line_cap - 1) ? proc->line_len : (line_cap - 1);
            memcpy(line_buf, proc->line_accum, copy_len);
            line_buf[copy_len] = '\0';
            proc->line_len = 0;
            return 1;
        }

        DWORD to_read = (DWORD)(avail < space ? avail : space);
        DWORD nread = 0;
        if (!ReadFile(proc->stdout_read, proc->line_accum + proc->line_len, to_read, &nread, NULL)) {
            DWORD err = GetLastError();
            if (err == ERROR_BROKEN_PIPE) {
                proc->stdout_eof = true;
                continue;
            }
            return -1;
        }
        if (nread == 0) {
            proc->stdout_eof = true;
            continue;
        }
        proc->line_len += nread;
    }
}

bool dt_proc_read_stdout_all(DtProc *proc,
                             char **out_buf,
                             size_t *out_len,
                             size_t max_bytes,
                             volatile LONG *cancel_flag) {
    if (!proc || !out_buf || !out_len) return false;
    *out_buf = NULL;
    *out_len = 0;

    size_t cap = 65536;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return false;
    buf[0] = '\0';

    for (;;) {
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            free(buf);
            return false;
        }

        DWORD avail = 0;
        if (!PeekNamedPipe(proc->stdout_read, NULL, 0, NULL, &avail, NULL)) {
            if (GetLastError() == ERROR_BROKEN_PIPE) break;
            free(buf);
            return false;
        }

        if (avail == 0) {
            DWORD wait_rc = WaitForSingleObject(proc->process, 20);
            if (wait_rc == WAIT_OBJECT_0) {
                DWORD avail_after = 0;
                if (!PeekNamedPipe(proc->stdout_read, NULL, 0, NULL, &avail_after, NULL) ||
                    avail_after == 0) {
                    break;
                }
            }
            continue;
        }

        if (len + avail + 1 > max_bytes) {
            free(buf);
            return false;
        }

        if (len + avail + 1 > cap) {
            size_t next = cap * 2;
            while (next < len + avail + 1) next *= 2;
            char *p = (char *)realloc(buf, next);
            if (!p) {
                free(buf);
                return false;
            }
            buf = p;
            cap = next;
        }

        DWORD nread = 0;
        if (!ReadFile(proc->stdout_read, buf + len, avail, &nread, NULL)) {
            if (GetLastError() == ERROR_BROKEN_PIPE) break;
            free(buf);
            return false;
        }
        if (nread == 0) break;
        len += nread;
        buf[len] = '\0';
    }

    *out_buf = buf;
    *out_len = len;
    return true;
}

void dt_proc_kill(DtProc *proc) {
    if (!proc) return;
    if (proc->job && proc->in_job) {
        TerminateJobObject(proc->job, 1);
    }
    if (proc->process) {
        TerminateProcess(proc->process, 1);
    }
}

bool dt_proc_wait_and_close(DtProc *proc,
                            DWORD *out_exit_code,
                            char *stderr_out,
                            size_t stderr_cap) {
    if (!proc) return false;
    if (out_exit_code) *out_exit_code = 1;

    if (proc->process) {
        DWORD wait_rc = WaitForSingleObject(proc->process, 5000);
        if (wait_rc != WAIT_OBJECT_0) {
            dt_proc_kill(proc);
            WaitForSingleObject(proc->process, 2000);
        }
        DWORD code = 1;
        if (GetExitCodeProcess(proc->process, &code) && out_exit_code) {
            *out_exit_code = code;
        }
    }

    if (proc->job) {
        CloseHandle(proc->job);
        proc->job = NULL;
    }

    if (proc->stdout_read) {
        CloseHandle(proc->stdout_read);
        proc->stdout_read = NULL;
    }

    if (proc->stderr_thread) {
        if (WaitForSingleObject(proc->stderr_thread, 2000) != WAIT_OBJECT_0) {
            CancelSynchronousIo(proc->stderr_thread);
            WaitForSingleObject(proc->stderr_thread, INFINITE);
        }
        CloseHandle(proc->stderr_thread);
        proc->stderr_thread = NULL;
    }

    if (proc->stderr_read) {
        CloseHandle(proc->stderr_read);
        proc->stderr_read = NULL;
    }

    if (stderr_out && stderr_cap > 0) {
        EnterCriticalSection(&proc->stderr_lock);
        snprintf(stderr_out, stderr_cap, "%s", proc->stderr_buf);
        LeaveCriticalSection(&proc->stderr_lock);
    }

    if (proc->thread) {
        CloseHandle(proc->thread);
        proc->thread = NULL;
    }
    if (proc->process) {
        CloseHandle(proc->process);
        proc->process = NULL;
    }
    DeleteCriticalSection(&proc->stderr_lock);
    return true;
}

void dt_http_abort_init(DtHttpAbortCtrl *ctrl) {
    if (!ctrl) return;
    memset(ctrl, 0, sizeof(*ctrl));
    InitializeCriticalSection(&ctrl->lock);
}

void dt_http_abort_trigger(DtHttpAbortCtrl *ctrl) {
    if (!ctrl) return;
    EnterCriticalSection(&ctrl->lock);
    ctrl->aborted = true;
    if (ctrl->active_session) {
        WinHttpCloseHandle(ctrl->active_session);
        ctrl->active_session = NULL;
    }
    LeaveCriticalSection(&ctrl->lock);
}

void dt_http_abort_reset(DtHttpAbortCtrl *ctrl) {
    if (!ctrl) return;
    EnterCriticalSection(&ctrl->lock);
    ctrl->aborted = false;
    LeaveCriticalSection(&ctrl->lock);
}

void dt_http_abort_destroy(DtHttpAbortCtrl *ctrl) {
    if (!ctrl) return;
    dt_http_abort_trigger(ctrl);
    DeleteCriticalSection(&ctrl->lock);
}

typedef struct DtParsedProxy {
    char     scheme[16];
    char     host[256];
    uint16_t port;
    char     user[128];
    char     pass[128];
    bool     valid;
} DtParsedProxy;

static void dt_parse_proxy_url(const char *proxy_url,
                               const char *user_override,
                               const char *pass_override,
                               DtParsedProxy *out) {
    memset(out, 0, sizeof(*out));
    if (!proxy_url || proxy_url[0] == '\0') return;

    const char *p = proxy_url;
    while (*p == ' ' || *p == '\t') ++p;

    const char *scheme_sep = strstr(p, "://");
    if (scheme_sep) {
        size_t slen = (size_t)(scheme_sep - p);
        if (slen == 0 || slen >= sizeof(out->scheme)) return;
        for (size_t i = 0; i < slen; ++i) {
            out->scheme[i] = (char)tolower((unsigned char)p[i]);
        }
        p = scheme_sep + 3;
    } else {
        snprintf(out->scheme, sizeof(out->scheme), "http");
    }

    const char *slash = strchr(p, '/');
    size_t auth_host_len = slash ? (size_t)(slash - p) : strlen(p);
    if (auth_host_len == 0 || auth_host_len >= 512) return;

    char auth_host[512];
    memcpy(auth_host, p, auth_host_len);
    auth_host[auth_host_len] = '\0';

    char *at = strrchr(auth_host, '@');
    char *hostport = auth_host;
    if (at) {
        *at = '\0';
        hostport = at + 1;
        char *colon = strchr(auth_host, ':');
        if (colon) {
            *colon = '\0';
            snprintf(out->user, sizeof(out->user), "%s", auth_host);
            snprintf(out->pass, sizeof(out->pass), "%s", colon + 1);
        } else {
            snprintf(out->user, sizeof(out->user), "%s", auth_host);
        }
    }

    if (user_override && user_override[0]) snprintf(out->user, sizeof(out->user), "%s", user_override);
    if (pass_override && pass_override[0]) snprintf(out->pass, sizeof(out->pass), "%s", pass_override);

    if (hostport[0] == '[') {
        char *rb = strchr(hostport, ']');
        if (!rb) return;
        *rb = '\0';
        snprintf(out->host, sizeof(out->host), "%s", hostport + 1);
        if (rb[1] == ':') {
            long port_l = strtol(rb + 2, NULL, 10);
            if (port_l <= 0 || port_l > 65535) return;
            out->port = (uint16_t)port_l;
        }
    } else {
        char *colon = strrchr(hostport, ':');
        if (colon) {
            *colon = '\0';
            long port_l = strtol(colon + 1, NULL, 10);
            if (port_l <= 0 || port_l > 65535) return;
            out->port = (uint16_t)port_l;
        }
        snprintf(out->host, sizeof(out->host), "%s", hostport);
    }

    if (out->host[0] == '\0') return;
    if (out->port == 0) {
        out->port = (strncmp(out->scheme, "socks", 5) == 0) ? 1080 : 8080;
    }
    out->valid = true;
}

static void dt_close_session_safe(DtHttpAbortCtrl *ctrl, HINTERNET hSession) {
    if (!hSession) return;
    if (ctrl) {
        EnterCriticalSection(&ctrl->lock);
        if (ctrl->active_session == hSession) {
            ctrl->active_session = NULL;
            WinHttpCloseHandle(hSession);
        }
        LeaveCriticalSection(&ctrl->lock);
    } else {
        WinHttpCloseHandle(hSession);
    }
}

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
                           size_t err_cap) {
    if (!url_utf8 || !dest_path_utf8) return false;

    wchar_t *wurl = dt_utf8_to_wide(url_utf8);
    if (!wurl) return false;

    URL_COMPONENTS uc = {0};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {0};
    wchar_t path[2048] = {0};
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)(sizeof(host) / sizeof(host[0]));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)(sizeof(path) / sizeof(path[0]));

    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        free(wurl);
        return false;
    }
    free(wurl);

    DWORD access_type = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
    wchar_t wproxy_str[512] = {0};
    DtParsedProxy px = {0};
    if (proxy_url && proxy_url[0]) {
        dt_parse_proxy_url(proxy_url, proxy_user, proxy_pass, &px);
        if (px.valid && strncmp(px.scheme, "http", 4) == 0) {
            char hp[320];
            snprintf(hp, sizeof(hp), "%s:%u", px.host, (unsigned)px.port);
            dt_utf8_to_wide_buf(hp, wproxy_str, sizeof(wproxy_str) / sizeof(wproxy_str[0]));
            access_type = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
        }
    }

    if (abort_ctrl) {
        EnterCriticalSection(&abort_ctrl->lock);
        bool aborted = abort_ctrl->aborted;
        LeaveCriticalSection(&abort_ctrl->lock);
        if (aborted) {
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
            return false;
        }
    }

    HINTERNET hSession = WinHttpOpen(
        L"DownloadThat/1.0",
        access_type,
        access_type == WINHTTP_ACCESS_TYPE_NAMED_PROXY ? wproxy_str : WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        return false;
    }

    if (abort_ctrl) {
        EnterCriticalSection(&abort_ctrl->lock);
        if (abort_ctrl->aborted) {
            LeaveCriticalSection(&abort_ctrl->lock);
            WinHttpCloseHandle(hSession);
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
            return false;
        }
        abort_ctrl->active_session = hSession;
        LeaveCriticalSection(&abort_ctrl->lock);
    }

    WinHttpSetTimeouts(hSession, 10000, 15000, 15000, 30000);
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof(redirect_policy));

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    DWORD req_flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path[0] ? path : L"/",
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, req_flags);
    if (!hRequest) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    if (px.valid && px.user[0]) {
        wchar_t *wu = dt_utf8_to_wide(px.user);
        wchar_t *wp = dt_utf8_to_wide(px.pass);
        if (wu && wp) {
            WinHttpSetCredentials(hRequest, WINHTTP_AUTH_TARGET_PROXY,
                                  WINHTTP_AUTH_SCHEME_BASIC, wu, wp, NULL);
        }
        free(wu);
        free(wp);
    }

    if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, NULL)) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    DWORD status_code = 0;
    DWORD sc_size = sizeof(status_code);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sc_size, WINHTTP_NO_HEADER_INDEX);
    if (status_code < 200 || status_code >= 300) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "HTTP %lu", (unsigned long)status_code);
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    uint64_t content_len = 0;
    wchar_t cl_buf[64] = {0};
    DWORD cl_size = sizeof(cl_buf);
    if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH,
                            WINHTTP_HEADER_NAME_BY_INDEX, cl_buf, &cl_size, WINHTTP_NO_HEADER_INDEX)) {
        content_len = _wcstoui64(cl_buf, NULL, 10);
    }

    char tmp_path[1200];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", dest_path_utf8);
    wchar_t *wtmp = dt_utf8_to_wide(tmp_path);
    if (!wtmp) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    HANDLE hFile = CreateFileW(wtmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        free(wtmp);
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    uint8_t buf[32768];
    uint64_t downloaded = 0;
    bool ok = true;

    for (;;) {
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
            ok = false;
            break;
        }

        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
            dt_format_win32_err(GetLastError(), err_buf, err_cap);
            ok = false;
            break;
        }
        if (avail == 0) break;

        while (avail > 0) {
            if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
                if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
                ok = false;
                break;
            }
            DWORD chunk = avail > sizeof(buf) ? (DWORD)sizeof(buf) : avail;
            DWORD nread = 0;
            if (!WinHttpReadData(hRequest, buf, chunk, &nread)) {
                dt_format_win32_err(GetLastError(), err_buf, err_cap);
                ok = false;
                break;
            }
            if (nread == 0) {
                avail = 0;
                break;
            }
            DWORD nwritten = 0;
            if (!WriteFile(hFile, buf, nread, &nwritten, NULL) || nwritten != nread) {
                dt_format_win32_err(GetLastError(), err_buf, err_cap);
                ok = false;
                break;
            }
            downloaded += nread;
            avail -= nread;
            if (progress_cb) {
                progress_cb(downloaded, content_len, user_data);
            }
        }
        if (!ok) break;
    }

    CloseHandle(hFile);
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    dt_close_session_safe(abort_ctrl, hSession);

    if (ok) {
        ok = dt_win32_move_replace(tmp_path, dest_path_utf8);
        if (!ok && err_buf && err_cap) {
            snprintf(err_buf, err_cap, "Failed to finalize downloaded file");
        }
    }
    if (!ok) {
        DeleteFileW(wtmp);
    }
    free(wtmp);
    return ok;
}

bool dt_http_get_text(const char *url_utf8,
                      const char *proxy_url,
                      const char *proxy_user,
                      const char *proxy_pass,
                      size_t max_bytes,
                      volatile LONG *cancel_flag,
                      DtHttpAbortCtrl *abort_ctrl,
                      char **out_body,
                      size_t *out_len,
                      char *err_buf,
                      size_t err_cap) {
    if (out_body) *out_body = NULL;
    if (out_len) *out_len = 0;
    if (!url_utf8 || !out_body || max_bytes == 0) return false;

    wchar_t *wurl = dt_utf8_to_wide(url_utf8);
    if (!wurl) return false;

    URL_COMPONENTS uc = {0};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {0};
    wchar_t path[2048] = {0};
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)(sizeof(host) / sizeof(host[0]));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)(sizeof(path) / sizeof(path[0]));

    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        free(wurl);
        return false;
    }
    free(wurl);

    DWORD access_type = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
    wchar_t wproxy_str[512] = {0};
    DtParsedProxy px = {0};
    if (proxy_url && proxy_url[0]) {
        dt_parse_proxy_url(proxy_url, proxy_user, proxy_pass, &px);
        if (px.valid && strncmp(px.scheme, "http", 4) == 0) {
            char hp[320];
            snprintf(hp, sizeof(hp), "%s:%u", px.host, (unsigned)px.port);
            dt_utf8_to_wide_buf(hp, wproxy_str, sizeof(wproxy_str) / sizeof(wproxy_str[0]));
            access_type = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
        }
    }

    if (abort_ctrl) {
        EnterCriticalSection(&abort_ctrl->lock);
        bool aborted = abort_ctrl->aborted;
        LeaveCriticalSection(&abort_ctrl->lock);
        if (aborted) {
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
            return false;
        }
    }

    HINTERNET hSession = WinHttpOpen(
        L"DownloadThat/1.2.0",
        access_type,
        access_type == WINHTTP_ACCESS_TYPE_NAMED_PROXY ? wproxy_str : WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        return false;
    }

    if (abort_ctrl) {
        EnterCriticalSection(&abort_ctrl->lock);
        if (abort_ctrl->aborted) {
            LeaveCriticalSection(&abort_ctrl->lock);
            WinHttpCloseHandle(hSession);
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
            return false;
        }
        abort_ctrl->active_session = hSession;
        LeaveCriticalSection(&abort_ctrl->lock);
    }

    WinHttpSetTimeouts(hSession, 10000, 15000, 15000, 30000);
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof(redirect_policy));

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    DWORD req_flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path[0] ? path : L"/",
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, req_flags);
    if (!hRequest) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    if (px.valid && px.user[0]) {
        wchar_t *wu = dt_utf8_to_wide(px.user);
        wchar_t *wp = dt_utf8_to_wide(px.pass);
        if (wu && wp) {
            WinHttpSetCredentials(hRequest, WINHTTP_AUTH_TARGET_PROXY,
                                  WINHTTP_AUTH_SCHEME_BASIC, wu, wp, NULL);
        }
        free(wu);
        free(wp);
    }

    static const wchar_t k_headers[] = L"Accept: application/vnd.github+json\r\n";
    if (!WinHttpSendRequest(hRequest, k_headers, (DWORD)-1L,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, NULL)) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    DWORD status_code = 0;
    DWORD sc_size = sizeof(status_code);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sc_size, WINHTTP_NO_HEADER_INDEX);
    if (status_code < 200 || status_code >= 300) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "HTTP %lu", (unsigned long)status_code);
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    size_t cap = 4096;
    size_t len = 0;
    char *body = (char *)malloc(cap);
    if (!body) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        dt_close_session_safe(abort_ctrl, hSession);
        return false;
    }

    bool ok = true;
    uint8_t chunk_buf[16384];
    for (;;) {
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
            ok = false;
            break;
        }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail)) {
            dt_format_win32_err(GetLastError(), err_buf, err_cap);
            ok = false;
            break;
        }
        if (avail == 0) break;

        while (avail > 0) {
            if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
                if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cancelled");
                ok = false;
                break;
            }
            DWORD want = avail > sizeof(chunk_buf) ? (DWORD)sizeof(chunk_buf) : avail;
            DWORD nread = 0;
            if (!WinHttpReadData(hRequest, chunk_buf, want, &nread)) {
                dt_format_win32_err(GetLastError(), err_buf, err_cap);
                ok = false;
                break;
            }
            if (nread == 0) {
                avail = 0;
                break;
            }
            if (len + nread + 1 > max_bytes) {
                if (err_buf && err_cap) snprintf(err_buf, err_cap, "Response exceeds limit");
                ok = false;
                break;
            }
            if (len + nread + 1 > cap) {
                size_t next_cap = cap * 2;
                while (next_cap < len + nread + 1) next_cap *= 2;
                char *nb = (char *)realloc(body, next_cap);
                if (!nb) {
                    ok = false;
                    break;
                }
                body = nb;
                cap = next_cap;
            }
            memcpy(body + len, chunk_buf, nread);
            len += nread;
            avail -= nread;
        }
        if (!ok) break;
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    dt_close_session_safe(abort_ctrl, hSession);

    if (!ok) {
        free(body);
        return false;
    }
    body[len] = '\0';
    *out_body = body;
    if (out_len) *out_len = len;
    return true;
}

bool dt_sha256_file(const char *path_utf8,
                    char out_hex[65],
                    char *err_buf,
                    size_t err_cap) {
    if (out_hex) out_hex[0] = '\0';
    if (!path_utf8 || !out_hex) return false;

    wchar_t *wpath = dt_utf8_to_wide(path_utf8);
    if (!wpath) return false;

    HANDLE hFile = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    free(wpath);
    if (hFile == INVALID_HANDLE_VALUE) {
        dt_format_win32_err(GetLastError(), err_buf, err_cap);
        return false;
    }

    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    PBYTE hash_obj = NULL;
    BYTE digest[32] = {0};
    DWORD obj_len = 0, cb_data = 0, hash_len = 0;
    bool ok = false;

    NTSTATUS st = BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0);
    if (st != 0) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "SHA-256 provider init failed");
        goto cleanup;
    }
    st = BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PBYTE)&obj_len, sizeof(DWORD), &cb_data, 0);
    if (st != 0 || obj_len == 0) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "SHA-256 object length failed");
        goto cleanup;
    }
    st = BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, (PBYTE)&hash_len, sizeof(DWORD), &cb_data, 0);
    if (st != 0 || hash_len != sizeof(digest)) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "SHA-256 digest length failed");
        goto cleanup;
    }
    hash_obj = (PBYTE)malloc(obj_len);
    if (!hash_obj) goto cleanup;

    st = BCryptCreateHash(hAlg, &hHash, hash_obj, obj_len, NULL, 0, 0);
    if (st != 0) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "SHA-256 hash create failed");
        goto cleanup;
    }

    uint8_t buf[65536];
    for (;;) {
        DWORD nread = 0;
        if (!ReadFile(hFile, buf, sizeof(buf), &nread, NULL)) {
            dt_format_win32_err(GetLastError(), err_buf, err_cap);
            goto cleanup;
        }
        if (nread == 0) break;
        st = BCryptHashData(hHash, buf, nread, 0);
        if (st != 0) {
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "SHA-256 hash update failed");
            goto cleanup;
        }
    }

    st = BCryptFinishHash(hHash, digest, sizeof(digest), 0);
    if (st != 0) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "SHA-256 finish failed");
        goto cleanup;
    }

    static const char k_hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) {
        out_hex[i * 2]     = k_hex[(digest[i] >> 4) & 0x0F];
        out_hex[i * 2 + 1] = k_hex[digest[i] & 0x0F];
    }
    out_hex[64] = '\0';
    ok = true;

cleanup:
    if (hHash) BCryptDestroyHash(hHash);
    if (hash_obj) free(hash_obj);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    CloseHandle(hFile);
    return ok;
}

static bool dt_socks5_test(const DtParsedProxy *px, int32_t *out_latency_ms, char *msg, size_t msg_cap) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        snprintf(msg, msg_cap, "WSAStartup failed");
        return false;
    }

    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%u", (unsigned)px->port);

    struct addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    if (getaddrinfo(px->host, port_str, &hints, &res) != 0 || !res) {
        snprintf(msg, msg_cap, "Could not resolve proxy host: %s", px->host);
        WSACleanup();
        return false;
    }

    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) {
        freeaddrinfo(res);
        snprintf(msg, msg_cap, "Socket creation failed");
        WSACleanup();
        return false;
    }

    DWORD timeout_ms = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));

    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);
    int conn_rc = connect(s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);

    if (conn_rc == SOCKET_ERROR) {
        if (WSAGetLastError() != WSAEWOULDBLOCK) {
            closesocket(s);
            snprintf(msg, msg_cap, "Failed to connect to %s:%u", px->host, (unsigned)px->port);
            WSACleanup();
            return false;
        }
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(s, &wfds);
        struct timeval tv = { 5, 0 };
        if (select(0, NULL, &wfds, NULL, &tv) <= 0) {
            closesocket(s);
            snprintf(msg, msg_cap, "Proxy connection timed out (%s:%u)", px->host, (unsigned)px->port);
            WSACleanup();
            return false;
        }
        int so_err = 0;
        int slen = sizeof(so_err);
        getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&so_err, &slen);
        if (so_err != 0) {
            closesocket(s);
            snprintf(msg, msg_cap, "Proxy connection refused (%s:%u)", px->host, (unsigned)px->port);
            WSACleanup();
            return false;
        }
    }

    nonblock = 0;
    ioctlsocket(s, FIONBIO, &nonblock);

    bool has_auth = (px->user[0] != '\0');
    uint8_t greet[4] = { 0x05, has_auth ? 2 : 1, 0x00, 0x02 };
    if (send(s, (const char *)greet, has_auth ? 4 : 3, 0) <= 0) {
        closesocket(s);
        snprintf(msg, msg_cap, "SOCKS5 handshake send failed");
        WSACleanup();
        return false;
    }

    uint8_t resp[2] = {0};
    if (recv(s, (char *)resp, 2, 0) != 2 || resp[0] != 0x05) {
        closesocket(s);
        snprintf(msg, msg_cap, "Invalid SOCKS5 server greeting");
        WSACleanup();
        return false;
    }

    if (resp[1] == 0x02) {
        if (!has_auth) {
            closesocket(s);
            snprintf(msg, msg_cap, "SOCKS5 proxy requires username/password");
            WSACleanup();
            return false;
        }
        size_t ulen_sz = strlen(px->user);
        size_t plen_sz = strlen(px->pass);
        if (ulen_sz > 255 || plen_sz > 255) {
            closesocket(s);
            snprintf(msg, msg_cap, "SOCKS5 credentials exceed 255 bytes");
            WSACleanup();
            return false;
        }
        uint8_t ulen = (uint8_t)ulen_sz;
        uint8_t plen = (uint8_t)plen_sz;
        uint8_t auth_pkt[520];
        size_t idx = 0;
        auth_pkt[idx++] = 0x01;
        auth_pkt[idx++] = ulen;
        memcpy(auth_pkt + idx, px->user, ulen);
        idx += ulen;
        auth_pkt[idx++] = plen;
        memcpy(auth_pkt + idx, px->pass, plen);
        idx += plen;
        if (send(s, (const char *)auth_pkt, (int)idx, 0) != (int)idx ||
            recv(s, (char *)resp, 2, 0) != 2 || resp[1] != 0x00) {
            closesocket(s);
            snprintf(msg, msg_cap, "SOCKS5 authentication failed");
            WSACleanup();
            return false;
        }
    } else if (resp[1] != 0x00) {
        closesocket(s);
        snprintf(msg, msg_cap, "SOCKS5 auth method rejected");
        WSACleanup();
        return false;
    }

    uint8_t req[10] = { 0x05, 0x01, 0x00, 0x01, 1, 1, 1, 1, 0x00, 0x50 };
    if (send(s, (const char *)req, sizeof(req), 0) != sizeof(req)) {
        closesocket(s);
        snprintf(msg, msg_cap, "SOCKS5 CONNECT send failed");
        WSACleanup();
        return false;
    }

    uint8_t crep[10] = {0};
    if (recv(s, (char *)crep, sizeof(crep), 0) < 4 || crep[1] != 0x00) {
        closesocket(s);
        snprintf(msg, msg_cap, "SOCKS5 CONNECT rejected (code %u)", (unsigned)crep[1]);
        WSACleanup();
        return false;
    }

    QueryPerformanceCounter(&t1);
    *out_latency_ms = (int32_t)(((t1.QuadPart - t0.QuadPart) * 1000) / freq.QuadPart);
    snprintf(msg, msg_cap, "SOCKS5 OK (%d ms)", *out_latency_ms);

    closesocket(s);
    WSACleanup();
    return true;
}

bool dt_proxy_test_sync(const char *proxy_url,
                        const char *proxy_user,
                        const char *proxy_pass,
                        int32_t *out_latency_ms,
                        char *msg_buf,
                        size_t msg_cap) {
    if (out_latency_ms) *out_latency_ms = -1;
    if (!msg_buf || msg_cap == 0) return false;

    DtParsedProxy px;
    dt_parse_proxy_url(proxy_url, proxy_user, proxy_pass, &px);
    if (!px.valid) {
        snprintf(msg_buf, msg_cap, "Invalid proxy URL (expected http:// or socks5://host:port)");
        return false;
    }

    if (strncmp(px.scheme, "socks", 5) == 0) {
        int32_t ms = -1;
        bool ok = dt_socks5_test(&px, &ms, msg_buf, msg_cap);
        if (out_latency_ms) *out_latency_ms = ms;
        return ok;
    }

    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    char hp[320];
    snprintf(hp, sizeof(hp), "%s:%u", px.host, (unsigned)px.port);
    wchar_t *whp = dt_utf8_to_wide(hp);
    if (!whp) return false;

    HINTERNET hSession = WinHttpOpen(L"DownloadThat-ProxyTest/1.0",
                                     WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                                     whp, WINHTTP_NO_PROXY_BYPASS, 0);
    free(whp);
    if (!hSession) {
        dt_format_win32_err(GetLastError(), msg_buf, msg_cap);
        return false;
    }
    WinHttpSetTimeouts(hSession, 5000, 5000, 5000, 5000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"www.gstatic.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = hConnect ? WinHttpOpenRequest(
        hConnect, L"GET", L"/generate_204", NULL,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : NULL;

    if (!hRequest) {
        dt_format_win32_err(GetLastError(), msg_buf, msg_cap);
        if (hConnect) WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    if (px.user[0]) {
        wchar_t *wu = dt_utf8_to_wide(px.user);
        wchar_t *wp = dt_utf8_to_wide(px.pass);
        if (wu && wp) {
            WinHttpSetCredentials(hRequest, WINHTTP_AUTH_TARGET_PROXY,
                                  WINHTTP_AUTH_SCHEME_BASIC, wu, wp, NULL);
        }
        free(wu);
        free(wp);
    }

    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hRequest, NULL);
    DWORD err = GetLastError();
    DWORD status = 0;
    DWORD slen = sizeof(status);
    if (ok) {
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (!ok || status >= 400) {
        if (!ok) {
            dt_format_win32_err(err, msg_buf, msg_cap);
        } else {
            snprintf(msg_buf, msg_cap, "Proxy returned HTTP %lu", (unsigned long)status);
        }
        return false;
    }

    QueryPerformanceCounter(&t1);
    int32_t ms = (int32_t)(((t1.QuadPart - t0.QuadPart) * 1000) / freq.QuadPart);
    if (out_latency_ms) *out_latency_ms = ms;
    snprintf(msg_buf, msg_cap, "HTTP Proxy OK (%d ms)", ms);
    return true;
}
