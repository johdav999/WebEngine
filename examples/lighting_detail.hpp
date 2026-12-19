#pragma once

#include "lighting_gallery.hpp"

namespace engine::lighting_detail_example {

enum class SceneMode { Contact, Rectangle, Point, Backface, ManyLights };

inline void build(Scene& scene,CameraComponent& camera,SceneMode mode,bool orthographic=false) {
    using lighting_example::material;
    using lighting_example::object;
    const auto plaster=material({.70f,.70f,.70f},0,.8f);
    scene.environment.reset();
    scene.ambient={.065f,.065f,.065f};
    scene.setLightingZones({});
    scene.setFog(std::nullopt);
    camera.transform={};
    if(orthographic) camera.setOrthographic(4.5f,.05f,40);
    else camera.setPerspective(.62f,.05f,40);

    if(mode==SceneMode::Contact) {
        scene.ambient={.48f,.48f,.48f};
        camera.transform.position={3.5f,3.8f,6.6f};
        camera.lookAt({0,.65f,-.2f});
        object(scene,"Floor",Mesh::cube(),{0,-.1f,0},{9,.2f,8},plaster);
        object(scene,"Wall",Mesh::cube(),{0,1.35f,-2.3f},{9,2.7f,.2f},plaster);
        object(scene,"Plinth",Mesh::cube(),{-.45f,.55f,-.28f},{1.4f,1.1f,1.35f},material({.53f,.56f,.59f}));
        object(scene,"Ceramic sphere",Mesh::sphere(),{1,.6f,.38f},{1.2f,1.2f,1.2f},material({.34f,.62f,.79f}));
        return;
    }

    camera.transform.position={0,1.9f,5.6f};
    camera.lookAt({0,1.9f,0});
    object(scene,"Receiver wall",Mesh::cube(),{0,1.9f,-.13f},{7.4f,4.6f,.25f},plaster);
    if(mode==SceneMode::ManyLights) {
        for(unsigned i=0;i<8;++i) {
            auto& light=scene.addChild<LightComponent>("Baseline point light",LightType::Point);
            light.intensity=0;
        }
        for(unsigned i=0;i<57;++i) {
            auto& light=scene.addChild<LightComponent>("Clustered point light",LightType::Point);
            const auto column=i%8, row=i/8;
            light.transform.position={(float(column)-3.5f)*.65f,.4f+float(row)*.44f,.24f};
            light.intensity=2.8f;
            light.range=.78f;
            light.color=column<4?Vec3{1,.35f,.13f}:Vec3{.13f,.46f,1};
            if(i==55) light.color={.18f,1,.21f}; // Exercises the last bit of the upper mask word.
            if(i==56) light.transform.position={0,1.95f,.24f}; // One visible light over the budget.
        }
        return;
    }

    auto& emitter=scene.addChild<LightComponent>("Fixture emitter",mode==SceneMode::Point?LightType::Point:LightType::Rectangle);
    emitter.transform.position={0,1.95f,.53f};
    emitter.direction=mode==SceneMode::Backface?Vec3{0,0,1}:Vec3{0,0,-1};
    emitter.areaRight={1,0,0};
    emitter.areaSize={4.0f,.26f};
    emitter.range=2.3f;
    emitter.intensity=4.5f;
    emitter.color={1,.84f,.57f};
}

} // namespace engine::lighting_detail_example
