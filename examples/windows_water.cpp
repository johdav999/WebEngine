#include "water_gallery.hpp"
#include "waterfall_gallery.hpp"
#include "volumetric_water_fixture.hpp"
#include "ocean_windows.hpp"
#include "water_body_gallery.hpp"
#include "engine/desktop.hpp"
#include <iostream>
using namespace engine;

static int runWaterfall(DesktopHost& host,const std::filesystem::path& capture,float height,bool side,
                        WaterfallProfile profile) {
    auto scene=std::make_unique<Scene>("Waterfall");
    scene->ambient={.16f,.19f,.22f};
    scene->environmentIntensity=0;
    scene->setSky(SkyBackground{});
    scene->adoptChild(waterfall_example::makeGallery(height,profile));
    auto& camera=scene->addChild<CameraComponent>("Camera");
    camera.setPerspective(pi/3,.1f,100);
    OrbitController orbit(camera);
    orbit.restore(waterfall_example::cameraView(height,side));
    orbit.orbit(0,0);
    const auto id=host.application().loadScene(std::move(scene));
    const DesktopView view{camera.id()};
    host.setViews(id,{&view,1});
    host.application().start(id);
    if(capture.empty()) {
        host.setEventHandler([&](const DesktopEvent& event) {
            if(event.type!=DesktopEventType::Control||!event.down||event.guiConsumed) return false;
            switch(event.control) {
                case DesktopControl::Left: orbit.orbit(12,0);break;
                case DesktopControl::Right: orbit.orbit(-12,0);break;
                case DesktopControl::Up: orbit.orbit(0,8);break;
                case DesktopControl::Down: orbit.orbit(0,-8);break;
                case DesktopControl::Space:
                    if(!event.repeat) host.setPaused(host.application().state()!=ApplicationState::Paused);
                    break;
                case DesktopControl::Escape: host.requestClose();break;
                default: return false;
            }
            return true;
        });
        const auto result=host.run();
        host.setEventHandler({});
        return result;
    }

    // Warm up the live emitters and capture one complete frame at a repeatable time.
    const double deadline=host.nowSeconds()+90;
    double stamp=0,simulation=0;
    ApplicationFrameCallbacks callbacks;
    callbacks.present=[&](Scene&,const ApplicationFrame& frame){simulation=frame.simulation.seconds;};
    auto step=[&] {
        if(!host.step(callbacks,stamp)) throw std::runtime_error("Waterfall gallery closed during capture");
        stamp+=1.0/30;
        if(host.nowSeconds()>deadline) throw std::runtime_error("Waterfall capture timed out");
    };
    while(simulation<1) step();
    host.setPaused(true);
    host.captureFrame(capture);
    do {step();} while(host.capturePending());
    if(!host.captureError().empty()) throw std::runtime_error(host.captureError());
    return 0;
}

static int captureVolumetricWater(DesktopHost& host,const std::filesystem::path& directory) {
    using namespace volumetric_water_example;
    std::filesystem::create_directories(directory);
    auto scene=std::make_unique<Scene>("Volumetric water acceptance");
    auto& world=*scene;
    auto& camera=world.addChild<CameraComponent>("Camera");
    auto* root=&world.spawn("Fixture");
    configure(world,*root,camera,BedClear,false);
    const auto id=host.application().loadScene(std::move(scene));
    const DesktopView view{camera.id()};
    host.setViews(id,{&view,1});
    host.application().start(id);
    host.setPaused(true);
    for(int profile=0;profile<3;++profile) {
        auto quality=host.quality();
        quality.msaaSamples=profile==2?4:1;
        host.setQuality(quality);
        for(int mode=0;mode<Count;++mode) {
            root->destroy();
            world.flushPendingDestroy();
            root=&world.spawn("Fixture");
            configure(world,*root,camera,static_cast<Case>(mode),profile==1);
            const auto until=host.nowSeconds()+60;
            const auto firstFrame=host.diagnostics().presentedFrames;
            auto step=[&]{
                if(!host.step())throw std::runtime_error("Water fixture closed during capture");
                const auto info=host.diagnostics();
                if(!info.error.empty())throw std::runtime_error(info.error);
                if(host.nowSeconds()>until)throw std::runtime_error("Volumetric water fixture timed out");
                return info;
            };
            DesktopDiagnostics info;
            do {info=step();} while(!info.ready||info.presentedFrames<firstFrame+3);
            host.captureFrame(directory/(std::to_string(profile)+"-"+std::to_string(mode)+".ppm"));
            do {info=step();} while(host.capturePending());
            if(!host.captureError().empty())throw std::runtime_error(host.captureError());
            if(mode==Count-1)std::cout<<info.renderState<<'\n';
        }
    }
    return 0;
}

