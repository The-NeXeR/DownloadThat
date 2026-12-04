#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Export discrete GPU preference hints (NVIDIA Optimus / AMD Switchable Graphics) */
__declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int   AmdPowerXpressRequestHighPerformance = 1;

typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);

/* Must match assets/app.rc resource ID */
#define DT_IDI_APP_ICON    101
#define WM_DT_TRAY         (WM_APP + 42)
#define ID_TRAY_OPEN       40001
#define ID_TRAY_PAUSE_ALL  40002
#define ID_TRAY_RESUME_ALL 40003
#define ID_TRAY_EXIT       40004

/* Mirror of DtTrayAction enum defined in ui_theme.h */
typedef enum DtWin32TrayAction {
    DT_WIN32_TRAY_NONE = 0,
    DT_WIN32_TRAY_OPEN,
    DT_WIN32_TRAY_PAUSE_ALL,
    DT_WIN32_TRAY_RESUME_ALL,
    DT_WIN32_TRAY_EXIT
} DtWin32TrayAction;

static struct {
    bool              initialized;
    HWND              hwnd;
    WNDPROC           orig_proc;
    HICON             icon_big;
    HICON             icon_small;
    bool              owns_icons;
    bool              tray_added;
    bool              hidden;
    bool              has_active;
    bool              minimize_to_tray;
    bool              close_requested;
    bool              force_close;
    UINT              msg_taskbar_created;
    DtWin32TrayAction pending_action;
    char              last_tip[128];
    ULONGLONG         last_tip_ms;
} tray_state = { 0 };

/* Converts a UTF-8 string into a fixed UTF-16 buffer safely */
static void utf8_to_wide_buf(const char *src, wchar_t *dst, int dst_chars) {
    if (!dst || dst_chars <= 0) return;
    dst[0] = L'\0';
    if (!src || !src[0]) return;
    MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dst_chars);
    dst[dst_chars - 1] = L'\0';
}

/* Shows and focuses the main window cleanly when restored from the tray */
void tray_restore_window(void) {
    if (!tray_state.hwnd) return;
    ShowWindow(tray_state.hwnd, SW_SHOW);
    if (IsIconic(tray_state.hwnd)) {
        ShowWindow(tray_state.hwnd, SW_RESTORE);
    }
    SetForegroundWindow(tray_state.hwnd);
    tray_state.hidden = false;
}

/* Hides the main window into the Windows system tray */
void tray_hide_window(void) {
    if (!tray_state.hwnd) return;
    ShowWindow(tray_state.hwnd, SW_HIDE);
    tray_state.hidden = true;
}

/* Returns true while the window is minimized/hidden to the system tray */
bool tray_is_hidden(void) {
    return tray_state.hidden;
}

/* Registers or re-registers the tray icon with the Windows shell */
static void tray_register_icon(HWND hwnd) {
    NOTIFYICONDATAW nid = { 0 };
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = DT_IDI_APP_ICON;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_DT_TRAY;
    nid.hIcon = tray_state.icon_small ? tray_state.icon_small : tray_state.icon_big;
    const char *tip = tray_state.last_tip[0] ? tray_state.last_tip : "DownloadThat";
    utf8_to_wide_buf(tip, nid.szTip, (int)(sizeof(nid.szTip) / sizeof(nid.szTip[0])));
    tray_state.tray_added = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
}

