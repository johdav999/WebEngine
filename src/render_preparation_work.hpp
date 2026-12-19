#pragma once
#include "engine/render_preparation.hpp"
#include "engine/scene.hpp"

namespace engine {
// Portable snapshot and progress shared between a host and its current backend.
// No scene, camera, or host pointers survive collection.
class RenderPreparationWork {
public:
    static constexpr std::size_t maxDraws = 40960;

    RenderPreparationWork(const Scene& scene, RenderPreparationOptions options)
        : identity_(scene.runtimeIdentity()), options_(options) {
        options_.budget.validate();
        draws_ = scene.collect().meshes;
        if (draws_.size() > maxDraws) throw std::invalid_argument("Render preparation draw budget exceeded");
        progress_.stage = RenderPreparationStage::CpuReady;
        progress_.totalDraws = draws_.size();
    }

    const RenderPreparationProgress& progress() const { return progress_; }
    bool terminal() const {
        return progress_.stage == RenderPreparationStage::FirstFrame ||
            progress_.stage == RenderPreparationStage::Cancelled ||
            progress_.stage == RenderPreparationStage::Failed;
    }
    void cancel() {
        if (!terminal()) finish(RenderPreparationStage::Cancelled);
    }
    void fail(std::string error) {
        if (terminal()) return;
        progress_.error = std::move(error);
        finish(RenderPreparationStage::Failed);
    }
    void restart() {
        if (terminal()) return;
        ++epoch_;
        progress_.preparedDraws = 0;
        progress_.stage = RenderPreparationStage::CpuReady;
    }
    std::uint64_t epoch() const { return epoch_; }
    void attach(const std::shared_ptr<const int>& device) {
        if (device_ && device_ != device) restart();
        device_ = device;
    }
    bool matches(const Scene& scene) const { return scene.runtimeIdentity() == identity_; }
    void gpuComplete(std::uint64_t epoch) {
        if (epoch == epoch_ && progress_.stage == RenderPreparationStage::WaitingForGpu)
            progress_.stage = RenderPreparationStage::GpuReady;
    }
    void presented(const Scene& scene) {
        if (progress_.stage == RenderPreparationStage::GpuReady && matches(scene))
            finish(RenderPreparationStage::FirstFrame);
    }

    // prepare(draw) returns admitted upload bytes. Failed/cancelled requests
    // never publish a scene. Returns true once so the backend can insert a fence.
    template<class Clock, class Prepare>
    bool advance(Clock now, Prepare prepare) {
        if (progress_.stage != RenderPreparationStage::CpuReady &&
            progress_.stage != RenderPreparationStage::Preparing) return false;
        progress_.stage = RenderPreparationStage::Preparing;
        const auto started = now();
        const auto limits = options_.budget;
        std::uint64_t bytes = 0, count = 0;
        while (progress_.preparedDraws < draws_.size()) {
            if (count && ((limits.maxBytes && bytes >= limits.maxBytes) ||
                          (limits.maxResources && count >= limits.maxResources) ||
                          (limits.maxMilliseconds && now() - started >= limits.maxMilliseconds))) return false;
            bytes += prepare(draws_[progress_.preparedDraws]);
            ++progress_.preparedDraws;
            ++count;
        }
        progress_.stage = RenderPreparationStage::WaitingForGpu;
        return true;
    }

private:
    void finish(RenderPreparationStage stage) {
        ++epoch_;
        progress_.stage = stage;
        std::vector<MeshDraw>().swap(draws_);
    }

    std::uint64_t identity_, epoch_ = 1;
    std::shared_ptr<const int> device_;
    RenderPreparationOptions options_;
    RenderPreparationProgress progress_;
    std::vector<MeshDraw> draws_;
};
}
