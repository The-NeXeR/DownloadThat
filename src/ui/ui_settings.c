#include "ui_theme.h"

#include <stdio.h>
#include <string.h>

static void draw_field_label(Clay_String label) {
    CLAY({
        .layout = {
            .sizing = { CLAY_SIZING_FIXED(224), CLAY_SIZING_FIT(0) },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        }
    }) {
        CLAY_TEXT(label, CLAY_TEXT_CONFIG({
            .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_secondary
        }));
    }
}

void draw_settings_page(DtEngine *engine, const DtSnapshot *snap) {
    static const char *const k_presets[]     = { "Best Available", "1080p MP4", "720p MP4", "Audio MP3", "Audio Opus" };
    static const char *const k_pl_modes[]    = { "Ask Each Time", "Single Video Only", "Expand Playlist" };
    static const char *const k_post_acts[]   = { "None", "Play Sound", "Notification", "Sleep PC", "Shutdown PC" };
    static const char *const k_cookie_opts[] = { "Inherit", "None", "cookies.txt File", "Browser" };

    DtSettings *ds = &app.cfg_draft;
    int32_t bw_mbps    = (int32_t)(ds->bandwidth_limit_kbps / 1000u);
    int32_t quick_mbps = (int32_t)(ds->quick_limit_kbps / 1000u);
    int32_t sched_mbps = (int32_t)(ds->schedule_limit_kbps / 1000u);
    if (quick_mbps < 1) quick_mbps = 5;
    if (sched_mbps < 1) sched_mbps = 2;

    CLAY({
        .id = CLAY_ID("SettingsScroll"),
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .padding = { 28, 28, 22, 24 },
            .childGap = 16
        },
        .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
    }) {
        CLAY({
            .layout = {
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .padding = { 0, 0, 0, 10 },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            },
            .border = { .color = COLORS.separator, .width = { .bottom = 1 } }
        }) {
            CLAY_TEXT(CLAY_STRING("Settings"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_XL, .fontSize = FONT_SIZES[FONT_XL], .textColor = COLORS.text_primary }));
            CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
            if (ui_button(CLAY_ID("BackToQueueBtn"), CLAY_STRING("Back to Queue"), BTN_GHOST, false)) {
                app.page = UI_PAGE_QUEUE;
                app.prev_page = UI_PAGE_QUEUE;
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Downloads Folder"));
            ui_textbox(CLAY_ID("DlDirInput"), ds->downloads_dir, sizeof(ds->downloads_dir),
                            &app.dl_dir_len, "C:\\Downloads", false, 38.0f);
            if (ui_button(CLAY_ID("BrowseDlDirBtn"), CLAY_STRING("Browse..."), BTN_SECONDARY, false)) {
                char picked[DT_MAX_PATH] = { 0 };
                if (win_pick_folder(GetWindowHandle(), ds->downloads_dir, picked, sizeof(picked))) {
                    snprintf(ds->downloads_dir, sizeof(ds->downloads_dir), "%s", picked);
                    app.dl_dir_len = (int)strlen(ds->downloads_dir);
                    app.focused_input_id = 0;
                }
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Global Workers"));
            ui_slider(CLAY_ID("SlGlobalConc"), 1, 16, &ds->max_concurrent_global);
            CLAY_TEXT(scratch_fmt(&scratch, "%d", ds->max_concurrent_global),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Per-Site Limit"));
            ui_slider(CLAY_ID("SlSiteConc"), 1, 8, &ds->max_concurrent_per_site);
            CLAY_TEXT(scratch_fmt(&scratch, "%d", ds->max_concurrent_per_site),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Auto-Retries"));
            ui_slider(CLAY_ID("SlRetries"), 0, 10, &ds->max_retries);
            CLAY_TEXT(scratch_fmt(&scratch, "%d", ds->max_retries),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Bandwidth Limit"));
            if (ui_slider(CLAY_ID("SlBandwidth"), 0, 100, &bw_mbps)) {
                ds->bandwidth_limit_kbps = (uint32_t)bw_mbps * 1000u;
            }
            Clay_String bw_lbl = (bw_mbps > 0) ? scratch_fmt(&scratch, "%d MB/s", bw_mbps) : CLAY_STRING("Unlimited");
            CLAY_TEXT(bw_lbl, CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Quick Status-Bar Cap"));
            if (ui_slider(CLAY_ID("SlQuickCap"), 1, 100, &quick_mbps)) {
                ds->quick_limit_kbps = (uint32_t)quick_mbps * 1000u;
            }
            CLAY_TEXT(scratch_fmt(&scratch, "%d MB/s", quick_mbps),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Quiet-Hours Schedule"));
            ui_switch(CLAY_ID("TogSched"), CLAY_STRING("Automatically cap download speed during hours"), &ds->schedule_enabled);
        }
        if (ds->schedule_enabled) {
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
                draw_field_label(CLAY_STRING("Schedule Start Hour"));
                ui_slider(CLAY_ID("SlSchedStart"), 0, 23, &ds->schedule_start_hour);
                CLAY_TEXT(scratch_fmt(&scratch, "%02d:00", ds->schedule_start_hour),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
            }
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
                draw_field_label(CLAY_STRING("Schedule End Hour"));
                ui_slider(CLAY_ID("SlSchedEnd"), 0, 23, &ds->schedule_end_hour);
                CLAY_TEXT(scratch_fmt(&scratch, "%02d:00", ds->schedule_end_hour),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
            }
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
                draw_field_label(CLAY_STRING("Scheduled Speed Cap"));
                if (ui_slider(CLAY_ID("SlSchedCap"), 1, 100, &sched_mbps)) {
                    ds->schedule_limit_kbps = (uint32_t)sched_mbps * 1000u;
                }
                CLAY_TEXT(scratch_fmt(&scratch, "%d MB/s", sched_mbps),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            int p_idx = (int)ds->default_preset - 1;
            if (p_idx < 0 || p_idx >= 5) p_idx = 0;
            draw_field_label(CLAY_STRING("Default Quality"));
            if (ui_dropdown(CLAY_ID("SetPresetDrop"), k_presets, 5, &p_idx)) {
                ds->default_preset = (DtPreset)(p_idx + 1);
            }
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            int pl_idx = (int)ds->default_playlist_mode;
            draw_field_label(CLAY_STRING("Playlist Handling"));
            if (ui_dropdown(CLAY_ID("SetPlaylistDrop"), k_pl_modes, 3, &pl_idx)) {
                ds->default_playlist_mode = (DtPlaylistMode)pl_idx;
            }
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            int pa_idx = (int)ds->post_batch_action;
            draw_field_label(CLAY_STRING("When Batch Ends"));
            if (ui_dropdown(CLAY_ID("SetPostDrop"), k_post_acts, 5, &pa_idx)) {
                ds->post_batch_action = (DtPostBatchAction)pa_idx;
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            int cm_idx = (int)ds->cookie_mode;
            draw_field_label(CLAY_STRING("Cookies Source"));
            if (ui_dropdown(CLAY_ID("SetCookieDrop"), k_cookie_opts, 4, &cm_idx)) {
                ds->cookie_mode = (DtCookieMode)cm_idx;
            }
            ui_textbox(CLAY_ID("SetCookieVal"), ds->cookie_value, sizeof(ds->cookie_value),
                            &app.cookie_val_len, "Browser (chrome/firefox) or cookies.txt path", false, 38.0f);
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Playlist Subfolders"));
            ui_switch(CLAY_ID("TogPlSub"), CLAY_STRING("Organize expanded playlists into subfolders"), &ds->playlist_subfolders);
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Embed Art & Tags"));
            ui_switch(CLAY_ID("TogEmbedMeta"), CLAY_STRING("Embed thumbnail cover art and metadata tags"), &ds->embed_metadata);
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Subtitles"));
            ui_switch(CLAY_ID("TogSubtitles"), CLAY_STRING("Download and embed subtitles"), &ds->download_subs);
        }
        if (ds->download_subs) {
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
                draw_field_label(CLAY_STRING("Subtitle Languages"));
                ui_textbox(CLAY_ID("SetSubLangs"), ds->sub_langs, sizeof(ds->sub_langs),
                           &app.sub_langs_len, "en,fr,de or all", false, 36.0f);
            }
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("SponsorBlock"));
            ui_switch(CLAY_ID("TogSponsorBlock"), CLAY_STRING("Remove sponsor segments on YouTube"), &ds->sponsorblock_remove);
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Clipboard Watcher"));
            ui_switch(CLAY_ID("TogClipSet"), CLAY_STRING("Auto-capture copied media links"), &ds->clipboard_watcher_enabled);
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("System Tray"));
            ui_switch(CLAY_ID("TogMinTray"), CLAY_STRING("Keep running in Windows system tray on close/minimize"), &ds->minimize_to_tray);
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Auto-Check Updates"));
            ui_switch(CLAY_ID("TogAutoUpdate"), CLAY_STRING("Automatically check GitHub Releases on startup"), &ds->auto_check_updates);
        }
        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 14 } }) {
            draw_field_label(CLAY_STRING("Start with Windows"));
            if (ui_switch(CLAY_ID("TogAutoStart"), CLAY_STRING("Run automatically on Windows startup"), &app.auto_start_enabled)) {
                if (win_set_auto_start(app.auto_start_enabled)) {
                    snprintf(app.settings_status, sizeof(app.settings_status),
                             app.auto_start_enabled ? "Windows startup enabled." : "Windows startup disabled.");
                    app.settings_status_err = false;
                } else {
                    app.auto_start_enabled = win_get_auto_start();
                    snprintf(app.settings_status, sizeof(app.settings_status), "Failed to update Windows startup.");
                    app.settings_status_err = true;
                }
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .padding = { 0, 0, 4, 4 },
                           .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 12 } }) {
            draw_field_label(CLAY_STRING(""));
            if (ui_button(CLAY_ID("SaveSettingsBtn"), CLAY_STRING("Save Settings"), BTN_PRIMARY, false)) {
                if (dt_save_settings(engine, ds)) {
                    snprintf(app.settings_status, sizeof(app.settings_status), "Settings saved.");
                    app.settings_status_err = false;
                } else {
                    snprintf(app.settings_status, sizeof(app.settings_status), "Failed to save settings.");
                    app.settings_status_err = true;
                }
            }
            if (app.settings_status[0]) {
                CLAY_TEXT(scratch_dup(&scratch, app.settings_status),
                          CLAY_TEXT_CONFIG({
                              .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM],
                              .textColor = app.settings_status_err ? COLORS.error : COLORS.info
                          }));
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }, .backgroundColor = COLORS.separator }) {}

        CLAY({ .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
            CLAY_TEXT(CLAY_STRING("Managed Dependencies"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
            CLAY_TEXT(scratch_fmt(&scratch, "yt-dlp: %s   \xC2\xB7   FFmpeg: %s   \xC2\xB7   Deno: %s",
                             snap->tools.ytdlp.state == DT_TOOL_READY ? snap->tools.ytdlp.version : "missing",
                             snap->tools.ffmpeg.state == DT_TOOL_READY ? "ready" : "missing",
                             snap->tools.deno.state == DT_TOOL_READY ? "ready" : "missing"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
            CLAY({ .layout = { .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
                if (!snap->tools.all_ready) {
                    if (ui_button(CLAY_ID("SetEnsureToolsBtn"), CLAY_STRING("Install Missing Tools"), BTN_SECONDARY, false)) {
                        dt_install_tools(engine);
                    }
                } else {
                    if (ui_button(CLAY_ID("SetUpdateYtdlpBtn"), CLAY_STRING("Update yt-dlp"), BTN_SECONDARY, false)) {
                        dt_update_ytdlp(engine);
                    }
                }
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }, .backgroundColor = COLORS.separator }) {}

        CLAY({ .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
            CLAY_TEXT(CLAY_STRING("Application Updates"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));

            Clay_Color upd_col = COLORS.text_secondary;
            Clay_String upd_msg;
            switch (snap->update.state) {
                case DT_UPDATE_CHECKING:
                    upd_col = COLORS.info;
                    upd_msg = scratch_fmt(&scratch, "DownloadThat v%s  \xC2\xB7  Checking GitHub for updates...", DT_APP_VERSION);
                    break;
                case DT_UPDATE_UP_TO_DATE:
                    upd_col = COLORS.info;
                    upd_msg = scratch_fmt(&scratch, "DownloadThat v%s  \xC2\xB7  You are on the latest version", DT_APP_VERSION);
                    break;
                case DT_UPDATE_AVAILABLE:
                    upd_col = COLORS.accent;
                    upd_msg = scratch_fmt(&scratch, "DownloadThat v%s  \xC2\xB7  v%s available (%s)",
                                          DT_APP_VERSION, snap->update.latest_version,
                                          snap->update.published_at[0] ? snap->update.published_at : "new release");
                    break;
                case DT_UPDATE_DOWNLOADING:
                    upd_col = COLORS.info;
                    upd_msg = scratch_fmt(&scratch, "Downloading v%s  \xC2\xB7  %d%%",
                                          snap->update.latest_version, (int)(snap->update.progress_01 * 100.0f));
                    break;
                case DT_UPDATE_READY_TO_INSTALL:
                    upd_col = COLORS.info;
                    upd_msg = scratch_fmt(&scratch, "Update v%s ready — restarting...", snap->update.latest_version);
                    break;
                case DT_UPDATE_ERROR:
                    upd_col = COLORS.error;
                    upd_msg = scratch_fmt(&scratch, "DownloadThat v%s  \xC2\xB7  %s",
                                          DT_APP_VERSION, snap->update.error[0] ? snap->update.error : "Update check failed");
                    break;
                default:
                    upd_msg = scratch_fmt(&scratch, "DownloadThat v%s  \xC2\xB7  Ready", DT_APP_VERSION);
                    break;
            }
            CLAY_TEXT(upd_msg, CLAY_TEXT_CONFIG({
                .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = upd_col
            }));

            CLAY({ .layout = { .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
                if (snap->update.state == DT_UPDATE_AVAILABLE) {
                    if (ui_button(CLAY_ID("SetInstallUpdateBtn"),
                                  scratch_fmt(&scratch, "Update to v%s", snap->update.latest_version),
                                  BTN_PRIMARY, false)) {
                        trigger_app_update_action(engine, snap);
                    }
                } else if (snap->update.state == DT_UPDATE_DOWNLOADING) {
                    if (ui_button(CLAY_ID("SetCancelUpdateBtn"), CLAY_STRING("Cancel Update"), BTN_SECONDARY, false)) {
                        dt_cancel_update(engine);
                    }
                } else {
                    if (ui_button(CLAY_ID("SetCheckUpdateBtn"), CLAY_STRING("Check for Updates"), BTN_SECONDARY,
                                  snap->update.state == DT_UPDATE_CHECKING)) {
                        dt_check_update(engine);
                    }
                }

                if (ui_button(CLAY_ID("SetPatchNotesBtn"), CLAY_STRING("Patch Notes"), BTN_SECONDARY, false)) {
                    app.patch_notes_open = true;
                    dt_fetch_releases(engine);
                }

                if (snap->update.read_only_dir && snap->update.release_url[0]) {
                    if (ui_button(CLAY_ID("SetOpenReleaseBtn"), CLAY_STRING("Open Release Page"), BTN_GHOST, false)) {
                        dt_open_url(snap->update.release_url);
                    }
                }
            }
        }
    }
}
