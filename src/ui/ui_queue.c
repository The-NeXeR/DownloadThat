#include "ui_theme.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ============================================================================
 * Queue Filtering, Searching & Sorting Helpers
 * ========================================================================= */

static int cur_sort_mode = 0;

/* Case-insensitive substring search for Queue & Archive filters */
static bool has_substr_ci(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return true;
    if (!hay || !hay[0]) return false;
    size_t nlen = strlen(needle);
    for (; *hay; ++hay) {
        size_t i = 0;
        while (i < nlen && hay[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

/* Maps job state strictly to semantic colors (accent only on active transfer, info for resolve/mux) */
static Clay_Color state_color(DtJobState st) {
    switch (st) {
        case DT_JOB_DOWNLOADING:       return COLORS.accent;
        case DT_JOB_RESOLVING:
        case DT_JOB_MUXING:            return COLORS.info;
        case DT_JOB_AWAITING_PLAYLIST:
        case DT_JOB_PAUSED:            return COLORS.warning;
        case DT_JOB_FAILED:            return COLORS.error;
        case DT_JOB_COMPLETED:
        case DT_JOB_SKIPPED:
        case DT_JOB_CANCELLED:
        case DT_JOB_QUEUED:
        default:                       return COLORS.text_secondary;
    }
}

/* Status sort rank so Active -> Playlist -> Paused -> Queued -> Failed -> Done */
static int state_sort_order(DtJobState st) {
    switch (st) {
        case DT_JOB_DOWNLOADING:       return 0;
        case DT_JOB_RESOLVING:         return 1;
        case DT_JOB_MUXING:            return 2;
        case DT_JOB_AWAITING_PLAYLIST: return 3;
        case DT_JOB_PAUSED:            return 4;
        case DT_JOB_QUEUED:            return 5;
        case DT_JOB_FAILED:            return 6;
        case DT_JOB_COMPLETED:         return 7;
        case DT_JOB_SKIPPED:           return 8;
        case DT_JOB_CANCELLED:         return 9;
        default:                       return 10;
    }
}

/* qsort comparator ordering filtered job pointers according to cur_sort_mode */
static int cmp_jobs(const void *pa, const void *pb) {
    const DtJobView *a = *(const DtJobView *const *)pa;
    const DtJobView *b = *(const DtJobView *const *)pb;

    if (cur_sort_mode == 1) { /* Newest First */
        if (b->created_at != a->created_at) return (b->created_at > a->created_at) ? 1 : -1;
        return (b->id > a->id) ? 1 : ((b->id < a->id) ? -1 : 0);
    } else if (cur_sort_mode == 2) { /* Status */
        int ra = state_sort_order(a->state);
        int rb = state_sort_order(b->state);
        if (ra != rb) return (ra > rb) ? 1 : -1;
    } else if (cur_sort_mode == 3) { /* Site */
        int cmp = _stricmp(a->site_name, b->site_name);
        if (cmp != 0) return cmp;
    } else if (cur_sort_mode == 4) { /* Size */
        uint64_t sa = (a->total_bytes > 0) ? a->total_bytes : a->downloaded_bytes;
        uint64_t sb = (b->total_bytes > 0) ? b->total_bytes : b->downloaded_bytes;
        if (sb != sa) return (sb > sa) ? 1 : -1;
    }

    /* Mode 0 (Priority / Added) and tie-breaker: higher priority first, then older id first */
    if (b->priority != a->priority) return (b->priority > a->priority) ? 1 : -1;
    return (a->id > b->id) ? 1 : ((a->id < b->id) ? -1 : 0);
}

/* Executes primary quick action for keyboard Space shortcut or quick row action */
void run_default_job_action(DtEngine *engine, const DtJobView *job) {
    if (!job) return;
    if (job->state == DT_JOB_QUEUED || job->state == DT_JOB_RESOLVING || job->state == DT_JOB_DOWNLOADING) {
        dt_pause_job(engine, job->id);
    } else if (job->state == DT_JOB_PAUSED) {
        dt_resume_job(engine, job->id);
    } else if (job->state == DT_JOB_FAILED || job->state == DT_JOB_SKIPPED || job->state == DT_JOB_CANCELLED) {
        dt_retry_job(engine, job->id);
    } else if (job->state == DT_JOB_COMPLETED && job->output_path[0]) {
        if (!dt_open_file(job->output_path)) {
            flash_status("Could not open file (file may have been moved or deleted).");
        }
    }
}

/* Helper returning whether a job matches active status tab, site filter, and search query */
static bool job_matches_filter(const DtJobView *j) {
    bool tab_ok = true;
    switch (app.queue_filter) {
        case 1: tab_ok = (j->state == DT_JOB_RESOLVING || j->state == DT_JOB_DOWNLOADING || j->state == DT_JOB_MUXING); break;
        case 2: tab_ok = (j->state == DT_JOB_QUEUED || j->state == DT_JOB_AWAITING_PLAYLIST || j->state == DT_JOB_PAUSED); break;
        case 3: tab_ok = (j->state == DT_JOB_FAILED); break;
        case 4: tab_ok = (j->state == DT_JOB_COMPLETED || j->state == DT_JOB_SKIPPED || j->state == DT_JOB_CANCELLED); break;
        case 0:
        default: tab_ok = true; break;
    }
    if (!tab_ok) return false;

    if (app.site_filter_idx > 0 && app.site_filter_name[0] &&
        strcmp(j->site_name, app.site_filter_name) != 0) {
        return false;
    }

    if (app.search_len > 0) {
        if (!has_substr_ci(j->title, app.search_buf) &&
            !has_substr_ci(j->url, app.search_buf) &&
            !has_substr_ci(j->site_name, app.search_buf)) {
            return false;
        }
    }
    return true;
}

/* ============================================================================
 * Queue Rows, Virtualized List & Right-Click Context Menu
 * ========================================================================= */

/* Renders one floating right-click / "..." menu item inside the job context menu */
static bool draw_menu_item(Clay_ElementId id, Clay_String label, bool danger) {
    bool hovered = Clay_PointerOver(id);
    bool clicked = false;
    CLAY({
        .id = id,
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(36) },
            .padding = { 12, 12, 4, 4 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = hovered ? (danger ? (Clay_Color){ 243, 139, 168, 22 } : COLORS.surface) : (Clay_Color){ 0 }
    }) {
        if (hovered) {
            app.hand_cursor = true;
            app.over_menu = true;
            if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) clicked = true;
        }
        CLAY_TEXT(label, CLAY_TEXT_CONFIG({
            .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM],
            .textColor = danger ? COLORS.error : COLORS.text_primary
        }));
    }
    return clicked;
}

/* Renders one unboxed hairline-separated row in the download queue with hover + contextual controls */
static void draw_job_row(DtEngine *engine, const DtJobView *job, uint32_t idx, float row_h) {
    bool selected = (app.selected_job_id == job->id);
    bool menu_open_here = (app.menu_job_id == job->id);
    Clay_Color prog_col = state_color(job->state);

    float disp_prog = 0.0f;
    float fade = 1.0f;
    lerp_job_row(job->id, job->progress_01, GetFrameTime(), &disp_prog, &fade);

    Clay_ElementId row_id = CLAY_IDI("JobRow", idx);
    bool hovered = Clay_PointerOver(row_id);
    Clay_Color row_bg = selected ? COLORS.surface_elevated : (hovered ? COLORS.surface : (Clay_Color){ 0 });

    Clay_BorderElementConfig row_border = {
        .color = COLORS.separator,
        .width = { .bottom = 1 }
    };
    if (selected) {
        row_border.width.left = 2;
    }

    CLAY({
        .id = row_id,
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(row_h) },
            .padding = { 24, 24, 12, 12 },
            .childGap = 7
        },
        .backgroundColor = row_bg,
        .border = row_border
    }) {
        if (Clay_Hovered()) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                double now_t = GetTime();
                bool over_btn = (Clay_PointerOver(CLAY_IDI("QuickAct", idx)) ||
                                 Clay_PointerOver(CLAY_IDI("CtxBtn", idx)));
                bool is_double = (!over_btn && app.last_click_job_id == job->id &&
                                  (now_t - app.last_click_time) <= 0.4);
                app.selected_job_id = job->id;
                app.last_click_job_id = job->id;
                app.last_click_time = is_double ? 0.0 : now_t;
                if (is_double && job->state == DT_JOB_COMPLETED && job->output_path[0]) {
                    run_default_job_action(engine, job);
                }
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                app.selected_job_id = job->id;
                app.menu_job_id = job->id;
                app.menu_pos = GetMousePosition();
                app.menu_just_opened = true;
            }
        }

        if (selected) {
            CLAY({
                .layout = { .sizing = { CLAY_SIZING_FIXED(2), CLAY_SIZING_FIXED(row_h) } },
                .backgroundColor = COLORS.accent,
                .floating = {
                    .attachTo = CLAY_ATTACH_TO_PARENT,
                    .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
                    .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
                    .zIndex = 2
                }
            }) {}
        }

        /* Row 1: Video/File Title + Right Telemetry & Hover Quick Actions */
        CLAY({
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(28) },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                .childGap = 10
            }
        }) {
            const char *display_title = job->title[0] ? job->title : job->url;
            Clay_Color title_col = COLORS.text_primary;
            title_col.a = (float)((unsigned char)(255.0f * fade));
            CLAY_TEXT(scratch_ellipsize(&scratch, display_title, 74),
                      CLAY_TEXT_CONFIG({
                          .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD],
                          .textColor = title_col,
                          .wrapMode = CLAY_TEXT_WRAP_NONE
                      }));

            CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

            if (job->state == DT_JOB_AWAITING_PLAYLIST) {
                CLAY_TEXT(scratch_fmt(&scratch, "Playlist (%d)", job->playlist_count),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.warning }));
                if (ui_button(CLAY_IDI("PlSingle", idx), CLAY_STRING("Single"), BTN_GHOST, false)) {
                    dt_resolve_playlist(engine, job->id, false);
                }
                if (ui_button(CLAY_IDI("PlExpand", idx), CLAY_STRING("Expand All"), BTN_SECONDARY, false)) {
                    dt_resolve_playlist(engine, job->id, true);
                }
            } else {
                if (job->state == DT_JOB_DOWNLOADING) {
                    char spd[32];
                    dt_fmt_speed(job->speed_bps, spd, sizeof(spd));
                    CLAY_TEXT(scratch_fmt(&scratch, "%s  \xC2\xB7  %.0f%%", spd, (double)(disp_prog * 100.0f)),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.info }));
                } else if (job->state == DT_JOB_RESOLVING) {
                    CLAY_TEXT(CLAY_STRING("Resolving\xE2\x80\xA6"),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.info }));
                } else if (job->state == DT_JOB_MUXING) {
                    CLAY_TEXT(CLAY_STRING("Muxing\xE2\x80\xA6"),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.info }));
                } else if (job->state == DT_JOB_FAILED) {
                    CLAY_TEXT(scratch_ellipsize(&scratch, job->error_summary[0] ? job->error_summary : dt_error_str(job->error_kind), 42),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.error }));
                }

                if (hovered || menu_open_here) {
                    const char *quick_lbl = NULL;
                    if (job->state == DT_JOB_QUEUED || job->state == DT_JOB_RESOLVING || job->state == DT_JOB_DOWNLOADING) {
                        quick_lbl = "Pause";
                    } else if (job->state == DT_JOB_PAUSED) {
                        quick_lbl = "Resume";
                    } else if (job->state == DT_JOB_FAILED || job->state == DT_JOB_SKIPPED || job->state == DT_JOB_CANCELLED) {
                        quick_lbl = "Retry";
                    } else if (job->state == DT_JOB_COMPLETED && job->output_path[0]) {
                        quick_lbl = "Open";
                    }
                    if (quick_lbl && ui_button(CLAY_IDI("QuickAct", idx), scratch_dup(&scratch, quick_lbl), BTN_GHOST, false)) {
                        run_default_job_action(engine, job);
                    }
                    if (ui_button(CLAY_IDI("CtxBtn", idx), CLAY_STRING("..."), BTN_GHOST, false)) {
                        app.selected_job_id = job->id;
                        if (app.menu_job_id == job->id) {
                            app.menu_job_id = 0;
                        } else {
                            app.menu_job_id = job->id;
                            app.menu_pos = GetMousePosition();
                            app.menu_just_opened = true;
                        }
                    }
                }
            }
        }

        /* Row 2: Source / Platform · Status · Downloaded / Total Size · ETA · Priority / Format tag */
        CLAY({
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                .childGap = 8
            }
        }) {
            CLAY_TEXT(scratch_dup(&scratch, job->site_name),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_primary }));

            char dl_buf[32], tot_buf[32], eta_buf[32];
            Clay_String meta;
            if (job->state == DT_JOB_COMPLETED && job->total_bytes > 0) {
                dt_fmt_bytes(job->total_bytes, tot_buf, sizeof(tot_buf));
                meta = scratch_fmt(&scratch, "\xC2\xB7  Completed  \xC2\xB7  %s", tot_buf);
            } else if (job->state == DT_JOB_DOWNLOADING) {
                dt_fmt_bytes(job->downloaded_bytes, dl_buf, sizeof(dl_buf));
                if (job->total_bytes > 0) {
                    dt_fmt_bytes(job->total_bytes, tot_buf, sizeof(tot_buf));
                    if (job->eta_seconds >= 0) {
                        dt_fmt_eta(job->eta_seconds, eta_buf, sizeof(eta_buf));
                        meta = scratch_fmt(&scratch, "\xC2\xB7  Downloading  \xC2\xB7  %s / %s  \xC2\xB7  ETA %s", dl_buf, tot_buf, eta_buf);
                    } else {
                        meta = scratch_fmt(&scratch, "\xC2\xB7  Downloading  \xC2\xB7  %s / %s", dl_buf, tot_buf);
                    }
                } else {
                    meta = scratch_fmt(&scratch, "\xC2\xB7  Downloading  \xC2\xB7  %s", dl_buf);
                }
            } else if (job->total_bytes > 0 && job->downloaded_bytes > 0) {
                dt_fmt_bytes(job->downloaded_bytes, dl_buf, sizeof(dl_buf));
                dt_fmt_bytes(job->total_bytes, tot_buf, sizeof(tot_buf));
                meta = scratch_fmt(&scratch, "\xC2\xB7  %s  \xC2\xB7  %s / %s", dt_state_str(job->state), dl_buf, tot_buf);
            } else {
                meta = scratch_fmt(&scratch, "\xC2\xB7  %s", dt_state_str(job->state));
            }
            CLAY_TEXT(meta, CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));

            if (job->priority > 0 && job->state == DT_JOB_QUEUED) {
                CLAY_TEXT(CLAY_STRING("\xC2\xB7  Top"),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.accent }));
            }
            if (job->format_id[0]) {
                CLAY_TEXT(scratch_fmt(&scratch, "\xC2\xB7  fmt %s", job->format_id),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.info }));
            }
        }

        /* Row 3: Thin 4px technical progress bar for active/paused/failed jobs, subtle line otherwise */
        if (job->state == DT_JOB_DOWNLOADING || job->state == DT_JOB_RESOLVING ||
            job->state == DT_JOB_MUXING || job->state == DT_JOB_PAUSED || job->state == DT_JOB_FAILED) {
            ui_progress_bar(CLAY_IDI("Prog", idx), disp_prog, prog_col);
        } else {
            CLAY({
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(2) } },
                .backgroundColor = (job->state == DT_JOB_COMPLETED)
                                       ? (Clay_Color){ 37, 42, 53, 140 }
                                       : (Clay_Color){ 20, 23, 32, 255 }
            }) {}
        }
    }
}

