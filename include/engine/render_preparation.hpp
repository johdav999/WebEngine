#pragma once
#include "engine/upload_budget.hpp"
#include <cstddef>
#include <memory>
#include <string>
#include <utility>

namespace engine {
class Scene;
class RenderPreparationWork;

enum class RenderPreparationStage {
    Idle, CpuReady, Preparing, WaitingForGpu, GpuReady, FirstFrame, Cancelled, Failed
};

struct RenderPreparationOptions {
    // Work on this request occurs after the active scene's submission work.
    // The byte and time limits are soft for one indivisible draw's resources.
    UploadBudget budget{8 * 1024 * 1024, 8, 2};
};

struct RenderPreparationProgress {
    RenderPreparationStage stage = RenderPreparationStage::Idle;
    std::size_t preparedDraws = 0, totalDraws = 0;
    std::string error;
};

// Owner-thread ticket. The renderer holds one live request. Explicit
// cancellation releases its snapshot and never changes the active scene.
class RenderPreparation {
public:
    RenderPreparation() = default;
    RenderPreparationProgress progress() const;
    void cancel();

private:
    friend class DesktopHost;
    friend class Renderer;
    explicit RenderPreparation(std::shared_ptr<RenderPreparationWork> work) : work_(std::move(work)) {}
    std::shared_ptr<RenderPreparationWork> work_;
};
}
