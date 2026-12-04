#include "ui_theme.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Shared Theme Palette, Font Sizes & Global State Instances
 * ========================================================================= */

const DtTheme COLORS = {
    .bg_main          = {   8,   9,  12, 255 }, /* #08090C */
    .bg_secondary     = {  14,  16,  21, 255 }, /* #0E1015 */
    .surface          = {  20,  23,  32, 255 }, /* #141720 */
    .surface_elevated = {  27,  31,  42, 255 }, /* #1B1F2A */
    .separator        = {  37,  42,  53, 255 }, /* #252A35 */
    .text_primary     = { 232, 234, 240, 255 }, /* #E8EAF0 */
    .text_secondary   = { 133, 140, 155, 255 }, /* #858C9B */
    .accent           = { 229, 107,  69, 255 }, /* #E56B45 */
    .accent_hover     = { 236, 125,  89, 255 }, /* #EC7D59 */
    .info             = { 137, 180, 250, 255 }, /* #89B4FA */
    .error            = { 243, 139, 168, 255 }, /* #F38BA8 */
    .warning          = { 249, 226, 175, 255 }  /* #F9E2AF */
};

const uint16_t FONT_SIZES[FONT_COUNT] = { 15, 16, 18, 21, 26, 14 };

AppState      app = { .archive_dirty = true };
ScratchBuf scratch = { 0 };
Font         ui_fonts[FONT_COUNT] = { 0 };
bool         fonts_loaded = false;
float        cur_dpi_scale = 1.0f;
bool         need_clay_reset = false;

static DtCustomDraw custom_draws[DT_MAX_CUSTOM_DRAWS];
static int          custom_draw_count = 0;

/* ============================================================================
 * Per-Frame String Scratch Arena & Helpers
 * ========================================================================= */

/* Allocates the per-frame string scratch buffer once at startup */
ScratchBuf scratch_init(size_t cap) {
    return (ScratchBuf){ .buf = (char *)malloc(cap), .cap = cap, .used = 0 };
}

/* Resets scratch arena and per-frame custom vector draw queue */
void scratch_clear(ScratchBuf *fs) {
    fs->used = 0;
    custom_draw_count = 0;
}

/* Copies a C string into the frame scratch buffer and returns a Clay_String slice */
Clay_String scratch_dup(ScratchBuf *fs, const char *s) {
    if (!s || !fs->buf) return (Clay_String){ .isStaticallyAllocated = false, .length = 0, .chars = "" };
    size_t len = strlen(s);
    if (fs->used + len + 1 > fs->cap) {
        return CLAY_STRING("...");
    }
    char *dst = fs->buf + fs->used;
    memcpy(dst, s, len + 1);
    fs->used += len + 1;
    return (Clay_String){ .isStaticallyAllocated = false, .length = (int32_t)len, .chars = dst };
}

