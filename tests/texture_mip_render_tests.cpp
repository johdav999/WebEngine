#include "engine/mesh_component.hpp"
#include "engine/render_view.hpp"
#include "engine/scene.hpp"
#include <iostream>
#ifdef __EMSCRIPTEN__
#include "engine/renderer.hpp"
#include <emscripten.h>
#else
#include "engine/desktop.hpp"
#endif

using namespace engine;
namespace {
constexpr std::uint32_t extent=384;

std::vector<std::uint8_t> solidMip(std::uint32_t edge,std::array<std::uint8_t,4> color) {
    std::vector<std::uint8_t> pixels(edge*edge*4);
    for(std::size_t i=0;i<pixels.size();i+=4)
        std::copy(color.begin(),color.end(),pixels.begin()+i);
    return pixels;
}

RenderQuality fixtureQuality() {
    RenderQuality quality;
    quality.textureMipResidency={true,64,1,1024*1024};
    quality.resolution.maxPixelRatio=1;
    return quality;
}

struct Fixture {
    std::unique_ptr<Scene> scene=std::make_unique<Scene>("Texture mip residency");
    CameraComponent* camera=nullptr;
    Fixture() {
        camera=&scene->spawn<Actor>().addComponent<CameraComponent>("Camera");
        camera->transform.position={0,0,5};
        camera->lookAt({});
        setNear(false);

        auto texture=std::make_shared<Texture>();
        texture->width=texture->height=256;
        texture->pixels=solidMip(256,{0,255,0,255});
        for(auto& tail:texture->cookedMipTails) {
            for(std::uint32_t edge=128;edge;edge/=2) {
                const auto color=edge==128?std::array<std::uint8_t,4>{0,0,255,255}:std::array<std::uint8_t,4>{255,0,0,255};
                tail.push_back({edge,edge,solidMip(edge,color)});
            }
        }
        auto material=std::make_shared<Material>();
        material->shader=MaterialShader::Unlit;
        material->doubleSided=true;
        material->baseColorTexture=texture;
        auto quad=std::make_shared<Mesh>();
        quad->vertices={{{-1,-1,0},{0,0,1},{0,1}},{{1,-1,0},{0,0,1},{1,1}},
                        {{1,1,0},{0,0,1},{1,0}},{{-1,1,0},{0,0,1},{0,0}}};
        quad->indices={0,1,2,0,2,3};
        quad->parts={{0,6,0}};
        quad->materials={material};
        auto& draw=scene->spawn<Actor>().addComponent<MeshComponent>("Mip color chart",quad);
        draw.color={1,1,1};
    }
    void setNear(bool near) {camera->setOrthographic(near?2.25f:32.f,0.1f,10);}
};

#ifdef __EMSCRIPTEN__
std::unique_ptr<Fixture> fixture;
std::unique_ptr<Renderer> renderer;
EM_JS(void,reportError,(const char* reason),{window.mipError=UTF8ToString(reason);});
EM_JS(int,nearRequested,(),{return Boolean(window.mipNear);});
EM_JS(int,lossRequested,(),{const requested = window.mipLoss; window.mipLoss = false; return Boolean(requested);});
void tick() try {
    fixture->setNear(nearRequested());
    if(lossRequested()) renderer->simulateDeviceLoss();
    renderer->serviceRecovery();
    if(renderer->ready()) {
        renderer->resetMeasurements();
        renderer->render(0,16);
    }
} catch(const std::exception& error) {
    reportError(error.what());
    emscripten_cancel_main_loop();
}
#endif
}

#ifdef __EMSCRIPTEN__
int main() {
    fixture=std::make_unique<Fixture>();
    renderer=std::make_unique<Renderer>(*fixture->scene,*fixture->camera);
    RenderView view{fixture->camera};
    view.skyEnabled=view.fogEnabled=false;
    renderer->setViews({&view,1});
    renderer->setShadowsEnabled(false);
    renderer->setQuality(fixtureQuality());
    const bool gl=EM_ASM_INT({return new URLSearchParams(location.search).get("renderer")==="webgl2";});
    renderer->initialize(gl?RenderBackendPreference::WebGl2:RenderBackendPreference::WebGpu);
    emscripten_set_main_loop(tick,0,false);
}
#else
int main(int argc,char** argv) try {
    if(argc!=3) throw std::invalid_argument("Expected backend and evidence directory");
    const std::string backend=argv[1];
    const auto output=std::filesystem::absolute(argv[2]);
    DesktopSettings settings;
    settings.hidden=true;
    settings.allowGraphicsFaultInjection=true;
    settings.width=settings.height=extent;
    if(backend=="d3d12") settings.backend=DesktopBackend::Direct3D12;
    else if(backend=="dawn") settings.backend=DesktopBackend::Dawn;
    else throw std::invalid_argument("Unknown backend");
    settings.quality=fixtureQuality();

    Fixture fixture;
    DesktopHost host(settings);
    const auto scene=host.application().loadScene(std::move(fixture.scene));
    DesktopView view{fixture.camera->id()};
    view.skyEnabled=view.fogEnabled=false;
    host.setViews(scene,{&view,1});
    host.setShadowsEnabled(false);
    host.application().start(scene);
    const auto deadline=host.nowSeconds()+45;
    std::uint64_t sampledFrame=0;
    const auto step=[&] {
        if(host.nowSeconds()>deadline) throw std::runtime_error("Mip rendering timed out");
        host.application().setSuspended(false);
        if(!host.step()) throw std::runtime_error("Desktop host stopped");
        auto stats=host.diagnostics();
        if(!stats.error.empty()) throw std::runtime_error(stats.error);
        if(stats.ready && stats.backend!=settings.backend) throw std::runtime_error("Unexpected native renderer");
        if(stats.presentedFrames>sampledFrame) {
            sampledFrame=stats.presentedFrames;
            std::cout<<stats.performance<<'\n';
        }
    };
    const auto capture=[&](const char* name) {
        host.captureFrame(output/(backend+name+".ppm"));
        while(host.capturePending()) step();
        if(!host.captureError().empty()) throw std::runtime_error(host.captureError());
    };
    while(sampledFrame<6) step();
    const auto coarseTime=host.nowSeconds()+.35;
    while(host.nowSeconds()<coarseTime) step();
    capture("-coarse");
    fixture.setNear(true);
    const auto fineFrame=sampledFrame+8;
    while(sampledFrame<fineFrame) step();
    const auto fineTime=host.nowSeconds()+.35;
    while(host.nowSeconds()<fineTime) step();
    capture("-fine");
    fixture.setNear(false);
    if(!host.simulateGraphicsLoss()) throw std::runtime_error("Could not inject native device loss");
    const auto recoveredFrame=sampledFrame+6;
    while(sampledFrame<recoveredFrame) step();
    const auto recoveredTime=host.nowSeconds()+.35;
    while(host.nowSeconds()<recoveredTime) step();
    capture("-recovered");
    return 0;
} catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
#endif
