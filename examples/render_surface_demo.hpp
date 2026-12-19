#pragma once
#include "engine/gui.hpp"
#include "engine/gui_surface_input.hpp"
#include "engine/mesh_component.hpp"
#include "engine/render_view.hpp"
#include "engine/scene.hpp"
#include <cmath>
#include <vector>

namespace render_surface_demo {
using namespace engine;

enum class Mode { Live, Frozen, Refreshed, Resized, Removed, GuiLive, GuiFrozen, GuiRefreshed, GuiRemoved };

inline bool isGuiMode(Mode mode) { return mode>=Mode::GuiLive; }

class Gauge final : public Widget {
public:
    explicit Gauge(bool altitude) : altitude_(altitude) {
        setStretch(true,true);
        setAccessibleName(altitude ? "Toggle altitude display" : "Toggle speed display");
    }
    void setHigh(bool high) { high_=high; }
    bool high() const { return high_; }
protected:
    bool interactive() const override { return true; }
    bool focusable() const override { return true; }
    bool onActivate() override { high_=!high_;return true; }
    GuiPointerResult onPointer(const GuiPointerEvent& event) override {
        if(event.action==GuiPointer::Down) return GuiPointerResult::Capture;
        if(event.action==GuiPointer::Up&&event.inside) onActivate();
        return GuiPointerResult::Handled;
    }
    void onPaint(GuiPainter& painter) override {
        const auto size=painter.size();
        const auto top=altitude_ ? (high_ ? GuiColor{1,0,1,1} : GuiColor{0,1,1,1})
                                 : (high_ ? GuiColor{0,1,0,1} : GuiColor{1,0,0,1});
        const auto bottom=altitude_ ? GuiColor{1,1,1,1} : GuiColor{0,0,1,1};
        painter.fill({0,size.y*.18f,size.x,size.y*.22f},top);
        painter.fill({0,size.y*.80f,size.x,size.y*.2f},bottom);
        const auto barWidth=size.x*.8f;
        const auto barX=size.x*.1f;
        const float pulse=.5f+.5f*float(std::sin(painter.seconds()*3));
        painter.fill({barX,size.y*.65f,barWidth,6},{.10f,.13f,.16f,1});
        painter.fill({barX,size.y*.65f,barWidth*((high_ ? .60f : .25f)+.10f*pulse),6},top);
    }
private:
    bool altitude_,high_=false;
};

class HudMarker final : public Widget {
public:
    HudMarker() { setStretch(true,true); }
protected:
    void onPaint(GuiPainter& painter) override {
        const auto size=painter.size();
        painter.fill({size.x*.5f-12,size.y*.12f-6,24,12},{1,1,1,1});
    }
};

class ClippedMarker final : public Widget {
public:
    ClippedMarker() {
        setSize({0,16});
        setStretch(true,false);
        setPosition({0,8});
    }
protected:
    void onPaint(GuiPainter& painter) override {
        const auto size=painter.size();
        painter.fill({0,-size.y,size.x,size.y*3},{1,1,1,1});
    }
};

class Monitor {
public:
    Monitor(Actor& root,CameraComponent& camera)
        : main_(camera),rear_(root.addChild<CameraComponent>("Rear camera")),
          screen_(panel(root,"Dashboard monitor",{0,0,0},{3.4f,1,2.2f},1)),
          feedback_(panel(root,"Monitor visible to rear camera",{12,0,1},{1,1,.6f},2)),
          upper_(panel(root,"Upper rear marker",{12,1,0},{10,1,2},2)),
          speedScreen_(panel(root,"Speed control board",{-1.25f,0,0},{2.1f,1,1.8f},1)),
          altitudeScreen_(panel(root,"Altitude control board",{1.25f,0,0},{2.1f,1,1.8f},1)),
          occluder_(panel(root,"Control board crossbar",{-1.25f,-.52f,.08f},{2.12f,1,.14f},1)),
          original_(std::make_shared<RenderSurface>(256,128)),
          resized_(std::make_shared<RenderSurface>(160,160)),
          speedTarget_(std::make_shared<RenderSurface>(256,160)),
          altitudeTarget_(std::make_shared<RenderSurface>(192,128)),
          speedGui_(std::make_shared<GuiSystem>()),altitudeGui_(std::make_shared<GuiSystem>()),
          speedGauge_(speedGui_->root().add<Gauge>(false)),altitudeGauge_(altitudeGui_->root().add<Gauge>(true)),
          speedText_(label(*speedGui_)),altitudeText_(label(*altitudeGui_)),input_(*root.scene()) {
        auto& lower=panel(root,"Lower rear marker",{12,-1,0},{10,1,2},2);
        lower.color={0,0,1};
        auto& bezel=panel(root,"Monitor bezel",{0,0,-.1f},{3.65f,1,2.45f},1);
        bezel.color={.075f,.085f,.10f};
        bezel_=&bezel;
        occluder_.color={};
        speedGauge_.add<ClippedMarker>();
        bindSurface(speedScreen_,speedTarget_);
        bindSurface(altitudeScreen_,altitudeTarget_);
        main_.transform={};
        main_.transform.position={0,0,5};
        main_.lookAt({});
        main_.setOrthographic(4,.1f,20);
        main_.setVisibilityMask(1);
        main_.setViewport({});
        rear_.transform.position={12,0,5};
        rear_.lookAt({12,0,0});
        rear_.setOrthographic(4,.1f,20);
        rear_.setVisibilityMask(2);
    }