/* printf-style formatter backed by ScratchBuf for dynamic UI labels */
Clay_String scratch_fmt(ScratchBuf *fs, const char *fmt, ...) {
    char tmp[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    return scratch_dup(fs, tmp);
}

/* Allocates a potentially large text input string + optional caret directly in ScratchBuf */
static Clay_String scratch_caret_str(ScratchBuf *fs, const char *s, int len, bool show_caret) {
    if (!fs->buf || len < 0) return CLAY_STRING("");
    size_t need = (size_t)len + (show_caret ? 2u : 1u);
    if (fs->used + need > fs->cap) {
        size_t tail = fs->cap / 4;
        if ((size_t)len > tail) {
            s += (size_t)len - tail;
            len = (int)tail;
        }
        need = (size_t)len + (show_caret ? 2u : 1u);
        if (fs->used + need > fs->cap) return CLAY_STRING("...");
    }
    char *dst = fs->buf + fs->used;
    if (len > 0) memcpy(dst, s, (size_t)len);
    if (show_caret) dst[len++] = '|';
    dst[len] = '\0';
    fs->used += (size_t)len + 1;
    return (Clay_String){ .isStaticallyAllocated = false, .length = (int32_t)len, .chars = dst };
}

/* UTF-8 safe string truncation with Unicode ellipsis for long titles and URLs */
Clay_String scratch_ellipsize(ScratchBuf *fs, const char *s, size_t max_bytes) {
    if (!s) return CLAY_STRING("");
    size_t len = strlen(s);
    if (len <= max_bytes || max_bytes < 5) return scratch_dup(fs, s);
    size_t cut = max_bytes - 3;
    while (cut > 0 && (((unsigned char)s[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    char tmp[1024];
    if (cut + 4 >= sizeof(tmp)) cut = sizeof(tmp) - 5;
    memcpy(tmp, s, cut);
    memcpy(tmp + cut, "\xE2\x80\xA6", 4);
    return scratch_dup(fs, tmp);
}

/* Converts a Clay RGBA color to a Raylib Color */
Color to_raylib_color(Clay_Color c) {
    return (Color){ (unsigned char)c.r, (unsigned char)c.g, (unsigned char)c.b, (unsigned char)c.a };
}

/* Allocates one per-frame custom vector draw descriptor for Clay .custom elements */
DtCustomDraw *push_custom_draw(DtCustomKind kind) {
    if (custom_draw_count >= DT_MAX_CUSTOM_DRAWS) return NULL;
    DtCustomDraw *d = &custom_draws[custom_draw_count++];
    memset(d, 0, sizeof(*d));
    d->kind = kind;
    return d;
}

/* Sets a transient status message displayed quietly in the bottom status bar */
void flash_status(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(app.toast_msg, sizeof(app.toast_msg), fmt, ap);
    va_end(ap);
    app.toast_until = GetTime() + 8.0;
}

/* ============================================================================
 * High-DPI 1:1 Nunito Regular Font Loading & Dark-UI Alpha Compensation
 * ========================================================================= */

/* Searches bundled assets and Windows font directories for Nunito-Regular.ttf */
static bool find_nunito_font(char *out, size_t cap) {
    if (FileExists("assets\\Nunito-Regular.ttf")) {
        snprintf(out, cap, "assets\\Nunito-Regular.ttf");
        return true;
    }
    const char *local_app = getenv("LOCALAPPDATA");
    if (local_app && local_app[0]) {
        snprintf(out, cap, "%s\\Microsoft\\Windows\\Fonts\\Nunito-Regular.ttf", local_app);
        if (FileExists(out)) return true;
    }
    snprintf(out, cap, "C:\\Windows\\Fonts\\Nunito-Regular.ttf");
    if (FileExists(out)) return true;
    return false;
}

/* Loads all UI font slots at exact 1:1 native pixel resolution with dark-UI alpha compensation */
void load_ui_fonts(Font fonts[FONT_COUNT], bool *from_file, float dpi_scale) {
    if (dpi_scale < 1.0f) dpi_scale = 1.0f;
    char font_path[512];
    if (!find_nunito_font(font_path, sizeof(font_path))) {
        for (int i = 0; i < FONT_COUNT; ++i) fonts[i] = GetFontDefault();
        *from_file = false;
        return;
    }

    int data_size = 0;
    unsigned char *file_data = LoadFileData(font_path, &data_size);
    if (!file_data || data_size <= 0) {
        if (file_data) UnloadFileData(file_data);
        for (int i = 0; i < FONT_COUNT; ++i) fonts[i] = GetFontDefault();
        *from_file = false;
        return;
    }

    static int codepoints[256];
    static int cp_count = 0;
    static unsigned char gamma_lut[256];
    static bool lut_ready = false;
    if (cp_count == 0) {
        for (int c = 0x20; c <= 0x7E; ++c) codepoints[cp_count++] = c;
        for (int c = 0xA0; c <= 0xFF; ++c) codepoints[cp_count++] = c;
        codepoints[cp_count++] = 0x2013; /* en dash */
        codepoints[cp_count++] = 0x2014; /* em dash */
        codepoints[cp_count++] = 0x2022; /* bullet */
        codepoints[cp_count++] = 0x2026; /* ellipsis */
    }
    if (!lut_ready) {
        gamma_lut[0] = 0;
        for (int a = 1; a < 256; ++a) {
            gamma_lut[a] = (unsigned char)roundf(powf((float)a / 255.0f, 0.78f) * 255.0f);
        }
        lut_ready = true;
    }

    bool integer_dpi = (fabsf(dpi_scale - roundf(dpi_scale)) < 0.01f);
    for (int i = 0; i < FONT_COUNT; ++i) {
        int baked_px = (int)roundf((float)FONT_SIZES[i] * dpi_scale);
        GlyphInfo *glyphs = LoadFontData(file_data, data_size, baked_px, codepoints, cp_count, FONT_DEFAULT);
        if (!glyphs) {
            for (int j = 0; j < i; ++j) UnloadFont(fonts[j]);
            for (int j = 0; j < FONT_COUNT; ++j) fonts[j] = GetFontDefault();
            UnloadFileData(file_data);
            *from_file = false;
            return;
        }

        Rectangle *recs = NULL;
        Image atlas = GenImageFontAtlas(glyphs, &recs, cp_count, baked_px, 4, 0);
        if (!atlas.data || !recs) {
            if (atlas.data) UnloadImage(atlas);
            if (recs) MemFree(recs);
            UnloadFontData(glyphs, cp_count);
            for (int j = 0; j < i; ++j) UnloadFont(fonts[j]);
            for (int j = 0; j < FONT_COUNT; ++j) fonts[j] = GetFontDefault();
            UnloadFileData(file_data);
            *from_file = false;
            return;
        }

        if (atlas.format == PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA) {
            unsigned char *px = (unsigned char *)atlas.data;
            size_t npix = (size_t)atlas.width * (size_t)atlas.height;
            for (size_t k = 0; k < npix; ++k) {
                px[2 * k + 1] = gamma_lut[px[2 * k + 1]];
            }
        }

        fonts[i] = (Font){
            .baseSize     = baked_px,
            .glyphCount   = cp_count,
            .glyphPadding = 4,
            .texture      = LoadTextureFromImage(atlas),
            .recs         = recs,
            .glyphs       = glyphs
        };
        UnloadImage(atlas);

        if (fonts[i].texture.id == 0) {
            MemFree(recs);
            UnloadFontData(glyphs, cp_count);
            for (int j = 0; j < i; ++j) UnloadFont(fonts[j]);
            for (int j = 0; j < FONT_COUNT; ++j) fonts[j] = GetFontDefault();
            UnloadFileData(file_data);
            *from_file = false;
            return;
        }
        SetTextureFilter(fonts[i].texture, integer_dpi ? TEXTURE_FILTER_POINT : TEXTURE_FILTER_BILINEAR);
    }

    UnloadFileData(file_data);
    *from_file = true;
    printf("INFO: FONT: Loaded 1:1 Nunito-Regular.ttf (%d slots, dpi %.2f, point=%d) from %s\n",
           FONT_COUNT, (double)dpi_scale, integer_dpi ? 1 : 0, font_path);
}

/* Unloads custom TTF fonts while never unloading Raylib's built-in default font */
void unload_ui_fonts(Font fonts[FONT_COUNT], bool from_file) {
    if (!from_file) return;
    for (int i = 0; i < FONT_COUNT; ++i) {
        if (fonts[i].texture.id != 0) {
            UnloadFont(fonts[i]);
        }
    }
}

/* ============================================================================
 * Smooth Per-Element Animation Helpers & Vector Custom Element Renderer
 * ========================================================================= */

/* Smoothly tracks toggle thumb position (0 = OFF, 1 = ON) across frames */
float lerp_switch(uint32_t id, bool on, float dt) {
    float target = on ? 1.0f : 0.0f;
    for (int i = 0; i < app.toggle_anim_count; ++i) {
        if (app.toggle_anims[i].id == id) {
            float k = 1.0f - expf(-18.0f * dt);
            app.toggle_anims[i].t += (target - app.toggle_anims[i].t) * k;
            return app.toggle_anims[i].t;
        }
    }
    if (app.toggle_anim_count < DT_MAX_TOGGLE_ANIMS) {
        app.toggle_anims[app.toggle_anim_count++] = (ToggleAnim){ .id = id, .t = target };
    }
    return target;
}

/* Smoothly interpolates download progress and subtle row entrance opacity */
void lerp_job_row(int64_t job_id, float target_prog, float dt, float *out_prog, float *out_fade) {
    if (target_prog < 0.0f) target_prog = 0.0f;
    if (target_prog > 1.0f) target_prog = 1.0f;

    for (int i = 0; i < app.job_anim_count; ++i) {
        if (app.job_anims[i].id == job_id) {
            if (target_prog < app.job_anims[i].prog - 0.05f) {
                app.job_anims[i].prog = target_prog;
            } else {
                app.job_anims[i].prog += (target_prog - app.job_anims[i].prog) * (1.0f - expf(-14.0f * dt));
            }
            app.job_anims[i].fade += (1.0f - app.job_anims[i].fade) * (1.0f - expf(-12.0f * dt));
            *out_prog = app.job_anims[i].prog;
            *out_fade = app.job_anims[i].fade;
            return;
        }
    }
    if (app.job_anim_count < DT_MAX_JOB_ANIMS) {
        app.job_anims[app.job_anim_count++] = (JobAnim){ .id = job_id, .prog = target_prog, .fade = 0.45f };
    }
    *out_prog = target_prog;
    *out_fade = 0.45f;
}

/* Draws minimalist precision icons, mechanical switches, and hairline sparklines */
void draw_custom_widget(const Clay_RenderCommand *cmd, void *ctx) {
    (void)ctx;
    const DtCustomDraw *d = (const DtCustomDraw *)cmd->renderData.custom.customData;
    if (!d) return;

    Clay_BoundingBox b = cmd->boundingBox;
    Vector2 center = { b.x + b.width * 0.5f, b.y + b.height * 0.5f };

    switch (d->kind) {
        case DT_CUSTOM_GEAR_ICON: {
            Color col = to_raylib_color(d->color);
            DrawRing(center, 3.9f, 7.0f, 0.0f, 360.0f, 24, col);
            for (int t = 0; t < 8; ++t) {
                float a_deg = d->angle_deg + (float)t * 45.0f;
                float a_rad = a_deg * (PI / 180.0f);
                Vector2 tc = { center.x + cosf(a_rad) * 8.4f, center.y + sinf(a_rad) * 8.4f };
                DrawRectanglePro((Rectangle){ tc.x, tc.y, 3.6f, 2.8f }, (Vector2){ 1.8f, 1.4f }, a_deg, col);
            }
            break;
        }
        case DT_CUSTOM_MECHANICAL_TOGGLE: {
            float bx = floorf(b.x);
            float by = floorf(b.y);
            float bw = floorf(b.width);
            float bh = floorf(b.height);
            DrawRectangle((int)bx, (int)by, (int)bw, (int)bh, to_raylib_color(COLORS.bg_secondary));
            DrawRectangleLinesEx((Rectangle){ bx, by, bw, bh }, 1.0f, to_raylib_color(COLORS.separator));

            float pad = 3.0f;
            float thumb_w = floorf((bw - pad * 2.0f) * 0.5f);
            float thumb_h = floorf(bh - pad * 2.0f);
            float thumb_x = roundf(bx + pad + d->anim_t * thumb_w);
            Color thumb_col = {
                (unsigned char)(COLORS.separator.r + (COLORS.accent.r - COLORS.separator.r) * d->anim_t),
                (unsigned char)(COLORS.separator.g + (COLORS.accent.g - COLORS.separator.g) * d->anim_t),
                (unsigned char)(COLORS.separator.b + (COLORS.accent.b - COLORS.separator.b) * d->anim_t),
                255
            };
            DrawRectangle((int)thumb_x, (int)(by + pad), (int)thumb_w, (int)thumb_h, thumb_col);

            Font f = d->label_font.glyphs ? d->label_font : GetFontDefault();
            float fsz = (float)FONT_SIZES[FONT_TOGGLE];
            Vector2 off_sz = MeasureTextEx(f, "OFF", fsz, 0.0f);
            Vector2 on_sz  = MeasureTextEx(f, "ON", fsz, 0.0f);
            Color off_col = (d->anim_t < 0.5f) ? to_raylib_color(COLORS.text_primary) : to_raylib_color(COLORS.text_secondary);
            Color on_col  = (d->anim_t >= 0.5f) ? to_raylib_color(COLORS.bg_main) : to_raylib_color(COLORS.text_secondary);

            DrawTextEx(f, "OFF",
                       (Vector2){ roundf(bx + pad + (thumb_w - off_sz.x) * 0.5f),
                                  roundf(by + (bh - off_sz.y) * 0.5f) },
                       fsz, 0.0f, off_col);
            DrawTextEx(f, "ON",
                       (Vector2){ roundf(bx + pad + thumb_w + (thumb_w - on_sz.x) * 0.5f),
                                  roundf(by + (bh - on_sz.y) * 0.5f) },
                       fsz, 0.0f, on_col);
            break;
        }
        case DT_CUSTOM_SPARKLINE: {
            const DtSpeedTelemetry *sp = d->speed;
            if (!sp || sp->history_count < 2) break;
            double max_bps = 128.0 * 1024.0;
            for (int i = 0; i < sp->history_count; ++i) {
                if (sp->history_bps[i] > max_bps) max_bps = sp->history_bps[i];
            }
            int show_n = sp->history_count > 36 ? 36 : sp->history_count;
            int start = sp->history_count - show_n;
            float dx = b.width / (float)(show_n - 1);
            float base_y = b.y + b.height - 1.0f;
            float usable_h = b.height - 2.0f;
            Color line_col = to_raylib_color(d->color);
            for (int i = 1; i < show_n; ++i) {
                float x0 = b.x + (float)(i - 1) * dx;
                float x1 = b.x + (float)i * dx;
                float y0 = base_y - (float)(sp->history_bps[start + i - 1] / max_bps) * usable_h;
                float y1 = base_y - (float)(sp->history_bps[start + i] / max_bps) * usable_h;
                DrawLineEx((Vector2){ x0, y0 }, (Vector2){ x1, y1 }, 1.5f, line_col);
            }
            break;
        }
        case DT_CUSTOM_CHEVRON: {
            Color col = to_raylib_color(d->color);
            DrawLineEx((Vector2){ center.x - 3.5f, center.y - 1.5f }, (Vector2){ center.x, center.y + 2.0f }, 1.3f, col);
            DrawLineEx((Vector2){ center.x, center.y + 2.0f }, (Vector2){ center.x + 3.5f, center.y - 1.5f }, 1.3f, col);
            break;
        }
        case DT_CUSTOM_DOT: {
            DrawCircleV(center, 3.5f, to_raylib_color(d->color));
            break;
        }
        case DT_CUSTOM_DOWN_ARROW: {
            Color col = to_raylib_color(d->color);
            float cx = floorf(center.x) + 0.5f;
            float cy = floorf(center.y) + 0.5f;
            DrawLineEx((Vector2){ cx, cy - 4.5f }, (Vector2){ cx, cy + 4.0f }, 1.5f, col);
            DrawLineEx((Vector2){ cx - 3.5f, cy + 0.5f }, (Vector2){ cx, cy + 4.0f }, 1.5f, col);
            DrawLineEx((Vector2){ cx + 3.5f, cy + 0.5f }, (Vector2){ cx, cy + 4.0f }, 1.5f, col);
            break;
        }
        default: break;
    }
}

/* ============================================================================
 * Distinctive Desktop Controls
 * ========================================================================= */

/* Flat desktop action button (Primary / Secondary / Ghost / Danger); returns true on release */
bool ui_button(Clay_ElementId id, Clay_String label, BtnVariant var, bool disabled) {
    bool hovered = !disabled && Clay_PointerOver(id);
    bool clicked = false;

    Clay_Color bg = { 0, 0, 0, 0 };
    Clay_Color fg = COLORS.text_primary;
    Clay_BorderElementConfig border = { 0 };
    Clay_Padding pad = { 16, 16, 8, 8 };
    DtFontId f_slot = FONT_MD;

    if (var == BTN_PRIMARY) {
        bg = hovered ? COLORS.accent_hover : COLORS.accent;
        fg = COLORS.bg_main;
        pad = (Clay_Padding){ 20, 20, 10, 10 };
    } else if (var == BTN_SECONDARY) {
        bg = hovered ? COLORS.surface_elevated : COLORS.surface;
        border = (Clay_BorderElementConfig){ .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) };
    } else if (var == BTN_GHOST) {
        bg = hovered ? COLORS.surface : (Clay_Color){ 0, 0, 0, 0 };
        fg = hovered ? COLORS.text_primary : COLORS.text_secondary;
        pad = (Clay_Padding){ 12, 12, 7, 7 };
        f_slot = FONT_SM;
    } else if (var == BTN_DANGER) {
        bg = hovered ? (Clay_Color){ 243, 139, 168, 24 } : (Clay_Color){ 0, 0, 0, 0 };
        fg = COLORS.error;
        pad = (Clay_Padding){ 12, 12, 7, 7 };
        f_slot = FONT_SM;
    }

    if (disabled) {
        bg.a = (float)((bg.a > 0) ? 70 : 0);
        fg = COLORS.text_secondary;
        fg.a = 100;
    }

    CLAY({
        .id = id,
        .layout = {
            .padding = pad,
            .childAlignment = { CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = bg,
        .cornerRadius = CLAY_CORNER_RADIUS(3),
        .border = border
    }) {
        if (!disabled && Clay_Hovered()) {
            app.hand_cursor = true;
            if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) clicked = true;
        }
        CLAY_TEXT(label, CLAY_TEXT_CONFIG({
            .fontId = (uint16_t)f_slot, .fontSize = FONT_SIZES[f_slot], .textColor = fg
        }));
    }
    return clicked;
}

/* Mechanical segmented two-position OFF/ON switch with smooth thumb transition */
bool ui_switch(Clay_ElementId id, Clay_String label, bool *value) {
    bool changed = false;
    float anim_t = lerp_switch(id.id, *value, GetFrameTime());

    CLAY({
        .id = id,
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIXED(34) },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
            .childGap = 10
        }
    }) {
        if (Clay_Hovered()) {
            app.hand_cursor = true;
            if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                *value = !(*value);
                changed = true;
            }
        }

        DtCustomDraw *cd = push_custom_draw(DT_CUSTOM_MECHANICAL_TOGGLE);
        if (cd) {
            cd->anim_t = anim_t;
            cd->label_font = ui_fonts[FONT_TOGGLE];
        }
        CLAY({
            .id = CLAY_ID_LOCAL("Switch"),
            .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(32) } },
            .custom = { .customData = cd }
        }) {}

        if (label.length > 0) {
            CLAY_TEXT(label, CLAY_TEXT_CONFIG({
                .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD],
                .textColor = Clay_Hovered() ? COLORS.text_primary : COLORS.text_secondary
            }));
        }
    }
    return changed;
}

