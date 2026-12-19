#pragma once

#include "engine/gui.hpp"
#include "engine/selection.hpp"

namespace engine {

struct GuiSurfaceBinding {
    ComponentId mesh;
    RenderSurfaceHandle surface;
    std::shared_ptr<GuiSystem> gui;
    std::uint32_t materialSlot=0;
};

// Optional owner-thread input router for a single scene and one primary pointer.
// The scene must outlive the router. Update bindings at idle boundaries with
// the associated view plan, and cancel before disposing the input owner.
class GuiSurfaceInput {
public:
    static constexpr std::size_t maxBindings=64;

    explicit GuiSurfaceInput(Scene& scene,std::uint32_t occluderMask=~0u)
        :scene_(scene),occluderMask_(occluderMask) {}
    GuiSurfaceInput(const GuiSurfaceInput&)=delete;
    GuiSurfaceInput& operator=(const GuiSurfaceInput&)=delete;

    void setBindings(std::span<const GuiSurfaceBinding> bindings);
    // Coordinates and viewport are in the same window pixel space. Route after
    // window GUI arbitration and before gameplay handling. Cancel is per ID.
    bool pointer(GuiPointer action,std::int32_t id,Vec2 pixel,const CameraComponent& camera,
        PixelViewport viewport,bool extendSelection=false);
    bool wheel(Vec2 pixel,Vec2 delta,const CameraComponent& camera,PixelViewport viewport);
    bool cancel(); // All pointers, including focus/scene loss.
    void synchronize(); // Revalidate capture and hover after scene edits.
    bool capturesPointer() const;

private:
    struct Hit { const GuiSurfaceBinding* binding; Vec2 position; };
    const GuiSurfaceBinding* binding(ComponentId mesh) const;
    std::optional<Material> material(const GuiSurfaceBinding& binding) const;
    std::optional<Hit> pick(Vec2,const CameraComponent&,PixelViewport);
    void clearHover();
    bool clearCapture();
    void revalidate();

    Scene& scene_;
    const std::uint32_t occluderMask_;
    std::vector<GuiSurfaceBinding> bindings_;
    ComponentId hover_,capture_;
    std::int32_t hoverId_=0,captureId_=0;
    bool dispatching_=false;
};

} // namespace engine
