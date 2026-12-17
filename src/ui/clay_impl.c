#define CLAY_IMPLEMENTATION
#include "clay.h"
#include "clay_renderer_raylib.c"

typedef void (*DtCustomRenderFn)(const Clay_RenderCommand *cmd, void *user_ctx);

static char *draw_str_buf = NULL;
static int   draw_str_cap = 0;
static float clay_dpi_scale = 1.0f;

void clay_set_dpi_scale(float dpi_scale) {
    clay_dpi_scale = (dpi_scale >= 1.0f) ? dpi_scale : 1.0f;
}

Clay_Dimensions measure_text_utf8(Clay_StringSlice text,
                                      Clay_TextElementConfig *config,
                                      void *userData) {
    Font *fonts = (Font *)userData;
    Font font = fonts[config->fontId];
    Font def_font = GetFontDefault();
    if (!font.glyphs) font = def_font;

    float scale = (font.baseSize > 0 && font.texture.id != def_font.texture.id)
                      ? (1.0f / clay_dpi_scale)
                      : ((font.baseSize > 0) ? ((float)config->fontSize / (float)font.baseSize) : 1.0f);
    float line_h = (config->lineHeight > 0) ? (float)config->lineHeight : (float)config->fontSize;
    float max_w = 0.0f;
    float cur_w = 0.0f;
    int line_count = 1;

    int i = 0;
    while (i < text.length) {
        char tmp[8] = { 0 };
        int rem = text.length - i;
        int copy_n = rem < 4 ? rem : 4;
        memcpy(tmp, text.chars + i, (size_t)copy_n);

        int cp_bytes = 0;
        int cp = GetCodepointNext(tmp, &cp_bytes);
        if (cp_bytes <= 0) cp_bytes = 1;
        i += cp_bytes;

        if (cp == '\n') {
            if (cur_w > max_w) max_w = cur_w;
            cur_w = 0.0f;
            line_count++;
            continue;
        }

        int gi = GetGlyphIndex(font, cp);
        float adv = (font.glyphs[gi].advanceX != 0)
                        ? (float)font.glyphs[gi].advanceX
                        : (font.recs[gi].width + (float)font.glyphs[gi].offsetX);
        cur_w += adv * scale + (float)config->letterSpacing;
    }

    if (cur_w > max_w) max_w = cur_w;
    return (Clay_Dimensions){
        .width  = max_w,
        .height = line_h * (float)line_count
    };
}

