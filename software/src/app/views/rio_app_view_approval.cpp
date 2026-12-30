// Approval view: native SVG and fallback presentation, exact scope readability.
// Bound click identity to the current epoch/proposal; enqueue intent, never execute action.
// Retain the Gate contract across both renderers.
#include "rio_app_view_contract.h"
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)


namespace rio_app_detail {
struct ApprovalBtn {
    uint32_t epoch, id;
    RioAction action;
};
static ApprovalBtn approval_buttons[2]{};
static void approval_click(lv_event_t *e) {
    auto *p = static_cast<const ApprovalBtn *>(lv_event_get_user_data(e));
    if (p && scoped(p->epoch))
        rio_app_dispatch(p->action, p->id, nullptr);
}
static bool glyphs_visible(const char *str, const lv_font_t *f) {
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
static const lv_font_t *approval_font(unsigned size, bool bold = false) {
    static lv_font_t f14 = rio_google_sans_14, f16 = rio_google_sans_16, f18 = rio_google_sans_18,
                     f20 = rio_google_sans_20, b16 = rio_google_sans_bold_16, b26 = rio_google_sans_bold_26;
    for (auto *f : {&f14, &f16, &f18, &f20, &b16, &b26})
        f->fallback = &rio_font_cjk;
    if (bold)
        return size >= 24 ? &b26 : &b16;
    return size <= 14 ? &f14 : size <= 16 ? &f16 : size <= 18 ? &f18 : &f20;
}
static lv_obj_t *approval_text(lv_obj_t *root, const char *txt, int x, int y, int w, const lv_font_t *f,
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
static void approval_bind(lv_obj_t *b, unsigned slot, RioAction action) {
    approval_buttons[slot] = {app_state.model.service_epoch, app_state.model.approval.id, action};
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, approval_click, LV_EVENT_CLICKED, &approval_buttons[slot]);
}
static lv_obj_t *approval_source_view(lv_obj_t *parent) {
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
}
