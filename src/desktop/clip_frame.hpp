#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

namespace engine {

// A composed top-down 8-bit window frame. The span is valid only in the callback.
struct ClipFrameView {
    std::span<const std::uint8_t> pixels;
    std::uint32_t width, height, rowPitch;
    bool bgra;
};

using ClipFrameCallback = std::function<void(ClipFrameView)>;
inline constexpr std::size_t clipReadbackSlots = 3;
inline constexpr std::uint64_t maxClipReadbackBytes = 64ull * 1024 * 1024;

inline void deliverClipFrame(ClipFrameCallback& callback, ClipFrameView frame) noexcept {
    try {
        callback(frame);
    } catch (...) {
        // A capture consumer cannot invalidate the submitted render frame.
    }
}

}
