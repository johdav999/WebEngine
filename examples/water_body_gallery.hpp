#pragma once
#include "engine/mesh_component.hpp"
#include "engine/water_body.hpp"

namespace engine::water_body_example {
inline WaterBodyField joinedWater() {
    const std::array profiles{
        WaterBodyProfile{.region={{{-3,-9},{0,-9},{2,-3},{-4,-3}},-1.6f},
            .flow={.2f,2},.blendDistance=2,.waveAmplitude=.07f,.foamStrength=.9f},
        WaterBodyProfile{.region={{{-5,-5},{2,-5},{6,0},{3,5},{-5,4}},-3},
            .flow={.1f,.45f},.blendDistance=2.5f,.waveAmplitude=.11f,.foamStrength=.45f},
        WaterBodyProfile{.region={{{-7,1},{5,1},{9,9},{-9,9}},-7},
            .flow={.6f,.2f},.blendDistance=3,.waveAmplitude=.35f,.wavelength=2.8f,.foamStrength=.28f},
    };
    return WaterBodyField::create(profiles);
}
struct Runtime {
    WaterBodyField field=joinedWater();
    double previous=-1e30;
    Vec2 focus{};
    void update(MeshComponent& surface,Vec3 eye,double time) {
        const auto bucket=std::floor(time*15);
        const Vec2 requested{std::floor(eye.x),std::floor(eye.z)};
        if(previous==bucket&&focus.x==requested.x&&focus.y==requested.y)return;
        auto update=field.buildSurface(requested,bucket/15,WaterBodyDetail{.nearSpacing=.7f,.farSpacing=2.f,.nearRadius=5});
        auto material=std::make_shared<Material>(surface.resolvedMaterial(0));
        material->water.spectralSurface=true;
        material->water.underwaterStrength=0;
        material->baseColorTexture=update.foam;
        surface.setMaterial(0,MaterialInstance{std::move(material)});
        surface.mesh=std::move(update.mesh);
        previous=bucket;focus=requested;
    }
};
}