    void setFont(const std::shared_ptr<GuiFont>& font) {
        if(font && speedGui_->font()!=font) {
            speedGui_->setFont(font);
            altitudeGui_->setFont(font);
        }
    }

    std::vector<RenderView> configure(Mode mode) {
        const bool guiMode=isGuiMode(mode);
        screen_.enabled=bezel_->enabled=!guiMode;
        speedScreen_.enabled=altitudeScreen_.enabled=occluder_.enabled=guiMode;
        if(mode==Mode::GuiLive||mode==Mode::GuiRefreshed) {
            const std::array bindings{GuiSurfaceBinding{speedScreen_.id(),speedTarget_,speedGui_},
                GuiSurfaceBinding{altitudeScreen_.id(),altitudeTarget_,altitudeGui_}};
            input_.setBindings(bindings);
        } else input_.setBindings({});
        RenderView main{&main_};
        main.skyEnabled=main.fogEnabled=false;
        if(guiMode) {
            const bool high=mode!=Mode::GuiLive;
            speedGauge_.setHigh(high);
            altitudeGauge_.setHigh(high);
            syncLabels();
            if(mode==Mode::GuiRemoved) return {main};
            return {main,guiView(speedTarget_,speedGui_,mode),guiView(altitudeTarget_,altitudeGui_,mode)};
        }
        upper_.color=mode==Mode::Live ? Vec3{1,0,0} : Vec3{0,1,0};
        const auto& target=mode==Mode::Resized ? resized_ : original_;
        bindSurface(screen_,target);
        bindSurface(feedback_,target);
        if(mode==Mode::Removed) return {main};
        RenderView rear{&rear_};
        rear.skyEnabled=rear.fogEnabled=false;
        rear.target=target;
        rear.refreshSurface=mode!=Mode::Frozen;
        return {main,rear};
    }

    bool pointer(GuiPointer action,std::int32_t id,Vec2 pixel,PixelViewport viewport) {
        const bool consumed=input_.pointer(action,id,pixel,main_,viewport);
        if(consumed&&action==GuiPointer::Up) syncLabels();
        return consumed;
    }

    void cancelInput() { input_.cancel(); }
    bool speedHigh() const { return speedGauge_.high(); }

private:
    void syncLabels() {
        speedText_.setText(speedGauge_.high() ? "SPEED  84 m/s" : "SPEED  26 m/s");
        altitudeText_.setText(altitudeGauge_.high() ? "ALT   480 m" : "ALT   120 m");
    }
    static TextLabel& label(GuiSystem& gui) {
        auto& text=gui.root().add<TextLabel>();
        text.setSize({156,28});
        text.setAnchor(GuiAnchor::Center);
        text.setPosition({0,5});
        text.style.foreground=GuiColor{1,1,1,1};
        return text;
    }

    static RenderView guiView(const RenderSurfaceHandle& target,const std::shared_ptr<GuiSystem>& gui,Mode mode) {
        RenderView view;
        view.clearColor=std::array<float,4>{.02f,.025f,.03f,1};
        view.target=target;
        view.refreshSurface=mode!=Mode::GuiFrozen;
        view.surfaceGui=gui;
        return view;
    }

    static void bindSurface(MeshComponent& screen,const RenderSurfaceHandle& target) {
        MaterialInstance material;
        material.shader=MaterialShader::Unlit;
        material.baseColorSurface=target;
        material.baseColorTexture=fallback();
        screen.setMaterial(0,material);
    }

    static MeshComponent& panel(Actor& root,const char* name,Vec3 position,Vec3 scale,std::uint32_t mask) {
        auto& panel=root.addChild<MeshComponent>(name,Mesh::plane());
        panel.transform.position=position;
        panel.transform.rotation.x=pi/2;
        panel.transform.scale=scale;
        panel.visibilityMask=mask;
        panel.color={1,1,1};
        MaterialInstance material;
        material.shader=MaterialShader::Unlit;
        panel.setMaterial(0,material);
        return panel;
    }

    static std::shared_ptr<const Texture> fallback() {
        static const auto image=[] {
            auto value=std::make_shared<Texture>();
            value->width=value->height=1;
            value->wrapU=value->wrapV=TextureWrap::Clamp;
            value->pixels={255,255,0,255};
            return value;
        }();
        return image;
    }

    CameraComponent& main_;
    CameraComponent& rear_;
    MeshComponent& screen_;
    MeshComponent& feedback_;
    MeshComponent& upper_;
    MeshComponent& speedScreen_;
    MeshComponent& altitudeScreen_;
    MeshComponent& occluder_;
    MeshComponent* bezel_=nullptr;
    RenderSurfaceHandle original_,resized_,speedTarget_,altitudeTarget_;
    std::shared_ptr<GuiSystem> speedGui_,altitudeGui_;
    Gauge& speedGauge_;
    Gauge& altitudeGauge_;
    TextLabel& speedText_;
    TextLabel& altitudeText_;
    GuiSurfaceInput input_;
};
} // namespace render_surface_demo