/* Subclassed Win32 window procedure handling minimize/close-to-tray, active close guard, and tray menu */
static LRESULT CALLBACK tray_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SYSCOMMAND: {
            if ((wp & 0xFFF0u) == SC_MINIMIZE && tray_state.minimize_to_tray && tray_state.tray_added) {
                tray_hide_window();
                return 0;
            }
            break;
        }
        case WM_CLOSE: {
            if (!tray_state.force_close) {
                if (tray_state.minimize_to_tray && tray_state.tray_added) {
                    tray_hide_window();
                    return 0;
                }
                if (tray_state.has_active) {
                    if (tray_state.hidden) {
                        tray_restore_window();
                    }
                    tray_state.close_requested = true;
                    return 0;
                }
            }
            break;
        }
        case WM_ENDSESSION: {
            if (wp != 0) {
                tray_state.force_close = true;
            }
            break;
        }
        case WM_DT_TRAY: {
            UINT umsg = (UINT)(lp & 0xFFFFu);
            if (umsg == WM_LBUTTONUP || umsg == WM_LBUTTONDBLCLK) {
                tray_state.pending_action = DT_WIN32_TRAY_OPEN;
            } else if (umsg == WM_RBUTTONUP || umsg == WM_CONTEXTMENU) {
                POINT pt;
                GetCursorPos(&pt);
                HMENU menu = CreatePopupMenu();
                if (menu) {
                    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN, L"Open DownloadThat");
                    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
                    AppendMenuW(menu, MF_STRING, ID_TRAY_PAUSE_ALL, L"Pause All");
                    AppendMenuW(menu, MF_STRING, ID_TRAY_RESUME_ALL, L"Resume All");
                    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
                    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Exit");
                    SetForegroundWindow(hwnd);
                    UINT cmd = (UINT)TrackPopupMenu(
                        menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                        pt.x, pt.y, 0, hwnd, NULL);
                    PostMessageW(hwnd, WM_NULL, 0, 0);
                    DestroyMenu(menu);

                    if (cmd == ID_TRAY_OPEN) tray_state.pending_action = DT_WIN32_TRAY_OPEN;
                    else if (cmd == ID_TRAY_PAUSE_ALL) tray_state.pending_action = DT_WIN32_TRAY_PAUSE_ALL;
                    else if (cmd == ID_TRAY_RESUME_ALL) tray_state.pending_action = DT_WIN32_TRAY_RESUME_ALL;
                    else if (cmd == ID_TRAY_EXIT) tray_state.pending_action = DT_WIN32_TRAY_EXIT;
                }
            }
            return 0;
        }
        default: {
            if (tray_state.msg_taskbar_created != 0 && msg == tray_state.msg_taskbar_created) {
                tray_register_icon(hwnd);
            }
            break;
        }
    }

    if (tray_state.orig_proc) {
        return CallWindowProcW(tray_state.orig_proc, hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/*
 * Enables Windows 10/11 immersive dark mode for the native Win32 title bar
 * using runtime-loaded dwmapi.dll so no extra link dependency is required.
 */
void win_set_dark_titlebar(void *hwnd) {
    if (!hwnd) return;

    HMODULE dwm = LoadLibraryA("dwmapi.dll");
    if (!dwm) return;

    DwmSetWindowAttributeFn set_attr =
        (DwmSetWindowAttributeFn)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (set_attr) {
        BOOL use_dark = TRUE;
        HRESULT hr = set_attr((HWND)hwnd, 20u, &use_dark, sizeof(use_dark));
        if (FAILED(hr)) {
            (void)set_attr((HWND)hwnd, 19u, &use_dark, sizeof(use_dark));
        }
    }

    FreeLibrary(dwm);
}

/* Sets taskbar/titlebar icon from embedded IDI_APP_ICON resource, subclasses WNDPROC, and adds tray icon */
void tray_setup(void *hwnd_ptr) {
    HWND hwnd = (HWND)hwnd_ptr;
    if (!hwnd || tray_state.initialized) return;

    memset(&tray_state, 0, sizeof(tray_state));
    tray_state.hwnd = hwnd;

    HINSTANCE hinst = GetModuleHandleW(NULL);
    int cx_big = GetSystemMetrics(SM_CXICON);
    int cy_big = GetSystemMetrics(SM_CYICON);
    int cx_sm  = GetSystemMetrics(SM_CXSMICON);
    int cy_sm  = GetSystemMetrics(SM_CYSMICON);

    tray_state.icon_big = (HICON)LoadImageW(
        hinst, MAKEINTRESOURCEW(DT_IDI_APP_ICON), IMAGE_ICON, cx_big, cy_big, LR_DEFAULTCOLOR);
    tray_state.icon_small = (HICON)LoadImageW(
        hinst, MAKEINTRESOURCEW(DT_IDI_APP_ICON), IMAGE_ICON, cx_sm, cy_sm, LR_DEFAULTCOLOR);

    if (tray_state.icon_big || tray_state.icon_small) {
        tray_state.owns_icons = true;
    } else {
        tray_state.icon_big   = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
        tray_state.icon_small = tray_state.icon_big;
    }

    if (tray_state.icon_big)   SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)tray_state.icon_big);
    if (tray_state.icon_small) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)tray_state.icon_small);

    tray_state.msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    tray_state.orig_proc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)tray_wnd_proc);

    tray_register_icon(hwnd);
    tray_state.initialized = true;
}

