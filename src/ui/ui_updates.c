#include "ui_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void clean_md_inline(const char *src, size_t len, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    size_t out = 0;
    size_t i = 0;
    while (i < len && out + 1 < cap) {
        if (i + 1 < len && src[i] == '*' && src[i + 1] == '*') {
            i += 2;
            continue;
        }
        if (src[i] == '`') {
            i += 1;
            continue;
        }
        dst[out++] = src[i++];
    }
    while (out > 0 && (dst[out - 1] == ' ' || dst[out - 1] == '\t' || dst[out - 1] == '\r')) {
        --out;
    }
    dst[out] = '\0';
}

static void draw_release_notes_body(const char *body, uint32_t base_id) {
    if (!body || !body[0]) {
        CLAY_TEXT(CLAY_STRING("No changelog details provided."),
                  CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
        return;
    }

    const char *p = body;
    uint32_t line_idx = 0;
    while (*p && line_idx < 80) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && p[len - 1] == '\r') --len;

        size_t start = 0;
        while (start < len && (p[start] == ' ' || p[start] == '\t')) ++start;

        if (start < len) {
            const char *s = p + start;
            size_t slen = len - start;

            bool is_heading = (s[0] == '#');
            bool is_bullet = (!is_heading && slen >= 2 &&
                              ((s[0] == '-' || s[0] == '*') && s[1] == ' '));
            bool is_utf8_bullet = (!is_heading && !is_bullet && slen >= 4 &&
                                   (unsigned char)s[0] == 0xE2 &&
                                   (unsigned char)s[1] == 0x80 &&
                                   (unsigned char)s[2] == 0xA2 &&
                                   s[3] == ' ');

            if (is_heading) {
                while (slen > 0 && (*s == '#' || *s == ' ')) {
                    ++s;
                    --slen;
                }
                char clean[512];
                clean_md_inline(s, slen, clean, sizeof(clean));
                if (clean[0]) {
                    CLAY({
                        .id = CLAY_IDI("RelHead", base_id + line_idx),
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .padding = { 0, 0, 6, 2 } }
                    }) {
                        CLAY_TEXT(scratch_dup(&scratch, clean), CLAY_TEXT_CONFIG({
                            .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary
                        }));
                    }
                }
            } else if (is_bullet || is_utf8_bullet) {
                size_t skip = is_utf8_bullet ? 4 : 2;
                s += skip;
                slen -= skip;
                char clean[1024];
                clean_md_inline(s, slen, clean, sizeof(clean));
                if (clean[0]) {
                    CLAY({
                        .id = CLAY_IDI("RelBul", base_id + line_idx),
                        .layout = {
                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .padding = { 6, 0, 1, 1 },
                            .childGap = 8
                        }
                    }) {
                        CLAY({
                            .layout = { .sizing = { CLAY_SIZING_FIXED(6), CLAY_SIZING_FIXED(16) },
                                        .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER } }
                        }) {
                            DtCustomDraw *dot = push_custom_draw(DT_CUSTOM_DOT);
                            if (dot) dot->color = COLORS.accent;
                            CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(5), CLAY_SIZING_FIXED(5) } },
                                   .custom = { .customData = dot } }) {}
                        }
                        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) } } }) {
                            CLAY_TEXT(scratch_dup(&scratch, clean), CLAY_TEXT_CONFIG({
                                .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary
                            }));
                        }
                    }
                }
            } else {
                char clean[1024];
                clean_md_inline(s, slen, clean, sizeof(clean));
                if (clean[0]) {
                    CLAY({
                        .id = CLAY_IDI("RelTxt", base_id + line_idx),
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .padding = { 0, 0, 1, 1 } }
                    }) {
                        CLAY_TEXT(scratch_dup(&scratch, clean), CLAY_TEXT_CONFIG({
                            .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary
                        }));
                    }
                }
            }
            line_idx++;
        }

        if (!nl) break;
        p = nl + 1;
    }
}