/* Understated text-only filter tabs with crisp bottom accent underline */
void ui_tabs(const char *const *labels, const int *counts, int count, int *active_index) {
    if (!labels || count <= 0 || !active_index) return;
    CLAY({
        .id = CLAY_ID_LOCAL("FilterTabBar"),
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0) },
            .childGap = 18
        }
    }) {
        for (int i = 0; i < count; ++i) {
            Clay_ElementId tid = CLAY_IDI_LOCAL("FilterTab", (uint32_t)i);
            bool active = (*active_index == i);
            bool hovered = Clay_PointerOver(tid);
            Clay_String txt = (counts && counts[i] > 0)
                                  ? scratch_fmt(&scratch, "%s  %d", labels[i], counts[i])
                                  : scratch_dup(&scratch, labels[i]);
            CLAY({
                .id = tid,
                .layout = { .padding = { 2, 2, 8, 9 } },
                .border = active
                              ? (Clay_BorderElementConfig){ .color = COLORS.accent, .width = { .bottom = 2 } }
                              : (Clay_BorderElementConfig){ 0 }
            }) {
                if (hovered) {
                    app.hand_cursor = true;
                    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) *active_index = i;
                }
                CLAY_TEXT(txt, CLAY_TEXT_CONFIG({
                    .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM],
                    .textColor = active ? COLORS.text_primary : (hovered ? COLORS.text_primary : COLORS.text_secondary)
                }));
            }
        }
    }
}

