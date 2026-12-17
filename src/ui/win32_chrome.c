#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <objbase.h>
#include <shobjidl.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);

#define DT_IDI_APP_ICON    101
#define DT_IDR_NUNITO_FONT 102
#define WM_DT_TRAY         (WM_APP + 42)
#define ID_TRAY_OPEN       40001
#define ID_TRAY_PAUSE_ALL  40002
#define ID_TRAY_RESUME_ALL 40003
#define ID_TRAY_EXIT       40004

typedef enum DtWin32TrayAction {
    DT_WIN32_TRAY_NONE = 0,
    DT_WIN32_TRAY_OPEN,
    DT_WIN32_TRAY_PAUSE_ALL,
    DT_WIN32_TRAY_RESUME_ALL,
    DT_WIN32_TRAY_EXIT
} DtWin32TrayAction;

static HANDLE g_instance_mutex = NULL;
static UINT   g_msg_show_window = 0;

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
    bool              ui_dirty;
    char              last_tip[128];
    ULONGLONG         last_tip_ms;
} tray_state = { 0 };

static void utf8_to_wide_buf(const char *src, wchar_t *dst, int dst_chars) {
    if (!dst || dst_chars <= 0) return;
    dst[0] = L'\0';
    if (!src || !src[0]) return;
    MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, dst_chars);
    dst[dst_chars - 1] = L'\0';
}

void tray_restore_window(void) {
    if (!tray_state.hwnd) return;
    ShowWindow(tray_state.hwnd, IsIconic(tray_state.hwnd) ? SW_RESTORE : SW_SHOW);
    BringWindowToTop(tray_state.hwnd);
    SetForegroundWindow(tray_state.hwnd);
    tray_state.hidden = false;
    tray_state.ui_dirty = true;
}

void tray_hide_window(void) {
    if (!tray_state.hwnd) return;
    ShowWindow(tray_state.hwnd, SW_HIDE);
    tray_state.hidden = true;
}

bool tray_is_hidden(void) {
    return tray_state.hidden;
}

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

static LRESULT CALLBACK tray_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT:
        case WM_ERASEBKGND:
        case WM_SIZE:
        case WM_SIZING:
        case WM_EXITSIZEMOVE:
        case WM_ACTIVATE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_SHOWWINDOW:
        case WM_DPICHANGED:
        case WM_DISPLAYCHANGE:
        case WM_MOUSEMOVE:
        case WM_MOUSELEAVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        case WM_CHAR:
        case WM_DROPFILES:
            tray_state.ui_dirty = true;
            break;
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
            if (g_msg_show_window != 0 && msg == g_msg_show_window) {
                tray_state.pending_action = DT_WIN32_TRAY_OPEN;
                return 0;
            }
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

bool win_acquire_single_instance(void) {
    g_msg_show_window = RegisterWindowMessageW(L"DownloadThat_ShowWindow_Msg");
    g_instance_mutex = CreateMutexW(NULL, FALSE, L"Local\\DownloadThat_SingleInstance_Mutex");
    if (g_instance_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(g_instance_mutex);
        g_instance_mutex = NULL;
        AllowSetForegroundWindow(ASFW_ANY);
        HWND existing = FindWindowW(NULL, L"DownloadThat");
        if (existing) {
            PostMessageW(existing, g_msg_show_window, 0, 0);
        } else if (g_msg_show_window != 0) {
            PostMessageW(HWND_BROADCAST, g_msg_show_window, 0, 0);
        }
        return false;
    }
    return true;
}

void win_release_single_instance(void) {
    if (g_instance_mutex) {
        CloseHandle(g_instance_mutex);
        g_instance_mutex = NULL;
    }
}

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
    tray_state.ui_dirty = true;
    tray_state.initialized = true;
}

bool win_consume_ui_dirty(void) {
    bool dirty = tray_state.ui_dirty;
    tray_state.ui_dirty = false;
    return dirty;
}

bool win_is_minimized(void) {
    return tray_state.hwnd != NULL && IsIconic(tray_state.hwnd) != FALSE;
}

void tray_sleep_until_msg(uint32_t timeout_ms) {
    MsgWaitForMultipleObjects(0, NULL, FALSE, (DWORD)timeout_ms, QS_ALLINPUT);
}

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

