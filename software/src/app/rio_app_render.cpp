// LVGL view creation, approval and attachment views, banners and render cycle.
#include "rio_app_internal.h"
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)

namespace rio_app_detail {
void button_event(lv_event_t *e) {
    auto a = (RioAction)(uintptr_t)lv_event_get_user_data(e);
    rio_app_dispatch(a, 0, nullptr);
}
const lv_font_t *localized(const lv_font_t *f) { return rio_ui_fonts::legacy_size(f); }

lv_obj_t *label(lv_obj_t *parent, const char *str, int y, int w = 375,
                const lv_font_t *f = &lv_font_montserrat_18, lv_color_t c = rio_theme::color(0xF3F4FA)) {
    auto *l = lv_label_create(parent);
    lv_label_set_text(l, rio_ui_i18n::caption(str));
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_font(l, localized(f), 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
lv_obj_t *shell(lv_obj_t *parent) {
    auto *v = lv_obj_create(parent);
    lv_obj_set_size(v, 466, 466);
    lv_obj_set_pos(v, 0, 0);
    lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_width(v, 0, 0);
    lv_obj_set_style_pad_all(v, 0, 0);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    return v;
}
lv_obj_t *control(lv_obj_t *v, const char *text, int x, int y, int w, int h, uint32_t color) {
    auto *b = lv_button_create(v);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 25, 0);
    lv_obj_set_style_bg_color(b, rio_theme::color(color), 0);
    auto *l = lv_label_create(b);
    lv_label_set_text(l, rio_ui_i18n::caption(text));
    lv_obj_set_style_text_font(l, localized(&lv_font_montserrat_18), 0);
    lv_obj_center(l);
    return b;
}
struct ApprovalBtn {
    uint32_t epoch, id;
    RioAction action;
};
ApprovalBtn approval_buttons[2]{};
void approval_click(lv_event_t *e) {
    auto *p = static_cast<const ApprovalBtn *>(lv_event_get_user_data(e));
    if (p && scoped(p->epoch))
        rio_app_dispatch(p->action, p->id, nullptr);
}
bool glyphs_visible(const char *str, const lv_font_t *f) {
    const auto *q = reinterpret_cast<const unsigned char *>(str);
    while (*q) {
        uint32_t cp = *q++;
        unsigned more = 0;
        if (cp >= 0xf0) {
            cp &= 7;
            more = 3;
        } else if (cp >= 0xe0) {
            cp &= 15;
            more = 2;
        } else if (cp >= 0xc0) {
            cp &= 31;
            more = 1;
        }
        while (more--) {
            if (!*q)
                return false;
            cp = (cp << 6) | (*q++ & 63);
        }
        lv_font_glyph_dsc_t d{};
        if (!cp || !lv_font_get_glyph_dsc(f, &d, cp, 0) || d.is_placeholder)
            return false;
    }
    return true;
}
// Source SVG design: keep original optical surface, native labels and native controls.
// The authoritative approval gate remains here, never in the design fixture.
const lv_font_t *approval_font(unsigned size, bool bold = false) {
    static lv_font_t f14 = rio_google_sans_14, f16 = rio_google_sans_16, f18 = rio_google_sans_18,
                     f20 = rio_google_sans_20, b16 = rio_google_sans_bold_16, b26 = rio_google_sans_bold_26;
    for (auto *f : {&f14, &f16, &f18, &f20, &b16, &b26})
        f->fallback = &rio_font_cjk;
    if (bold)
        return size >= 24 ? &b26 : &b16;
    return size <= 14 ? &f14 : size <= 16 ? &f16 : size <= 18 ? &f18 : &f20;
}
lv_obj_t *approval_text(lv_obj_t *root, const char *txt, int x, int y, int w, const lv_font_t *f,
                        uint32_t color, lv_text_align_t align = LV_TEXT_ALIGN_LEFT, bool wrap = false) {
    auto *l = lv_label_create(root);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_label_set_long_mode(l, wrap ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
    lv_label_set_text(l, txt);
    if (!wrap)
        lv_obj_set_height(l, lv_font_get_line_height(f) + 1);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}
void approval_bind(lv_obj_t *b, unsigned slot, RioAction action) {
    approval_buttons[slot] = {app_state.model.service_epoch, app_state.model.approval.id, action};
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, approval_click, LV_EVENT_CLICKED, &approval_buttons[slot]);
}
lv_obj_t *approval_source_view(lv_obj_t *parent) {
    using namespace rio_svg_native;
    ReadAsset reader = nullptr;
    void *ctx = nullptr;
    if (!app_state.model.approval_valid || rio_theme::light() || !rio_svg_bridge::source(reader, ctx))
        return nullptr;
    const bool mcp = !strcmp(app_state.model.approval.action, "mcp.call");
    unsigned index = find_screen(mcp ? "2-agent-settings/14-mcp-call" : "1-core/08-expanded-approval");
    if (index >= screen_count)
        return nullptr;
    auto *s = create(parent, index, {reader, ctx, nullptr, nullptr, false});
    if (!s)
        return nullptr;
    if (failed_assets(s)) {
        destroy(s);
        return nullptr;
    }
    auto *v = root(s);
    app_state.tasks.approval_review.begin_render();
    const auto &scene = screens[index];
    lv_obj_t *approve = nullptr, *reject = nullptr, *progress = nullptr, *scope_box = nullptr,
             *glass = nullptr, *approve_icon = nullptr, *reject_icon = nullptr;
    for (unsigned i = 0; i < scene.count; ++i) {
        const auto &n = scene.nodes[i];
        auto *o = node(s, i);
        if (n.kind == LABEL) {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        if (n.kind == BUTTON && n.action) {
            if (!strcmp(n.action, "approval_review"))
                approve = o;
            else if (!strcmp(n.action, "approval_reject"))
                reject = o;
        }
        if (n.kind == BOX && n.y == 214 && n.w == 143)
            progress = o;
        if (n.kind == BOX && n.y == (mcp ? 141 : 162))
            scope_box = o;
        if (n.kind == GRAD && n.y == (mcp ? 50 : 56))
            glass = o;
        if (n.kind == ART && n.y == (mcp ? 258 : 251) && n.w == 16)
            approve_icon = o;
        if (n.kind == ART && n.y == 309 && n.w == 14)
            reject_icon = o;
    }
    if (!approve || !reject || !scope_box || (!mcp && !progress) || !glass) {
        destroy(s);
        return nullptr;
    }
    auto hide = [](lv_obj_t *o) {
        if (o)
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    };
    // Reuse original card including highlight and icons, but never its sample content.
    approval_text(v, app_state.model.time[0] ? app_state.model.time : "--:--", 165, 21, 136,
                  approval_font(20), 0xE8E7ED, LV_TEXT_ALIGN_CENTER);
    const bool full = app_state.tasks.approval_review.full_scope(), risk = approval_needs_confirmation();
    char title[120]{}, sub[64]{}, sec[16]{};
    constexpr char prefix[] = "Gateway inbox: ";
    const char *end = nullptr;
    if (!strcmp(app_state.model.approval.action, "hash") &&
        !strncmp(app_state.model.approval.scope, prefix, sizeof prefix - 1))
        end = strstr(app_state.model.approval.scope + sizeof prefix - 1, "; SHA-256");
    if (end && end > app_state.model.approval.scope + sizeof prefix - 1)
        snprintf(title, sizeof title, "Verify %.*s",
                 int(end - (app_state.model.approval.scope + sizeof prefix - 1)),
                 app_state.model.approval.scope + sizeof prefix - 1);
    else if (!strcmp(app_state.model.approval.action, "build.project") &&
             !strncmp(app_state.model.approval.scope, "Build ", 6)) {
        const char *e = strchr(app_state.model.approval.scope + 6, ' ');
        if (e)
            snprintf(title, sizeof title, "%.*s", int(e - app_state.model.approval.scope),
                     app_state.model.approval.scope);
    }
    if (!title[0]) {
        const auto *t = task(app_state.model.approval.task_id);
        snprintf(title, sizeof title, "%s", t ? t->title : app_state.model.approval.action);
    }
    snprintf(sub, sizeof sub, "Action: %s", app_state.model.approval.action);
    snprintf(sec, sizeof sec, "%lus", (unsigned long)((app_state.model.approval.expires_in_ms + 999) / 1000));
    approval_text(v, full ? "Exact scope" : title, 147, mcp ? 80 : 100, 180, approval_font(16, true),
                  0xE8E7ED);
    approval_text(v, sec, 329, mcp ? 76 : 96, 52, approval_font(26, true), 0xFFD39C, LV_TEXT_ALIGN_RIGHT);
    // Action has a full-width dedicated line; the actual scope below is never truncated
    // for an approved operation. Long scopes require an explicit new rendered page.
    int action_top = mcp ? 125 : 147;
    auto *a =
        approval_text(v, sub, 87, action_top, 292, approval_font(14), 0x9A9CA6, LV_TEXT_ALIGN_LEFT, true);
    lv_obj_update_layout(v);
    int action_bottom = action_top + lv_obj_get_height(a);
    int scope_y = std::max(mcp ? 146 : 166, action_bottom + 3);
    auto *scope = approval_text(v, app_state.model.approval.scope, 101, scope_y + 5, 264,
                                rio_ui_fonts::mono(), 0xE8E7ED, LV_TEXT_ALIGN_LEFT, true);
    lv_obj_update_layout(v);
    int scope_bottom = scope_y + 5 + lv_obj_get_height(scope);
    int bar_y = full ? 273 : mcp ? 232 : 219;
    bool glyphs = glyphs_visible(app_state.model.approval.action, approval_font(14)) &&
                  glyphs_visible(app_state.model.approval.scope, rio_ui_fonts::mono());
    bool fits = scope_bottom <= bar_y - 5;
    bool needs_full = !full && (strlen(app_state.model.approval.scope) > 72 || !fits);
    if (needs_full) {
        lv_obj_delete(scope);
        scope = nullptr;
        approval_text(v, "Review full scope before approving", 99, scope_y + 5, 268, approval_font(14),
                      0xFFD39C, LV_TEXT_ALIGN_LEFT, true);
        app_state.tasks.approval_review.layout(false, glyphs && !app_state.model.approval_decision_pending);
    } else {
        app_state.tasks.approval_review.layout(glyphs && fits, false);
        if (!fits)
            hide(scope);
    }
    if (full) {
        lv_obj_set_height(glass, 360);
        lv_obj_set_pos(approve, 87, 309);
        lv_obj_set_pos(reject, 87, 367);
        hide(approve_icon);
        hide(reject_icon);
    }
    lv_obj_set_pos(scope_box, 87, scope_y);
    lv_obj_set_size(scope_box, 292, std::max(40, bar_y - scope_y - 8));
    // Scope box was originally below static labels. Keep our labels on top of it.
    if (scope)
        lv_obj_move_foreground(scope);
    for (unsigned i = 0; i < scene.count; ++i) {
        const auto &n = scene.nodes[i];
        if (n.kind == BOX && n.y == 214 && n.w == 292)
            lv_obj_set_y(node(s, i), bar_y);
    }
    if (progress) {
        lv_obj_set_y(progress, bar_y);
        lv_obj_set_width(progress,
                         std::max(1, int(292ULL * app_state.model.approval.expires_in_ms /
                                         std::max<uint32_t>(1, app_state.tasks.approval_initial_ms))));
    }
    if (app_state.model.approval_decision_pending) {
        app_state.tasks.approval_review.begin_render();
        hide(approve);
        hide(reject);
        hide(approve_icon);
        hide(reject_icon);
        approval_text(v, "Waiting for gateway", 87, 263, 292, approval_font(16, true), 0xFFD39C,
                      LV_TEXT_ALIGN_CENTER);
        return v;
    }
    int ay = full ? 309 : mcp ? 244 : 236, ry = full ? 367 : mcp ? 298 : 294;
    if (risk && (app_state.tasks.approval_review.readable())) {
        hide(approve_icon);
        approval_text(
            v, app_state.tasks.approval_review.armed() ? "Confirm remote input" : "Changes another device",
            147, mcp ? 104 : 123, 233, approval_font(14), 0xFFD39C);
    } else if (app_state.model.approval.agent_step) {
        char step[32];
        snprintf(step, sizeof step, "Agent step %u", unsigned(app_state.model.approval.agent_step));
        approval_text(v, step, 147, mcp ? 104 : 123, 233, approval_font(14), 0x9A9CA6);
    }
    const char *confirm =
        app_state.tasks.approval_review.next_ready() ? "Full scope"
        : app_state.tasks.approval_review.readable()
            ? (risk ? (app_state.tasks.approval_review.armed() ? "Confirm" : "Continue") : "Approve")
            : "Scope not visible";
    if (strcmp(confirm, "Approve"))
        hide(approve_icon);
    approval_text(
        v, confirm, (!full && !strcmp(confirm, "Approve")) ? 106 : 87, ay + 14, 292, approval_font(16, true),
        app_state.tasks.approval_review.readable() || app_state.tasks.approval_review.next_ready() ? 0x35250C
                                                                                                   : 0x888888,
        LV_TEXT_ALIGN_CENTER);
    approval_text(v, "Reject", full ? 87 : 106, ry + 13, 292, approval_font(16, true), 0xF28B82,
                  LV_TEXT_ALIGN_CENTER);
    if (app_state.tasks.approval_review.next_ready())
        approval_bind(approve, 1, RIO_ACT_APPROVAL_SCOPE);
    else if (app_state.tasks.approval_review.readable())
        approval_bind(approve, 1,
                      risk && app_state.tasks.approval_review.armed() ? RIO_ACT_APPROVE_CONFIRM
                                                                      : RIO_ACT_APPROVE);
    else
        lv_obj_add_state(approve, LV_STATE_DISABLED);
    approval_bind(reject, 0, RIO_ACT_REJECT);
    return v;
}
lv_obj_t *approval_view(lv_obj_t *parent) {
    if (auto *source = approval_source_view(parent))
        return source;
    auto *v = shell(parent);
    app_state.tasks.approval_review.begin_render();
    label(v, app_state.tasks.approval_review.full_scope() ? "Review scope 2 / 2" : "Review approval", 49, 300,
          &lv_font_montserrat_20, rio_theme::color(0xBDC3D3));
    if (!app_state.model.approval_valid) {
        label(v, "No current proposal", 155, 280, &lv_font_montserrat_20);
        auto *b = control(v, "Back", 153, 344, 160, 50, 0x30343D);
        lv_obj_add_event_cb(b, button_event, LV_EVENT_CLICKED, (void *)(uintptr_t)RIO_ACT_BACK);
        return v;
    }
    // Human-readable preview only. Never mutate the wire action, scope or digest.
    // The exact action and full scope are always shown in the review below it.
    char title[120]{}, meta[96]{};
    constexpr char prefix[] = "Gateway inbox: ";
    const char *scope_text = app_state.model.approval.scope;
    const char *end = nullptr;
    if (!std::strcmp(app_state.model.approval.action, "hash") &&
        !std::strncmp(scope_text, prefix, sizeof prefix - 1))
        end = std::strstr(scope_text + sizeof prefix - 1, "; SHA-256");
    if (end && end > scope_text + sizeof prefix - 1) {
        std::snprintf(title, sizeof title, "Verify %.*s", int(end - (scope_text + sizeof prefix - 1)),
                      scope_text + sizeof prefix - 1);
    } else if (!std::strcmp(app_state.model.approval.action, "build.project") &&
               !std::strncmp(scope_text, "Build ", 6) && scope_text[6]) {
        const char *profile_end = std::strchr(scope_text + 6, ' ');
        // Profile names have no spaces. Use only the human title prefix from the
        // authority-supplied scope; all remaining terminal arguments stay visible.
        if (profile_end && profile_end > scope_text + 6)
            std::snprintf(title, sizeof title, "%.*s", int(profile_end - scope_text), scope_text);
    }
    if (!title[0]) {
        const auto *t = task(app_state.model.approval.task_id);
        std::snprintf(title, sizeof title, "%s", t ? t->title : app_state.model.approval.action);
    }
    auto *heading =
        label(v, app_state.tasks.approval_review.full_scope() ? "Exact action and scope" : title, 82, 300,
              app_state.tasks.approval_review.full_scope() ? &lv_font_montserrat_20 : &lv_font_montserrat_28,
              rio_theme::color(0xF3D19A));
    lv_obj_update_layout(v);
    // Keep the primary label informative but bounded; the complete authoritative
    // action/scope below, not this optional title, determines approval eligibility.
    if (lv_obj_get_height(heading) > 68) {
        lv_obj_set_height(heading, 62);
        lv_label_set_long_mode(heading, LV_LABEL_LONG_DOT);
    }
    const int meta_y = 82 + std::min<int>(lv_obj_get_height(heading), 62) + 8;
    if (app_state.tasks.approval_decision_unconfirmed)
        std::snprintf(meta, sizeof meta, "Not confirmed  •  %us remaining",
                      unsigned((app_state.model.approval.expires_in_ms + 999) / 1000));
    else if (app_state.model.approval.agent_step)
        std::snprintf(meta, sizeof meta, "Step %u  •  %us remaining",
                      unsigned(app_state.model.approval.agent_step),
                      unsigned((app_state.model.approval.expires_in_ms + 999) / 1000));
    else
        std::snprintf(meta, sizeof meta, "Proposal #%u  •  %us remaining",
                      unsigned(app_state.model.approval.id),
                      unsigned((app_state.model.approval.expires_in_ms + 999) / 1000));
    auto *step = label(v, meta, meta_y, 310, &lv_font_montserrat_16, rio_theme::color(0xBDC3D3));
    lv_obj_update_layout(v);
    const int action_y = meta_y + lv_obj_get_height(step) + 10;
    char action[64];
    std::snprintf(action, sizeof action, "Action: %s", app_state.model.approval.action);
    auto *a = label(v, action, action_y, 324, &lv_font_montserrat_16, rio_theme::color(0xD3D9E8));
    lv_obj_update_layout(v);
    const int scope_y = action_y + lv_obj_get_height(a) + 8;
    auto *scope = label(v, app_state.model.approval.scope, scope_y, 324, &lv_font_montserrat_16,
                        rio_theme::color(0xF3F4FA));
    lv_obj_update_layout(v);
    const int bottom = approval_needs_confirmation() ? 309 : 327;
    const bool full_glyphs =
        glyphs_visible(app_state.model.approval.action, localized(&lv_font_montserrat_16)) &&
        glyphs_visible(app_state.model.approval.scope, localized(&lv_font_montserrat_16));
    const bool fits = scope_y + lv_obj_get_height(scope) <= bottom;
    // Long scopes get their own unclipped review page, with the exact action repeated.
    // No approval can be queued in the same tick as a page change.
    const bool separate = !app_state.tasks.approval_review.full_scope() &&
                          (std::strlen(app_state.model.approval.scope) > 72 || !fits);
    if (separate) {
        lv_obj_delete(scope);
        app_state.tasks.approval_review.layout(false, full_glyphs && scope_y <= bottom - 20 &&
                                                          !app_state.model.approval_decision_pending);
        if (app_state.tasks.approval_review.next_ready())
            label(v, "Read full scope (1 / 2)", std::min(scope_y + 6, bottom - 23), 300,
                  &lv_font_montserrat_16, rio_theme::color(0xC4D7FF));
    } else {
        app_state.tasks.approval_review.layout(full_glyphs && fits, false);
        if (!fits) {
            lv_obj_set_height(scope, std::max(0, bottom - 1 - scope_y));
            lv_label_set_long_mode(scope, LV_LABEL_LONG_DOT);
        }
    }
    if (app_state.model.approval_decision_pending) {
        app_state.tasks.approval_review.begin_render();
        label(v, "Waiting for gateway", 339, 310, &lv_font_montserrat_18, rio_theme::color(0xC4D7FF));
        return v;
    }
    auto *reject = control(v, "Reject", 81, 348, 144, 50, 0x49383C);
    approval_buttons[0] = {app_state.model.service_epoch, app_state.model.approval.id, RIO_ACT_REJECT};
    lv_obj_add_event_cb(reject, approval_click, LV_EVENT_CLICKED, &approval_buttons[0]);
    if (app_state.tasks.approval_review.next_ready()) {
        auto *next = control(v, "Full scope", 241, 348, 144, 50, 0x425575);
        approval_buttons[1] = {app_state.model.service_epoch, app_state.model.approval.id,
                               RIO_ACT_APPROVAL_SCOPE};
        lv_obj_add_event_cb(next, approval_click, LV_EVENT_CLICKED, &approval_buttons[1]);
    } else if (app_state.tasks.approval_review.readable()) {
        const bool risk = approval_needs_confirmation();
        if (risk)
            label(v,
                  app_state.tasks.approval_review.armed() ? "Confirm a real remote input"
                                                          : "Changes another device",
                  321, 282, &lv_font_montserrat_14, rio_theme::color(0xF3D19A));
        auto *approve =
            control(v, risk ? (app_state.tasks.approval_review.armed() ? "Confirm" : "Continue") : "Approve",
                    241, 348, 144, 50, app_state.tasks.approval_review.armed() ? 0x72563B : 0x425575);
        approval_buttons[1] = {app_state.model.service_epoch, app_state.model.approval.id,
                               risk && app_state.tasks.approval_review.armed() ? RIO_ACT_APPROVE_CONFIRM
                                                                               : RIO_ACT_APPROVE};
        lv_obj_add_event_cb(approve, approval_click, LV_EVENT_CLICKED, &approval_buttons[1]);
    } else
        label(v, "Scope not fully visible", 326, 260, &lv_font_montserrat_14, rio_theme::color(0xF28B82));
    return v;
}
struct PreviewBtn {
    uint32_t epoch, task, id;
};
PreviewBtn preview_buttons[3]{};
void preview_click(lv_event_t *e) {
    auto *p = static_cast<const PreviewBtn *>(lv_event_get_user_data(e));
    if (p && scoped(p->epoch) && p->task == app_state.model.selected_task)
        rio_app_dispatch(RIO_ACT_OPEN_ATTACHMENT, p->id, nullptr);
}
void attachment_scroll(lv_event_t *e) {
    bool next = (uintptr_t)lv_event_get_user_data(e) == 1;
    if (next)
        ++app_state.tasks.attachment_page;
    else if (app_state.tasks.attachment_page)
        --app_state.tasks.attachment_page;
    app_state.view.dirty = true;
}
lv_obj_t *attachment_view(lv_obj_t *parent) {
    auto *v = shell(parent);
    label(v, app_state.model.time, 32, 220, &lv_font_montserrat_18, rio_theme::color(0xB6BAC2));
    auto *t = task(app_state.model.selected_task);
    label(v, app_state.tasks.show_images ? "Screenshots" : "Files", 62, 350, &lv_font_montserrat_28);
    if (app_state.tasks.preview_id && app_state.tasks.preview_task_id == app_state.model.selected_task) {
        auto *f = attachment(app_state.tasks.preview_task_id, app_state.tasks.preview_id);
        label(v, f ? f->name : "Screenshot", 103, 300, &lv_font_montserrat_16);
        if (app_state.tasks.preview_ready) {
            auto *i = lv_image_create(v);
            lv_image_set_src(i, &app_state.tasks.preview_dsc);
            uint32_t scale =
                std::min<uint32_t>(512, std::min<uint32_t>(256 * 260 / app_state.tasks.preview_dsc.header.w,
                                                           256 * 190 / app_state.tasks.preview_dsc.header.h));
            lv_image_set_scale(i, scale);
            lv_obj_align(i, LV_ALIGN_CENTER, 0, 12);
            preview_buttons[0] = {app_state.model.service_epoch, app_state.tasks.preview_task_id,
                                  app_state.tasks.preview_id};
            lv_obj_add_flag(i, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(i, preview_click, LV_EVENT_CLICKED, &preview_buttons[0]);
        } else if (app_state.tasks.preview_failed) {
            label(v, "Preview unavailable", 197, 315, &lv_font_montserrat_18, rio_theme::color(0xA6AAB4));
            auto *retry = control(v, "Retry", 143, 282, 180, 46, 0x425575);
            preview_buttons[0] = {app_state.model.service_epoch, app_state.tasks.preview_task_id,
                                  app_state.tasks.preview_id};
            lv_obj_add_event_cb(retry, preview_click, LV_EVENT_CLICKED, &preview_buttons[0]);
        } else
            label(v, "Waiting for authorized image", 214, 315, &lv_font_montserrat_18,
                  rio_theme::color(0xA6AAB4));
    } else {
        label(v, t ? t->title : "No task", 103, 340, &lv_font_montserrat_20);
        uint8_t matched[20]{};
        unsigned count = 0;
        for (unsigned i = 0; i < app_state.tasks.file_count; ++i)
            if (app_state.tasks.files[i].task_id == app_state.model.selected_task &&
                app_state.tasks.files[i].is_image == app_state.tasks.show_images)
                matched[count++] = uint8_t(i);
        unsigned pages = std::max(1u, (count + 2) / 3);
        app_state.tasks.attachment_page =
            (uint8_t)std::min<unsigned>(app_state.tasks.attachment_page, pages - 1);
        for (unsigned j = 0; j < 3 && app_state.tasks.attachment_page * 3 + j < count; ++j) {
            auto &f = app_state.tasks.files[matched[app_state.tasks.attachment_page * 3 + j]];
            char meta[48];
            std::snprintf(meta, sizeof meta, "%u B", unsigned(f.size_bytes));
            if (app_state.tasks.show_images) {
                auto *b = control(v, "", 90, 148 + 52 * j, 286, 47, 0x2E3440);
                auto *l = lv_obj_get_child(b, 0);
                lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_width(l, 260);
                lv_label_set_text(l, f.name);
                lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
                preview_buttons[j] = {app_state.model.service_epoch, f.task_id, f.id};
                lv_obj_add_event_cb(b, preview_click, LV_EVENT_CLICKED, &preview_buttons[j]);
            } else {
                auto *b = control(v, "", 90, 148 + 52 * j, 286, 47, 0x2E3440);
                auto *l = lv_obj_get_child(b, 0);
                lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_width(l, 260);
                lv_label_set_text(l, f.name);
                lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
                preview_buttons[j] = {app_state.model.service_epoch, f.task_id, f.id};
                lv_obj_add_event_cb(b, preview_click, LV_EVENT_CLICKED, &preview_buttons[j]);
            }
        }
        if (!count)
            label(v, app_state.model.demo ? "Demo count only - no file" : "No metadata delivered yet", 178,
                  340, &lv_font_montserrat_18, rio_theme::color(0xA6AAB4));
        if (pages > 1) {
            char n[24];
            std::snprintf(n, sizeof n, "%u / %u", app_state.tasks.attachment_page + 1, pages);
            label(v, n, 310, 130, &lv_font_montserrat_16);
            if (app_state.tasks.attachment_page) {
                auto *b = control(v, LV_SYMBOL_LEFT, 115, 294, 48, 48, 0x30343D);
                lv_obj_add_event_cb(b, attachment_scroll, LV_EVENT_CLICKED, (void *)0);
            }
            if (unsigned(app_state.tasks.attachment_page) + 1 < pages) {
                auto *b = control(v, LV_SYMBOL_RIGHT, 303, 294, 48, 48, 0x30343D);
                lv_obj_add_event_cb(b, attachment_scroll, LV_EVENT_CLICKED, (void *)1);
            }
        }
    }
    if (app_state.tasks.preview_ready && app_state.tasks.preview_id) {
        auto *full = control(v, "Open", 303, 300, 84, 42, 0x425575);
        lv_obj_add_event_cb(full, preview_click, LV_EVENT_CLICKED, &preview_buttons[0]);
    }
    auto *b = control(v, "Back", 143, 349, 180, 50, 0x30343D);
    lv_obj_add_event_cb(b, button_event, LV_EVENT_CLICKED, (void *)(uintptr_t)RIO_ACT_BACK);
    return v;
}
void alarm_ack(lv_event_t *e) {
    auto raw = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    rio_app_dispatch(RIO_ACT_APP_ACTION, raw, nullptr);
}
void sync_alert() {
    int which = app_state.model.alarm_ringing     ? RIO_APP_ALARM
                : app_state.model.timer_ringing   ? RIO_APP_TIMER
                : app_state.model.offline_ringing ? RIO_APP_NOTIFICATIONS
                                                  : -1;
    if ((which == RIO_APP_ALARM || which == RIO_APP_TIMER) && app_state.model.page == RIO_HOME &&
        (app_state.model.island_mask & RIO_ISLAND_TIMERS) && !app_state.view.svg_view &&
        rio_home_smart_visible(app_state.view.view))
        which = -1;
    if (which != app_state.view.alert_kind) {
        if (app_state.view.alert_view) {
            lv_obj_delete(app_state.view.alert_view);
            app_state.view.alert_view = nullptr;
        }
        app_state.view.alert_kind = which;
        if (which >= 0) {
            app_state.view.alert_view = lv_obj_create(app_state.view.host);
            lv_obj_set_size(app_state.view.alert_view, RIO_W, RIO_H);
            lv_obj_set_pos(app_state.view.alert_view, 0, 0);
            lv_obj_remove_flag(app_state.view.alert_view, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_pad_all(app_state.view.alert_view, 0, 0);
            lv_obj_set_style_border_width(app_state.view.alert_view, 0, 0);
            lv_obj_set_style_radius(app_state.view.alert_view, 0, 0);
            lv_obj_set_style_bg_color(app_state.view.alert_view, rio_theme::color(0), 0);
            lv_obj_set_style_bg_opa(app_state.view.alert_view, LV_OPA_90, 0);
            label(app_state.view.alert_view,
                  which == RIO_APP_ALARM   ? "Alarm"
                  : which == RIO_APP_TIMER ? "Timer finished"
                                           : "Offline reminder",
                  125, 330, &lv_font_montserrat_28);
            label(app_state.view.alert_view,
                  which == RIO_APP_NOTIFICATIONS           ? "Saved cue - reconnect to verify"
                  : app_state.model.alert_output_available ? "Device reminder"
                                                           : "Screen reminder",
                  184, 320, &lv_font_montserrat_20, rio_theme::color(0xA6AAB4));
            auto *b = lv_button_create(app_state.view.alert_view);
            lv_obj_set_size(b, 214, 70);
            lv_obj_set_pos(b, 126, 281);
            lv_obj_set_style_radius(b, 35, 0);
            lv_obj_set_style_bg_color(b, rio_theme::color(0xADC6F9), 0);
            auto *l = lv_label_create(b);
            lv_label_set_text(l, "Dismiss");
            lv_obj_set_style_text_font(l, rio_ui_fonts::text(26, true), 0);
            lv_obj_set_style_text_color(l, rio_theme::color(0x112A4B), 0);
            lv_obj_center(l);
            lv_obj_add_event_cb(b, alarm_ack, LV_EVENT_CLICKED,
                                reinterpret_cast<void *>(uintptr_t((uint32_t(which) << 16) | 5)));
        }
    }
    if (app_state.view.alert_view)
        lv_obj_move_foreground(app_state.view.alert_view);
}
void sync_notice_banner() {
    const bool show = app_state.notices.notice_banner_ms && !app_state.model.dnd &&
                      !app_state.model.alarm_ringing && !app_state.model.timer_ringing &&
                      !app_state.model.offline_ringing && app_state.model.page == RIO_HOME &&
                      !app_state.model.conversation_active &&
                      (app_state.view.svg_view || !rio_home_smart_visible(app_state.view.view));
    if (!show) {
        if (app_state.view.notice_banner) {
            lv_obj_delete(app_state.view.notice_banner);
            app_state.view.notice_banner = nullptr;
        }
        return;
    }
    if (!app_state.view.notice_banner) {
        app_state.view.notice_banner = lv_obj_create(app_state.view.host);
        lv_obj_set_size(app_state.view.notice_banner, 244, 46);
        lv_obj_align(app_state.view.notice_banner, LV_ALIGN_TOP_MID, 0, 48);
        lv_obj_remove_flag(app_state.view.notice_banner, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(app_state.view.notice_banner, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_pad_all(app_state.view.notice_banner, 0, 0);
        lv_obj_set_style_radius(app_state.view.notice_banner, 23, 0);
        lv_obj_set_style_border_width(app_state.view.notice_banner, 0, 0);
        lv_obj_set_style_bg_color(app_state.view.notice_banner, rio_theme::color(0x303136), 0);
        auto *l = label(app_state.view.notice_banner, "New notification", 11, 220, &lv_font_montserrat_18);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_move_foreground(app_state.view.notice_banner);
}
void render() {
    if (!app_state.view.host)
        return;
    static uint8_t painted_theme = 255;
    static bool painted_locale = false;
    bool locale_changed = painted_locale != rio_ui_i18n::enabled();
    painted_locale = rio_ui_i18n::enabled();
    bool changed = painted_theme != rio_theme::choice;
    if (changed || !app_state.view.view) {
        lv_obj_set_style_bg_color(app_state.view.host, rio_theme::color(0), 0);
        lv_obj_set_style_text_font(app_state.view.host, rio_ui_fonts::text(16), 0);
        painted_theme = rio_theme::choice;
    }
    bool new_view = locale_changed || (changed && app_state.model.page != RIO_ONBOARDING) ||
                    !app_state.view.view || app_state.view.rendered != app_state.model.page ||
                    ((app_state.model.page == RIO_APP_DETAIL || app_state.model.page == RIO_MUSIC) &&
                     app_state.model.app != app_state.view.rendered_app);
    if ((app_state.model.page == RIO_ATTACHMENTS || app_state.model.page == RIO_APPROVAL_DETAIL) &&
        app_state.view.dirty)
        new_view = true;
    const unsigned svg_choice = rio_svg_bridge::select(app_state.model);
    if (app_state.view.svg_view && rio_svg_bridge::held(app_state.view.svg_view)) {
        rio_svg_bridge::refresh(app_state.view.svg_view, app_state.model);
        sync_alert();
        return;
    }
    if ((app_state.view.svg_view && rio_svg_bridge::index(app_state.view.svg_view) != svg_choice) ||
        (!app_state.view.svg_view && svg_choice < rio_svg_native::screen_count))
        new_view = true;
    if (new_view) {
        if (app_state.view.view)
            lv_obj_delete(app_state.view.view);
        app_state.view.svg_view = nullptr;
        app_state.view.view = nullptr;
        RioCallbacks c{rio_app_dispatch, nullptr,
                       [](const char *text, void *) { rio_app_set_chat_draft(text); }};
        if (svg_choice < rio_svg_native::screen_count) {
            app_state.view.svg_view =
                rio_svg_bridge::create(app_state.view.host, svg_choice, app_state.model, c);
            if (app_state.view.svg_view)
                app_state.view.view = rio_svg_bridge::root(app_state.view.svg_view);
        }
        if (app_state.view.view) {
        } else if (app_state.model.page == RIO_HOME)
            app_state.view.view = rio_home_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_TYPE)
            app_state.view.view = rio_chat_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_ISLAND_SETTINGS)
            app_state.view.view = rio_island_settings_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_AGENT_SETTINGS || rio_agent_settings_shortcut(app_state.model))
            app_state.view.view = rio_agent_settings_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_ONBOARDING)
            app_state.view.view = rio_onboarding_visual_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_TASKS)
            app_state.view.view = rio_tasks_create(app_state.view.host, &app_state.model, c);
        else if (app_state.model.page == RIO_ATTACHMENTS)
            app_state.view.view = attachment_view(app_state.view.host);
        else if (app_state.model.page == RIO_APPROVAL_DETAIL)
            app_state.view.view = approval_view(app_state.view.host);
        else if (app_state.model.page == RIO_DOCUMENTS)
            app_state.view.view = rio_documents_create(app_state.view.host);
        else if (app_state.model.page == RIO_MINI_APPS)
            app_state.view.view = rio_miniapps_create(app_state.view.host);
        else
            app_state.view.view = rio_apps_create(app_state.view.host, &app_state.model, c);
        app_state.view.rendered = app_state.model.page;
        app_state.view.rendered_app = app_state.model.app;
    } else if (app_state.view.svg_view) {
        if (app_state.view.dirty)
            rio_svg_bridge::refresh(app_state.view.svg_view, app_state.model);
    } else if (app_state.model.page == RIO_DOCUMENTS) {
        rio_documents_refresh(app_state.view.view);
    } else if (app_state.model.page == RIO_MINI_APPS) {
        rio_miniapps_refresh(app_state.view.view);
    } else if (app_state.view.dirty) {
        if (app_state.model.page == RIO_HOME)
            rio_home_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_TYPE)
            rio_chat_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_ISLAND_SETTINGS)
            rio_island_settings_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_AGENT_SETTINGS || rio_agent_settings_shortcut(app_state.model))
            rio_agent_settings_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_ONBOARDING)
            rio_onboarding_visual_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page == RIO_TASKS)
            rio_tasks_refresh(app_state.view.view, &app_state.model);
        else if (app_state.model.page != RIO_ATTACHMENTS && app_state.model.page != RIO_APPROVAL_DETAIL)
            rio_apps_refresh(app_state.view.view, &app_state.model);
    }
    sync_notice_banner();
    sync_alert();
    app_state.view.dirty = false;
}
} // namespace rio_app_detail