/* Virtualized scrollable queue rendered cleanly on #08090C with zero surrounding card/border */
static void draw_job_list(DtEngine *engine, const DtJobView **filtered, int total) {
    const float ROW_H = 88.0f;

    Clay_ScrollContainerData sc = Clay_GetScrollContainerData(CLAY_ID("QueueScroll"));
    float scroll_y = sc.found ? -sc.scrollPosition->y : 0.0f;
    float view_h   = sc.found ? sc.scrollContainerDimensions.height : 520.0f;
    if (scroll_y < 0.0f) scroll_y = 0.0f;

    int first = (int)(scroll_y / ROW_H) - 2;
    int last  = (int)((scroll_y + view_h) / ROW_H) + 2;
    if (first < 0) first = 0;
    if (last >= total) last = total - 1;

    float top_pad    = (total > 0) ? (float)first * ROW_H : 0.0f;
    float bottom_pad = (total > 0 && last < total - 1) ? (float)(total - 1 - last) * ROW_H : 0.0f;

    CLAY({
        .id = CLAY_ID("QueueScroll"),
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) }
        },
        .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
    }) {
        if (total == 0) {
            CLAY({
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = { 28, 28, 48, 24 },
                    .childGap = 6
                }
            }) {
                CLAY_TEXT(CLAY_STRING("No matching jobs"),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
                CLAY_TEXT(CLAY_STRING("Click '+ Add Batch', press Ctrl+V, or drop a .txt URL list into the window."),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_secondary }));
            }
        } else {
            if (top_pad > 0.0f) {
                CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(top_pad) } } }) {}
            }
            for (int i = first; i <= last; ++i) {
                draw_job_row(engine, filtered[i], (uint32_t)filtered[i]->id, ROW_H);
            }
            if (bottom_pad > 0.0f) {
                CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(bottom_pad) } } }) {}
            }
        }
    }
}

