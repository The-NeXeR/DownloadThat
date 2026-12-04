#ifndef DT_UI_THEME_H
#define DT_UI_THEME_H

#include "download_engine.h"
#include "raylib.h"
#include "clay.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ============================================================================
 * Palette, Typography, Animation & Shared UI State Declarations
 * ========================================================================= */

/* Restrained dark desktop utility palette (#08090C main canvas, #E56B45 accent) */
typedef struct DtTheme {
    Clay_Color bg_main;
    Clay_Color bg_secondary;
    Clay_Color surface;
    Clay_Color surface_elevated;
    Clay_Color separator;
    Clay_Color text_primary;
    Clay_Color text_secondary;
    Clay_Color accent;
    Clay_Color accent_hover;
    Clay_Color info;
    Clay_Color error;
    Clay_Color warning;
} DtTheme;

/* Distinct font size slots baked 1:1 at current DPI from Nunito-Regular.ttf */
typedef enum DtFontId {
    FONT_XS = 0, /* 15px - status bar, row metadata, nav counts */
    FONT_SM,     /* 16px - filter tabs, context menu, secondary actions, logs */
    FONT_MD,     /* 18px - primary buttons, sidebar nav, job titles, inputs */
    FONT_LG,     /* 21px - section headings, modal titles */
    FONT_XL,     /* 26px - page headings */
    FONT_TOGGLE, /* 14px - mechanical switch OFF/ON labels */
    FONT_COUNT
} DtFontId;

/* Button style hierarchy for ui_button() */
typedef enum BtnVariant {
    BTN_PRIMARY = 0,
    BTN_SECONDARY,
    BTN_GHOST,
    BTN_DANGER
} BtnVariant;

/* Top-level navigation pages (Settings accessed via top-left gear icon) */
typedef enum UiPage {
    UI_PAGE_QUEUE = 0,
    UI_PAGE_RULES_AND_PROXIES,
    UI_PAGE_SETTINGS
} UiPage;

/* Custom Raylib vector primitives dispatched inline by render_clay_cmds() */
typedef enum DtCustomKind {
    DT_CUSTOM_GEAR_ICON = 0,
    DT_CUSTOM_MECHANICAL_TOGGLE,
    DT_CUSTOM_SPARKLINE,
    DT_CUSTOM_CHEVRON,
    DT_CUSTOM_DOT,
    DT_CUSTOM_DOWN_ARROW
} DtCustomKind;

/* Payload attached to a Clay .custom element for z-ordered Raylib drawing */
typedef struct DtCustomDraw {
    DtCustomKind            kind;
    Clay_Color              color;
    float                   angle_deg;
    float                   anim_t;
    const DtSpeedTelemetry *speed;
    Font                    label_font;
} DtCustomDraw;

/* Smooth visual state for mechanical ON/OFF switches */
typedef struct ToggleAnim {
    uint32_t id;
    float    t;
} ToggleAnim;

/* Smooth visual state for job progress bars and subtle row entrance fade */
typedef struct JobAnim {
    int64_t id;
    float   prog;
    float   fade;
} JobAnim;

#define DT_MAX_CUSTOM_DRAWS 256
#define DT_MAX_TOGGLE_ANIMS 32
#define DT_MAX_JOB_ANIMS    128

/* Tray event identifiers matching win32_chrome.c */
typedef enum DtTrayAction {
    DT_TRAY_ACT_NONE = 0,
    DT_TRAY_ACT_OPEN,
    DT_TRAY_ACT_PAUSE_ALL,
    DT_TRAY_ACT_RESUME_ALL,
    DT_TRAY_ACT_EXIT
} DtTrayAction;

/* Per-frame string scratch buffer preventing dangling Clay_String pointers */
typedef struct ScratchBuf {
    char  *buf;
    size_t cap;
    size_t used;
} ScratchBuf;

/* Centralized transient UI-only state owned by the main thread */
typedef struct AppState {
    UiPage   page;
    UiPage   prev_page;
    int      queue_filter;          /* 0=All, 1=Active, 2=Queued, 3=Failed, 4=Done */
    uint32_t focused_input_id;
    uint32_t active_slider_id;
    uint32_t open_dropdown_id;

    bool     over_input;
    bool     over_dropdown;
    bool     over_menu;
    bool     over_tools;
    bool     over_modal;
    bool     hand_cursor;

    /* Queue search, site filter & sort state */
    char     search_buf[256];
    int      search_len;
    int      site_filter_idx;
    char     site_filter_name[DT_MAX_SITE];
    int      sort_mode;             /* 0=Priority/Added, 1=Newest, 2=Status, 3=Site, 4=Size */

    /* Modal & contextual menu state */
    bool     add_popup_open;
    int64_t  selected_job_id;
    int64_t  last_click_job_id;
    double   last_click_time;
    int64_t  log_job_id;
    int64_t  fmt_job_id;
    bool     history_open;
    bool     quit_prompt_open;
    bool     should_quit;
    int64_t  menu_job_id;
    Vector2  menu_pos;
    bool     menu_just_opened;
    bool     tools_open;
    bool     tools_just_toggled;

    /* Searchable Archive modal cache */
    char            archive_search[256];
    int             archive_search_len;
    char            archive_last_query[256];
    bool            archive_dirty;
    DtArchiveEntry *archive_entries;
    size_t          archive_count;

    /* Subtle animations */
    float      gear_angle_deg;
    ToggleAnim toggle_anims[DT_MAX_TOGGLE_ANIMS];
    int        toggle_anim_count;
    JobAnim    job_anims[DT_MAX_JOB_ANIMS];
    int        job_anim_count;

    /* Batch paste modal buffers */
    char     paste_buf[65536];
    int      paste_len;
    int      paste_preset_idx;

    /* Transient quiet status banner shown in bottom status bar */
    char     toast_msg[256];
    double   toast_until;

    /* Settings & Global Proxy editable drafts (synced from snapshot on startup) */
    bool       cfg_loaded;
    DtSettings cfg_draft;
    int        dl_dir_len;
    int        proxy_url_len;
    int        proxy_user_len;
    int        proxy_pass_len;
    int        cookie_val_len;
    char       settings_status[128];
    bool       settings_status_err;

    /* Proxy Pool "Add Entry" draft inputs */
    char     pool_add_url[DT_MAX_URL];
    int      pool_add_url_len;
    char     pool_add_user[DT_MAX_PROXY_USER];
    int      pool_add_user_len;
    char     pool_add_pass[DT_MAX_PROXY_PASS];
    int      pool_add_pass_len;

    /* Per-Site Rule editor draft inputs */
    char     rule_site[DT_MAX_SITE];
    int      rule_site_len;
    int      rule_preset_idx;
    int      rule_proxy_mode_idx;
    char     rule_proxy_url[DT_MAX_URL];
    int      rule_proxy_url_len;
    int      rule_cookie_mode_idx;
    char     rule_cookie_val[DT_MAX_COOKIE_VAL];
    int      rule_cookie_val_len;
    int32_t  rule_max_concurrent;
} AppState;