/* Thin 4px technical progress hairline with muted track and semantic fill */
void ui_progress_bar(Clay_ElementId id, float progress_01, Clay_Color fill_col) {
    if (progress_01 < 0.0f) progress_01 = 0.0f;
    if (progress_01 > 1.0f) progress_01 = 1.0f;

    CLAY({
        .id = id,
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(4) },
            .childAlignment = { CLAY_ALIGN_X_LEFT, CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = COLORS.surface_elevated
    }) {
        if (progress_01 > 0.002f) {
            CLAY({
                .id = CLAY_ID_LOCAL("Fill"),
                .layout = { .sizing = { CLAY_SIZING_PERCENT(progress_01), CLAY_SIZING_GROW(0) } },
                .backgroundColor = fill_col
            }) {}
        }
    }
}

/* Precision linear slider with 2px track and vertical notch thumb */
bool ui_slider(Clay_ElementId id, int32_t min_v, int32_t max_v, int32_t *val) {
    bool changed = false;
    float t = (max_v > min_v) ? (float)(*val - min_v) / (float)(max_v - min_v) : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;

    CLAY({
        .id = id,
        .layout = {
            .sizing = { CLAY_SIZING_FIXED(200), CLAY_SIZING_FIXED(22) },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        }
    }) {
        if (Clay_Hovered()) {
            app.hand_cursor = true;
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app.active_slider_id = id.id;
        }
        if (app.active_slider_id == id.id) {
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                Clay_ElementData box = Clay_GetElementData(id);
                if (box.found && box.boundingBox.width > 1.0f) {
                    float nt = (GetMousePosition().x - box.boundingBox.x) / box.boundingBox.width;
                    if (nt < 0.0f) nt = 0.0f;
                    if (nt > 1.0f) nt = 1.0f;
                    int32_t nv = min_v + (int32_t)roundf(nt * (float)(max_v - min_v));
                    if (nv != *val) { *val = nv; changed = true; }
                }
            } else {
                app.active_slider_id = 0;
            }
        }

        CLAY({
            .id = CLAY_ID_LOCAL("SliderTrack"),
            .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(2) } },
            .backgroundColor = COLORS.separator
        }) {
            if (t > 0.0f) {
                CLAY({
                    .id = CLAY_ID_LOCAL("SliderFill"),
                    .layout = { .sizing = { CLAY_SIZING_PERCENT(t), CLAY_SIZING_GROW(0) } },
                    .backgroundColor = COLORS.accent
                }) {}
            }
        }

        CLAY({
            .id = CLAY_ID_LOCAL("SliderNotch"),
            .layout = { .sizing = { CLAY_SIZING_FIXED(4), CLAY_SIZING_FIXED(14) } },
            .backgroundColor = COLORS.text_primary,
            .cornerRadius = CLAY_CORNER_RADIUS(1),
            .floating = {
                .attachTo = CLAY_ATTACH_TO_PARENT,
                .attachPoints = { CLAY_ATTACH_POINT_CENTER_CENTER, CLAY_ATTACH_POINT_LEFT_CENTER },
                .offset = { t * 200.0f, 0.0f },
                .pointerCaptureMode = CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
                .zIndex = 2
            }
        }) {}
    }
    return changed;
}

