#pragma once
// Application-owned ocean demo policy, shared by browser and Windows galleries.
#include "engine/ocean.hpp"
#include "engine/mesh_component.hpp"

namespace engine::ocean_example {
inline OceanSettings settings(std::uint32_t cascades=3,bool wakesOnly=false) {
    OceanSettings value;value.resolution=64;value.cascadeCount=cascades;
    value.periods={32,8,2};value.wakeExtent=18;value.amplitude=wakesOnly?0.f:.65f;
    value.foamGain=wakesOnly?0.f:2.f;return value;
}
struct Surface {
    OceanSimulation simulation{settings()};
    std::shared_ptr<const OceanFrame> frame;
    bool physicsDriven=false;
    std::uint64_t generation=0;
    void reset(std::uint32_t cascades=3,bool wakesOnly=false) {
        simulation.configure(settings(cascades,wakesOnly));frame.reset();++generation;
    }
    bool update(MeshComponent& water,double time,std::span<const WaterInteraction> sources={},bool exact=false) {
        auto next=physicsDriven?simulation.frame():simulation.update(time,sources);
        if(!next)next=simulation.update(0);
        if(frame&&!exact&&next->time()>=frame->time()&&next->time()-frame->time()<1.0/30.0-1e-7)return false;
        if(next==frame)return false;
        auto output=makeOceanSurface(*next,18,128);
        auto material=std::make_shared<Material>(water.resolvedMaterial(0));
        material->water.spectralSurface=true;material->water.amplitude=0;
        material->baseColorTexture=output.foam;material->validate();
        water.setMaterial(0,MaterialInstance(material));water.mesh=output.mesh;frame=std::move(next);
        return true;
    }
    float maxFoam()const {
        float result=0;if(!frame)return result;
        for(int z=0;z<64;++z)for(int x=0;x<64;++x)
            result=std::max(result,frame->sample({18*(float(x)/64-.5f),18*(float(z)/64-.5f)}).foam);
        return result;
    }
};
inline WaterInteraction movingWake(double time) {
    WaterInteraction wake;wake.position={float(3*std::cos(time*.35)),0,float(2*std::sin(time*.35))};
    wake.direction=normalized(Vec3{float(-1.05*std::sin(time*.35)),0,float(.7*std::cos(time*.35))});
    wake.startTime=std::max(0.0,time-1.0/30.0);wake.wakeLength=4;wake.radius=.45f;wake.strength=.9f;wake.wavelength=.7f;return wake;
}
}