/* Floating desktop right-click / "..." context menu for a single download job */
void draw_job_menu(DtEngine *engine, const DtSnapshot *snap) {
    if (app.menu_job_id == 0) return;

    const DtJobView *job = NULL;
    for (size_t i = 0; i < snap->job_count; ++i) {
        if (snap->jobs[i].id == app.menu_job_id) {
            job = &snap->jobs[i];
            break;
        }
    }
    if (!job) {
        app.menu_job_id = 0;
        return;
    }

    float menu_w = 240.0f;
    float est_h  = 330.0f;
    float px = app.menu_pos.x;
    float py = app.menu_pos.y;
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    if (px + menu_w + 8.0f > sw) px = sw - menu_w - 8.0f;
    if (py + est_h + 8.0f > sh) py = sh - est_h - 8.0f;
    if (px < 8.0f) px = 8.0f;
    if (py < 8.0f) py = 8.0f;

    bool is_active  = (job->state == DT_JOB_RESOLVING || job->state == DT_JOB_DOWNLOADING || job->state == DT_JOB_MUXING);
    bool can_pause  = (job->state == DT_JOB_QUEUED || job->state == DT_JOB_RESOLVING || job->state == DT_JOB_DOWNLOADING);
    bool can_resume = (job->state == DT_JOB_PAUSED);
    bool can_retry  = (job->state == DT_JOB_FAILED || job->state == DT_JOB_SKIPPED || job->state == DT_JOB_CANCELLED);
    bool can_cancel = (can_pause || can_resume);
    bool can_top    = (job->state == DT_JOB_QUEUED || job->state == DT_JOB_PAUSED);
    bool can_fmt    = (!is_active && job->state != DT_JOB_COMPLETED);
    bool can_open   = (job->state == DT_JOB_COMPLETED && job->output_path[0] != '\0');
    bool has_log    = (job->last_log[0] != '\0' || job->error_summary[0] != '\0');
    bool can_remove = !is_active;

    CLAY({
        .id = CLAY_ID("JobContextMenu"),
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED(menu_w), CLAY_SIZING_FIT(0) },
            .padding = { 0, 0, 4, 4 }
        },
        .backgroundColor = COLORS.surface_elevated,
        .cornerRadius = CLAY_CORNER_RADIUS(2),
        .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .offset = { px, py },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 80
        }
    }) {
        if (Clay_Hovered()) app.over_menu = true;

        bool has_lifecycle = (can_pause || can_resume || can_retry || can_cancel || can_top || can_fmt);
        if (can_pause && draw_menu_item(CLAY_ID("CtxPause"), CLAY_STRING("Pause"), false)) {
            dt_pause_job(engine, job->id);
            app.menu_job_id = 0;
        }
        if (can_resume && draw_menu_item(CLAY_ID("CtxResume"), CLAY_STRING("Resume"), false)) {
            dt_resume_job(engine, job->id);
            app.menu_job_id = 0;
        }
        if (can_retry && draw_menu_item(CLAY_ID("CtxRetry"), CLAY_STRING("Retry"), false)) {
            dt_retry_job(engine, job->id);
            app.menu_job_id = 0;
        }
        if (can_cancel && draw_menu_item(CLAY_ID("CtxCancel"), CLAY_STRING("Cancel"), true)) {
            dt_cancel_job(engine, job->id);
            app.menu_job_id = 0;
        }
        if (can_top && draw_menu_item(CLAY_ID("CtxTop"), CLAY_STRING("Move to Top"), false)) {
            dt_bump_job(engine, job->id);
            flash_status("Moved job to top of queue.");
            app.menu_job_id = 0;
        }
        if (can_fmt && draw_menu_item(CLAY_ID("CtxFmt"), CLAY_STRING("Choose Format\xE2\x80\xA6"), false)) {
            app.fmt_job_id = job->id;
            dt_fetch_formats(engine, job->id);
            app.menu_job_id = 0;
        }

        if (has_lifecycle) {
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }, .backgroundColor = COLORS.separator }) {}
        }

        if (can_open && draw_menu_item(CLAY_ID("CtxOpenFile"), CLAY_STRING("Open File"), false)) {
            if (!dt_open_file(job->output_path)) {
                flash_status("Could not open file (file may have been moved or deleted).");
            }
            app.menu_job_id = 0;
        }
        if (can_open && draw_menu_item(CLAY_ID("CtxOpenFolder"), CLAY_STRING("Open Containing Folder"), false)) {
            dt_open_folder(job->output_path);
            app.menu_job_id = 0;
        }
        if (draw_menu_item(CLAY_ID("CtxCopyUrl"), CLAY_STRING("Copy URL"), false)) {
            SetClipboardText(job->url);
            flash_status("Copied URL to clipboard.");
            app.menu_job_id = 0;
        }
        if (has_log && draw_menu_item(CLAY_ID("CtxViewLog"), CLAY_STRING("View Log"), false)) {
            app.log_job_id = job->id;
            app.menu_job_id = 0;
        }

        if (can_remove) {
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }, .backgroundColor = COLORS.separator }) {}
            if (draw_menu_item(CLAY_ID("CtxRemove"), CLAY_STRING("Remove"), true)) {
                dt_remove_job(engine, job->id);
                app.menu_job_id = 0;
            }
        }
    }
}