/* Processes keyboard typing, UTF-8 backspace, and Ctrl+V/C/Backspace for focused input */
static void update_textbox_keys(char *buf, int cap, int *len, bool multiline) {
    int cp = GetCharPressed();
    while (cp > 0) {
        if (cp >= 32) {
            int utf8_len = 0;
            const char *u = CodepointToUTF8(cp, &utf8_len);
            if (*len + utf8_len < cap) {
                memcpy(buf + *len, u, (size_t)utf8_len);
                *len += utf8_len;
                buf[*len] = '\0';
            }
        }
        cp = GetCharPressed();
    }

    if (multiline && IsKeyPressed(KEY_ENTER) && *len + 1 < cap) {
        buf[(*len)++] = '\n';
        buf[*len] = '\0';
    }

    bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    if (ctrl && IsKeyPressed(KEY_C) && *len > 0) {
        SetClipboardText(buf);
    }
    if (ctrl && IsKeyPressed(KEY_BACKSPACE)) {
        *len = 0;
        buf[0] = '\0';
    } else if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) {
        if (*len > 0) {
            (*len)--;
            while (*len > 0 && (((unsigned char)buf[*len]) & 0xC0) == 0x80) (*len)--;
            buf[*len] = '\0';
        }
    }

    if (ctrl && IsKeyPressed(KEY_V)) {
        const char *clip = GetClipboardText();
        if (clip) {
            for (const char *p = clip; *p && *len + 1 < cap; ++p) {
                if (*p == '\r') continue;
                if (!multiline && *p == '\n') continue;
                buf[(*len)++] = *p;
            }
            buf[*len] = '\0';
        }
    }
}

