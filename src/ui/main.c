/* 

The Only Thing They Fear Is You - Mick Gordon

*/

#include "ui_theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void on_clay_error(Clay_ErrorData errorData) {
    fprintf(stderr, "Clay error (%d): %.*s\n",
            (int)errorData.errorType,
            (int)errorData.errorText.length,
            errorData.errorText.chars);
    if (errorData.errorType == CLAY_ERROR_TYPE_ELEMENTS_CAPACITY_EXCEEDED) {
        Clay_SetMaxElementCount(Clay_GetMaxElementCount() * 2);
        need_clay_reset = true;
    } else if (errorData.errorType == CLAY_ERROR_TYPE_TEXT_MEASUREMENT_CAPACITY_EXCEEDED) {
        Clay_SetMaxMeasureTextCacheWordCount(Clay_GetMaxMeasureTextCacheWordCount() * 2);
        need_clay_reset = true;
    }
}

static void pull_settings_draft(const DtSnapshot *snap) {
    app.cfg_draft = snap->settings;
    app.dl_dir_len = (int)strlen(app.cfg_draft.downloads_dir);
    app.proxy_url_len     = (int)strlen(app.cfg_draft.proxy_url);
    app.proxy_user_len    = (int)strlen(app.cfg_draft.proxy_user);
    app.proxy_pass_len    = (int)strlen(app.cfg_draft.proxy_pass);
    app.cookie_val_len    = (int)strlen(app.cfg_draft.cookie_value);
    app.sub_langs_len     = (int)strlen(app.cfg_draft.sub_langs);
    app.auto_start_enabled = win_get_auto_start();
    app.cfg_loaded = true;
}

static void draw_nav_row(Clay_ElementId id, Clay_String label, int count, UiPage page) {
    bool active  = (app.page == page);
    bool hovered = Clay_PointerOver(id);

    CLAY({
        .id = id,
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(42) },
            .padding = { 16, 16, 0, 0 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = active ? COLORS.surface : (hovered ? (Clay_Color){ 20, 23, 32, 140 } : (Clay_Color){ 0 }),
        .border = active
                      ? (Clay_BorderElementConfig){ .color = COLORS.accent, .width = { .left = 2 } }
                      : (Clay_BorderElementConfig){ 0 }
    }) {
        if (hovered) {
            app.hand_cursor = true;
            if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                app.page = page;
                if (page != UI_PAGE_SETTINGS) app.prev_page = page;
            }
        }
        CLAY_TEXT(label, CLAY_TEXT_CONFIG({
            .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD],
            .textColor = (active || hovered) ? COLORS.text_primary : COLORS.text_secondary
        }));
        CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
        if (count > 0) {
            CLAY_TEXT(scratch_fmt(&scratch, "%d", count), CLAY_TEXT_CONFIG({
                .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS],
                .textColor = COLORS.text_secondary
            }));
        }
    }
}

static void draw_sidebar(const DtSnapshot *snap) {
    CLAY({
        .id = CLAY_ID("Sidebar"),
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED(196), CLAY_SIZING_GROW(0) },
            .padding = { 0, 0, 14, 14 },
            .childGap = 14
        },
        .backgroundColor = COLORS.bg_secondary,
        .border = { .color = COLORS.separator, .width = { .right = 1 } }
    }) {
        CLAY({
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(40) },
                .padding = { 14, 14, 0, 0 },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            Clay_ElementId gear_id = CLAY_ID("SettingsIconBtn");
            bool on_settings = (app.page == UI_PAGE_SETTINGS);
            bool gear_hov = Clay_PointerOver(gear_id);
            float target_angle = on_settings ? 90.0f : (gear_hov ? 45.0f : 0.0f);
            float diff_angle = target_angle - app.gear_angle_deg;
            if (fabsf(diff_angle) < 0.25f) {
                app.gear_angle_deg = target_angle;
            } else {
                app.gear_angle_deg += diff_angle * (1.0f - expf(-10.0f * app.frame_dt));
                if (fabsf(target_angle - app.gear_angle_deg) < 0.25f) {
                    app.gear_angle_deg = target_angle;
                } else {
                    app.anim_active = true;
                }
            }

            DtCustomDraw *gear = push_custom_draw(DT_CUSTOM_GEAR_ICON);
            if (gear) {
                gear->angle_deg = app.gear_angle_deg;
                gear->color = on_settings ? COLORS.accent : (gear_hov ? COLORS.text_primary : COLORS.text_secondary);
            }

            CLAY({
                .id = gear_id,
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED(38), CLAY_SIZING_FIXED(38) },
                    .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
                },
                .backgroundColor = on_settings ? COLORS.surface_elevated : (gear_hov ? COLORS.surface : (Clay_Color){ 0 }),
                .cornerRadius = CLAY_CORNER_RADIUS(3)
            }) {
                if (Clay_Hovered()) {
                    app.hand_cursor = true;
                    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                        if (app.page == UI_PAGE_SETTINGS) {
                            app.page = app.prev_page;
                        } else {
                            app.prev_page = app.page;
                            app.page = UI_PAGE_SETTINGS;
                            app.auto_start_enabled = win_get_auto_start();
                        }
                    }
                }
                CLAY({
                    .layout = { .sizing = { CLAY_SIZING_FIXED(24), CLAY_SIZING_FIXED(24) } },
                    .custom = { .customData = gear }
                }) {}
            }
        }

        CLAY({
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .childGap = 2
            }
        }) {
            draw_nav_row(CLAY_ID("NavQueue"), CLAY_STRING("Queue"), snap->counts.total, UI_PAGE_QUEUE);
            draw_nav_row(CLAY_ID("NavRules"), CLAY_STRING("Rules & Proxies"), (int)snap->site_rule_count, UI_PAGE_RULES_AND_PROXIES);
        }
    }
}

