#pragma once
#include "clip_frame.hpp"
#include "engine/desktop.hpp"
#include "sdl_display.hpp"

namespace engine {
inline DesktopSize desktopLogicalSize(SDL_Window& window) {
    int w=0,h=0,pw=0,ph=0;SDL_GetWindowSize(&window,&w,&h);SDL_GetWindowSizeInPixels(&window,&pw,&ph);
    const auto scale=desktopCoordinateScale(window);
    return {float(w)/scale,float(h)/scale,w>0?float(pw)/w*scale:1};
}
// Store camera IDs across scene and graphics recovery. GUI sources and targets
// have shared ownership and can be copied directly into the stored plan.
inline std::vector<DesktopView> storeDesktopViews(Scene* scene,std::span<const RenderView> views) {
    std::vector<DesktopView> result;
    result.reserve(views.size());
    for(const auto& view:views) {
        if(!scene || (view.camera && view.camera->scene()!=scene))
            throw std::invalid_argument("Desktop view must belong to its scene");
        const auto camera=view.camera ? view.camera->id() : ComponentId{};
        result.push_back({camera,view.clearColor,view.skyEnabled,view.fogEnabled,
                          view.target,view.refreshSurface,view.surfaceGui});
    }
    return result;
}
inline std::vector<RenderView> resolveDesktopViews(Scene& scene,std::span<const DesktopView> views,bool strict) {
    std::vector<RenderView> result;
    result.reserve(views.size());
    for(const auto& view:views) {
        auto* camera=view.camera ? dynamic_cast<CameraComponent*>(scene.findComponent(view.camera)) : nullptr;
        if(view.surfaceGui && view.camera)
            throw std::invalid_argument("Desktop GUI surface cannot have a camera handle");
        if(!view.surfaceGui && !camera) {
            if(strict)throw std::invalid_argument("Desktop view has a stale or foreign camera");
            continue;
        }
        result.push_back({camera,view.clearColor,view.skyEnabled,view.fogEnabled,
                          view.target,view.refreshSurface,view.surfaceGui});
    }
    return result;
}

// Private owner-thread graphics boundary. Window/GUI outlive the implementation.
// bind(nullptr) releases every scene/view borrow before scene shutdown.
class DesktopGraphics {
public:
    virtual ~DesktopGraphics()=default;
    virtual void bind(Scene*,std::span<const RenderView>)=0;
    virtual void setViews(std::span<const RenderView>)=0;
    virtual void service()=0;
    virtual void render(double seconds,double intervalMs)=0;
    virtual void setRenderPreparation(std::shared_ptr<RenderPreparationWork>) {}
    virtual void setWaterTime(double) {} // Host simulation clock, independent of GUI presentation.
    virtual void setQuality(const RenderQuality&)=0;
    virtual const RenderCapabilities& capabilities() const=0;
    virtual void setShadows(bool)=0;
    virtual void setWaterInteractions(const WaterInteractions&)=0;
    virtual DesktopDiagnostics diagnostics() const=0;
    virtual std::string gpuProfileTrace() const {return "{\"traceEvents\":[]}";}
    virtual void retry()=0;
    virtual bool simulateLoss()=0;
    virtual void capture(const std::filesystem::path&)=0;
    virtual bool capturePending() const=0;
    virtual std::string captureError() const=0;
    // Reserves one post-GUI frame asynchronously. A full ring drops the request.
    virtual bool requestClipFrame(ClipFrameCallback) {return false;}
    virtual void cancelClipFrames() {}
    virtual DesktopBackend backend() const {return DesktopBackend::Dawn;}
    virtual bool simulateFailure() {return false;}
};
using DesktopGraphicsFactory=std::function<std::unique_ptr<DesktopGraphics>(DesktopBackend,const RenderQuality&)>;
// Only a lost device enters reacquisition. Invalid content/user exceptions retain
// their normal failure paths rather than becoming recovery/fallback signals.
class DesktopDeviceLost : public std::runtime_error {public:using std::runtime_error::runtime_error;};
std::unique_ptr<DesktopGraphics> makeRecoveringD3D12Graphics(DesktopGraphicsFactory,const RenderQuality&,std::function<double()> clock={});
// Private injectable composition seam for bounded fallback/lifetime tests.
std::unique_ptr<DesktopGraphics> makeFallbackGraphics(std::vector<DesktopBackend>,DesktopGraphicsFactory,const RenderQuality&);
std::unique_ptr<DesktopGraphics> makeDesktopGraphics(DesktopBackend,SDL_Window&,GuiSystem&,const RenderQuality&);
std::unique_ptr<DesktopGraphics> makeDawnGraphics(SDL_Window&,GuiSystem&,const RenderQuality&,DesktopBackend=DesktopBackend::Dawn);
std::unique_ptr<DesktopGraphics> makeD3D12Graphics(SDL_Window&,GuiSystem&,const RenderQuality&);
}
