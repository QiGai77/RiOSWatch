// Attachment list and preview presentation. Bound click identity prevents stale task focus.
// Pagination and preview presentation are view state; received image data is validated by ingress.
#include "rio_app_view_contract.h"

namespace rio_app_detail {
struct PreviewBtn {
    uint32_t epoch, task, id;
};
static PreviewBtn preview_buttons[3]{};
static void preview_click(lv_event_t *e) {
    auto *p = static_cast<const PreviewBtn *>(lv_event_get_user_data(e));
    if (p && scoped(p->epoch) && p->task == app_state.model.selected_task)
        rio_app_dispatch(RIO_ACT_OPEN_ATTACHMENT, p->id, nullptr);
}
static void attachment_scroll(lv_event_t *e) {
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
}
