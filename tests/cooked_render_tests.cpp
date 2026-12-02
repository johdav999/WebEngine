#include "engine/cooked_manifest.hpp"
#include "engine/mesh_component.hpp"
#include "engine/render_view.hpp"
#include "engine/scene.hpp"
#include <iostream>
#ifdef __EMSCRIPTEN__
#include "engine/asset_browser.hpp"
#include "engine/renderer.hpp"
#include <emscripten.h>
#else
#include "engine/asset_desktop.hpp"
#include "engine/desktop.hpp"
#include <thread>
#endif

using namespace engine;
namespace {
const AssetId model("level/model"), color("level/color");
struct Probe {
    AssetManager manager;
    AssetRequest catalogue;
    std::unique_ptr<AssetPreparation> prepared;
    std::unique_ptr<Scene> scene;
    CameraComponent* camera=nullptr;

    bool load(const std::function<AssetLoader(const CookedAssetEntry&)>& factory) {
        manager.update();
        if(!prepared) {
            const auto status=catalogue.progress();
            if(status.status==AssetStatus::Failed) throw std::runtime_error(status.error);
            auto manifest=catalogue.get<CookedManifest>();
            if(!manifest) return false;
            manifest->mount(manager,factory);
            prepared=std::make_unique<AssetPreparation>(manager,manifest->closure(std::array{model}));
        }
        const auto progress=prepared->progress();
        if(progress.status==AssetStatus::Failed) throw std::runtime_error(progress.error);
        if(progress.status!=AssetStatus::Ready) return false;
        scene=std::make_unique<Scene>("Cooked render probe");
        camera=&scene->spawn<Actor>().addComponent<CameraComponent>("Camera");
        camera->transform.position={0,0,5};camera->lookAt({});camera->setOrthographic(3.0f,0.1f,10);
        auto& mesh=scene->spawn<Actor>().addComponent<MeshComponent>("Cooked grid",prepared->get<Mesh>(model));
        mesh.color={1,1,1};
        auto material=std::make_shared<Material>();
        material->shader=MaterialShader::Unlit;
        material->doubleSided=true;
        material->baseColorTexture=prepared->get<Texture>(color);
        mesh.setMaterial(0,MaterialInstance(material));
        return true;
    }
};
#ifdef __EMSCRIPTEN__
Probe probe;
std::unique_ptr<Renderer> renderer;
EM_JS(void,failure,(const char* why),{window.cookedError=UTF8ToString(why);});
void tick() try {
    if(!renderer) {
        if(!probe.load([](const auto& entry){return browserCookedAssetLoader("cooked",entry);})) return;
        renderer=std::make_unique<Renderer>(*probe.scene,*probe.camera);
        RenderView view{probe.camera};view.skyEnabled=view.fogEnabled=false;
        renderer->setViews({&view,1});
        renderer->setShadowsEnabled(false);
        auto quality=renderer->quality();
        quality.anisotropicMaterialFiltering=true;
        renderer->setQuality(quality);
        renderer->setAssetUploadBudget({0,1,0});
        const bool gl=EM_ASM_INT({return new URLSearchParams(location.search).get('renderer')==='webgl2';});
        renderer->initialize(gl ? RenderBackendPreference::WebGl2 : RenderBackendPreference::WebGpu);
    }
    renderer->serviceRecovery();
    if(renderer->ready()) {
        renderer->resetMeasurements(); // Request a performance sample on every cold frame.
        renderer->render(0,16);
    }
} catch(const std::exception& error) { failure(error.what());emscripten_cancel_main_loop(); }
#endif
}
#ifdef __EMSCRIPTEN__
int main() {
    const AssetId id("manifest");
    probe.manager.registerAsset<CookedManifest>(id,browserCookedManifestLoader("cooked/manifest.wecook"));
    probe.catalogue=probe.manager.load<CookedManifest>(id);
    emscripten_set_main_loop(tick,0,false);
}
#else
int main(int argc,char** argv) try {
    if(argc!=4) throw std::invalid_argument("Expected backend, cooked directory, capture.ppm");
    DesktopSettings settings;
    settings.hidden=true;settings.width=settings.height=320;
    const std::string backend=argv[1];
    if(backend=="dawn") settings.backend=DesktopBackend::Dawn;
    else if(backend=="d3d12") settings.backend=DesktopBackend::Direct3D12;
    else throw std::invalid_argument("Unknown backend");
    const auto capture=std::filesystem::absolute(argv[3]);
    DesktopFileSettings filesConfig;
    filesConfig.assetDirectory=argv[2];
    filesConfig.userDirectory=capture.parent_path()/"user";
    DesktopFiles files(filesConfig);
    DesktopAssetExecutor executor;
    Probe probe;
    const AssetId id("manifest");
    probe.manager.registerAsset<CookedManifest>(id,executor.assetLoader<CookedManifest>(
        files,"manifest.wecook",CookedManifest::parse,{CookedManifest::maxBytes,30000}));
    probe.catalogue=probe.manager.load<CookedManifest>(id);
    while(!probe.load([&](const auto& entry){return executor.cookedAssetLoader(files,{},entry);}))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    DesktopHost host(settings);
    const auto level=host.application().loadScene(std::move(probe.scene));
    DesktopView view{probe.camera->id()};view.skyEnabled=view.fogEnabled=false;
    host.setViews(level,{&view,1});host.setShadowsEnabled(false);host.application().start(level);
    bool requested=false;
    const auto deadline=host.nowSeconds()+45;
    while(host.nowSeconds()<deadline) {
        host.application().setSuspended(false);
        if(!host.step()) break;
        auto diagnostics=host.diagnostics();
        if(!diagnostics.error.empty()) throw std::runtime_error(diagnostics.error);
        if(requested && !host.capturePending()) {
            if(!host.captureError().empty()) throw std::runtime_error(host.captureError());
            if(diagnostics.backend!=settings.backend) throw std::runtime_error("Unexpected native render backend");
            std::cout<<"Captured "<<backend<<" after "<<diagnostics.presentedFrames<<" presented frames\n";
            return 0;
        }
        if(!requested && diagnostics.presentedFrames>=10) { host.captureFrame(capture);requested=true; }
    }
    throw std::runtime_error("Cooked render capture timed out");
} catch(const std::exception& error) { std::cerr<<error.what()<<'\n';return 1; }
#endif
