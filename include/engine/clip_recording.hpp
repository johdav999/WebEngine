#pragma once
#include <cstdint>
#include <string>

namespace engine {
inline constexpr std::uint32_t ClipRecordingWidth=1280;
inline constexpr std::uint32_t ClipRecordingHeight=720;
inline constexpr std::uint32_t ClipRecordingFramesPerSecond=30;
inline constexpr double ClipRecordingMaxSeconds=120;

enum class ClipRecordingState { Idle, Recording, Finalizing, Saved, Failed, Cancelled };
struct ClipRecordingStatus {
    ClipRecordingState state=ClipRecordingState::Idle;
    double elapsedSeconds=0;
    std::uint64_t droppedVideoFrames=0;
    std::string error;
};
}
