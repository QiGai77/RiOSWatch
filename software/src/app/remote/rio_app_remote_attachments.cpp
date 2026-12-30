// Task-bound attachment metadata and RGB565 preview results. UI owner only.
// Preview completion must match epoch, task, attachment and nonce. Bounds are checked
// before copying into the bounded UI-owned buffer; stale replies do not alter it.
#include "rio_app_remote_contract.h"
#include <cstdlib>
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif

namespace {
void* allocate_preview(size_t size) {
#if defined(ARDUINO_ARCH_ESP32)
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return std::malloc(size);
#endif
}
void release_preview(void* pixels) {
#if defined(ARDUINO_ARCH_ESP32)
    heap_caps_free(pixels);
#else
    std::free(pixels);
#endif
}
} // namespace

using namespace rio_app_detail;
extern "C" {
static bool set_attachments_impl(const RioAttachment *p, uint8_t count) {
    if (count > 20 || (count && !p))
        return false;
    for (unsigned i = 0; i < count; i++) {
        if (!p[i].id || !task(p[i].task_id) || !visible_text(p[i].name, sizeof p[i].name) ||
            !has_nul(p[i].mime, sizeof p[i].mime))
            return false;
        for (unsigned j = 0; j < i; j++)
            if (p[i].id == p[j].id && p[i].task_id == p[j].task_id)
                return false;
    }
    if (app_state.tasks.preview_id) {
        auto *old = attachment(app_state.tasks.preview_task_id, app_state.tasks.preview_id);
        bool same = false;
        for (unsigned i = 0; i < count && old; i++)
            if (p[i].task_id == old->task_id && p[i].id == old->id && p[i].is_image &&
                p[i].size_bytes == old->size_bytes && !std::strcmp(p[i].name, old->name) &&
                !std::strcmp(p[i].mime, old->mime))
                same = true;
        if (!same)
            clear_preview();
    }
    if (app_state.model.page == RIO_DOCUMENTS) {
        auto d = rio_documents_status();
        if (d.active && !d.resource && d.task) {
            bool known = false;
            for (unsigned i = 0; i < count; i++)
                if (p[i].task_id == d.task && p[i].id == d.attachment)
                    known = true;
            if (!known)
                go(RIO_TASKS);
        }
    }
    std::memset(app_state.tasks.files, 0, sizeof app_state.tasks.files);
    app_state.tasks.file_count = count;
    if (count)
        std::memcpy(app_state.tasks.files, p, count * sizeof(RioAttachment));
    app_state.view.dirty = true;
    return true;
}
bool rio_app_set_attachments(const RioAttachment *p, uint8_t count) {
    return app_state.model.demo && set_attachments_impl(p, count);
}
bool rio_app_set_attachments_scoped(uint32_t epoch, uint32_t seq, const RioAttachment *p, uint8_t count) {
    if (!remote_newer_sequence(epoch, seq, app_state.tasks.attachment_seq) || !set_attachments_impl(p, count))
        return false;
    app_state.tasks.attachment_seq = seq;
    return true;
}
uint32_t rio_app_preview_request_id() {
    return app_state.tasks.preview_wait_ms ? app_state.tasks.preview_nonce : 0;
}
uint8_t rio_app_preview_status() {
    return !app_state.tasks.preview_id      ? 0
           : app_state.tasks.preview_ready  ? 2
           : app_state.tasks.preview_failed ? 3
                                            : 1;
}
static bool preview_matches(uint32_t epoch, uint32_t tid, uint32_t aid, uint32_t nonce) {
    return scoped(epoch) && app_state.model.page == RIO_ATTACHMENTS && app_state.tasks.show_images && tid &&
           tid == app_state.model.selected_task && tid == app_state.tasks.preview_task_id && aid &&
           aid == app_state.tasks.preview_id && nonce && nonce == app_state.tasks.preview_nonce &&
           app_state.tasks.preview_wait_ms;
}
bool rio_app_preview_failed(uint32_t epoch, uint32_t tid, uint32_t aid, uint32_t nonce) {
    if (!preview_matches(epoch, tid, aid, nonce))
        return false;
    app_state.tasks.preview_wait_ms = 0;
    app_state.tasks.preview_failed = true;
    app_state.view.dirty = true;
    return true;
}
bool rio_app_set_preview_rgb565(uint32_t epoch, uint32_t tid, uint32_t aid, uint32_t nonce, uint16_t w,
                                uint16_t h, const uint8_t *bytes, uint32_t size) {
    if (!preview_matches(epoch, tid, aid, nonce) || !w || w > 160 || !h || h > 160 || !bytes ||
        size != uint32_t(w) * h * 2)
        return false;
    auto *f = attachment(tid, aid);
    if (!f || !f->is_image)
        return false;
    // The target transport already uses PSRAM for the received image. Keep
    // a separate UI-owned copy there, never consuming scarce internal heap.
    // Allocation failure is an explicit retryable preview error, not a timeout.
    if (!app_state.tasks.preview_pixels.copy(bytes, size, allocate_preview, release_preview)) {
        rio_app_preview_failed(epoch, tid, aid, nonce);
        return false;
    }
    app_state.tasks.preview_dsc = {};
    app_state.tasks.preview_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    app_state.tasks.preview_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    app_state.tasks.preview_dsc.header.w = w;
    app_state.tasks.preview_dsc.header.h = h;
    app_state.tasks.preview_dsc.header.stride = w * 2;
    app_state.tasks.preview_dsc.data_size = size;
    app_state.tasks.preview_dsc.data = app_state.tasks.preview_pixels.data();
    app_state.tasks.preview_ready = true;
    app_state.tasks.preview_wait_ms = 0;
    app_state.tasks.preview_failed = false;
    app_state.view.dirty = true;
    return true;
}
unsigned rio_app_copy_task_attachments(uint32_t task_id, RioAttachment *out, unsigned capacity) {
    if (!out || !capacity || !task(task_id) || (!app_state.model.online && !app_state.model.demo))
        return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < app_state.tasks.file_count && n < capacity; i++)
        if (app_state.tasks.files[i].task_id == task_id)
            out[n++] = app_state.tasks.files[i];
    return n;
}
}