int main(int argc,char** argv){try{
    DesktopSettings settings;settings.title="WebEngine | Water";settings.quality.post.enabled=true;std::filesystem::path capture,volumetricSmoke,oceanSmoke;bool ocean=false,waterfall=false,joinedWater=false;
    float dropHeight=waterfall_example::standardDrop;
    WaterfallProfile profile=WaterfallProfile::Curtain;
    bool side=false;
    for(int i=1;i<argc;i++){const std::string key=argv[i];if(key=="--backend"&&i+1<argc){const std::string value=argv[++i];if(value=="d3d12")settings.backend=DesktopBackend::Direct3D12;else if(value=="dawn")settings.backend=DesktopBackend::Dawn;else throw std::invalid_argument("Backend must be dawn or d3d12");}
        else if(key=="--capture"&&i+1<argc){capture=argv[++i];settings.hidden=true;}
        else if(key=="--volumetric-smoke"&&i+1<argc){volumetricSmoke=argv[++i];settings.hidden=true;}
        else if(key=="--ocean"){ocean=true;settings.title="WebEngine | Spectral ocean";}
        else if(key=="--joined-water"){joinedWater=true;settings.title="WebEngine | Joined water bodies";}
        else if(key=="--waterfall"){waterfall=true;settings.title="WebEngine | Waterfall | Arrow keys orbit, Space pauses";}
        else if(key=="--spillway"){waterfall=true;profile=WaterfallProfile::ClearSpillway;}
        else if(key=="--drop"&&i+1<argc){
            const std::string value=argv[++i];
            if(value=="short") dropHeight=waterfall_example::shortDrop;
            else if(value=="tall") dropHeight=waterfall_example::tallDrop;
            else if(value=="standard") dropHeight=waterfall_example::standardDrop;
            else throw std::invalid_argument("Waterfall drop must be short, standard or tall");
        }
        else if(key=="--view"&&i+1<argc){
            const std::string value=argv[++i];
            if(value!="front"&&value!="side") throw std::invalid_argument("Waterfall view must be front or side");
            side=value=="side";
        }
        else if(key=="--ocean-smoke"&&i+1<argc){ocean=true;oceanSmoke=argv[++i];settings.hidden=true;}
        else{std::cout<<"webengine_water_windows [--backend dawn|d3d12] [--capture image.ppm] [--joined-water] [--waterfall|--spillway [--drop short|standard|tall] [--view front|side]] [--volumetric-smoke output-directory] [--ocean] [--ocean-smoke output-directory]\n";return key=="--help"?0:1;}}
    if(waterfall){DesktopHost host(settings);return runWaterfall(host,capture,dropHeight,side,profile);}
    if(ocean){if(!oceanSmoke.empty()){settings.quality.post.enabled=false;settings.width=640;settings.height=480;}DesktopHost host(settings);return ocean_example::runWindows(host,oceanSmoke);}
    if(!volumetricSmoke.empty()){
        settings.quality.post.enabled=false;
        settings.width=640;settings.height=480;
        DesktopHost host(settings);
        return captureVolumetricWater(host,volumetricSmoke);
    }
    DesktopFiles files;DesktopHost host(settings);auto g=water_example::makeGallery();auto m=g.defaults;m.water.speed=1;g.apply(m);
    std::optional<water_body_example::Runtime> joined;
    if(joinedWater)joined.emplace();
    auto& boat=lighting_example::object(*g.world,"Moving wake",Mesh::cube(),{},{.5f,.2f,.8f},lighting_example::material({1,.65f,.06f}));boat.castsShadow=false;
    const auto id=host.application().loadScene(std::move(g.scene));const DesktopView view{g.camera->id()};host.setViews(id,{&view,1});host.application().start(id);
    host.gui().setFont(GuiFont::loadTrustedTrueType(files.readAsset("fonts/NotoSans-Regular.ttf",16*1024*1024),17));
    auto& panel=host.gui().root().add<Panel>();panel.setPosition({16,16});panel.setSize({310,674});panel.setPadding(12);panel.setLayout(VerticalLayout{5});
    panel.add<TextLabel>("WATER AND REFLECTIONS").setSize({286,24});
    auto box=[&](const char* label,bool value,std::function<void(bool)> action)->Checkbox&{auto& item=panel.add<Checkbox>(label);item.setSize({286,30});item.setChecked(value);item.onChange(std::move(action));return item;};
    auto slider=[&](const char* label,float lo,float hi,float value,std::function<void(float)> action){panel.add<TextLabel>(label).setSize({286,24});auto& item=panel.add<Slider>();item.setSize({286,28});item.setAccessibleName(label);item.setRange(lo,hi,.01f);item.setValue(value);item.onChange(std::move(action));};
    box("Animate water",true,[&](bool v){host.setPaused(!v);});
    slider("Wave height",0,.6f,.22f,[&](float v){auto material=g.current;material.water.amplitude=v;g.apply(material);});
    slider("Refraction",0,1,.85f,[&](float v){auto material=g.current;material.water.refractionStrength=v;g.apply(material);});
    slider("Shoreline foam width",.01f,2,.6f,[&](float v){auto material=g.current;material.water.foamWidth=v;g.apply(material);});
    box("Planar reflections",true,[&](bool v){auto material=g.current;material.water.planarReflectionStrength=v?1.f:0.f;g.apply(material);});
    box("Underwater camera",false,[&](bool v){g.underwater(v);});
    box("Underwater fog and absorption",true,[&](bool v){auto material=g.current;material.water.underwaterStrength=v?1.f:0.f;g.apply(material);});
    box("Underwater caustics",true,[&](bool v){auto material=g.current;material.water.causticsStrength=v?1.6f:0.f;g.apply(material);});
    bool interactions=true;box("Contact ripples and moving wake",true,[&](bool v){interactions=v;});
    box("Height fog",false,[&](bool v){g.world->setFog(v?std::optional<FogSettings>{FogSettings{}}:std::nullopt);});
    auto& hdr=box("HDR post-processing",true,[&](bool v){auto q=host.quality();q.post.enabled=v;host.setQuality(q);});
    auto& msaa=box("Smooth edges (4x MSAA)",false,[&](bool v){auto q=host.quality();q.msaaSamples=v?4:1;host.setQuality(q);});
    auto& quit=panel.add<Button>("Quit / Esc");quit.setSize({286,32});quit.onClick([&]{host.requestClose();});
    host.setEventHandler([&](const DesktopEvent& e){if(e.type==DesktopEventType::Control&&e.down&&!e.repeat&&!e.guiConsumed){if(e.control==DesktopControl::F11){host.setFullscreen(!host.fullscreen());return true;}if(e.control==DesktopControl::Escape){host.requestClose();return true;}}return false;});
    ApplicationFrameCallbacks callbacks;callbacks.present=[&](Scene&,const ApplicationFrame& frame){
        const auto time=frame.simulation.seconds;boat.transform.position={float(std::sin(time*.5)*4),.25f,1};boat.transform.rotation.y=std::cos(time*.5)>=0?pi/2:-pi/2;
        if(joined) {
            joined->update(*g.water,g.camera->worldPosition(),time);
            auto& p=boat.transform.position;
            if(const auto water=joined->field.sample({p.x,p.z},time))p.y=water->height+.25f;
        }
        if(interactions){WaterInteraction wake;wake.position=boat.transform.position;wake.position.y=0;wake.direction={std::cos(time*.5)>=0?1.f:-1.f,0,0};wake.startTime=time-.15;wake.wakeLength=5;wake.radius=.5f;wake.strength=.9f;
            WaterInteraction ring;ring.position={-1,0,3};ring.startTime=std::floor(time);ring.radius=.6f;const std::array values{wake,ring};host.setWaterInteractions(values);
        }else host.setWaterInteractions({});hdr.setEnabled(host.capabilities().hdrPostProcessing);msaa.setEnabled(host.capabilities().msaa4x);
    };
    if(capture.empty())return host.run(callbacks);host.setPaused(true);const auto deadline=host.nowSeconds()+120;bool queued=false;
    while(host.step(callbacks)){if(!host.diagnostics().error.empty())throw std::runtime_error(host.diagnostics().error);if(host.nowSeconds()>deadline)throw std::runtime_error("Water gallery capture timeout");
        if(host.diagnostics().presentedFrames>8&&!queued){host.captureFrame(capture);queued=true;}if(queued&&!host.capturePending()){if(!host.captureError().empty())throw std::runtime_error(host.captureError());host.requestClose();}}
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
