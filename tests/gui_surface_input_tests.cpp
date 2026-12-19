#include "engine/gui_surface_input.hpp"
#include "engine/mesh_component.hpp"
#include <iostream>

namespace {
using namespace engine;

void check(bool condition,const char* message) {
    if(!condition) throw std::runtime_error(message);
}

class Contact final : public Widget {
public:
    Contact() { setSize({100,50}); }
    int downs=0,ups=0,cancels=0;
    Vec2 last{};
protected:
    bool interactive() const override { return true; }
    GuiPointerResult onPointer(const GuiPointerEvent& event) override {
        last=event.position;
        if(event.action==GuiPointer::Down) { ++downs;return GuiPointerResult::Capture; }
        if(event.action==GuiPointer::Up&&event.inside) ++ups;
        if(event.action==GuiPointer::Cancel) ++cancels;
        return GuiPointerResult::Handled;
    }
};

void routing() {
    Scene scene;
    auto& camera=scene.addChild<CameraComponent>("Screen camera");
    camera.transform.position={0,0,4};
    camera.lookAt({});
    camera.setOrthographic(2,.1f,20);
    auto& actor=scene.spawn("Panel assembly");
    auto& mesh=actor.addComponent<MeshComponent>("Panel display",Mesh::plane());
    mesh.transform.rotation.x=pi/2;
    auto& occluder=actor.addComponent<MeshComponent>("Cover on same actor",Mesh::plane());
    occluder.transform.rotation.x=pi/2;
    occluder.transform.position.z=.2f;
    occluder.enabled=false;

    auto surface=std::make_shared<RenderSurface>(100,50);
    MaterialInstance material;
    material.shader=MaterialShader::Unlit;
    material.baseColorSurface=surface;
    mesh.setMaterial(0,material);
    auto gui=std::make_shared<GuiSystem>();
    auto& contact=gui->root().add<Contact>();
    gui->layout({100,50});

    GuiSurfaceInput router(scene);
    const GuiSurfaceBinding valid{mesh.id(),surface,gui};
    router.setBindings({&valid,1});
    const PixelViewport viewport{60,40,400,400};
    const Vec2 center{260,240};
    const auto pointer=[&](GuiPointer action,Vec2 point,std::int32_t id=1) {
        return router.pointer(action,id,point,camera,viewport);
    };
    const auto click=[&] {
        pointer(GuiPointer::Down,center);
        pointer(GuiPointer::Up,center);
    };
    click();
    check(contact.ups==1&&std::abs(contact.last.x-50)<.01f&&std::abs(contact.last.y-25)<.01f,
        "Screen center maps to panel UV center without an interaction provider");
    const Vec2 upper{260,200};
    pointer(GuiPointer::Move,upper);
    check(contact.last.y<25&&gui->visualState(contact).hovered,"Top-left UV orientation and hover");
    pointer(GuiPointer::Move,{0,0});
    check(!gui->visualState(contact).hovered,"Leaving the panel clears hover");

    occluder.enabled=true;
    click();
    check(contact.ups==1,"A closer sibling mesh occludes the panel");
    occluder.enabled=false;
    check(pointer(GuiPointer::Down,center)&&router.capturesPointer(),"A press captures the primary pointer");
    check(!pointer(GuiPointer::Up,center,2)&&router.capturesPointer(),"An unrelated contact cannot release capture");
    check(pointer(GuiPointer::Move,{0,0})&&router.capturesPointer(),"Leaving the panel preserves capture");
    check(pointer(GuiPointer::Up,{0,0})&&!router.capturesPointer()&&contact.ups==1,
        "Off-panel release reaches the captured GUI without activating it");

    pointer(GuiPointer::Down,center);
    try {
        const std::array duplicates{valid,valid};
        router.setBindings(duplicates);
        throw std::runtime_error("Duplicate bindings were accepted");
    } catch(const std::invalid_argument&) {}
    check(router.capturesPointer(),"Invalid replacement preserves old bindings and capture");
    router.setBindings({});
    check(!router.capturesPointer()&&contact.cancels==1,"Unregistering a panel cancels capture");
    click();
    check(contact.ups==1,"Unregistered panels receive no events");

    router.setBindings({&valid,1});
    pointer(GuiPointer::Down,center);
    check(router.cancel()&&contact.cancels==2,"Global cancellation releases captured input");
    pointer(GuiPointer::Down,center);
    mesh.destroy();
    scene.flushPendingDestroy();
    router.synchronize();
    click();
    check(!router.capturesPointer()&&contact.cancels==3&&contact.ups==1,"Destroying a mesh invalidates its binding");
}
}

int main() {
    try {
        routing();
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