static void draw_tools_popup(DtEngine *engine, const DtSnapshot *snap) {
    if (!app.tools_open) return;

    float sh = (float)GetScreenHeight();
    bool updating = (snap->tools.ytdlp.state == DT_TOOL_DOWNLOADING ||
                     snap->tools.ytdlp.state == DT_TOOL_EXTRACTING ||
                     snap->tools.ytdlp.state == DT_TOOL_UPDATING ||
                     snap->tools.ffmpeg.state == DT_TOOL_DOWNLOADING ||
                     snap->tools.ffmpeg.state == DT_TOOL_EXTRACTING ||
                     snap->tools.deno.state == DT_TOOL_DOWNLOADING ||
                     snap->tools.deno.state == DT_TOOL_EXTRACTING);

    CLAY({
        .id = CLAY_ID("ToolsPopover"),
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED(290), CLAY_SIZING_FIT(0) },
            .padding = CLAY_PADDING_ALL(14),
            .childGap = 10
        },
        .backgroundColor = COLORS.surface_elevated,
        .cornerRadius = CLAY_CORNER_RADIUS(2),
        .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_BOTTOM, CLAY_ATTACH_POINT_LEFT_TOP },
            .offset = { 10.0f, sh - 44.0f },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 60
        }
    }) {
        if (Clay_Hovered()) app.over_tools = true;

        CLAY_TEXT(CLAY_STRING("Managed Tools"),
                  CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {
            CLAY_TEXT(CLAY_STRING("yt-dlp"), CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
            CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
            CLAY_TEXT(scratch_dup(&scratch, snap->tools.ytdlp.state == DT_TOOL_READY
                                       ? (snap->tools.ytdlp.version[0] ? snap->tools.ytdlp.version : "ready")
                                       : "missing"),
                      CLAY_TEXT_CONFIG({
                          .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM],
                          .textColor = (snap->tools.ytdlp.state == DT_TOOL_READY) ? COLORS.text_primary : COLORS.warning
                      }));
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {
            CLAY_TEXT(CLAY_STRING("FFmpeg"), CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
            CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
            CLAY_TEXT(scratch_dup(&scratch, snap->tools.ffmpeg.state == DT_TOOL_READY ? "ready" : "missing"),
                      CLAY_TEXT_CONFIG({
                          .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM],
                          .textColor = (snap->tools.ffmpeg.state == DT_TOOL_READY) ? COLORS.text_primary : COLORS.warning
                      }));
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {
            CLAY_TEXT(CLAY_STRING("Deno"), CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
            CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
            CLAY_TEXT(scratch_dup(&scratch, snap->tools.deno.state == DT_TOOL_READY ? "ready" : "missing"),
                      CLAY_TEXT_CONFIG({
                          .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM],
                          .textColor = (snap->tools.deno.state == DT_TOOL_READY) ? COLORS.text_primary : COLORS.warning
                      }));
        }

        if (updating) {
            ui_progress_bar(CLAY_ID("ToolBootProg"), snap->tools.ytdlp.progress_01, COLORS.info);
            if (snap->tools.status_text[0]) {
                CLAY_TEXT(scratch_ellipsize(&scratch, snap->tools.status_text, 44),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.info }));
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }, .backgroundColor = COLORS.separator }) {}

        if (!snap->tools.all_ready) {
            if (ui_button(CLAY_ID("PopEnsureToolsBtn"), CLAY_STRING("Install Missing Tools"), BTN_PRIMARY, updating)) {
                dt_install_tools(engine);
            }
        } else {
            if (ui_button(CLAY_ID("PopUpdateYtdlpBtn"), CLAY_STRING("Update yt-dlp"), BTN_SECONDARY, updating)) {
                dt_update_ytdlp(engine);
            }
        }
    }
}