void trigger_app_update_action(DtEngine *engine, const DtSnapshot *snap) {
    if (!engine || !snap) return;
    if (snap->update.read_only_dir) {
        if (snap->update.release_url[0]) {
            dt_open_url(snap->update.release_url);
        }
        flash_status("Application folder is read-only — opened release page.");
    } else if (snap->counts.active > 0) {
        app.update_confirm_open = true;
    } else {
        dt_download_update(engine);
    }
}

void draw_whats_new_popup(DtEngine *engine) {
    if (!app.whats_new_open) return;

    const DtReleaseNote *n = &app.whats_new_note;
    const char *ver = n->version[0] ? n->version : DT_APP_VERSION;

    CLAY({
        .id = CLAY_ID("WhatsNewBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 200 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 110
        }
    }) {
        CLAY({
            .id = CLAY_ID("WhatsNewCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(620), CLAY_SIZING_FIXED(460) },
                .padding = CLAY_PADDING_ALL(20),
                .childGap = 12
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY({
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                    .childGap = 10
                }
            }) {
                CLAY_TEXT(scratch_fmt(&scratch, "What's New in DownloadThat v%s", ver),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                if (n->published_at[0]) {
                    CLAY_TEXT(scratch_dup(&scratch, n->published_at),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
                }
            }

            if (n->title[0] && strcmp(n->title, n->tag) != 0) {
                CLAY_TEXT(scratch_dup(&scratch, n->title),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.accent }));
            }

            CLAY({
                .id = CLAY_ID("WhatsNewScroll"),
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = CLAY_PADDING_ALL(14),
                    .childGap = 4
                },
                .backgroundColor = COLORS.bg_secondary,
                .cornerRadius = CLAY_CORNER_RADIUS(3),
                .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
            }) {
                draw_release_notes_body(n->body, 1000u);
            }

            CLAY({
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                    .childGap = 8
                }
            }) {
                if (ui_button(CLAY_ID("WhatsNewAllBtn"), CLAY_STRING("View All Patch Notes"), BTN_GHOST, false)) {
                    app.whats_new_open = false;
                    app.patch_notes_open = true;
                    dt_fetch_releases(engine);
                }
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                if (ui_button(CLAY_ID("WhatsNewCloseBtn"), CLAY_STRING("Got it"), BTN_PRIMARY, false)) {
                    app.whats_new_open = false;
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.whats_new_open = false;
        }
    }
}

void draw_patch_notes_popup(DtEngine *engine, const DtSnapshot *snap) {
    if (!app.patch_notes_open) return;

    if (!app.releases || app.releases_rev != snap->update.releases_rev) {
        dt_free_releases(app.releases);
        app.releases = NULL;
        app.release_count = dt_query_releases(engine, &app.releases);
        app.releases_rev = snap->update.releases_rev;
    }

    CLAY({
        .id = CLAY_ID("PatchNotesBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 200 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 105
        }
    }) {
        CLAY({
            .id = CLAY_ID("PatchNotesCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(700), CLAY_SIZING_FIXED(520) },
                .padding = CLAY_PADDING_ALL(20),
                .childGap = 12
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY({
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                    .childGap = 10
                }
            }) {
                CLAY_TEXT(CLAY_STRING("Patch Notes & Release History"),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                Clay_String status_lbl = snap->update.releases_loading
                                             ? CLAY_STRING("Refreshing...")
                                             : scratch_fmt(&scratch, "Installed v%s", DT_APP_VERSION);
                CLAY_TEXT(status_lbl, CLAY_TEXT_CONFIG({
                    .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS],
                    .textColor = snap->update.releases_loading ? COLORS.info : COLORS.text_secondary
                }));
            }

            CLAY({
                .id = CLAY_ID("PatchNotesScroll"),
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = CLAY_PADDING_ALL(12),
                    .childGap = 12
                },
                .backgroundColor = COLORS.bg_secondary,
                .cornerRadius = CLAY_CORNER_RADIUS(3),
                .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
            }) {
                if (app.release_count == 0) {
                    if (snap->update.releases_loading) {
                        CLAY_TEXT(CLAY_STRING("Fetching release notes from GitHub..."),
                                  CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.info }));
                    } else if (snap->update.releases_error[0]) {
                        CLAY_TEXT(scratch_fmt(&scratch, "Could not fetch release history (%s).", snap->update.releases_error),
                                  CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.error }));
                    } else {
                        CLAY_TEXT(CLAY_STRING("No cached releases found yet. Click Refresh to load patch notes."),
                                  CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
                    }
                } else {
                    for (size_t i = 0; i < app.release_count; ++i) {
                        const DtReleaseNote *rn = &app.releases[i];
                        bool is_cur = (strcmp(rn->version, DT_APP_VERSION) == 0);
                        CLAY({
                            .id = CLAY_IDI("RelCard", (uint32_t)i),
                            .layout = {
                                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                .padding = CLAY_PADDING_ALL(12),
                                .childGap = 6
                            },
                            .backgroundColor = COLORS.surface,
                            .cornerRadius = CLAY_CORNER_RADIUS(3),
                            .border = { .color = is_cur ? COLORS.accent : COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
                        }) {
                            CLAY({
                                .layout = {
                                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                                    .childGap = 8
                                }
                            }) {
                                CLAY_TEXT(scratch_dup(&scratch, rn->title[0] ? rn->title : (rn->tag[0] ? rn->tag : rn->version)),
                                          CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
                                if (is_cur) {
                                    CLAY({
                                        .layout = { .padding = { 6, 6, 2, 2 } },
                                        .backgroundColor = { 216, 48, 34, 42 },
                                        .cornerRadius = CLAY_CORNER_RADIUS(2)
                                    }) {
                                        CLAY_TEXT(CLAY_STRING("Current"),
                                                  CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.accent }));
                                    }
                                }
                                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                                if (rn->published_at[0]) {
                                    CLAY_TEXT(scratch_dup(&scratch, rn->published_at),
                                              CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
                                }
                            }
                            draw_release_notes_body(rn->body, (uint32_t)(5000u + i * 256u));
                        }
                    }
                }
            }

            CLAY({
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                    .childGap = 8
                }
            }) {
                if (ui_button(CLAY_ID("RefreshPatchesBtn"), CLAY_STRING("Refresh"), BTN_SECONDARY, snap->update.releases_loading)) {
                    dt_fetch_releases(engine);
                }
                if (ui_button(CLAY_ID("OpenGithubRelBtn"), CLAY_STRING("GitHub Releases"), BTN_GHOST, false)) {
                    char url[DT_MAX_URL];
                    snprintf(url, sizeof(url), "https://github.com/%s/releases", DT_GITHUB_REPO);
                    dt_open_url(url);
                }
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                if (ui_button(CLAY_ID("ClosePatchesBtn"), CLAY_STRING("Close"), BTN_PRIMARY, false)) {
                    app.patch_notes_open = false;
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.patch_notes_open = false;
        }
    }
}