int tray_next_action(void) {
    int a = (int)tray_state.pending_action;
    tray_state.pending_action = DT_WIN32_TRAY_NONE;
    return a;
}

bool tray_pop_close_prompt(void) {
    bool r = tray_state.close_requested;
    tray_state.close_requested = false;
    return r;
}

void tray_allow_quit(void) {
    tray_state.force_close = true;
}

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

bool win_get_auto_start(void) {
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LSTATUS st = RegQueryValueExW(hk, L"DownloadThat", NULL, &type, NULL, &size);
    RegCloseKey(hk);
    return (st == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) &&
            size > sizeof(wchar_t));
}

bool win_set_auto_start(bool enable) {
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS) {
        return false;
    }
    LSTATUS st;
    if (enable) {
        wchar_t exe_path[MAX_PATH];
        DWORD len = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            RegCloseKey(hk);
            return false;
        }
        wchar_t cmd[MAX_PATH + 32];
        int n = swprintf_s(cmd, sizeof(cmd) / sizeof(cmd[0]), L"\"%ls\" --tray", exe_path);
        if (n <= 0) {
            RegCloseKey(hk);
            return false;
        }
        DWORD bytes = (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t));
        st = RegSetValueExW(hk, L"DownloadThat", 0, REG_SZ, (const BYTE *)cmd, bytes);
    } else {
        st = RegDeleteValueW(hk, L"DownloadThat");
        if (st == ERROR_FILE_NOT_FOUND) st = ERROR_SUCCESS;
    }
    RegCloseKey(hk);
    return (st == ERROR_SUCCESS);
}

const unsigned char *win_get_embedded_font(int *out_size) {
    if (out_size) *out_size = 0;
    HMODULE mod = GetModuleHandleW(NULL);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(DT_IDR_NUNITO_FONT), (LPCWSTR)RT_RCDATA);
    if (!res) return NULL;
    DWORD sz = SizeofResource(mod, res);
    if (sz == 0) return NULL;
    HGLOBAL mem = LoadResource(mod, res);
    if (!mem) return NULL;
    const void *ptr = LockResource(mem);
    if (!ptr) return NULL;
    if (out_size) *out_size = (int)sz;
    return (const unsigned char *)ptr;
}

void win_cleanup_old_exe(uint32_t old_pid) {
    if (old_pid != 0) {
        HANDLE hp = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)old_pid);
        if (hp) {
            WaitForSingleObject(hp, 4000);
            CloseHandle(hp);
        }
    }

    wchar_t exe_w[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(NULL, exe_w, (DWORD)(sizeof(exe_w) / sizeof(exe_w[0])));
    if (len == 0 || len >= (DWORD)(sizeof(exe_w) / sizeof(exe_w[0]))) return;

    wchar_t old_w[MAX_PATH * 2];
    wchar_t new_w[MAX_PATH * 2];
    wchar_t tmp_w[MAX_PATH * 2];
    swprintf_s(old_w, sizeof(old_w) / sizeof(old_w[0]), L"%ls.old", exe_w);
    swprintf_s(new_w, sizeof(new_w) / sizeof(new_w[0]), L"%ls.new", exe_w);
    swprintf_s(tmp_w, sizeof(tmp_w) / sizeof(tmp_w[0]), L"%ls.new.tmp", exe_w);

    for (int attempt = 0; attempt < 20; ++attempt) {
        if (DeleteFileW(old_w) || GetLastError() == ERROR_FILE_NOT_FOUND) {
            break;
        }
        Sleep(100);
    }
    DeleteFileW(new_w);
    DeleteFileW(tmp_w);
}