static void draw_bottom_bar(DtEngine *engine, const DtSnapshot *snap) {
    char spd_buf[48], free_buf[48], sess_buf[48];
    dt_fmt_speed(snap->speed.current_bps, spd_buf, sizeof(spd_buf));
    dt_fmt_bytes(snap->disk.free_bytes, free_buf, sizeof(free_buf));
    dt_fmt_bytes(snap->speed.session_bytes, sess_buf, sizeof(sess_buf));

    bool any_tool_err = (snap->tools.ytdlp.state == DT_TOOL_ERROR ||
                         snap->tools.ffmpeg.state == DT_TOOL_ERROR ||
                         snap->tools.deno.state == DT_TOOL_ERROR);
    bool any_tool_busy = (snap->tools.ytdlp.state == DT_TOOL_DOWNLOADING ||
                          snap->tools.ytdlp.state == DT_TOOL_UPDATING ||
                          snap->tools.ytdlp.state == DT_TOOL_EXTRACTING ||
                          snap->tools.ffmpeg.state == DT_TOOL_DOWNLOADING ||
                          snap->tools.deno.state == DT_TOOL_DOWNLOADING);

    Clay_Color dot_col = COLORS.text_secondary;
    if (any_tool_err) dot_col = COLORS.error;
    else if (!snap->tools.all_ready || any_tool_busy) dot_col = COLORS.warning;

    CLAY({
        .id = CLAY_ID("StatusBar"),
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(38) },
            .padding = { 12, 16, 0, 0 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
            .childGap = 12
        },
        .backgroundColor = COLORS.bg_secondary,
        .border = { .color = COLORS.separator, .width = { .top = 1 } }
    }) {
        Clay_ElementId tbtn_id = CLAY_ID("ToolsStatusBtn");
        bool tools_hov = Clay_PointerOver(tbtn_id);
        CLAY({
            .id = tbtn_id,
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(30) },
                .padding = { 8, 8, 0, 0 },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                .childGap = 7
            },
            .backgroundColor = (tools_hov || app.tools_open) ? COLORS.surface : (Clay_Color){ 0 },
            .cornerRadius = CLAY_CORNER_RADIUS(2)
        }) {
            if (Clay_Hovered()) {
                app.hand_cursor = true;
                if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                    app.tools_open = !app.tools_open;
                    app.tools_just_toggled = true;
                }
            }
            DtCustomDraw *dot = push_custom_draw(DT_CUSTOM_DOT);
            if (dot) dot->color = dot_col;
            CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(8), CLAY_SIZING_FIXED(8) } }, .custom = { .customData = dot } }) {}

            Clay_String tools_lbl = snap->tools.all_ready
                                        ? scratch_fmt(&scratch, "yt-dlp %s \xC2\xB7 FFmpeg \xC2\xB7 Deno",
                                                 snap->tools.ytdlp.version[0] ? snap->tools.ytdlp.version : "ready")
                                        : scratch_dup(&scratch, snap->tools.status_text[0] ? snap->tools.status_text : "Tools missing");
            CLAY_TEXT(tools_lbl, CLAY_TEXT_CONFIG({
                .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS],
                .textColor = (any_tool_err ? COLORS.error : (!snap->tools.all_ready ? COLORS.warning : COLORS.text_secondary))
            }));
        }

        if (snap->update.state == DT_UPDATE_AVAILABLE || snap->update.state == DT_UPDATE_DOWNLOADING) {
            bool is_dl = (snap->update.state == DT_UPDATE_DOWNLOADING);
            Clay_ElementId ubtn_id = CLAY_ID("UpdateStatusBtn");
            bool upd_hov = Clay_PointerOver(ubtn_id);
            CLAY({
                .id = ubtn_id,
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(28) },
                    .padding = { 10, 10, 0, 0 },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                    .childGap = 6
                },
                .backgroundColor = upd_hov
                                       ? COLORS.surface_elevated
                                       : (is_dl ? COLORS.surface : (Clay_Color){ 216, 48, 34, 34 }),
                .cornerRadius = CLAY_CORNER_RADIUS(3),
                .border = { .color = is_dl ? COLORS.info : COLORS.accent, .width = CLAY_BORDER_OUTSIDE(1) }
            }) {
                if (Clay_Hovered()) {
                    app.hand_cursor = true;
                    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                        if (is_dl) {
                            dt_cancel_update(engine);
                        } else {
                            trigger_app_update_action(engine, snap);
                        }
                    }
                }
                DtCustomDraw *udot = push_custom_draw(DT_CUSTOM_DOT);
                if (udot) udot->color = is_dl ? COLORS.info : COLORS.accent;
                CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(7), CLAY_SIZING_FIXED(7) } },
                       .custom = { .customData = udot } }) {}

                Clay_String upd_lbl = is_dl
                                          ? scratch_fmt(&scratch, "Updating v%s (%d%%)",
                                                        snap->update.latest_version,
                                                        (int)(snap->update.progress_01 * 100.0f))
                                          : scratch_fmt(&scratch, "New update v%s available",
                                                        snap->update.latest_version);
                CLAY_TEXT(upd_lbl, CLAY_TEXT_CONFIG({
                    .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS],
                    .textColor = is_dl ? COLORS.info : COLORS.text_primary
                }));
            }
        }

        const char *msg = NULL;
        if (snap->last_post_action_msg[0]) {
            msg = snap->last_post_action_msg;
        } else if (app.toast_msg[0] && GetTime() < app.toast_until) {
            msg = app.toast_msg;
        }
        if (msg) {
            CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(1), CLAY_SIZING_FIXED(14) } }, .backgroundColor = COLORS.separator }) {}
            CLAY_TEXT(scratch_ellipsize(&scratch, msg, 60), CLAY_TEXT_CONFIG({
                .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.info
            }));
        }

        CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

        Clay_ElementId cap_id = CLAY_ID("SpeedCapToggleBtn");
        bool cap_hov = Clay_PointerOver(cap_id);
        uint32_t eff_cap = snap->effective_bandwidth_limit_kbps;
        Clay_String cap_lbl;
        Clay_Color  cap_col = COLORS.text_secondary;
        if (snap->settings.quick_limit_active) {
            cap_lbl = scratch_fmt(&scratch, "Cap %u MB/s", (unsigned)(snap->settings.quick_limit_kbps / 1000u));
            cap_col = COLORS.warning;
        } else if (snap->schedule_limit_active) {
            cap_lbl = scratch_fmt(&scratch, "Sched %u MB/s", (unsigned)(eff_cap / 1000u));
            cap_col = COLORS.warning;
        } else if (eff_cap > 0) {
            cap_lbl = scratch_fmt(&scratch, "Max %u MB/s", (unsigned)(eff_cap / 1000u));
            cap_col = COLORS.text_secondary;
        } else {
            cap_lbl = CLAY_STRING("Unlimited");
        }
        CLAY({
            .id = cap_id,
            .layout = {
                .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(26) },
                .padding = { 8, 8, 0, 0 },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .backgroundColor = cap_hov ? COLORS.surface : (Clay_Color){ 0 },
            .cornerRadius = CLAY_CORNER_RADIUS(2)
        }) {
            if (cap_hov) {
                app.hand_cursor = true;
                if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                    dt_toggle_speed_cap(engine);
                    app.cfg_draft.quick_limit_active = !snap->settings.quick_limit_active;
                }
            }
            CLAY_TEXT(cap_lbl, CLAY_TEXT_CONFIG({
                .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS],
                .textColor = cap_hov ? COLORS.text_primary : cap_col
            }));
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(1), CLAY_SIZING_FIXED(14) } }, .backgroundColor = COLORS.separator }) {}

        if (snap->speed.peak_bps > 0.0) {
            DtCustomDraw *sp = push_custom_draw(DT_CUSTOM_SPARKLINE);
            if (sp) {
                sp->speed = &snap->speed;
                sp->color = COLORS.info;
            }
            CLAY({
                .id = CLAY_ID("StatusSparkline"),
                .layout = { .sizing = { CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(14) } },
                .custom = { .customData = sp }
            }) {}
        }

        Clay_Color spd_col = (snap->speed.current_bps > 1.0) ? COLORS.info : COLORS.text_secondary;
        DtCustomDraw *arr = push_custom_draw(DT_CUSTOM_DOWN_ARROW);
        if (arr) arr->color = spd_col;
        CLAY({
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                .childGap = 4
            }
        }) {
            CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(10), CLAY_SIZING_FIXED(12) } }, .custom = { .customData = arr } }) {}
            CLAY_TEXT(scratch_dup(&scratch, spd_buf), CLAY_TEXT_CONFIG({
                .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = spd_col
            }));
        }

        if (snap->speed.session_bytes > 0) {
            CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(1), CLAY_SIZING_FIXED(14) } }, .backgroundColor = COLORS.separator }) {}
            CLAY_TEXT(scratch_fmt(&scratch, "Session %s", sess_buf), CLAY_TEXT_CONFIG({
                .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary
            }));
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(1), CLAY_SIZING_FIXED(14) } }, .backgroundColor = COLORS.separator }) {}
        CLAY_TEXT(scratch_fmt(&scratch, "%s free%s", free_buf, snap->disk.low_space_paused ? "  (Low Disk)" : ""),
                  CLAY_TEXT_CONFIG({
                      .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS],
                      .textColor = snap->disk.low_space_paused ? COLORS.error : COLORS.text_secondary
                  }));
    }
}