void draw_update_confirm_popup(DtEngine *engine, const DtSnapshot *snap) {
    if (!app.update_confirm_open) return;

    CLAY({
        .id = CLAY_ID("UpdConfirmBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 205 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 115
        }
    }) {
        CLAY({
            .id = CLAY_ID("UpdConfirmCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(470), CLAY_SIZING_FIT(0) },
                .padding = CLAY_PADDING_ALL(20),
                .childGap = 14
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY_TEXT(scratch_fmt(&scratch, "Install Update v%s?",
                                  snap->update.latest_version[0] ? snap->update.latest_version : ""),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
            CLAY_TEXT(scratch_fmt(&scratch,
                                  "%d download(s) are currently running. They will be paused cleanly and resumed automatically after DownloadThat restarts.",
                                  snap->counts.active),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));

            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .childAlignment = { .x = CLAY_ALIGN_X_RIGHT }, .childGap = 8 } }) {
                if (ui_button(CLAY_ID("CancelUpdConfirmBtn"), CLAY_STRING("Cancel"), BTN_SECONDARY, false)) {
                    app.update_confirm_open = false;
                }
                if (ui_button(CLAY_ID("ProceedUpdConfirmBtn"), CLAY_STRING("Download & Install"), BTN_PRIMARY, false)) {
                    app.update_confirm_open = false;
                    dt_download_update(engine);
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.update_confirm_open = false;
        }
    }
}