void render_clay_cmds(Clay_RenderCommandArray renderCommands,
                      Font *fonts,
                      DtCustomRenderFn custom_fn,
                      void *custom_ctx) {
    for (int j = 0; j < renderCommands.length; j++) {
        Clay_RenderCommand *renderCommand = Clay_RenderCommandArray_Get(&renderCommands, j);
        Clay_BoundingBox boundingBox = {
            roundf(renderCommand->boundingBox.x),
            roundf(renderCommand->boundingBox.y),
            roundf(renderCommand->boundingBox.width),
            roundf(renderCommand->boundingBox.height)
        };

        switch (renderCommand->commandType) {
            case CLAY_RENDER_COMMAND_TYPE_NONE: {
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_TEXT: {
                Clay_TextRenderData *textData = &renderCommand->renderData.text;
                Font fontToUse = fonts[textData->fontId];
                if (!fontToUse.glyphs) fontToUse = GetFontDefault();

                int needed = textData->stringContents.length + 1;
                if (needed > draw_str_cap) {
                    free(draw_str_buf);
                    draw_str_buf = (char *)malloc((size_t)needed);
                    draw_str_cap = draw_str_buf ? needed : 0;
                }
                if (draw_str_buf && textData->stringContents.length >= 0) {
                    if (textData->stringContents.length > 0) {
                        memcpy(draw_str_buf, textData->stringContents.chars,
                               (size_t)textData->stringContents.length);
                    }
                    draw_str_buf[textData->stringContents.length] = '\0';
                    Font def_font = GetFontDefault();
                    float snap_x = roundf(renderCommand->boundingBox.x * clay_dpi_scale) / clay_dpi_scale;
                    float snap_y = roundf(renderCommand->boundingBox.y * clay_dpi_scale) / clay_dpi_scale;
                    float draw_sz = (fontToUse.baseSize > 0 && fontToUse.texture.id != def_font.texture.id)
                                        ? ((float)fontToUse.baseSize / clay_dpi_scale)
                                        : (float)textData->fontSize;
                    DrawTextEx(fontToUse,
                               draw_str_buf,
                               (Vector2){ snap_x, snap_y },
                               draw_sz,
                               (float)textData->letterSpacing,
                               CLAY_COLOR_TO_RAYLIB_COLOR(textData->textColor));
                }
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_IMAGE: {
                Texture2D imageTexture = *(Texture2D *)renderCommand->renderData.image.imageData;
                Clay_Color tintColor = renderCommand->renderData.image.backgroundColor;
                if (tintColor.r == 0 && tintColor.g == 0 && tintColor.b == 0 && tintColor.a == 0) {
                    tintColor = (Clay_Color){ 255, 255, 255, 255 };
                }
                DrawTexturePro(
                    imageTexture,
                    (Rectangle){ 0, 0, (float)imageTexture.width, (float)imageTexture.height },
                    (Rectangle){ boundingBox.x, boundingBox.y, boundingBox.width, boundingBox.height },
                    (Vector2){ 0, 0 },
                    0.0f,
                    CLAY_COLOR_TO_RAYLIB_COLOR(tintColor));
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START: {
                BeginScissorMode((int)roundf(boundingBox.x),
                                 (int)roundf(boundingBox.y),
                                 (int)roundf(boundingBox.width),
                                 (int)roundf(boundingBox.height));
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END: {
                EndScissorMode();
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
                Clay_RectangleRenderData *config = &renderCommand->renderData.rectangle;
                if (config->cornerRadius.topLeft > 0.0f) {
                    float min_dim = fminf(boundingBox.width, boundingBox.height);
                    if (min_dim > 0.5f) {
                        float radius = (config->cornerRadius.topLeft * 2.0f) / min_dim;
                        if (radius < 0.0f) radius = 0.0f;
                        if (radius > 1.0f) radius = 1.0f;
                        DrawRectangleRounded(
                            (Rectangle){ boundingBox.x, boundingBox.y, boundingBox.width, boundingBox.height },
                            radius, 8, CLAY_COLOR_TO_RAYLIB_COLOR(config->backgroundColor));
                    } else {
                        DrawRectangle((int)boundingBox.x, (int)boundingBox.y,
                                      (int)boundingBox.width, (int)boundingBox.height,
                                      CLAY_COLOR_TO_RAYLIB_COLOR(config->backgroundColor));
                    }
                } else {
                    DrawRectangle((int)boundingBox.x, (int)boundingBox.y,
                                  (int)boundingBox.width, (int)boundingBox.height,
                                  CLAY_COLOR_TO_RAYLIB_COLOR(config->backgroundColor));
                }
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_BORDER: {
                Clay_BorderRenderData *config = &renderCommand->renderData.border;
                Color col = CLAY_COLOR_TO_RAYLIB_COLOR(config->color);

                if (config->width.left > 0) {
                    DrawRectangle((int)roundf(boundingBox.x),
                                  (int)roundf(boundingBox.y + config->cornerRadius.topLeft),
                                  (int)config->width.left,
                                  (int)roundf(boundingBox.height - config->cornerRadius.topLeft - config->cornerRadius.bottomLeft),
                                  col);
                }
                if (config->width.right > 0) {
                    DrawRectangle((int)roundf(boundingBox.x + boundingBox.width - config->width.right),
                                  (int)roundf(boundingBox.y + config->cornerRadius.topRight),
                                  (int)config->width.right,
                                  (int)roundf(boundingBox.height - config->cornerRadius.topRight - config->cornerRadius.bottomRight),
                                  col);
                }
                if (config->width.top > 0) {
                    DrawRectangle((int)roundf(boundingBox.x + config->cornerRadius.topLeft),
                                  (int)roundf(boundingBox.y),
                                  (int)roundf(boundingBox.width - config->cornerRadius.topLeft - config->cornerRadius.topRight),
                                  (int)config->width.top,
                                  col);
                }
                if (config->width.bottom > 0) {
                    DrawRectangle((int)roundf(boundingBox.x + config->cornerRadius.bottomLeft),
                                  (int)roundf(boundingBox.y + boundingBox.height - config->width.bottom),
                                  (int)roundf(boundingBox.width - config->cornerRadius.bottomLeft - config->cornerRadius.bottomRight),
                                  (int)config->width.bottom,
                                  col);
                }

                if (config->cornerRadius.topLeft > 0.0f && config->width.top > 0 && config->width.left > 0) {
                    DrawRing((Vector2){ roundf(boundingBox.x + config->cornerRadius.topLeft),
                                        roundf(boundingBox.y + config->cornerRadius.topLeft) },
                             roundf(config->cornerRadius.topLeft - config->width.top),
                             config->cornerRadius.topLeft, 180, 270, 10, col);
                }
                if (config->cornerRadius.topRight > 0.0f && config->width.top > 0 && config->width.right > 0) {
                    DrawRing((Vector2){ roundf(boundingBox.x + boundingBox.width - config->cornerRadius.topRight),
                                        roundf(boundingBox.y + config->cornerRadius.topRight) },
                             roundf(config->cornerRadius.topRight - config->width.top),
                             config->cornerRadius.topRight, 270, 360, 10, col);
                }
                if (config->cornerRadius.bottomLeft > 0.0f && config->width.bottom > 0 && config->width.left > 0) {
                    DrawRing((Vector2){ roundf(boundingBox.x + config->cornerRadius.bottomLeft),
                                        roundf(boundingBox.y + boundingBox.height - config->cornerRadius.bottomLeft) },
                             roundf(config->cornerRadius.bottomLeft - config->width.bottom),
                             config->cornerRadius.bottomLeft, 90, 180, 10, col);
                }
                if (config->cornerRadius.bottomRight > 0.0f && config->width.bottom > 0 && config->width.right > 0) {
                    DrawRing((Vector2){ roundf(boundingBox.x + boundingBox.width - config->cornerRadius.bottomRight),
                                        roundf(boundingBox.y + boundingBox.height - config->cornerRadius.bottomRight) },
                             roundf(config->cornerRadius.bottomRight - config->width.bottom),
                             config->cornerRadius.bottomRight, 0.1f, 90, 10, col);
                }
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_CUSTOM: {
                if (custom_fn) {
                    custom_fn(renderCommand, custom_ctx);
                }
                break;
            }
            default: {
                fprintf(stderr, "Unhandled Clay render command: %d\n", (int)renderCommand->commandType);
                break;
            }
        }
    }
}

void close_raylib_window(void) {
    free(draw_str_buf);
    draw_str_buf = NULL;
    draw_str_cap = 0;
    Clay_Raylib_Close();
}