/* Flat desktop text box using #89B4FA focus border and quiet #252A35 unfocused border */
void ui_textbox(Clay_ElementId id, char *buf, int cap, int *len,
                     const char *placeholder, bool multiline, float height_px) {
    bool focused = (app.focused_input_id == id.id);
    if (focused) update_textbox_keys(buf, cap, len, multiline);

    CLAY({
        .id = id,
        .layout = {
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(height_px) },
            .padding = { 10, 10, 7, 7 },
            .childAlignment = { .y = multiline ? CLAY_ALIGN_Y_TOP : CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = COLORS.bg_secondary,
        .cornerRadius = CLAY_CORNER_RADIUS(2),
        .border = {
            .color = focused ? COLORS.info : COLORS.separator,
            .width = CLAY_BORDER_OUTSIDE(1)
        },
        .clip = { .horizontal = !multiline, .vertical = multiline }
    }) {
        if (Clay_Hovered()) {
            app.over_input = true;
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                app.focused_input_id = id.id;
            }
        }
        bool show_caret = focused && (((int)(GetTime() * 2.0)) % 2 == 0);
        if (*len == 0 && !focused) {
            CLAY_TEXT(scratch_dup(&scratch, placeholder),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_secondary }));
        } else {
            CLAY_TEXT(scratch_caret_str(&scratch, buf, *len, show_caret),
                      CLAY_TEXT_CONFIG({
                          .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD],
                          .textColor = COLORS.text_primary,
                          .wrapMode = multiline ? CLAY_TEXT_WRAP_WORDS : CLAY_TEXT_WRAP_NONE
                      }));
        }
    }
}

