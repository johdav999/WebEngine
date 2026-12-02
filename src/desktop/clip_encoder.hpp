#pragma once

#include "clip_frame.hpp"
#include "engine/clip_recording.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>

namespace engine {
class DesktopAudioBackend;
class ClipAudioTap;

// Private Windows service. Video and controls belong to the host owner thread.
// The SDL mixer is the sole producer for the independent audio queue.
class ClipEncoder {
public:
    ClipEncoder(const std::filesystem::path& destination, bool audioEnabled);
    ~ClipEncoder();
    ClipEncoder(const ClipEncoder&) = delete;
    ClipEncoder& operator=(const ClipEncoder&) = delete;

    void connectAudio(DesktopAudioBackend& audio, std::chrono::steady_clock::time_point clipStart);
    bool submitVideo(ClipFrameView frame, double elapsedSeconds);
    void submitAudio(std::span<const float> stereo, double elapsedSeconds) noexcept;
    void stop(double elapsedSeconds);
    void cancel() noexcept;
    ClipRecordingStatus status() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The backend and attached encoder share this stable slot; either may be destroyed
// first. The audio thread never waits for attachment or runs encoder destruction.
class ClipAudioTap {
public:
    bool active() const noexcept { return active_.load(std::memory_order_acquire); }
    void attach(ClipEncoder& encoder, std::chrono::steady_clock::time_point clipStart);
    void detach(ClipEncoder& encoder) noexcept;
    void submit(std::span<const float> stereo, std::chrono::steady_clock::time_point at) noexcept;

private:
    std::mutex mutex_;
    std::atomic_bool active_{false};
    std::chrono::steady_clock::time_point start_;
    ClipEncoder* encoder_ = nullptr;
};
}
