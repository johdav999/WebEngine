#include "engine/application.hpp"
#include "engine/cooked_manifest.hpp"
#include "engine/terrain.hpp"
#include "../src/asset_sha256.hpp"
#include <array>
#include <iostream>
#ifdef __EMSCRIPTEN__
#include "engine/asset_browser.hpp"
#include <emscripten.h>
#else
#include "engine/asset_desktop.hpp"
#include <chrono>
#include <thread>
#endif

using namespace engine;
namespace {
void check(bool condition,const char* message) {
    if(!condition) throw std::runtime_error(message);
}
template<class F> void rejects(F action) {
    try { action(); } catch(const std::invalid_argument&) { return; }
    throw std::runtime_error("Expected invalid cooked package to fail");
}
void invalidManifests() {
    const auto digest=[](std::string_view s){ return asset_detail::sha256(std::as_bytes(std::span(s))); };
    check(digest("abc")=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","SHA-256 abc vector");
    check(digest("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1","SHA-256 padding vector");
    const std::string header="WECOOK\t1\n";
    const std::string fields="\ttexture\t"+std::string(64,'a')+"\t3";
    const auto parse=[](const std::string& s) {return CookedManifest::parse(std::as_bytes(std::span(s)));};
    for(const auto& body:{std::string{},std::string("../x")+fields,"a//b"+fields,"a"+fields+"\ta",
        "a"+fields+"\tb","a"+fields+"\na"+fields,"a"+fields+"\tb\tb\nb"+fields,
        std::string("a\tmesh\tdeadbeef\t32"),"a"+fields+"x"}) {
        rejects([&]{parse(header+body);});
    }
    std::string chain;
    for(int n=0;n<65;++n) {
        chain+=std::to_string(n)+fields;
        if(n) chain+='\t'+std::to_string(n-1);
        chain+='\n';
    }
    rejects([&]{parse(header+chain);});
}
const AssetId model("level/model"),ground("level/ground"),color("level/color"),manifestId("fixture-manifest"),damaged("damaged-color");
using Loader=std::function<AssetLoader(const CookedAssetEntry&,bool)>;
struct Fixture {
    Application app;
    Loader loader;
    SceneId loading,level;
    AssetRequest manifestRequest;
    int stage=0,activations=0;
    explicit Fixture(AssetLoader manifestLoader,Loader factory):loader(std::move(factory)) {
        invalidManifests();
        app.assets().registerAsset<CookedManifest>(manifestId,std::move(manifestLoader));
        manifestRequest=app.assets().load<CookedManifest>(manifestId);
        loading=app.loadScene(std::make_unique<Scene>("Loading"));
        app.start(loading);
    }
    bool advance(double now) {
        if(stage==2) {
            try { app.advance(now); }
            catch(const std::runtime_error& error) {
                check(std::string_view(error.what()).find("SHA-256 mismatch")!=std::string_view::npos,error.what());
                check(app.activeSceneId()==level && activations==1,"Damaged object changed the active scene");
                return true;
            }
            return false;
        }
        app.advance(now);
        if(stage==0) {
            const auto status=manifestRequest.progress();
            check(status.status!=AssetStatus::Failed,status.error.c_str());
            auto manifest=manifestRequest.get<CookedManifest>();
            if(!manifest) return false;
            const auto factory=[&](const CookedAssetEntry& entry){ return loader(entry,false); };
            AssetManager overlap;
            overlap.registerAsset<Mesh>(model,[](AssetLoadContext)->AssetCancel{return {};});
            rejects([&]{manifest->mount(overlap,factory);});
            rejects([&]{overlap.load<Texture>(color);});
            auto throwingFactory=[&](const CookedAssetEntry& entry) {
                if(entry.id==ground) throw std::invalid_argument("Injected loader configuration failure");
                return factory(entry);
            };
            rejects([&]{manifest->mount(app.assets(),throwingFactory);});
            rejects([&]{app.assets().load<Texture>(color);});
            manifest->mount(app.assets(),factory);
            const auto ids=manifest->closure(std::array{model,model});
            check(ids.size()==3 && app.assets().dependencies(model).size()==2,"Invalid cooked readiness closure");
            auto prep=std::make_shared<AssetPreparation>(app.assets(),ids);
            auto secondConsumer=app.assets().load<Mesh>(model);
            secondConsumer.cancel();
            check(secondConsumer.progress().status==AssetStatus::Cancelled,"Cancelled consumer retained its interest");
            level=app.loadScene(std::make_unique<Scene>("Prepared"));
            app.prepareScene(level,prep,[this](Scene& scene,const AssetPreparation& ready) {
                check(app.activeSceneId()==loading,"Scene activated before preparation");
                auto mesh=ready.get<Mesh>(model);
                auto texture=ready.get<Texture>(color);
                auto terrain=ready.get<TerrainAsset>(ground);
                check(mesh && !mesh->vertices.empty() && texture && !texture->pixels.empty(),"Missing prepared mesh or texture");
                check(terrain && terrain->patch() && terrain->chunks().size()==1,"Missing prepared terrain patch");
                scene.spawn<Actor>().addComponent<MeshComponent>("Cooked mesh",mesh);
                scene.spawn<Actor>().addComponent<TerrainComponent>("Cooked ground",terrain,0);
                ++activations;
            });
            app.requestTransition(level);
            check(!app.commitTransition() && app.activeSceneId()==loading,"Unloaded objects passed scene gate");
            app.assets().registerAsset<Texture>(damaged,loader(manifest->entries().at(color.value()),true));
            stage=1;
        } else if(app.activeSceneId()==level) {
            const auto other=app.loadScene(std::make_unique<Scene>("Damaged"));
            app.prepareScene(other,std::make_shared<AssetPreparation>(app.assets(),std::vector{damaged}),
                [](Scene&,const AssetPreparation&){throw std::logic_error("Damaged object exposed to scene");});
            app.requestTransition(other);
            stage=2;
        }
        return false;
    }
};
#ifdef __EMSCRIPTEN__
std::unique_ptr<Fixture> fixture;
EM_JS(void,finish,(const char* error),{window.cookedTestResult={error:UTF8ToString(error)};});
void tick() {
    try {
        if(!fixture->advance(emscripten_get_now()/1000.0)) return;
        finish("");
    } catch(const std::exception& error) { finish(error.what()); }
    emscripten_cancel_main_loop();
    fixture.reset();
}
#else
struct Scratch {
    std::filesystem::path path;
    Scratch() {
        const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
        path=std::filesystem::temp_directory_path()/("wecook-loading-test-"+std::to_string(stamp));
        check(std::filesystem::create_directory(path),"Could not create private test directory");
    }
    ~Scratch() {std::error_code error;std::filesystem::remove_all(path,error);}
};
#endif
}

#ifdef __EMSCRIPTEN__
int main() try {
    fixture=std::make_unique<Fixture>(browserCookedManifestLoader("cooked/manifest.wecook"),
        [](const CookedAssetEntry& entry,bool bad){return browserCookedAssetLoader(bad?"damaged":"cooked",entry);});
    emscripten_set_main_loop(tick,0,false);
    return 0;
} catch(const std::exception& error) { finish(error.what());return 1; }
#else
int main(int argc,char** argv) try {
    const auto package=argc>1?std::filesystem::absolute(argv[1]):std::filesystem::absolute(argv[0]).parent_path()/"cooked";
    Scratch scratch;
    DesktopFileSettings settings;
    settings.assetDirectory=package;
    settings.userDirectory=scratch.path/"user";
    DesktopFiles files(settings);
    settings.assetDirectory=scratch.path;
    DesktopFiles damagedFiles(settings);
    DesktopAssetExecutor executor;
    Fixture fixture(executor.assetLoader<CookedManifest>(files,"manifest.wecook",CookedManifest::parse,
        {CookedManifest::maxBytes,30000}),[&](const CookedAssetEntry& entry,bool bad) {
        if(!bad) return executor.cookedAssetLoader(files,{},entry);
        auto bytes=files.readAsset(entry.objectPath());
        bytes.back()^=std::byte{1};
        writeDesktopFileAtomic(scratch.path/entry.objectPath(),bytes);
        return executor.cookedAssetLoader(damagedFiles,{},entry);
    });
    const auto start=std::chrono::steady_clock::now();
    for(;;) {
        const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        check(elapsed<30,"Cooked loading fixture timed out");
        if(fixture.advance(elapsed)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::cout<<"PASS packaged mesh, texture and terrain scene activation, manifest rollback and damaged-object rejection\n";
    return 0;
} catch(const std::exception& error) { std::cerr<<error.what()<<'\n';return 1; }
#endif