/* ============================================================================
 * Modals: Batch Paste, Log Inspector, Format Picker, Archive History, Close Guard
 * ========================================================================= */

/* Modal dialog for pasting 1 or 60+ URLs with live line count and quality preset override */
void draw_add_urls_popup(DtEngine *engine) {
    if (!app.add_popup_open) return;

    static const char *const k_presets[] = {
        "Default Preset", "Best Available", "1080p MP4", "720p MP4", "Audio MP3", "Audio Opus"
    };

    int non_empty_lines = 0;
    bool in_line = false;
    for (int i = 0; i < app.paste_len; ++i) {
        char ch = app.paste_buf[i];
        if (ch == '\n' || ch == '\r') {
            in_line = false;
        } else if (ch != ' ' && ch != '\t' && !in_line) {
            in_line = true;
            non_empty_lines++;
        }
    }

    CLAY({
        .id = CLAY_ID("ModalBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 195 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 100
        }
    }) {
        CLAY({
            .id = CLAY_ID("ModalCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(660), CLAY_SIZING_FIT(0) },
                .padding = CLAY_PADDING_ALL(20),
                .childGap = 14
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                CLAY_TEXT(CLAY_STRING("Add Batch URLs"),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                CLAY_TEXT(non_empty_lines > 0 ? scratch_fmt(&scratch, "%d line(s)", non_empty_lines) : CLAY_STRING("Paste one URL per line"),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
            }

            ui_textbox(CLAY_ID("PasteBox"), app.paste_buf, sizeof(app.paste_buf),
                            &app.paste_len, "Paste YouTube, TikTok, X, or any yt-dlp URLs here...", true, 220.0f);

            CLAY({
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                    .childGap = 8
                }
            }) {
                if (ui_button(CLAY_ID("PasteClipQuick"), CLAY_STRING("Paste Clipboard"), BTN_GHOST, false)) {
                    const char *clip = GetClipboardText();
                    if (clip && clip[0]) {
                        if (app.paste_len > 0 && app.paste_buf[app.paste_len - 1] != '\n' &&
                            app.paste_len + 1 < (int)sizeof(app.paste_buf)) {
                            app.paste_buf[app.paste_len++] = '\n';
                        }
                        for (const char *p = clip; *p && app.paste_len + 1 < (int)sizeof(app.paste_buf); ++p) {
                            if (*p == '\r') continue;
                            app.paste_buf[app.paste_len++] = *p;
                        }
                        app.paste_buf[app.paste_len] = '\0';
                    }
                }
                if (ui_button(CLAY_ID("ClearPasteQuick"), CLAY_STRING("Clear"), BTN_GHOST, app.paste_len == 0)) {
                    app.paste_buf[0] = '\0';
                    app.paste_len = 0;
                }
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                ui_dropdown(CLAY_ID("PastePresetDrop"), k_presets, 6, &app.paste_preset_idx);
                if (ui_button(CLAY_ID("CancelPaste"), CLAY_STRING("Cancel"), BTN_SECONDARY, false)) {
                    app.add_popup_open = false;
                    app.focused_input_id = 0;
                }
                if (ui_button(CLAY_ID("SubmitPaste"), CLAY_STRING("Add to Queue"), BTN_PRIMARY, app.paste_len == 0)) {
                    DtBatchIntakeResult r = dt_add_urls(
                        engine, app.paste_buf, (DtPreset)app.paste_preset_idx);
                    flash_status("Queued: %d added, %d skipped, %d playlist(s)",
                                     r.added, r.duplicates_skipped, r.playlists_detected);
                    app.paste_buf[0] = '\0';
                    app.paste_len = 0;
                    app.add_popup_open = false;
                    app.focused_input_id = 0;
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && !app.over_dropdown &&
            IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.add_popup_open = false;
            app.focused_input_id = 0;
        }
    }
}

/* Modal dialog displaying error summary and raw yt-dlp log output for one job */
void draw_log_popup(const DtSnapshot *snap) {
    if (app.log_job_id == 0) return;

    const DtJobView *target = NULL;
    for (size_t i = 0; i < snap->job_count; ++i) {
        if (snap->jobs[i].id == app.log_job_id) {
            target = &snap->jobs[i];
            break;
        }
    }
    if (!target) {
        app.log_job_id = 0;
        return;
    }

    CLAY({
        .id = CLAY_ID("LogModalBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 195 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 100
        }
    }) {
        CLAY({
            .id = CLAY_ID("LogModalCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(680), CLAY_SIZING_FIXED(420) },
                .padding = CLAY_PADDING_ALL(20),
                .childGap = 12
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY_TEXT(scratch_fmt(&scratch, "Log  \xC2\xB7  %s  \xC2\xB7  %s",
                             target->site_name,
                             scratch_ellipsize(&scratch, target->title[0] ? target->title : target->url, 56).chars),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));

            if (target->error_summary[0]) {
                CLAY_TEXT(scratch_fmt(&scratch, "%s: %s",
                                 dt_error_str(target->error_kind), target->error_summary),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.error }));
            }

            CLAY({
                .id = CLAY_ID("LogScrollBody"),
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = CLAY_PADDING_ALL(10)
                },
                .backgroundColor = COLORS.bg_secondary,
                .cornerRadius = CLAY_CORNER_RADIUS(2),
                .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
            }) {
                CLAY_TEXT(scratch_dup(&scratch, target->last_log[0] ? target->last_log : "(No log output recorded)"),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
            }

            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .childAlignment = { .x = CLAY_ALIGN_X_RIGHT }, .childGap = 8 } }) {
                if (ui_button(CLAY_ID("CopyLogBtn"), CLAY_STRING("Copy Log"), BTN_SECONDARY, false)) {
                    SetClipboardText(target->last_log[0] ? target->last_log : target->error_summary);
                    flash_status("Copied job log to clipboard.");
                }
                if (ui_button(CLAY_ID("CloseLogBtn"), CLAY_STRING("Close"), BTN_PRIMARY, false)) {
                    app.log_job_id = 0;
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.log_job_id = 0;
        }
    }
}

/* Modal dialog letting the user pick a specific yt-dlp stream format for a queued/paused job */
void draw_format_popup(DtEngine *engine, const DtSnapshot *snap) {
    if (app.fmt_job_id == 0) return;

    const DtFormatProbeView *fp = &snap->format_probe;
    bool matches = (fp->job_id == app.fmt_job_id);

    CLAY({
        .id = CLAY_ID("FmtModalBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 195 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 100
        }
    }) {
        CLAY({
            .id = CLAY_ID("FmtModalCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(740), CLAY_SIZING_FIXED(490) },
                .padding = CLAY_PADDING_ALL(20),
                .childGap = 12
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY_TEXT(CLAY_STRING("Single-Video Format Inspector"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
            if (matches && fp->title[0]) {
                CLAY_TEXT(scratch_ellipsize(&scratch, fp->title, 76),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
            }

            CLAY({
                .id = CLAY_ID("FmtScrollBody"),
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = { 8, 8, 6, 6 }
                },
                .backgroundColor = COLORS.bg_secondary,
                .cornerRadius = CLAY_CORNER_RADIUS(2),
                .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
            }) {
                if (!matches || fp->state == DT_FMT_PROBE_LOADING) {
                    CLAY_TEXT(CLAY_STRING("Fetching available formats from yt-dlp\xE2\x80\xA6"),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.info }));
                } else if (fp->state == DT_FMT_PROBE_ERROR) {
                    CLAY_TEXT(scratch_dup(&scratch, fp->error[0] ? fp->error : "Failed to fetch formats."),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.error }));
                } else if (fp->format_count == 0) {
                    CLAY_TEXT(CLAY_STRING("No selectable formats returned."),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_secondary }));
                } else {
                    for (size_t i = 0; i < fp->format_count; ++i) {
                        const DtFormatOption *opt = &fp->formats[i];
                        Clay_ElementId frow = CLAY_IDI("FmtOpt", (uint32_t)i);
                        bool hov = Clay_PointerOver(frow);
                        char sz_str[32] = "~";
                        if (opt->filesize > 0) dt_fmt_bytes(opt->filesize, sz_str, sizeof(sz_str));

                        CLAY({
                            .id = frow,
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(38) },
                                .padding = { 10, 10, 0, 0 },
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                                .childGap = 10
                            },
                            .backgroundColor = hov ? COLORS.surface_elevated : (Clay_Color){ 0 },
                            .border = { .color = COLORS.separator, .width = { .bottom = 1 } }
                        }) {
                            if (hov) {
                                app.hand_cursor = true;
                                if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                                    char sel[64];
                                    if (opt->has_video && !opt->has_audio) {
                                        snprintf(sel, sizeof(sel), "%s+ba/b", opt->format_id);
                                    } else {
                                        snprintf(sel, sizeof(sel), "%s", opt->format_id);
                                    }
                                    dt_set_job_format(engine, app.fmt_job_id, sel);
                                    flash_status("Set custom format: %s", sel);
                                    app.fmt_job_id = 0;
                                }
                            }
                            CLAY_TEXT(scratch_dup(&scratch, opt->format_id),
                                      CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.accent }));
                            Clay_String res_lbl = (opt->fps > 0)
                                                      ? scratch_fmt(&scratch, "%s %dfps", opt->resolution, opt->fps)
                                                      : scratch_dup(&scratch, opt->resolution);
                            CLAY_TEXT(res_lbl, CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_primary }));
                            CLAY_TEXT(scratch_fmt(&scratch, "%s  \xC2\xB7  %s / %s", opt->ext, opt->vcodec, opt->acodec),
                                      CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
                            CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                            const char *kind_tag = (opt->has_video && opt->has_audio) ? "Video+Audio"
                                                   : (opt->has_video ? "Video (+audio)" : "Audio");
                            CLAY_TEXT(scratch_fmt(&scratch, "%s  \xC2\xB7  %s", kind_tag, sz_str),
                                      CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.info }));
                        }
                    }
                }
            }

            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .childAlignment = { .x = CLAY_ALIGN_X_RIGHT }, .childGap = 8 } }) {
                if (ui_button(CLAY_ID("ResetFmtBtn"), CLAY_STRING("Reset to Preset"), BTN_SECONDARY, false)) {
                    dt_set_job_format(engine, app.fmt_job_id, "");
                    flash_status("Cleared custom format selector (using preset).");
                    app.fmt_job_id = 0;
                }
                if (ui_button(CLAY_ID("CloseFmtBtn"), CLAY_STRING("Close"), BTN_GHOST, false)) {
                    app.fmt_job_id = 0;
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.fmt_job_id = 0;
        }
    }
}

