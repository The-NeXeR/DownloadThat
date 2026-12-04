#include "ui_theme.h"

#include <stdio.h>

/* ============================================================================
 * Rules & Proxies Configuration Page
 * ========================================================================= */

/* Renders flat, whitespace-structured Global Proxy, Proxy Pool, and Per-Site Rules page */
void draw_rules_page(DtEngine *engine, const DtSnapshot *snap) {
    static const char *const k_pool_strats[]  = { "Pool Off", "Round Robin", "Failover" };
    static const char *const k_presets[]      = { "Inherit", "Best Available", "1080p MP4", "720p MP4", "Audio MP3", "Audio Opus" };
    static const char *const k_proxy_modes[]  = { "Inherit Global", "Direct (No Proxy)", "Custom Proxy" };
    static const char *const k_cookie_modes[] = { "Inherit", "None", "cookies.txt File", "Browser Cookies" };

    CLAY({
        .id = CLAY_ID("RulesScroll"),
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0) },
            .padding = { 28, 28, 22, 24 },
            .childGap = 24
        },
        .clip = { .vertical = true, .childOffset = Clay_GetScrollOffset() }
    }) {
        /* Section 1: Global Proxy + Optional Auth */
        CLAY({ .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
            CLAY_TEXT(CLAY_STRING("Global Proxy"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
            CLAY_TEXT(CLAY_STRING("Route downloads through an HTTP or SOCKS5 proxy unless overridden by pool rotation or site rules."),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
                ui_textbox(CLAY_ID("GlobalProxyUrl"), app.cfg_draft.proxy_url,
                                sizeof(app.cfg_draft.proxy_url), &app.proxy_url_len,
                                "http://127.0.0.1:8080 or socks5://127.0.0.1:1080", false, 38.0f);
                if (ui_button(CLAY_ID("TestGlobalProxyBtn"), CLAY_STRING("Test"), BTN_SECONDARY, false)) {
                    dt_test_proxy(engine, app.cfg_draft.proxy_url,
                                               app.cfg_draft.proxy_user, app.cfg_draft.proxy_pass);
                }
                if (ui_button(CLAY_ID("SaveGlobalProxyBtn"), CLAY_STRING("Save"), BTN_PRIMARY, false)) {
                    dt_save_settings(engine, &app.cfg_draft);
                    flash_status("Saved global proxy configuration.");
                }
            }
            CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
                ui_textbox(CLAY_ID("GlobalProxyUser"), app.cfg_draft.proxy_user,
                                sizeof(app.cfg_draft.proxy_user), &app.proxy_user_len,
                                "Proxy username (optional)", false, 38.0f);
                ui_textbox(CLAY_ID("GlobalProxyPass"), app.cfg_draft.proxy_pass,
                                sizeof(app.cfg_draft.proxy_pass), &app.proxy_pass_len,
                                "Proxy password (optional)", false, 38.0f);
            }
            if (snap->proxy_test.state != DT_PROXY_TEST_IDLE) {
                Clay_Color pc = (snap->proxy_test.state == DT_PROXY_TEST_OK) ? COLORS.info
                                : (snap->proxy_test.state == DT_PROXY_TEST_FAILED ? COLORS.error : COLORS.warning);
                CLAY_TEXT(scratch_dup(&scratch, snap->proxy_test.message),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = pc }));
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }, .backgroundColor = COLORS.separator }) {}

        /* Section 2: Proxy Pool */
        CLAY({ .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 10 } }) {
            CLAY_TEXT(CLAY_STRING("Proxy Pool"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
            CLAY({
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 8 }
            }) {
                int strat = (int)app.cfg_draft.proxy_pool_strategy;
                if (ui_dropdown(CLAY_ID("PoolStratDrop"), k_pool_strats, 3, &strat)) {
                    app.cfg_draft.proxy_pool_strategy = (DtProxyPoolStrategy)strat;
                    dt_save_settings(engine, &app.cfg_draft);
                }
                ui_textbox(CLAY_ID("PoolAddUrl"), app.pool_add_url, sizeof(app.pool_add_url),
                                &app.pool_add_url_len, "Add proxy URL to pool...", false, 38.0f);
                if (ui_button(CLAY_ID("PoolAddBtn"), CLAY_STRING("Add"), BTN_PRIMARY, app.pool_add_url_len == 0)) {
                    dt_pool_add(engine, app.pool_add_url, app.pool_add_user, app.pool_add_pass);
                    app.pool_add_url[0] = '\0';
                    app.pool_add_url_len = 0;
                }
                if (ui_button(CLAY_ID("PoolTestAllBtn"), CLAY_STRING("Test Pool"), BTN_SECONDARY,
                                 snap->proxy_pool_count == 0)) {
                    dt_pool_test_all(engine);
                }
            }

            if (snap->proxy_pool_count == 0) {
                CLAY_TEXT(CLAY_STRING("No proxies configured in pool."),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
            } else {
                for (size_t i = 0; i < snap->proxy_pool_count; ++i) {
                    const DtProxyPoolEntry *pe = &snap->proxy_pool[i];
                    CLAY({
                        .id = CLAY_IDI("PoolEntry", (uint32_t)pe->id),
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(42) },
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 12 },
                        .border = { .color = COLORS.separator, .width = { .bottom = 1 } }
                    }) {
                        bool en = pe->enabled;
                        if (ui_switch(CLAY_ID_LOCAL("En"), scratch_dup(&scratch, pe->url), &en)) {
                            dt_pool_toggle(engine, pe->id, en);
                        }
                        CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                        CLAY_TEXT(scratch_fmt(&scratch, "%s (%d ms)", pe->healthy ? "Healthy" : "Cooldown", pe->last_latency_ms),
                                  CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS],
                                                     .textColor = pe->healthy ? COLORS.info : COLORS.warning }));
                        if (ui_button(CLAY_ID_LOCAL("Del"), CLAY_STRING("Remove"), BTN_DANGER, false)) {
                            dt_pool_remove(engine, pe->id);
                        }
                    }
                }
            }
        }

        CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1) } }, .backgroundColor = COLORS.separator }) {}

        /* Section 3: Per-Site Rules */
        CLAY({ .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 10 } }) {
            CLAY_TEXT(CLAY_STRING("Per-Site Rules"),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_LG, .fontSize = FONT_SIZES[FONT_LG], .textColor = COLORS.text_primary }));
            CLAY_TEXT(CLAY_STRING("Override quality preset, proxy routing, and cookies per domain (e.g. YouTube, TikTok, X)."),
                      CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
            CLAY({
                .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 8 }
            }) {
                ui_textbox(CLAY_ID("RuleSiteIn"), app.rule_site, sizeof(app.rule_site),
                                &app.rule_site_len, "Site name (e.g. YouTube, TikTok)", false, 38.0f);
                ui_dropdown(CLAY_ID("RulePresetDrop"), k_presets, 6, &app.rule_preset_idx);
                ui_dropdown(CLAY_ID("RuleProxyDrop"), k_proxy_modes, 3, &app.rule_proxy_mode_idx);
                ui_dropdown(CLAY_ID("RuleCookieDrop"), k_cookie_modes, 4, &app.rule_cookie_mode_idx);
                if (ui_button(CLAY_ID("SaveRuleBtn"), CLAY_STRING("Save Rule"), BTN_PRIMARY, app.rule_site_len == 0)) {
                    DtSiteRule sr = { 0 };
                    snprintf(sr.site_name, sizeof(sr.site_name), "%s", app.rule_site);
                    sr.preset = (DtPreset)app.rule_preset_idx;
                    sr.proxy_mode = (DtProxyMode)app.rule_proxy_mode_idx;
                    snprintf(sr.proxy_url, sizeof(sr.proxy_url), "%s", app.rule_proxy_url);
                    sr.cookie_mode = (DtCookieMode)app.rule_cookie_mode_idx;
                    snprintf(sr.cookie_value, sizeof(sr.cookie_value), "%s", app.rule_cookie_val);
                    sr.max_concurrent = app.rule_max_concurrent;
                    dt_save_site_rule(engine, &sr);
                    flash_status("Saved site rule for %s.", sr.site_name);
                }
            }

            if (app.rule_proxy_mode_idx == DT_PROXY_CUSTOM || app.rule_cookie_mode_idx >= DT_COOKIE_FILE) {
                CLAY({ .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0) }, .childGap = 8 } }) {
                    if (app.rule_proxy_mode_idx == DT_PROXY_CUSTOM) {
                        ui_textbox(CLAY_ID("RuleProxyUrl"), app.rule_proxy_url, sizeof(app.rule_proxy_url),
                                        &app.rule_proxy_url_len, "Site custom proxy URL...", false, 38.0f);
                    }
                    if (app.rule_cookie_mode_idx >= DT_COOKIE_FILE) {
                        ui_textbox(CLAY_ID("RuleCookieVal"), app.rule_cookie_val, sizeof(app.rule_cookie_val),
                                        &app.rule_cookie_val_len,
                                        app.rule_cookie_mode_idx == DT_COOKIE_FILE ? "Path to cookies.txt" : "Browser (chrome/firefox/edge)",
                                        false, 38.0f);
                    }
                }
            }

            if (snap->site_rule_count == 0) {
                CLAY_TEXT(CLAY_STRING("No site-specific overrides added."),
                          CLAY_TEXT_CONFIG({ .fontId = FONT_SM, .fontSize = FONT_SIZES[FONT_SM], .textColor = COLORS.text_secondary }));
            } else {
                for (size_t i = 0; i < snap->site_rule_count; ++i) {
                    const DtSiteRule *sr = &snap->site_rules[i];
                    CLAY({
                        .id = CLAY_IDI("SiteRuleRow", (uint32_t)i),
                        .layout = { .sizing = { CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(42) },
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }, .childGap = 12 },
                        .border = { .color = COLORS.separator, .width = { .bottom = 1 } }
                    }) {
                        CLAY_TEXT(scratch_dup(&scratch, sr->site_name),
                                  CLAY_TEXT_CONFIG({ .fontId = FONT_MD, .fontSize = FONT_SIZES[FONT_MD], .textColor = COLORS.text_primary }));
                        CLAY_TEXT(scratch_fmt(&scratch, "Preset: %s  \xC2\xB7  Max Concurrent: %d",
                                         dt_preset_str(sr->preset), sr->max_concurrent),
                                  CLAY_TEXT_CONFIG({ .fontId = FONT_XS, .fontSize = FONT_SIZES[FONT_XS], .textColor = COLORS.text_secondary }));
                        CLAY({ .layout = { .sizing = { .width = CLAY_SIZING_GROW(0) } } }) {}
                        if (ui_button(CLAY_ID_LOCAL("DelRule"), CLAY_STRING("Delete"), BTN_DANGER, false)) {
                            dt_delete_site_rule(engine, sr->site_name);
                        }
                    }
                }
            }
        }
    }
}