bool win_apply_update_and_relaunch(const char *staged_exe_utf8, char *err_buf, size_t err_cap) {
    if (!staged_exe_utf8 || !staged_exe_utf8[0]) return false;

    wchar_t exe_w[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(NULL, exe_w, (DWORD)(sizeof(exe_w) / sizeof(exe_w[0])));
    if (len == 0 || len >= (DWORD)(sizeof(exe_w) / sizeof(exe_w[0]))) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Failed to query executable path");
        return false;
    }

    wchar_t staged_w[MAX_PATH * 2];
    staged_w[0] = L'\0';
    utf8_to_wide_buf(staged_exe_utf8, staged_w, (int)(sizeof(staged_w) / sizeof(staged_w[0])));
    if (!staged_w[0]) return false;

    wchar_t old_w[MAX_PATH * 2];
    swprintf_s(old_w, sizeof(old_w) / sizeof(old_w[0]), L"%ls.old", exe_w);

    if (!MoveFileExW(exe_w, old_w, MOVEFILE_REPLACE_EXISTING)) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Could not rename current executable");
        return false;
    }

    if (!MoveFileExW(staged_w, exe_w, MOVEFILE_REPLACE_EXISTING)) {
        MoveFileExW(old_w, exe_w, MOVEFILE_REPLACE_EXISTING);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Could not move updated executable into place");
        return false;
    }

    wchar_t cmd_w[MAX_PATH * 2 + 96];
    swprintf_s(cmd_w, sizeof(cmd_w) / sizeof(cmd_w[0]),
               L"\"%ls\" --updated --cleanup-pid %lu", exe_w, (unsigned long)GetCurrentProcessId());

    STARTUPINFOW si = { 0 };
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = { 0 };
    if (!CreateProcessW(exe_w, cmd_w, NULL, NULL, FALSE,
                        CREATE_NEW_PROCESS_GROUP, NULL, NULL, &si, &pi)) {
        MoveFileExW(exe_w, staged_w, MOVEFILE_REPLACE_EXISTING);
        MoveFileExW(old_w, exe_w, MOVEFILE_REPLACE_EXISTING);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Failed to launch updated executable");
        return false;
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

void win_show_error_box(const char *title_utf8, const char *msg_utf8) {
    wchar_t wtitle[256];
    wchar_t wmsg[1024];
    utf8_to_wide_buf(title_utf8 ? title_utf8 : "DownloadThat", wtitle, (int)(sizeof(wtitle) / sizeof(wtitle[0])));
    utf8_to_wide_buf(msg_utf8 ? msg_utf8 : "Operation failed.", wmsg, (int)(sizeof(wmsg) / sizeof(wmsg[0])));
    MessageBoxW(NULL, wmsg, wtitle, MB_OK | MB_ICONERROR);
}

bool win_pick_folder(void *hwnd_ptr,
                     const char *initial_dir_utf8,
                     char *out_path_utf8,
                     size_t out_cap) {
    if (!out_path_utf8 || out_cap == 0) return false;
    out_path_utf8[0] = '\0';

    HRESULT hr_com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr_com) && hr_com != RPC_E_CHANGED_MODE) {
        return false;
    }
    bool did_com = (hr_com == S_OK || hr_com == S_FALSE);

    IFileOpenDialog *dlg = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER,
                                  &IID_IFileOpenDialog, (void **)&dlg);
    bool ok = false;
    if (SUCCEEDED(hr) && dlg) {
        DWORD opts = 0;
        if (SUCCEEDED(IFileOpenDialog_GetOptions(dlg, &opts))) {
            IFileOpenDialog_SetOptions(dlg, opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        IFileOpenDialog_SetTitle(dlg, L"Select Downloads Folder");

        if (initial_dir_utf8 && initial_dir_utf8[0]) {
            wchar_t winit[MAX_PATH * 2];
            utf8_to_wide_buf(initial_dir_utf8, winit, (int)(sizeof(winit) / sizeof(winit[0])));
            if (winit[0]) {
                IShellItem *init_item = NULL;
                if (SUCCEEDED(SHCreateItemFromParsingName(winit, NULL, &IID_IShellItem, (void **)&init_item)) &&
                    init_item) {
                    IFileOpenDialog_SetFolder(dlg, init_item);
                    IShellItem_Release(init_item);
                }
            }
        }

        if (SUCCEEDED(IFileOpenDialog_Show(dlg, (HWND)hwnd_ptr))) {
            IShellItem *item = NULL;
            if (SUCCEEDED(IFileOpenDialog_GetResult(dlg, &item)) && item) {
                PWSTR wpath = NULL;
                if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &wpath)) && wpath) {
                    int n = WideCharToMultiByte(CP_UTF8, 0, wpath, -1, out_path_utf8, (int)out_cap, NULL, NULL);
                    ok = (n > 0);
                    CoTaskMemFree(wpath);
                }
                IShellItem_Release(item);
            }
        }
        IFileOpenDialog_Release(dlg);
    }

    if (did_com) {
        CoUninitialize();
    }
    return ok;
}