/* Searchable modal displaying the persistent SQLite download archive history */
void draw_history_popup(DtEngine *engine) {
    if (!app.history_open) return;

    if (app.archive_dirty || strcmp(app.archive_last_query, app.archive_search) != 0) {
        dt_free_history(app.archive_entries);
        app.archive_entries = NULL;
        app.archive_count = dt_query_history(engine, app.archive_search, &app.archive_entries);
        snprintf(app.archive_last_query, sizeof(app.archive_last_query), "%s", app.archive_search);
        app.archive_dirty = false;
    }

    CLAY({
        .id = CLAY_ID("ArchModalBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 195 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 100
        }
    }) {
        CLAY({
            .id = CLAY_ID("ArchModalCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(760), CLAY_SIZING_FIXED(510) },
                .padding = CLAY_PADDING_ALL(20),
                .childGap = 12
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childAlignment = { .y = CLAY_ALIGN_Y_CENTER } } }) {
                CLAY_TEXT(CLAY_STRING("Download Archive History"),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                CLAY_TEXT(scratch_fmt(&scratch, "%zu entry(s)", app.archive_count),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
            }

            ui_textbox(CLAY_ID("ArchiveSearchBox"), app.archive_search, sizeof(app.archive_search),
                            &app.archive_search_len, "Search archive by title, site, or URL...", false, 38.0f);

            CLAY({
                .id = CLAY_ID("ArchScrollBody"),
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
                    .padding = { 8, 8, 6, 6 }
                },
                .backgroundColor = COLORS.bg_secondary,
                .cornerRadius = CLAY_CORNER_RADIUS(2),
                .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
                .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
            }) {
                if (app.archive_count == 0) {
                    CLAY_TEXT(CLAY_STRING("No archived downloads match your search."),
                              CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_secondary }));
                } else {
                    for (size_t i = 0; i < app.archive_count; ++i) {
                        const DtArchiveEntry *ae = &app.archive_entries[i];
                        char date_buf[32] = "";
                        if (ae->downloaded_at > 0) {
                            time_t t = (time_t)ae->downloaded_at;
                            struct tm lt = { 0 };
                            if (localtime_s(&lt, &t) == 0) {
                                strftime(date_buf, sizeof(date_buf), "%Y-%m-%d", &lt);
                            }
                        }
                        CLAY({
                            .id = CLAY_IDI("ArchRow", (uint32_t)ae->id),
                            .layout = {
                                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(42) },
                                .padding = { 8, 8, 0, 0 },
                                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                                .childGap = 10
                            },
                            .border = { .color = COLORS.separator, .width = { .bottom = 1 } }
                        }) {
                            CLAY_TEXT(scratch_dup(&scratch, ae->site_name),
                                      CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.info }));
                            CLAY_TEXT(scratch_ellipsize(&scratch, ae->title[0] ? ae->title : ae->norm_url, 54),
                                      CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_primary }));
                            CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                            if (date_buf[0]) {
                                CLAY_TEXT(scratch_dup(&scratch, date_buf),
                                          CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
                            }
                            if (ui_button(CLAY_ID_LOCAL("ArchDel"), CLAY_STRING("Forget"), BTN_DANGER, false)) {
                                dt_delete_history(engine, ae->id);
                                app.archive_dirty = true;
                            }
                        }
                    }
                }
            }

            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 8 } }) {
                if (ui_button(CLAY_ID("ClearArchBtn"), CLAY_STRING("Clear All History"), BTN_DANGER, app.archive_count == 0)) {
                    dt_clear_history(engine);
                    app.archive_dirty = true;
                }
                CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                if (ui_button(CLAY_ID("CloseArchBtn"), CLAY_STRING("Close"), BTN_PRIMARY, false)) {
                    app.history_open = false;
                    app.focused_input_id = 0;
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.history_open = false;
            app.focused_input_id = 0;
        }
    }
}

