#pragma once
// One bounded, UI-owned preview allocation. Never reserve a full RGB565
// frame in internal static RAM; keep the address stable until app shutdown
// because LVGL can still reference it until the next page render.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rio_app_detail {
class PreviewPixels {
public:
    static constexpr std::size_t capacity = 160 * 160 * 2;
    using Allocate = void* (*)(std::size_t);
    using Release = void (*)(void*);
    PreviewPixels() = default;
    ~PreviewPixels() { if (pixels_) release_(pixels_); }
    PreviewPixels(const PreviewPixels&) = delete;
    PreviewPixels& operator=(const PreviewPixels&) = delete;

    bool copy(const uint8_t* bytes, std::size_t size, Allocate allocate, Release release) {
        if (!bytes || !size || size > capacity)
            return false;
        if (!pixels_) {
            if (!allocate || !release)
                return false;
            pixels_ = static_cast<uint8_t*>(allocate(capacity));
            if (!pixels_)
                return false;
            release_ = release;
        }
        std::memcpy(pixels_, bytes, size);
        std::memset(pixels_ + size, 0, capacity - size);
        return true;
    }
    void clear() {
        if (pixels_)
            std::memset(pixels_, 0, capacity);
    }
    const uint8_t* data() const { return pixels_; }

private:
    uint8_t* pixels_ = nullptr;
    Release release_ = nullptr;
};
} // namespace rio_app_detail