/* Configurable-width dropdown select with chevron and floating left-accent option list */
bool ui_dropdown_w(Clay_ElementId id, const char *const *items, int count, int *selected, float width_px) {
    if (!items || count <= 0 || !selected) return false;
    if (*selected < 0 || *selected >= count) *selected = 0;

    bool changed = false;
    bool open = (app.open_dropdown_id == id.id);
    bool hovered = Clay_PointerOver(id);

    CLAY({
        .id = id,
        .layout = {
            .sizing = { CLAY_SIZING_FIXED(width_px), CLAY_SIZING_FIXED(38) },
            .padding = { 10, 10, 5, 5 },
            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
        },
        .backgroundColor = hovered ? COLORS.surface_elevated : COLORS.surface,
        .cornerRadius = CLAY_CORNER_RADIUS(2),
        .border = { .color = open ? COLORS.info : COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) }
    }) {
        if (hovered) {
            app.hand_cursor = true;
            app.over_dropdown = true;
            if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                app.open_dropdown_id = open ? 0 : id.id;
            }
        }
        CLAY_TEXT(scratch_dup(&scratch, items[*selected]),
                  CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_primary }));
        CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}

        DtCustomDraw *chev = push_custom_draw(DT_CUSTOM_CHEVRON);
        if (chev) chev->color = COLORS.text_secondary;
        CLAY({
            .layout = { .sizing = { CLAY_SIZING_FIXED(12), CLAY_SIZING_FIXED(12) } },
            .custom = { .customData = chev }
        }) {}

        if (open) {
            CLAY({
                .id = CLAY_ID_LOCAL("Menu"),
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_FIXED(width_px), CLAY_SIZING_FIT(0) },
                    .padding = { 0, 0, 4, 4 }
                },
                .backgroundColor = COLORS.surface_elevated,
                .cornerRadius = CLAY_CORNER_RADIUS(2),
                .border = { .color = COLORS.separator, .width = CLAY_BORDER_OUTSIDE(1) },
                .floating = {
                    .attachTo = CLAY_ATTACH_TO_PARENT,
                    .attachPoints = { CLAY_ATTACH_POINT_LEFT_TOP, CLAY_ATTACH_POINT_LEFT_BOTTOM },
                    .offset = { 0, 2 },
                    .zIndex = 40
                }
            }) {
                if (Clay_Hovered()) app.over_dropdown = true;
                for (int i = 0; i < count; ++i) {
                    Clay_ElementId opt_id = CLAY_IDI_LOCAL("Opt", (uint32_t)i);
                    bool is_sel = (i == *selected);
                    bool item_hov = Clay_PointerOver(opt_id);
                    CLAY({
                        .id = opt_id,
                        .layout = {
                            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(34) },
                            .padding = { 10, 10, 4, 4 },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        },
                        .backgroundColor = item_hov ? COLORS.surface : (Clay_Color){ 0 },
                        .border = is_sel ? (Clay_BorderElementConfig){ .color = COLORS.accent, .width = { .left = 2 } }
                                         : (Clay_BorderElementConfig){ 0 }
                    }) {
                        if (item_hov) {
                            app.hand_cursor = true;
                            app.over_dropdown = true;
                            if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
                                *selected = i;
                                app.open_dropdown_id = 0;
                                changed = true;
                            }
                        }
                        CLAY_TEXT(scratch_dup(&scratch, items[i]), CLAY_TEXT_CONFIG({
                            .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM],
                            .textColor = (is_sel || item_hov) ? COLORS.text_primary : COLORS.text_secondary
                        }));
                    }
                }
            }
        }
    }
    return changed;
}

/* Standard 220px dropdown select wrapper */
bool ui_dropdown(Clay_ElementId id, const char *const *items, int count, int *selected) {
    return ui_dropdown_w(id, items, count, selected, 220.0f);
}
