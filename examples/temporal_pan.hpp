#pragma once
#include "foliage/scene.hpp"
#include "lighting_gallery.hpp"
#include "engine/desktop.hpp"
#include <fstream>

namespace temporal_pan_example {
using namespace engine;

inline int run(DesktopHost& host,const std::filesystem::path& directory,bool diagonal) {
    std::filesystem::create_directories(directory);
    auto scene=std::make_unique<Scene>("Temporal reconstruction pan");
    auto& camera=scene->addChild<CameraComponent>("Pan camera");
    camera.transform.position={0,0,6};
    camera.lookAt({});
    camera.setOrthographic(3,.1f,30);
    auto paint=std::make_shared<Material>();
    paint->shader=MaterialShader::Unlit;
    paint->baseColor={.94f,.84f,.62f};
    const auto slat=Mesh::cube();
    for(int i=-42;i<=42;++i) {
        auto& fence=lighting_example::object(*scene,"Fence slat",slat,
            {float(i)*(diagonal?.103f:.089f),.8f,0},{diagonal?.024f:.014f,1.35f,.04f},paint);
        fence.transform.rotation.z=diagonal?-.39f:.12f;
    }

    auto mesh=std::make_shared<Mesh>(*foliage_example::cards(.10f,.58f,2));
    auto leaf=std::make_shared<Material>(*mesh->materials[0]);
    leaf->shader=MaterialShader::Unlit;
    mesh->materials={leaf};
    std::vector<MeshInstance> blades;
    for(unsigned i=0;i<240;++i) {
        MeshInstance blade;
        blade.key=i+1;
        blade.phase=float(i)*.37f;
        blade.transform.position={float(i%80)*.086f-3.4f,-1.23f+.20f*float(i/80),.18f*float(i/80)};
        blade.transform.rotation.z=.35f*std::sin(float(i));
        blades.push_back(blade);
    }
    auto& grass=scene->spawn("Wind-blown foliage").addComponent<MeshInstancesComponent>("Leaf cards",mesh);
    auto wind=std::make_shared<MeshWindState>();
    std::vector<float> bend;
    for(const auto& v:mesh->vertices)bend.push_back(v.position.y/.58f);
    grass.setInstances(MeshInstanceSet::create(mesh,std::move(blades)));
    grass.setBend(MeshBend::create(mesh,bend),wind);
    const auto id=host.application().loadScene(std::move(scene));
    const DesktopView view{camera.id(),std::array<float,4>{.055f,.09f,.14f,1},false,false};
    host.setViews(id,{&view,1});
    host.application().start(id);
    host.setPaused(true);
    host.setShadowsEnabled(false);

    const double deadline=host.nowSeconds()+120;
    auto step=[&] {
        host.application().setSuspended(false);
        if(!host.step()||host.nowSeconds()>deadline)throw std::runtime_error("Temporal pan interrupted");
        auto d=host.diagnostics();
        if(!d.error.empty())throw std::runtime_error(d.error);
        if(!host.captureError().empty())throw std::runtime_error(host.captureError());
        return d;
    };
    auto d=step();
    while(!d.presentedFrames)d=step();
    // Keep motion tied to presented frame number across machines and backends.
    // Separate uncaptured timing frames from the image readbacks.
    for(unsigned n=0;n<432;++n) {
        camera.transform.position.x=diagonal?.64f*std::sin(float(n)*.062f):.48f*std::sin(float(n)*.037f);
        camera.transform.position.y=diagonal?.22f*std::cos(float(n)*.043f):0.f;
        wind->configure(double(n)/60,{{1,.2f},diagonal?.34f:.23f,1.3f,.25f});
        if(n==384) {
            std::ofstream(directory/"timing.json")<<d.performance;
            std::ofstream(directory/"state.json")<<d.renderState;
        }
        if(n>=384&&(n-384)%6==0) {
            if(host.capturePending())throw std::runtime_error("Temporal pan readback exceeded capture interval");
            host.captureFrame(directory/("frame-"+std::to_string(n)+".ppm"));
        }
        const auto previous=d.presentedFrames;
        do {d=step();}while(d.presentedFrames==previous);
    }
    while(host.capturePending())step();
    return 0;
}
}
