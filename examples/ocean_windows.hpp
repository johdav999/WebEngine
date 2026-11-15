#pragma once
#include "ocean_gallery.hpp"
#include "water_gallery.hpp"
#include "engine/desktop.hpp"
#include <fstream>

namespace engine::ocean_example {
inline int runWindows(DesktopHost& host,const std::filesystem::path& smoke) {
    auto gallery=water_example::makeGallery();
    auto material=gallery.defaults;material.water.speed=1;material.water.spectralSurface=true;
    material.water.spectralFoamStrength=1;material.water.amplitude=0;material.water.rippleStrength=.07f;
    gallery.apply(material);
    auto& boat=lighting_example::object(*gallery.world,"Ocean wake source",Mesh::cube(),{},{.55f,.3f,1.1f},lighting_example::material({1,.65f,.06f}));
    boat.castsShadow=false;
    Surface ocean;bool wakes=true,wakeOnly=false;std::uint32_t cascades=3;double clockOffset=0;
    auto publish=[&](double time,bool exact) {
        const auto wake=movingWake(time);
        boat.enabled=wakes&&!wakeOnly;boat.transform.position=wake.position+Vec3{0,.2f,0};
        boat.transform.rotation.y=std::atan2(wake.direction.x,wake.direction.z);
        ocean.update(*gallery.water,time,wakes?std::span<const WaterInteraction>(&wake,1):std::span<const WaterInteraction>{},exact);
        host.setWaterTime(time);host.setWaterInteractions({});
    };
    const auto id=host.application().loadScene(std::move(gallery.scene));
    const DesktopView view{gallery.camera->id()};host.setViews(id,{&view,1});host.application().start(id);
    publish(0,true);
    auto foam=[&](bool visible){auto m=gallery.water->resolvedMaterial(0);m.water.spectralFoamStrength=visible?1.f:0.f;gallery.apply(m);};
    if(!smoke.empty()) {
        host.setPaused(true);std::filesystem::create_directories(smoke);
        std::ofstream report(smoke/"diagnostics.json");report<<"{\"cases\":[";bool first=true;
        auto capture=[&](const char* name) {
            const auto before=host.diagnostics().presentedFrames;const auto until=host.nowSeconds()+90;
            auto step=[&]{if(!host.step())throw std::runtime_error("Ocean capture closed");const auto info=host.diagnostics();
                if(!info.error.empty())throw std::runtime_error(info.error);if(host.nowSeconds()>until)throw std::runtime_error("Ocean capture timed out");return info;};
            DesktopDiagnostics info;do{info=step();}while(!info.ready||info.presentedFrames<before+3);
            host.captureFrame(smoke/(std::string(name)+".ppm"));do{info=step();}while(host.capturePending());
            if(!host.captureError().empty())throw std::runtime_error(host.captureError());
            if(!first)report<<',';first=false;
            report<<"{\"name\":\""<<name<<"\",\"time\":"<<ocean.frame->time()<<",\"revision\":"<<ocean.frame->revision()
                <<",\"maxFoam\":"<<ocean.maxFoam()<<",\"cascades\":"<<ocean.simulation.settings().cascadeCount
                <<",\"height\":"<<ocean.frame->sample({0,0}).displacement.y<<",\"effectiveMsaaSamples\":"<<info.effectiveMsaaSamples
                <<",\"width\":"<<info.width<<",\"heightPixels\":"<<info.height<<",\"renderState\":\"";
            for(char c:info.renderState){if(c=='\\'||c=='\"')report<<'\\';if(c=='\n')report<<"\\n";else if(c=='\r')report<<"\\r";else report<<c;}
            report<<"\"}";report.flush();
        };
        auto advance=[&](double from,double to) {
            for(int i=1;i<=int(std::round((to-from)*30));++i){const double t=from+double(i)/30;
                const auto wake=movingWake(t);ocean.simulation.update(t,wakes?std::span<const WaterInteraction>(&wake,1):std::span<const WaterInteraction>{});}
            publish(to,true);
        };
        auto reset=[&](std::uint32_t count,bool isolateWake=false){
            wakeOnly=isolateWake;
            ocean.reset(count,wakeOnly);
            auto m=gallery.water->resolvedMaterial(0);m.water.rippleStrength=wakeOnly?0.f:.07f;
            m.water.foamStrength=wakeOnly?0.f:gallery.defaults.water.foamStrength;gallery.apply(m);
            publish(0,true);
        };
        capture("spectral-t0");advance(0,1);capture("spectral-t1");publish(1,true);capture("paused");
        reset(1);advance(0,1);capture("one-cascade");
        reset(3);advance(0,1);foam(false);capture("foam-off");foam(true);
        reset(3,true);capture("wake-flat");advance(0,1);capture("wakes-only");wakes=false;advance(1,2);capture("wakes-after");
        wakes=true;reset(3);advance(0,1);gallery.underwater(true);capture("underwater");gallery.underwater(false);
        const auto normalWater=gallery.water->resolvedMaterial(0);
        auto shoreline=normalWater;
        auto mask=std::make_shared<Texture>(*normalWater.baseColorTexture);
        for(std::size_t y=0;y<mask->height;++y) for(std::size_t x=0;x<mask->width;++x) {
            if(x>mask->width/3 && x<2*mask->width/3) mask->pixels[(y*mask->width+x)*4+1]=255;
        }
        shoreline.baseColorTexture=std::move(mask);
        shoreline.water.foamMode=WaterFoamMode::ShorelineMask;
        shoreline.water.foamStrength=.65f;
        shoreline.water.refractionStrength=0;
        shoreline.water.planarReflectionStrength=0;
        gallery.apply(shoreline);
        capture("shoreline-mask");
        shoreline.water.foamStrength=0;
        gallery.apply(shoreline);
        capture("shoreline-mask-off");
        gallery.apply(normalWater);
        auto quality=host.quality();quality.msaaSamples=4;host.setQuality(quality);capture("msaa-four");
        host.setWindowSize(800,520);capture("resized");report<<"]}\n";return 0;
    }
    DesktopFiles files;
    host.gui().setFont(GuiFont::loadTrustedTrueType(files.readAsset("fonts/NotoSans-Regular.ttf",16*1024*1024),17));
    auto& panel=host.gui().root().add<Panel>();panel.setPosition({16,16});panel.setSize({300,392});panel.setPadding(12);panel.setLayout(VerticalLayout{6});
    panel.add<TextLabel>("SPECTRAL OCEAN").setSize({276,26});
    auto box=[&](const char* label,bool value,std::function<void(bool)> action)->Checkbox&{auto& item=panel.add<Checkbox>(label);item.setSize({276,30});item.setChecked(value);item.onChange(std::move(action));return item;};
    box("Animate ocean",true,[&](bool value){host.setPaused(!value);});
    box("Three wavelength cascades",true,[&](bool value){cascades=value?3:1;ocean.reset(cascades);});
    box("Persistent crest and wake foam",true,foam);
    box("Moving vessel wakes",true,[&](bool value){wakes=value;});
    box("Underwater camera",false,[&](bool value){gallery.underwater(value);});
    auto& msaa=box("Smooth edges (4x MSAA)",false,[&](bool value){auto quality=host.quality();quality.msaaSamples=value?4:1;host.setQuality(quality);});
    double lastSimulationTime=0;
    auto& resetButton=panel.add<Button>("Reset ocean history");resetButton.setSize({276,32});resetButton.onClick([&]{clockOffset=lastSimulationTime;ocean.reset(cascades);publish(0,true);});
    auto& quit=panel.add<Button>("Quit / Esc");quit.setSize({276,32});quit.onClick([&]{host.requestClose();});
    host.setEventHandler([&](const DesktopEvent& event){if(event.type==DesktopEventType::Control&&event.down&&!event.repeat&&!event.guiConsumed&&event.control==DesktopControl::Escape){host.requestClose();return true;}return false;});
    ApplicationFrameCallbacks callbacks;callbacks.present=[&](Scene&,const ApplicationFrame& frame){lastSimulationTime=frame.simulation.seconds;publish(std::max(0.0,lastSimulationTime-clockOffset),false);msaa.setEnabled(host.capabilities().msaa4x);};
    return host.run(callbacks);
}
}