/* Confirmation dialog when user attempts to close window while downloads are active */
void draw_quit_confirm(const DtSnapshot *snap) {
    if (!app.quit_prompt_open) return;

    CLAY({
        .id = CLAY_ID("CloseModalBackdrop"),
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = { 8, 9, 12, 195 },
        .floating = {
            .attachTo = CLAY_ATTACH_TO_ROOT,
            .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_TOP },
            .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_CAPTURE,
            .zIndex = 110
        }
    }) {
        CLAY({
            .id = CLAY_ID("CloseModalCard"),
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_FIXED(480), CLAY_SIZING_FIT(0) },
                .padding = CLAY_PADDING_ALL(22),
                .childGap = 14
            },
            .backgroundColor = COLORS.surface,
            .cornerRadius = CLAY_CORNER_RADIUS(4),
            .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
        }) {
            if (Clay_Hovered()) app.over_modal = true;

            CLAY_TEXT(CLAY_STRING("Downloads Still Active"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
            CLAY_TEXT(scratch_fmt(&scratch, "%d download(s) are currently running. Minimize to tray to continue in the background?",
                             snap->counts.active),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_secondary }));

            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                               .childAlignment = { .x = CLAY_ALIGN_X_RIGHT }, .childGap = 8 } }) {
                if (ui_button(CLAY_ID("CloseKeepBtn"), CLAY_STRING("Cancel"), BTN_GHOST, false)) {
                    app.quit_prompt_open = false;
                }
                if (ui_button(CLAY_ID("CloseExitBtn"), CLAY_STRING("Exit Anyway"), BTN_DANGER, false)) {
                    app.quit_prompt_open = false;
                    tray_allow_quit();
                    app.should_quit = true;
                }
                if (ui_button(CLAY_ID("CloseTrayBtn"), CLAY_STRING("Minimize to Tray"), BTN_PRIMARY, false)) {
                    app.quit_prompt_open = false;
                    tray_hide_window();
                }
            }
        }

        if (Clay_Hovered() && !app.over_modal && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            app.quit_prompt_open = false;
        }
    }
}

