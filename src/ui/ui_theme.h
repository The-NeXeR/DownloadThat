#ifndef DT_UI_THEME_H
#define DT_UI_THEME_H

#include "download_engine.h"
#include "raylib.h"
#include "clay.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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

typedef enum DtFontId {
    FONT_XS = 0,
    FONT_SM,
    FONT_MD,
    FONT_LG,
    FONT_XL,
    FONT_TOGGLE,
    FONT_COUNT
} DtFontId;

typedef enum BtnVariant {
    BTN_PRIMARY = 0,
    BTN_SECONDARY,
    BTN_GHOST,
    BTN_DANGER
} BtnVariant;

typedef enum UiPage {
    UI_PAGE_QUEUE = 0,
    UI_PAGE_RULES_AND_PROXIES,
    UI_PAGE_SETTINGS
} UiPage;

typedef enum DtCustomKind {
    DT_CUSTOM_GEAR_ICON = 0,
    DT_CUSTOM_MECHANICAL_TOGGLE,
    DT_CUSTOM_SPARKLINE,
    DT_CUSTOM_CHEVRON,
    DT_CUSTOM_DOT,
    DT_CUSTOM_DOWN_ARROW
} DtCustomKind;

typedef struct DtCustomDraw {
    DtCustomKind            kind;
    Clay_Color              color;
    float                   angle_deg;
    float                   anim_t;
    const DtSpeedTelemetry *speed;
    Font                    label_font;
} DtCustomDraw;

typedef struct ToggleAnim {
    uint32_t id;
    float    t;
} ToggleAnim;

typedef struct JobAnim {
    int64_t id;
    float   prog;
    float   fade;
} JobAnim;

#define DT_MAX_CUSTOM_DRAWS 256
#define DT_MAX_TOGGLE_ANIMS 32
#define DT_MAX_JOB_ANIMS    128

typedef enum DtTrayAction {
    DT_TRAY_ACT_NONE = 0,
    DT_TRAY_ACT_OPEN,
    DT_TRAY_ACT_PAUSE_ALL,
    DT_TRAY_ACT_RESUME_ALL,
    DT_TRAY_ACT_EXIT
} DtTrayAction;

typedef struct ScratchBuf {
    char  *buf;
    size_t cap;
    size_t used;
} ScratchBuf;

typedef struct AppState {
    UiPage   page;
    UiPage   prev_page;
    int      queue_filter;
    uint32_t focused_input_id;
    uint32_t active_slider_id;
    uint32_t open_dropdown_id;

    bool     over_input;
    bool     over_dropdown;
    bool     over_menu;
    bool     over_tools;
    bool     over_modal;
    bool     hand_cursor;

    char     search_buf[256];
    int      search_len;
    int      site_filter_idx;
    char     site_filter_name[DT_MAX_SITE];
    int      sort_mode;

    bool     add_popup_open;
    int64_t  selected_job_id;
    int64_t  last_click_job_id;
    double   last_click_time;
    int64_t  log_job_id;
    int64_t  fmt_job_id;
    bool     history_open;
    bool     quit_prompt_open;
    bool     whats_new_open;
    bool     patch_notes_open;
    bool     update_confirm_open;
    bool     should_quit;
    int64_t  menu_job_id;
    Vector2  menu_pos;
    bool     menu_just_opened;
    bool     tools_open;
    bool     tools_just_toggled;

    char            archive_search[256];
    int             archive_search_len;
    char            archive_last_query[256];
    bool            archive_dirty;
    DtArchiveEntry *archive_entries;
    size_t          archive_count;

    DtReleaseNote   whats_new_note;
    DtReleaseNote  *releases;
    size_t          release_count;
    int32_t         releases_rev;
    char            pending_update_exe[DT_MAX_PATH];
    DtUpdateState   last_update_state;

    float      gear_angle_deg;
    float      settings_scroll_y;
    float      settings_scroll_target;
    bool       anim_active;
    float      frame_dt;
    double     active_until;
    uint64_t   last_snap_hash;
    ToggleAnim toggle_anims[DT_MAX_TOGGLE_ANIMS];
    int        toggle_anim_count;
    JobAnim    job_anims[DT_MAX_JOB_ANIMS];
    int        job_anim_count;

    char     paste_buf[65536];
    int      paste_len;
    int      paste_preset_idx;

    char     toast_msg[256];
    double   toast_until;

    bool       cfg_loaded;
    bool       auto_start_enabled;
    DtSettings cfg_draft;
    int        dl_dir_len;
    int        proxy_url_len;
    int        proxy_user_len;
    int        proxy_pass_len;
    int        cookie_val_len;
    int        sub_langs_len;
    char       settings_status[128];
    bool       settings_status_err;

    char     pool_add_url[DT_MAX_URL];
    int      pool_add_url_len;
    char     pool_add_user[DT_MAX_PROXY_USER];
    int      pool_add_user_len;
    char     pool_add_pass[DT_MAX_PROXY_PASS];
    int      pool_add_pass_len;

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

extern const DtTheme   COLORS;
extern const uint16_t  FONT_SIZES[FONT_COUNT];
extern AppState         app;
extern ScratchBuf    scratch;
extern Font            ui_fonts[FONT_COUNT];
extern bool            fonts_loaded;
extern float           cur_dpi_scale;
extern bool            need_clay_reset;

typedef void (*DtCustomRenderFn)(const Clay_RenderCommand *cmd, void *user_ctx);

extern void Clay_Raylib_Initialize(int width, int height, const char *title, unsigned int flags);
extern void render_clay_cmds(Clay_RenderCommandArray renderCommands, Font *fonts, DtCustomRenderFn custom_fn, void *custom_ctx);
extern void close_raylib_window(void);
extern void clay_set_dpi_scale(float dpi_scale);
extern Clay_Dimensions measure_text_utf8(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData);

extern bool win_acquire_single_instance(void);
extern void win_release_single_instance(void);
extern void win_set_dark_titlebar(void *hwnd);
extern void tray_setup(void *hwnd_ptr);
extern void tray_sync(bool has_active_downloads, bool minimize_to_tray, const char *tooltip_utf8);
extern void tray_restore_window(void);
extern void tray_hide_window(void);
extern bool tray_is_hidden(void);
extern bool win_consume_ui_dirty(void);
extern bool win_is_minimized(void);
extern int  tray_next_action(void);
extern bool tray_pop_close_prompt(void);
extern void tray_allow_quit(void);
extern void tray_sleep_until_msg(uint32_t timeout_ms);
extern void tray_cleanup(void);
extern bool win_pick_save_txt(void *hwnd_ptr, const char *default_name_utf8, char *out_path_utf8, size_t out_cap);
extern bool win_pick_folder(void *hwnd_ptr, const char *initial_dir_utf8, char *out_path_utf8, size_t out_cap);
extern bool win_get_auto_start(void);
extern bool win_set_auto_start(bool enable);
extern const unsigned char *win_get_embedded_font(int *out_size);
extern void win_cleanup_old_exe(uint32_t old_pid);
extern bool win_apply_update_and_relaunch(const char *staged_exe_utf8, char *err_buf, size_t err_cap);
extern void win_show_error_box(const char *title_utf8, const char *msg_utf8);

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

void trigger_app_update_action(DtEngine *engine, const DtSnapshot *snap);
void draw_whats_new_popup(DtEngine *engine);
void draw_patch_notes_popup(DtEngine *engine, const DtSnapshot *snap);
void draw_update_confirm_popup(DtEngine *engine, const DtSnapshot *snap);

#endif