/* Waits efficiently for Win32 window/tray messages without busy-spinning CPU */
void tray_sleep_until_msg(uint32_t timeout_ms) {
    MsgWaitForMultipleObjects(0, NULL, FALSE, (DWORD)timeout_ms, QS_ALLINPUT);
}

/* Updates close-guard / minimize-to-tray flags and refreshes tray tooltip when changed */
void tray_sync(bool has_active_downloads, bool minimize_to_tray, const char *tooltip_utf8) {
    if (!tray_state.initialized) return;
    tray_state.has_active = has_active_downloads;
    tray_state.minimize_to_tray = minimize_to_tray;

    if (!tray_state.tray_added || !tooltip_utf8) return;
    ULONGLONG now = GetTickCount64();
    if (strcmp(tray_state.last_tip, tooltip_utf8) != 0 && (now - tray_state.last_tip_ms) >= 500) {
        snprintf(tray_state.last_tip, sizeof(tray_state.last_tip), "%s", tooltip_utf8);
        tray_state.last_tip_ms = now;

        NOTIFYICONDATAW nid = { 0 };
        nid.cbSize = sizeof(nid);
        nid.hWnd = tray_state.hwnd;
        nid.uID = DT_IDI_APP_ICON;
        nid.uFlags = NIF_TIP;
        utf8_to_wide_buf(tooltip_utf8, nid.szTip, (int)(sizeof(nid.szTip) / sizeof(nid.szTip[0])));
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

/* Polls and consumes any pending tray menu or tray click action */
int tray_next_action(void) {
    int a = (int)tray_state.pending_action;
    tray_state.pending_action = DT_WIN32_TRAY_NONE;
    return a;
}

/* Polls and consumes whether window close was intercepted due to active downloads */
bool tray_pop_close_prompt(void) {
    bool r = tray_state.close_requested;
    tray_state.close_requested = false;
    return r;
}

/* Forces window close bypassing the active-downloads close guard */
void tray_allow_quit(void) {
    tray_state.force_close = true;
}

/* Unregisters tray icon, restores original WNDPROC, and frees loaded icon handles */
void tray_cleanup(void) {
    if (!tray_state.initialized) return;

    if (tray_state.tray_added) {
        NOTIFYICONDATAW nid = { 0 };
        nid.cbSize = sizeof(nid);
        nid.hWnd = tray_state.hwnd;
        nid.uID = DT_IDI_APP_ICON;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        tray_state.tray_added = false;
    }

    if (tray_state.hwnd && tray_state.orig_proc &&
        GetWindowLongPtrW(tray_state.hwnd, GWLP_WNDPROC) == (LONG_PTR)tray_wnd_proc) {
        SetWindowLongPtrW(tray_state.hwnd, GWLP_WNDPROC, (LONG_PTR)tray_state.orig_proc);
    }

    if (tray_state.owns_icons) {
        if (tray_state.icon_big) DestroyIcon(tray_state.icon_big);
        if (tray_state.icon_small && tray_state.icon_small != tray_state.icon_big) DestroyIcon(tray_state.icon_small);
    }

    memset(&tray_state, 0, sizeof(tray_state));
}

/* Opens a native Windows Save File dialog for exporting queue URLs as a .txt file */
bool win_pick_save_txt(void *hwnd_ptr,
                              const char *default_name_utf8,
                              char *out_path_utf8,
                              size_t out_cap) {
    if (!out_path_utf8 || out_cap == 0) return false;
    out_path_utf8[0] = '\0';

    wchar_t wpath[MAX_PATH * 2];
    wpath[0] = L'\0';
    if (default_name_utf8 && default_name_utf8[0]) {
        utf8_to_wide_buf(default_name_utf8, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])));
    } else {
        wcsncpy_s(wpath, sizeof(wpath) / sizeof(wpath[0]), L"downloadthat_urls.txt", _TRUNCATE);
    }

    OPENFILENAMEW ofn = { 0 };
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = (HWND)hwnd_ptr;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = wpath;
    ofn.nMaxFile = (DWORD)(sizeof(wpath) / sizeof(wpath[0]));
    ofn.lpstrDefExt = L"txt";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetSaveFileNameW(&ofn)) return false;

    int n = WideCharToMultiByte(CP_UTF8, 0, wpath, -1, out_path_utf8, (int)out_cap, NULL, NULL);
    return n > 0;
}