/* ============================================================================
 * Main Queue Workspace Page
 * ========================================================================= */

/* Renders the central Queue view: action bar, search/site/sort filters, and virtualized job rows */
void draw_queue_page(DtEngine *engine, const DtSnapshot *snap) {
    static const char *const k_filters[] = { "All", "Active", "Queued", "Failed", "Done" };
    static const char *const k_sorts[]   = { "Priority", "Newest", "Status", "Site", "Size" };

    int tab_counts[5] = {
        snap->counts.total,
        snap->counts.active,
        snap->counts.queued + snap->counts.awaiting_playlist + snap->counts.paused,
        snap->counts.failed,
        snap->counts.completed + snap->counts.skipped + snap->counts.cancelled
    };

    /* Build dynamic unique site list from current jobs */
    const char *site_opts[32];
    int site_opt_count = 0;
    site_opts[site_opt_count++] = "All Sites";
    for (size_t i = 0; i < snap->job_count && site_opt_count < 32; ++i) {
        const char *sn = snap->jobs[i].site_name;
        if (!sn[0]) continue;
        bool seen = false;
        for (int k = 1; k < site_opt_count; ++k) {
            if (strcmp(site_opts[k], sn) == 0) { seen = true; break; }
        }
        if (!seen) site_opts[site_opt_count++] = sn;
    }

    if (app.site_filter_idx > 0 && app.site_filter_name[0]) {
        int found_idx = 0;
        for (int k = 1; k < site_opt_count; ++k) {
            if (strcmp(site_opts[k], app.site_filter_name) == 0) { found_idx = k; break; }
        }
        app.site_filter_idx = found_idx;
        if (found_idx == 0) app.site_filter_name[0] = '\0';
    }

    /* Top command row: prominent + Add Batch focal point + contextual utility actions */
    CLAY({
        .id = CLAY_ID("QueueToolbar"),
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .padding = { 24, 24, 16, 10 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
            .childGap = 8
        }
    }) {
        if (ui_button(CLAY_ID("OpenPasteModalBtn"), CLAY_STRING("+ Add Batch"), BTN_PRIMARY, false)) {
            app.add_popup_open = true;
            app.focused_input_id = Clay_GetElementId(CLAY_STRING("PasteBox")).id;
        }
        if ((snap->counts.active + snap->counts.queued) > 0 &&
            ui_button(CLAY_ID("PauseAllBtn"), CLAY_STRING("Pause All"), BTN_GHOST, false)) {
            dt_pause_all(engine);
        }
        if (snap->counts.paused > 0 &&
            ui_button(CLAY_ID("ResumeAllBtn"), CLAY_STRING("Resume All"), BTN_GHOST, false)) {
            dt_resume_all(engine);
        }
        if (snap->counts.failed > 0 &&
            ui_button(CLAY_ID("RetryFailedBtn"), CLAY_STRING("Retry Failed"), BTN_GHOST, false)) {
            dt_retry_failed(engine);
        }
        if (snap->counts.failed > 0 &&
            ui_button(CLAY_ID("CopyFailedBtn"), CLAY_STRING("Copy Failed"), BTN_GHOST, false)) {
            char *buf = (char *)malloc(65536);
            if (buf) {
                size_t n = dt_copy_failed(engine, buf, 65536);
                if (n > 0) {
                    SetClipboardText(buf);
                    flash_status("Copied %zu failed URL(s) to clipboard.", n);
                }
                free(buf);
            }
        }
        if ((snap->counts.completed + snap->counts.skipped + snap->counts.cancelled) > 0 &&
            ui_button(CLAY_ID("ClearDoneBtn"), CLAY_STRING("Clear Done"), BTN_GHOST, false)) {
            dt_clear_done(engine);
        }
        if (snap->counts.total > 0 &&
            ui_button(CLAY_ID("ExportUrlsBtn"), CLAY_STRING("Export"), BTN_GHOST, false)) {
            char exp_path[DT_MAX_PATH] = { 0 };
            if (win_pick_save_txt(GetWindowHandle(), "downloadthat_urls.txt", exp_path, sizeof(exp_path))) {
                int exp_mode = (app.queue_filter == 3) ? 2 :
                               ((app.queue_filter == 4) ? 3 :
                               ((app.queue_filter == 1 || app.queue_filter == 2) ? 1 : 0));
                size_t exported = dt_export_urls(engine, exp_mode, exp_path);
                flash_status("Exported %zu URL(s) to file.", exported);
            }
        }
        if (ui_button(CLAY_ID("OpenHistoryBtn"), CLAY_STRING("History"), BTN_GHOST, false)) {
            app.history_open = true;
            app.archive_dirty = true;
            app.focused_input_id = Clay_GetElementId(CLAY_STRING("ArchiveSearchBox")).id;
        }

        CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

        bool clip_watch = snap->settings.clipboard_watcher_enabled;
        if (ui_switch(CLAY_ID("ClipWatchToggle"), CLAY_STRING("Clipboard"), &clip_watch)) {
            dt_set_clip_watch(engine, clip_watch);
            app.cfg_draft.clipboard_watcher_enabled = clip_watch;
        }
    }

    /* Filter tabs + search box + site filter + sort dropdown */
    CLAY({
        .id = CLAY_ID("FilterStrip"),
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
            .padding = { 24, 24, 0, 6 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
            .childGap = 10
        },
        .border = { .color = COLORS.separator, .width = { .bottom = 1 } }
    }) {
        ui_tabs(k_filters, tab_counts, 5, &app.queue_filter);
        CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

        CLAY({ .layout = { .sizing = { CLAY_SIZING_FIXED(200), CLAY_SIZING_FIT(0) } } }) {
            ui_textbox(CLAY_ID("QueueSearchBox"), app.search_buf, sizeof(app.search_buf),
                            &app.search_len, "Search queue (Ctrl+F)...", false, 36.0f);
        }
        if (ui_dropdown_w(CLAY_ID("SiteFilterDrop"), site_opts, site_opt_count, &app.site_filter_idx, 146.0f)) {
            if (app.site_filter_idx > 0 && app.site_filter_idx < site_opt_count) {
                snprintf(app.site_filter_name, sizeof(app.site_filter_name), "%s", site_opts[app.site_filter_idx]);
            } else {
                app.site_filter_name[0] = '\0';
            }
        }
        ui_dropdown_w(CLAY_ID("SortModeDrop"), k_sorts, 5, &app.sort_mode, 136.0f);
    }

    /* Filter & sort job pointers cleanly before virtualized rendering */
    const DtJobView **filtered = NULL;
    int filtered_count = 0;
    if (snap->job_count > 0) {
        filtered = (const DtJobView **)malloc(snap->job_count * sizeof(const DtJobView *));
        if (filtered) {
            for (size_t i = 0; i < snap->job_count; ++i) {
                if (job_matches_filter(&snap->jobs[i])) {
                    filtered[filtered_count++] = &snap->jobs[i];
                }
            }
            if (filtered_count > 1) {
                cur_sort_mode = app.sort_mode;
                qsort((void *)filtered, (size_t)filtered_count, sizeof(const DtJobView *), cmp_jobs);
            }
        }
    }
    draw_job_list(engine, filtered, filtered_count);
    free((void *)filtered);
}