/* Globals defined in ui_widgets.c */
extern const DtTheme   COLORS;
extern const uint16_t  FONT_SIZES[FONT_COUNT];
extern AppState         app;
extern ScratchBuf    scratch;
extern Font            ui_fonts[FONT_COUNT];
extern bool            fonts_loaded;
extern float           cur_dpi_scale;
extern bool            need_clay_reset;

/* Custom renderer callback type defined in clay_impl.c */
typedef void (*DtCustomRenderFn)(const Clay_RenderCommand *cmd, void *user_ctx);

/* Clay + Raylib bridge functions defined in clay_impl.c */
extern void Clay_Raylib_Initialize(int width, int height, const char *title, unsigned int flags);
extern void render_clay_cmds(Clay_RenderCommandArray renderCommands, Font *fonts, DtCustomRenderFn custom_fn, void *custom_ctx);
extern void close_raylib_window(void);
extern Clay_Dimensions measure_text_utf8(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData);

/* Native Win32 integration functions defined in win32_chrome.c */
extern void win_set_dark_titlebar(void *hwnd);
extern void tray_setup(void *hwnd_ptr);
extern void tray_sync(bool has_active_downloads, bool minimize_to_tray, const char *tooltip_utf8);
extern void tray_restore_window(void);
extern void tray_hide_window(void);
extern bool tray_is_hidden(void);
extern int  tray_next_action(void);
extern bool tray_pop_close_prompt(void);
extern void tray_allow_quit(void);
extern void tray_sleep_until_msg(uint32_t timeout_ms);
extern void tray_cleanup(void);
extern bool win_pick_save_txt(void *hwnd_ptr, const char *default_name_utf8, char *out_path_utf8, size_t out_cap);

/* Shared Scratch, Font, Animation & Widget API (ui_widgets.c) */
ScratchBuf  scratch_init(size_t cap);
void          scratch_clear(ScratchBuf *fs);
Clay_String   scratch_dup(ScratchBuf *fs, const char *s);
Clay_String   scratch_fmt(ScratchBuf *fs, const char *fmt, ...);
Clay_String   scratch_ellipsize(ScratchBuf *fs, const char *s, size_t max_bytes);
Color         to_raylib_color(Clay_Color c);
DtCustomDraw *push_custom_draw(DtCustomKind kind);
void          flash_status(const char *fmt, ...);

void load_ui_fonts(Font fonts[FONT_COUNT], bool *from_file, float dpi_scale);
void unload_ui_fonts(Font fonts[FONT_COUNT], bool from_file);
float lerp_switch(uint32_t id, bool on, float dt);
void  lerp_job_row(int64_t job_id, float target_prog, float dt, float *out_prog, float *out_fade);
void  draw_custom_widget(const Clay_RenderCommand *cmd, void *ctx);

bool ui_button(Clay_ElementId id, Clay_String label, BtnVariant var, bool disabled);
bool ui_switch(Clay_ElementId id, Clay_String label, bool *value);
void ui_tabs(const char *const *labels, const int *counts, int count, int *active_index);
void ui_progress_bar(Clay_ElementId id, float progress_01, Clay_Color fill_col);
bool ui_slider(Clay_ElementId id, int32_t min_v, int32_t max_v, int32_t *val);
void ui_textbox(Clay_ElementId id, char *buf, int cap, int *len,
                     const char *placeholder, bool multiline, float height_px);
bool ui_dropdown_w(Clay_ElementId id, const char *const *items, int count, int *selected, float width_px);
bool ui_dropdown(Clay_ElementId id, const char *const *items, int count, int *selected);

/* Page & Modal Renderers (ui_queue.c, ui_rules.c, ui_settings.c) */
void run_default_job_action(DtEngine *engine, const DtJobView *job);
void draw_queue_page(DtEngine *engine, const DtSnapshot *snap);
void draw_job_menu(DtEngine *engine, const DtSnapshot *snap);
void draw_add_urls_popup(DtEngine *engine);
void draw_log_popup(const DtSnapshot *snap);
void draw_format_popup(DtEngine *engine, const DtSnapshot *snap);
void draw_history_popup(DtEngine *engine);
void draw_quit_confirm(const DtSnapshot *snap);

void draw_rules_page(DtEngine *engine, const DtSnapshot *snap);
void draw_settings_page(DtEngine *engine, const DtSnapshot *snap);

#endif /* DT_UI_THEME_H */
