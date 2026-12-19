#include "engine/actor.hpp"
#include "engine/runtime_mesh.hpp"
#include "engine/scene.hpp"
#include <array>
#include <iostream>
#ifdef __EMSCRIPTEN__
#include "engine/renderer.hpp"
#include <emscripten.h>
#else
#include "engine/desktop.hpp"
#endif

namespace {
using namespace engine;
constexpr std::uint32_t extent=256;
struct Fixture {
    std::unique_ptr<Scene> scene=std::make_unique<Scene>("Runtime mesh edits");
    CameraComponent* camera;
    CameraComponent* rightCamera;
    RuntimeMeshComponent* editable;
    unsigned stage=0;
    Fixture() {
        camera=&scene->spawn("Camera").addComponent<CameraComponent>("Camera");
        camera->transform.position={0,0,4};
        camera->lookAt({});
        camera->setOrthographic(2,.1f,10);
        rightCamera=&scene->spawn("Second camera").addComponent<CameraComponent>("Second camera");
        rightCamera->transform.position={4,0,4};rightCamera->setOrthographic(2,.1f,10);
        Mesh mesh;
        const auto triangle=[&](float x) {
            mesh.vertices.push_back({{x-.16f,-.15f,0},{0,0,1},{0,0}});
            mesh.vertices.push_back({{x+.16f,-.15f,0},{0,0,1},{1,0}});
            mesh.vertices.push_back({{x,.16f,0},{0,0,1},{.5f,1}});
        };
        triangle(-.55f);
        triangle(.55f);
        mesh.indices={0,1,2,3,4,5};
        auto material=std::make_shared<Material>();
        material->shader=MaterialShader::Unlit;
        material->doubleSided=true;
        mesh.materials={material};
        auto& current=scene->spawn("Edited row");
        current.transform.position.y=.35f;
        editable=&current.addComponent<RuntimeMeshComponent>("Editable",mesh);
        editable->color={1,0,0};
        auto& original=scene->spawn("Held original");
        original.transform.position.y=-.35f;
        original.addComponent<MeshComponent>("Original",editable->mesh).color={0,1,0};
    }
    void advance() {
        if(stage==0) {
            std::array<Vertex,3> moved;
            std::copy_n(editable->mesh->vertices.begin(),3,moved.begin());
            for(auto& vertex:moved)vertex.position.x+=.55f;
            editable->updateGeometry({.vertices=moved});
        }else if(stage==1) {
            const std::array<std::uint32_t,3> indices{0,1,2};
            editable->updateGeometry({.firstIndex=3,.indices=indices});
        }else if(stage==2) {
            camera->setViewport({0,0,.5f,1});
            rightCamera->setViewport({.5f,0,.5f,1});
            PostProcessVolume dark;
            dark.minimum={3,-1,3};dark.maximum={5,1,5};dark.exposure=-2.f;
            editable->scene()->setPostProcessVolumes({dark});
        }else if(stage==3) {
            rightCamera->transform.position.x=0;
        }else if(stage==4) {
            editable->scene()->setPostProcessVolumes({});
        }
        ++stage;
    }
    std::array<RenderView,2> postViews() const {
        const std::array<float,4> gray{.3f,.3f,.3f,1};
        if(stage>=5)return {RenderView{camera,std::array{.02f,.02f,.02f,1.f},false,false},
                            RenderView{rightCamera,std::array{.9f,.9f,.9f,1.f},false,false}};
        return {RenderView{camera,gray,false,false},RenderView{rightCamera,gray,false,false}};
    }
};
RenderQuality postFixtureQuality(unsigned stage) {
    RenderQuality quality;
    quality.post.enabled=true;
    quality.post.bloomStrength=0;
    if(stage>=6)quality.post.localExposure={1,95,2,0};
    return quality;
}

#ifdef __EMSCRIPTEN__
std::unique_ptr<Fixture> fixture;
std::unique_ptr<Renderer> renderer;
EM_JS(unsigned,requestedStage,(),{return window.meshRequestedStage||0;});
EM_JS(void,reportStage,(unsigned stage),{window.meshRenderedStage=stage;});
EM_JS(void,reportError,(const char* reason),{window.meshError=UTF8ToString(reason);});
void tick() try {
    renderer->serviceRecovery();
    if(!renderer->ready())return;
    if(fixture->stage<requestedStage()) {
        fixture->advance();
        if(fixture->stage==3||fixture->stage>=5) {
            renderer->setQuality(postFixtureQuality(fixture->stage));
            renderer->setViews(fixture->postViews());
        }
    }
    renderer->render(0,16);
    reportStage(fixture->stage);
}catch(const std::exception& error) {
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
    const bool gl=EM_ASM_INT({return new URLSearchParams(location.search).get("renderer")==="webgl2";});
    renderer->initialize(gl?RenderBackendPreference::WebGl2:RenderBackendPreference::WebGpu);
    emscripten_set_main_loop(tick,0,false);
}
#else
int main(int argc,char** argv) try {
    if(argc!=3)throw std::invalid_argument("Expected backend and evidence directory");
    const std::string backend=argv[1];
    DesktopSettings settings;
    settings.hidden=true;
    settings.width=settings.height=extent;
    if(backend=="d3d12")settings.backend=DesktopBackend::Direct3D12;
    else if(backend=="dawn")settings.backend=DesktopBackend::Dawn;
    else throw std::invalid_argument("Unknown backend");
    Fixture fixture;
    DesktopHost host(settings);
    const auto id=host.application().loadScene(std::move(fixture.scene));
    DesktopView view{fixture.camera->id()};
    view.skyEnabled=view.fogEnabled=false;
    host.setViews(id,{&view,1});
    host.setShadowsEnabled(false);
    host.application().start(id);
    const auto output=std::filesystem::absolute(argv[2]);
    std::filesystem::create_directories(output);
    const auto deadline=host.nowSeconds()+45;
    const auto step=[&] {
        if(host.nowSeconds()>deadline)throw std::runtime_error("Runtime mesh capture timed out");
        host.application().setSuspended(false);
        if(!host.step())throw std::runtime_error("Desktop runtime stopped");
        const auto info=host.diagnostics();
        if(!info.error.empty())throw std::runtime_error(info.error);
        if(info.ready&&info.backend!=settings.backend)throw std::runtime_error("Unexpected renderer");
    };
    while(!host.diagnostics().presentedFrames)step();
    for(unsigned stage=0;stage<7;++stage) {
        if(stage)fixture.advance();
        if(stage==3||stage>=5) {
            host.setQuality(postFixtureQuality(stage));
            const auto renderViews=fixture.postViews();
            const std::array views{DesktopView{fixture.camera->id(),renderViews[0].clearColor,false,false},
                                   DesktopView{fixture.rightCamera->id(),renderViews[1].clearColor,false,false}};
            host.setViews(id,views);
        }
        host.captureFrame(output/(backend+"-"+std::to_string(stage)+".ppm"));
        while(host.capturePending())step();
        if(!host.captureError().empty())throw std::runtime_error(host.captureError());
    }
}catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';return 1;
}
#endif