int main(int argc, char **argv) {
    const char *screenshot_path = NULL;
    bool start_in_tray = false;
    bool just_updated = false;
    uint32_t cleanup_pid = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshot_path = argv[++i];
        } else if (strcmp(argv[i], "--tray") == 0) {
            start_in_tray = true;
        } else if (strcmp(argv[i], "--updated") == 0) {
            just_updated = true;
        } else if (strcmp(argv[i], "--cleanup-pid") == 0 && i + 1 < argc) {
            cleanup_pid = (uint32_t)strtoul(argv[++i], NULL, 10);
        }
    }

    win_cleanup_old_exe(cleanup_pid);

    bool own_instance_lock = false;
    if (!screenshot_path) {
        if (!win_acquire_single_instance()) {
            return 0;
        }
        own_instance_lock = true;
    }

    DtEngineConfig cfg = { 0 };
    cfg.auto_bootstrap_tools = true;
    cfg.auto_check_updates = true;
    DtEngine *engine = dt_init(&cfg);
    if (!engine) {
        fprintf(stderr, "Failed to initialize DownloadThat engine.\n");
        if (own_instance_lock) win_release_single_instance();
        return 1;
    }
    if (!screenshot_path && dt_get_whats_new(engine, just_updated, &app.whats_new_note)) {
        app.whats_new_open = true;
    } else if (just_updated && dt_get_whats_new(engine, true, &app.whats_new_note)) {
        app.whats_new_open = true;
    }

    Clay_Raylib_Initialize(1280, 720, "DownloadThat",
                           FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE |
                           FLAG_WINDOW_HIGHDPI | FLAG_WINDOW_HIDDEN);
    SetTargetFPS(60);
    SetWindowMinSize(760, 480);
    SetExitKey(KEY_NULL);
    win_set_dark_titlebar(GetWindowHandle());
    tray_setup(GetWindowHandle());

    DtSnapshot *init_snap = dt_snapshot(engine);
    if (init_snap) {
        tray_sync(false, init_snap->settings.minimize_to_tray, "DownloadThat \xC2\xB7 Idle");
        dt_snapshot_free(init_snap);
    }

    cur_dpi_scale = GetWindowScaleDPI().x;
    if (cur_dpi_scale < 1.0f) cur_dpi_scale = 1.0f;
    clay_set_dpi_scale(cur_dpi_scale);
    load_ui_fonts(ui_fonts, &fonts_loaded, cur_dpi_scale);

    uint64_t clay_mem_size = Clay_MinMemorySize();
    void *clay_mem = malloc((size_t)clay_mem_size);
    Clay_Arena clay_arena = Clay_CreateArenaWithCapacityAndMemory((size_t)clay_mem_size, clay_mem);
    Clay_Initialize(clay_arena,
                    (Clay_Dimensions){ (float)GetScreenWidth(), (float)GetScreenHeight() },
                    (Clay_ErrorHandler){ on_clay_error, 0 });
    Clay_SetMeasureTextFunction(measure_text_utf8, ui_fonts);

    scratch = scratch_init(256 * 1024);
    if (start_in_tray && !screenshot_path) {
        tray_hide_window();
    } else {
        ClearWindowState(FLAG_WINDOW_HIDDEN);
    }

    int frame_num = 0;
    app.frame_dt = 0.016f;
    while (!WindowShouldClose() && !app.should_quit) {
        DtSnapshot *snap = dt_snapshot(engine);
        if (!app.cfg_loaded) {
            pull_settings_draft(snap);
        }

        char tray_tip[128], spd_tip[32];
        if (snap->counts.active > 0) {
            dt_fmt_speed(snap->speed.current_bps, spd_tip, sizeof(spd_tip));
            snprintf(tray_tip, sizeof(tray_tip), "DownloadThat \xC2\xB7 %d active \xC2\xB7 %s",
                     snap->counts.active, spd_tip);
        } else {
            snprintf(tray_tip, sizeof(tray_tip), "DownloadThat \xC2\xB7 Idle");
        }
        tray_sync(snap->counts.active > 0, snap->settings.minimize_to_tray, tray_tip);

        DtTrayAction tray_act = (DtTrayAction)tray_next_action();
        if (tray_act == DT_TRAY_ACT_OPEN) {
            ClearWindowState(FLAG_WINDOW_HIDDEN);
            tray_restore_window();
        } else if (tray_act == DT_TRAY_ACT_PAUSE_ALL) {
            dt_pause_all(engine);
        } else if (tray_act == DT_TRAY_ACT_RESUME_ALL) {
            dt_resume_all(engine);
        } else if (tray_act == DT_TRAY_ACT_EXIT) {
            if (snap->counts.active > 0) {
                ClearWindowState(FLAG_WINDOW_HIDDEN);
                tray_restore_window();
                app.quit_prompt_open = true;
            } else {
                tray_allow_quit();
                app.should_quit = true;
            }
        }
        if (tray_pop_close_prompt()) {
            ClearWindowState(FLAG_WINDOW_HIDDEN);
            tray_restore_window();
            app.quit_prompt_open = true;
        }

        if (snap->update.state == DT_UPDATE_READY_TO_INSTALL &&
            snap->update.staged_path[0] &&
            !app.pending_update_exe[0]) {
            snprintf(app.pending_update_exe, sizeof(app.pending_update_exe),
                     "%s", snap->update.staged_path);
            tray_allow_quit();
            app.should_quit = true;
        }
        if (snap->update.state == DT_UPDATE_ERROR &&
            app.last_update_state != DT_UPDATE_ERROR &&
            snap->update.user_initiated &&
            snap->update.error[0]) {
            flash_status("Update error: %s", snap->update.error);
        }
        app.last_update_state = snap->update.state;

        if ((tray_is_hidden() || win_is_minimized()) && !app.should_quit && !screenshot_path) {
            tray_sleep_until_msg(150);
            PollInputEvents();
            dt_snapshot_free(snap);
            continue;
        }

        uint64_t snap_hash = 14695981039346656037ULL;
        const uint8_t *hb = NULL;
        uint64_t hv = 0;
        #define HASH_BYTES(ptr, sz) do { hb = (const uint8_t *)(ptr); for (size_t hi = 0; hi < (sz); ++hi) { snap_hash ^= hb[hi]; snap_hash *= 1099511628211ULL; } } while (0)
        #define HASH_VAL(v) do { hv = (uint64_t)(v); HASH_BYTES(&hv, sizeof(hv)); } while (0)

        HASH_BYTES(&snap->counts, sizeof(snap->counts));
        HASH_VAL((uint64_t)(snap->speed.current_bps / 1024.0));
        HASH_VAL(snap->speed.session_bytes);
        HASH_VAL(snap->speed.history_count);
        HASH_VAL(snap->disk.free_bytes / (1024ULL * 1024ULL));
        HASH_VAL(snap->disk.low_space_paused);
        HASH_VAL(snap->tools.all_ready);
        HASH_VAL(snap->tools.ytdlp.state);
        HASH_VAL((uint32_t)(snap->tools.ytdlp.progress_01 * 100.0f));
        HASH_BYTES(snap->tools.ytdlp.version, strlen(snap->tools.ytdlp.version));
        HASH_VAL(snap->tools.ffmpeg.state);
        HASH_VAL((uint32_t)(snap->tools.ffmpeg.progress_01 * 100.0f));
        HASH_VAL(snap->tools.deno.state);
        HASH_VAL((uint32_t)(snap->tools.deno.progress_01 * 100.0f));
        HASH_VAL(snap->update.state);
        HASH_VAL((uint32_t)(snap->update.progress_01 * 100.0f));
        HASH_VAL(snap->update.releases_loading);
        HASH_VAL(snap->update.releases_rev);
        HASH_BYTES(snap->update.latest_version, strlen(snap->update.latest_version));
        HASH_BYTES(snap->update.error, strlen(snap->update.error));
        HASH_VAL(snap->proxy_test.state);
        HASH_VAL(snap->proxy_test.latency_ms);
        HASH_BYTES(snap->proxy_test.message, strlen(snap->proxy_test.message));
        HASH_VAL(snap->format_probe.job_id);
        HASH_VAL(snap->format_probe.state);
        HASH_VAL(snap->format_probe.format_count);
        HASH_VAL(snap->effective_bandwidth_limit_kbps);
        HASH_VAL(snap->schedule_limit_active);
        HASH_VAL(snap->settings.quick_limit_active);
        HASH_VAL(snap->settings.clipboard_watcher_enabled);
        HASH_VAL(snap->site_rule_count);
        HASH_VAL(snap->proxy_pool_count);
        HASH_BYTES(snap->last_post_action_msg, strlen(snap->last_post_action_msg));
        for (size_t ji = 0; ji < snap->job_count; ++ji) {
            const DtJobView *j = &snap->jobs[ji];
            HASH_VAL(j->id);
            HASH_VAL(j->state);
            HASH_VAL((uint32_t)(j->progress_01 * 1000.0f));
            HASH_VAL(j->downloaded_bytes / 1024ULL);
            HASH_VAL(j->total_bytes / 1024ULL);
            HASH_VAL((uint64_t)(j->speed_bps / 1024.0));
            HASH_VAL(j->eta_seconds);
            HASH_VAL(j->retry_count);
            HASH_VAL(j->priority);
            HASH_VAL(j->error_kind);
            HASH_BYTES(j->title, strlen(j->title));
            HASH_BYTES(j->format_id, strlen(j->format_id));
        }

        double now_t = GetTime();
        if (app.focused_input_id != 0) {
            HASH_VAL((uint64_t)(now_t * 2.0));
        }
        bool toast_active = (app.toast_msg[0] && now_t < app.toast_until);
        HASH_VAL(toast_active);
        #undef HASH_VAL
        #undef HASH_BYTES

        float cur_dpi = GetWindowScaleDPI().x;
        if (cur_dpi < 1.0f) cur_dpi = 1.0f;
        bool dpi_changed = (fabsf(cur_dpi - cur_dpi_scale) > 0.05f);

        bool dirty = win_consume_ui_dirty();
        bool has_drop = IsFileDropped();
        bool mouse_down = IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
        if (dirty || has_drop || mouse_down) {
            app.active_until = now_t + 0.30;
        }

        bool need_render = (frame_num < 4 ||
                            screenshot_path != NULL ||
                            dpi_changed ||
                            dirty ||
                            has_drop ||
                            mouse_down ||
                            need_clay_reset ||
                            app.anim_active ||
                            snap_hash != app.last_snap_hash ||
                            now_t < app.active_until);

        if (!need_render) {
            bool busy_bg = (snap->counts.active > 0 ||
                            snap->tools.ytdlp.state == DT_TOOL_DOWNLOADING ||
                            snap->tools.ytdlp.state == DT_TOOL_EXTRACTING ||
                            snap->tools.ytdlp.state == DT_TOOL_UPDATING ||
                            snap->tools.ffmpeg.state == DT_TOOL_DOWNLOADING ||
                            snap->tools.ffmpeg.state == DT_TOOL_EXTRACTING ||
                            snap->tools.deno.state == DT_TOOL_DOWNLOADING ||
                            snap->tools.deno.state == DT_TOOL_EXTRACTING ||
                            snap->update.state == DT_UPDATE_CHECKING ||
                            snap->update.state == DT_UPDATE_DOWNLOADING ||
                            snap->update.releases_loading ||
                            snap->proxy_test.state == DT_PROXY_TEST_RUNNING ||
                            snap->format_probe.state == DT_FMT_PROBE_LOADING);
            uint32_t sleep_ms = busy_bg ? 100u : ((app.focused_input_id != 0 || toast_active) ? 250u : 500u);
            tray_sleep_until_msg(sleep_ms);
            PollInputEvents();
            dt_snapshot_free(snap);
            continue;
        }

        app.last_snap_hash = snap_hash;
        app.anim_active = false;

        if (dpi_changed) {
            unload_ui_fonts(ui_fonts, fonts_loaded);
            cur_dpi_scale = cur_dpi;
            clay_set_dpi_scale(cur_dpi_scale);
            load_ui_fonts(ui_fonts, &fonts_loaded, cur_dpi_scale);
            Clay_ResetMeasureTextCache();
        }

        if (need_clay_reset) {
            free(clay_mem);
            clay_mem_size = Clay_MinMemorySize();
            clay_mem = malloc((size_t)clay_mem_size);
            clay_arena = Clay_CreateArenaWithCapacityAndMemory((size_t)clay_mem_size, clay_mem);
            Clay_Initialize(clay_arena,
                            (Clay_Dimensions){ (float)GetScreenWidth(), (float)GetScreenHeight() },
                            (Clay_ErrorHandler){ on_clay_error, 0 });
            Clay_SetMeasureTextFunction(measure_text_utf8, ui_fonts);
            need_clay_reset = false;
        }

        scratch_clear(&scratch);
        app.hand_cursor = false;
        app.over_input = false;
        app.over_dropdown = false;
        app.over_menu = false;
        app.over_tools = false;
        app.over_modal = false;
        app.menu_just_opened = false;
        app.tools_just_toggled = false;

        if (IsKeyPressed(KEY_F12)) {
            Clay_SetDebugModeEnabled(!Clay_IsDebugModeEnabled());
        }

        if (IsKeyPressed(KEY_ESCAPE)) {
            if (app.update_confirm_open) app.update_confirm_open = false;
            else if (app.quit_prompt_open) app.quit_prompt_open = false;
            else if (app.whats_new_open) app.whats_new_open = false;
            else if (app.patch_notes_open) app.patch_notes_open = false;
            else if (app.menu_job_id) app.menu_job_id = 0;
            else if (app.tools_open) app.tools_open = false;
            else if (app.open_dropdown_id) app.open_dropdown_id = 0;
            else if (app.fmt_job_id) app.fmt_job_id = 0;
            else if (app.history_open) { app.history_open = false; app.focused_input_id = 0; }
            else if (app.log_job_id) app.log_job_id = 0;
            else if (app.add_popup_open) { app.add_popup_open = false; app.focused_input_id = 0; }
            else if (app.focused_input_id) app.focused_input_id = 0;
            else if (app.page == UI_PAGE_SETTINGS) app.page = app.prev_page;
        }

        bool any_modal = (app.add_popup_open || app.log_job_id != 0 ||
                          app.fmt_job_id != 0 || app.history_open || app.quit_prompt_open ||
                          app.whats_new_open || app.patch_notes_open || app.update_confirm_open);
        bool modal_or_input = (any_modal || app.focused_input_id != 0);
        bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);

        if (!any_modal && ctrl && IsKeyPressed(KEY_F)) {
            app.page = UI_PAGE_QUEUE;
            app.prev_page = UI_PAGE_QUEUE;
            app.focused_input_id = Clay_GetElementId(CLAY_STRING("QueueSearchBox")).id;
        }

        if (!modal_or_input && ctrl && IsKeyPressed(KEY_COMMA)) {
            if (app.page == UI_PAGE_SETTINGS) {
                app.page = app.prev_page;
            } else {
                app.prev_page = app.page;
                app.page = UI_PAGE_SETTINGS;
                app.auto_start_enabled = win_get_auto_start();
            }
        }

        if (!modal_or_input && ctrl && IsKeyPressed(KEY_V)) {
            const char *clip = GetClipboardText();
            if (clip && clip[0]) {
                DtBatchIntakeResult r = dt_add_urls(engine, clip, DT_PRESET_INHERIT);
                flash_status("Pasted: %d added, %d skipped, %d playlist(s)",
                                 r.added, r.duplicates_skipped, r.playlists_detected);
            }
        }
        if (!modal_or_input && IsKeyPressed(KEY_R)) {
            dt_retry_failed(engine);
        }

        if (IsFileDropped()) {
            FilePathList dropped = LoadDroppedFiles();
            for (unsigned int i = 0; i < dropped.count; ++i) {
                DtBatchIntakeResult r = dt_add_url_file(engine, dropped.paths[i], DT_PRESET_INHERIT);
                flash_status("File intake: %d added, %d skipped", r.added, r.duplicates_skipped);
            }
            UnloadDroppedFiles(dropped);
        }

        if (!modal_or_input && app.page == UI_PAGE_QUEUE && app.selected_job_id != 0) {
            const DtJobView *sel_job = NULL;
            for (size_t i = 0; i < snap->job_count; ++i) {
                if (snap->jobs[i].id == app.selected_job_id) { sel_job = &snap->jobs[i]; break; }
            }
            if (sel_job) {
                if (IsKeyPressed(KEY_SPACE)) {
                    run_default_job_action(engine, sel_job);
                } else if (IsKeyPressed(KEY_DELETE) &&
                           sel_job->state != DT_JOB_RESOLVING &&
                           sel_job->state != DT_JOB_DOWNLOADING &&
                           sel_job->state != DT_JOB_MUXING) {
                    dt_remove_job(engine, sel_job->id);
                    app.selected_job_id = 0;
                } else if (ctrl && IsKeyPressed(KEY_C)) {
                    SetClipboardText(sel_job->url);
                    flash_status("Copied URL to clipboard.");
                } else if (IsKeyPressed(KEY_ENTER) && sel_job->state == DT_JOB_COMPLETED && sel_job->output_path[0]) {
                    if (!dt_open_file(sel_job->output_path)) {
                        flash_status("Could not open file (file may have been moved or deleted).");
                    }
                }
            }
        }

        Vector2 mouse = GetMousePosition();
        Vector2 wheel = GetMouseWheelMoveV();
        float dt = GetFrameTime();
        if (dt <= 0.0f || dt > 0.05f) dt = 0.016f;
        app.frame_dt = dt;
        Clay_SetPointerState((Clay_Vector2){ mouse.x, mouse.y }, IsMouseButtonDown(MOUSE_BUTTON_LEFT));
        Clay_SetLayoutDimensions((Clay_Dimensions){ (float)GetScreenWidth(), (float)GetScreenHeight() });

        bool smooth_settings = (app.page == UI_PAGE_SETTINGS && !any_modal && app.open_dropdown_id == 0);
        Clay_UpdateScrollContainers(
            false,
            smooth_settings ? (Clay_Vector2){ 0.0f, 0.0f } : (Clay_Vector2){ wheel.x * 32.0f, wheel.y * 32.0f },
            dt);

        if (app.page == UI_PAGE_SETTINGS) {
            Clay_ScrollContainerData sc = Clay_GetScrollContainerData(CLAY_ID("SettingsScroll"));
            if (sc.found && sc.scrollPosition) {
                float max_scroll = sc.contentDimensions.height - sc.scrollContainerDimensions.height;
                if (max_scroll < 0.0f) max_scroll = 0.0f;
                float min_y = -max_scroll;

                if (smooth_settings && wheel.y != 0.0f && Clay_PointerOver(CLAY_ID("SettingsScroll"))) {
                    app.settings_scroll_target += wheel.y * 110.0f;
                }
                if (!modal_or_input) {
                    if (IsKeyPressed(KEY_PAGE_DOWN)) {
                        app.settings_scroll_target -= sc.scrollContainerDimensions.height * 0.75f;
                    }
                    if (IsKeyPressed(KEY_PAGE_UP)) {
                        app.settings_scroll_target += sc.scrollContainerDimensions.height * 0.75f;
                    }
                    if (IsKeyPressed(KEY_HOME)) {
                        app.settings_scroll_target = 0.0f;
                    }
                    if (IsKeyPressed(KEY_END)) {
                        app.settings_scroll_target = min_y;
                    }
                }
                if (app.settings_scroll_target < min_y) app.settings_scroll_target = min_y;
                if (app.settings_scroll_target > 0.0f) app.settings_scroll_target = 0.0f;

                float k = 1.0f - expf(-14.0f * dt);
                app.settings_scroll_y += (app.settings_scroll_target - app.settings_scroll_y) * k;
                if (fabsf(app.settings_scroll_target - app.settings_scroll_y) < 0.25f) {
                    app.settings_scroll_y = app.settings_scroll_target;
                } else {
                    app.anim_active = true;
                }
                if (app.settings_scroll_y < min_y) app.settings_scroll_y = min_y;
                if (app.settings_scroll_y > 0.0f) app.settings_scroll_y = 0.0f;
                sc.scrollPosition->y = app.settings_scroll_y;
            }
        } else {
            app.settings_scroll_y = 0.0f;
            app.settings_scroll_target = 0.0f;
        }

        Clay_BeginLayout();
        CLAY({
            .id = CLAY_ID("Root"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }
            },
            .backgroundColor = COLORS.bg_main
        }) {
            CLAY({
                .id = CLAY_ID("Workspace"),
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }
                }
            }) {
                draw_sidebar(snap);

                CLAY({
                    .id = CLAY_ID("MainContent"),
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }
                    }
                }) {
                    if (app.page == UI_PAGE_QUEUE) {
                        draw_queue_page(engine, snap);
                    } else if (app.page == UI_PAGE_RULES_AND_PROXIES) {
                        draw_rules_page(engine, snap);
                    } else {
                        draw_settings_page(engine, snap);
                    }
                }
            }

            draw_bottom_bar(engine, snap);
            draw_tools_popup(engine, snap);
            draw_job_menu(engine, snap);
            draw_add_urls_popup(engine);
            draw_log_popup(snap);
            draw_format_popup(engine, snap);
            draw_history_popup(engine);
            draw_quit_confirm(snap);
            draw_patch_notes_popup(engine, snap);
            draw_whats_new_popup(engine);
            draw_update_confirm_popup(engine, snap);
        }
        Clay_RenderCommandArray cmds = Clay_EndLayout();

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (!app.over_input) app.focused_input_id = 0;
            if (!app.over_dropdown) app.open_dropdown_id = 0;
            if (!app.over_menu && !app.menu_just_opened) app.menu_job_id = 0;
            if (!app.over_tools && !app.tools_just_toggled) app.tools_open = false;
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
            if (!app.over_menu && !app.menu_just_opened) app.menu_job_id = 0;
            if (!app.over_tools) app.tools_open = false;
        }
        SetMouseCursor(app.hand_cursor ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);

        BeginDrawing();
        ClearBackground(to_raylib_color(COLORS.bg_main));
        render_clay_cmds(cmds, ui_fonts, draw_custom_widget, NULL);
        EndDrawing();
        frame_num++;

        dt_snapshot_free(snap);
        if (screenshot_path && frame_num == 4) {
            TakeScreenshot(screenshot_path);
            break;
        }
    }

    tray_cleanup();
    dt_free_releases(app.releases);
    dt_free_history(app.archive_entries);
    unload_ui_fonts(ui_fonts, fonts_loaded);
    close_raylib_window();
    free(scratch.buf);
    free(clay_mem);
    dt_shutdown(engine);
    if (own_instance_lock) win_release_single_instance();
    if (app.pending_update_exe[0]) {
        char upd_err[DT_MAX_ERR] = { 0 };
        if (!win_apply_update_and_relaunch(app.pending_update_exe, upd_err, sizeof(upd_err))) {
            win_show_error_box("DownloadThat Update Failed", upd_err);
        }
    }
    return 0;
}
