#include "engine/ocean.hpp"
#include "engine/water_body.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace engine;
namespace {
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F> void rejects(F fn){bool rejected=false;try{fn();}catch(const std::invalid_argument&){rejected=true;}check(rejected,"Invalid ocean input was accepted");}
float distance(Vec3 a,Vec3 b){return std::sqrt(dot(a-b,a-b));}
float energy(const OceanFrame& frame,float extent,float inner=0){float total=0;for(int z=-20;z<=20;++z)for(int x=-20;x<=20;++x){const Vec2 p{x*extent/40,z*extent/40};if(std::hypot(p.x,p.y)>=inner){const auto s=frame.sample(p);total+=s.displacement.y*s.displacement.y;}}return total;}
float foamSum(const OceanFrame& frame,float extent){float total=0;for(int z=-20;z<=20;++z)for(int x=-20;x<=20;++x)total+=frame.sample({x*extent/40,z*extent/40}).foam;return total;}
void waterBodies(){
    const std::array profiles{
        WaterBodyProfile{.region={{{0,0},{6,0},{6,5},{0,5}},-2},.flow={2,0},.blendDistance=2,.foamStrength=.9f},
        WaterBodyProfile{.region={{{4,0},{10,0},{10,5},{4,5}},-4},.flow={0,0},.blendDistance=2,.foamStrength=.5f},
    };
    const auto water=WaterBodyField::create(profiles);
    check(!water.sample({5,5.1f},0),"Water lookup leaked outside the shoreline");
    check(std::abs(water.sample({2,2},1)->flow.x-2)<1e-5f,"River flow was lost");
    check(std::abs(water.sample({5,2},1)->flow.x-1)<1e-5f,"Overlapping water currents did not blend continuously");
    check(water.sample({5,.05f},1)->depth<.06f,"Nearshore depth does not attenuate waves");
    check(water.sample({2,.4f},1)->foam!=water.sample({2,.4f},0)->foam,"Water foam does not move with flow");
    const auto surface=water.buildSurface({4,2},1,{.nearSpacing=.75f,.farSpacing=2,.nearRadius=2});
    check(surface.mesh->indices.size()>24&&surface.foam->pixels.size()==64*64*4,"No usable water render output");
    double area=0;
    for(std::size_t i=0;i<surface.mesh->indices.size();i+=3){
        const auto a=surface.mesh->vertices[surface.mesh->indices[i]].position;
        const auto b=surface.mesh->vertices[surface.mesh->indices[i+1]].position;
        const auto c=surface.mesh->vertices[surface.mesh->indices[i+2]].position;
        const auto projectedArea=cross(b-a,c-a).y*.5;
        check(projectedArea>0,"Invalid generated triangle winding");
        area+=projectedArea;
    }
    check(std::abs(area-50)<.0002,"Water join contains holes or duplicate surface area");
    const auto elsewhere=water.buildSurface({9,2},1,{.nearSpacing=.75f,.farSpacing=2,.nearRadius=2});
    check(surface.mesh->vertices.size()!=elsewhere.mesh->vertices.size()||
          distance(surface.mesh->vertices.front().position,elsewhere.mesh->vertices.front().position)>0,
          "Water focus did not adjust mesh detail");
    const auto invalid=WaterBodyDetail{.nearSpacing=0};
    rejects([&]{water.buildSurface({},0,invalid);});
    rejects([&]{water.sample({0,0},std::numeric_limits<double>::infinity());});
}
}
int main(){try{
    const auto started=std::chrono::steady_clock::now();
    waterBodies();
    OceanSettings settings;settings.resolution=32;settings.periods={64,16,4};settings.wakeExtent=16;
    OceanSimulation ocean(settings);check(!ocean.frame(),"New ocean unexpectedly published a frame");
    auto a=ocean.update(1);check(a==ocean.update(1),"Paused ocean rebuilt identical frame");
    check(a->diagnostics().maxImaginaryResidual<1e-9,"FFT does not produce Hermitian real displacement");
    const auto bands=a->diagnostics().wavelengthBands;
    check(bands[0].x==bands[1].y&&bands[1].x==bands[2].y,"Cascade frequency windows overlap or leave a gap");
    check(a->diagnostics().fieldSamples==3*32*32+64*64,"Ocean field budget differs from settings");
    for(Vec2 p: {Vec2{0,0},Vec2{3,2},Vec2{-7,11},Vec2{64,0}}){
        const auto s=a->sample(p);check(std::isfinite(s.displacement.y)&&std::abs(dot(s.normal,s.normal)-1)<1e-4,"Invalid ocean surface normal");
        check(s.foam>=0&&s.foam<=1,"Foam coverage exceeded bounds");
    }
    check(energy(*a,32)>.01,"Spectral ocean is flat");
    check(distance(a->sample({2,3}).displacement,a->sample({66,67}).displacement)<1e-5,"Spectral periods do not tile");
    auto b=ocean.update(2);check(distance(a->sample({2,3}).displacement,b->sample({2,3}).displacement)>.001,"Spectral ocean does not animate");
    auto loop=ocean.update(1+settings.loopPeriod);check(distance(a->sample({2,3}).displacement,loop->sample({2,3}).displacement)<1e-5,"Spectral dispersion loop does not repeat");
    OceanSimulation identical(settings);check(distance(a->sample({2,3}).displacement,identical.update(1)->sample({2,3}).displacement)<1e-6,"Ocean seed is not deterministic");
    auto other=settings;other.seed++;OceanSimulation changed(other);check(distance(a->sample({2,3}).displacement,changed.update(1)->sample({2,3}).displacement)>.001,"Changing seed did not change the spectrum");
    const auto published=ocean.frame();auto bad=settings;bad.resolution=33;rejects([&]{ocean.configure(bad);});
    check(ocean.frame()==published&&ocean.settings().resolution==32,"Failed configuration destroyed prior ocean");
    bad=settings;bad.periods[1]=64;rejects([&]{ocean.configure(bad);});
    bad=settings;bad.windDirection={};rejects([&]{ocean.configure(bad);});
    rejects([&]{ocean.update(std::numeric_limits<double>::quiet_NaN());});
    WaterInteraction invalid;invalid.strength=2;rejects([&]{ocean.update(3,std::span{&invalid,1});});
    check(ocean.frame()==published,"Rejected interaction published partial ocean state");
    rejects([&]{published->sample({std::numeric_limits<float>::infinity(),0});});
    rejects([&]{makeOceanSurface(*published,32,257);});
    const auto surface=makeOceanSurface(*a,32,32);
    check(surface.mesh->vertices.size()==33*33&&surface.mesh->indices.size()==32*32*6,"Ocean grid topology invalid");
    check(surface.foam->pixels.size()==33*33*4&&surface.foam->pixels[3]==255,"Ocean foam texture invalid");
    for(unsigned z=0;z<=32;++z)for(unsigned x=0;x<=32;++x){
        const auto& vertex=surface.mesh->vertices[z*33+x];
        check(std::abs(vertex.uv.x*surface.foam->width-.5f-float(x))<1e-5f&&std::abs(vertex.uv.y*surface.foam->height-.5f-float(z))<1e-5f,"Foam texture samples are displaced from their geometry vertices");
        const Vec2 p{float(x)-16,float(z)-16};
        check(distance(vertex.position,Vec3{p.x,0,p.y}+a->sample(p).displacement)<1e-6f,"Foam UV alignment changed ocean geometry sampling");
    }
    const auto bounds=surface.mesh->localBounds();check(bounds.valid&&bounds.maximum.y>bounds.minimum.y,"Ocean bounds exclude displaced geometry");
    for(const auto& v:surface.mesh->vertices)check(v.position.y>=bounds.minimum.y&&v.position.y<=bounds.maximum.y,"Ocean bounds omit vertices");

    OceanSettings calm=settings;calm.amplitude=0;calm.foamThreshold=0;calm.foamGain=4;calm.wakeSpeed=4;calm.wakeDamping=.5f;
    OceanSimulation wakes(calm);wakes.update(0);WaterInteraction impulse;impulse.position={0,0,0};impulse.radius=.6f;impulse.strength=1;impulse.lifetime=.15f;
    for(unsigned i=1;i<=10;++i)wakes.update(i*.02,std::span{&impulse,1});
    auto wakeStart=wakes.frame();const float initialOuter=energy(*wakeStart,12,1.5f),initialFoam=foamSum(*wakeStart,12);
    check(energy(*wakeStart,12)>1e-5,"Wake forcing did not displace water");check(initialFoam>.01,"Wake forcing did not generate foam");
    for(unsigned i=11;i<=45;++i)wakes.update(i*.02);
    auto wakeAfter=wakes.frame();check(energy(*wakeAfter,12,1.5f)>initialOuter+1e-5,"Wake did not propagate after its source disappeared");
    check(foamSum(*wakeAfter,12)>0,"Persistent foam vanished with its source");
    check(std::abs(wakeAfter->sample({20,0}).displacement.y)<1e-6,"Finite wake field wrapped outside its region");
    auto decayed=wakes.update(20);check(energy(*decayed,12)<1e-10,"Large time jump retained stale wake displacement");
    check(foamSum(*decayed,12)<initialFoam,"Foam did not decay across a large time gap");
    auto rewound=wakes.update(0);check(energy(*rewound,12)==0&&foamSum(*rewound,12)==0,"Rewind retained future wake/foam history");
    WaterInteraction ship;ship.position={2,0,0};ship.direction={1,0,0};ship.wakeLength=6;ship.radius=.7f;ship.wavelength=2;ship.strength=1;
    for(unsigned i=1;i<=15;++i)wakes.update(i*.02,std::span{&ship,1});
    const float behind=std::abs(wakes.frame()->sample({0,.7f}).displacement.y),ahead=std::abs(wakes.frame()->sample({4,.7f}).displacement.y);
    check(behind>ahead+.001f,"Directed wake does not trail the source heading");
    OceanSimulation masked(calm);masked.update(0);ship.visibilityMask=2;
    for(unsigned i=1;i<=15;++i)masked.update(i*.02,std::span{&ship,1},1);
    check(energy(*masked.frame(),12)==0,"Masked wake affected the ocean");
    auto still=masked.frame();check(masked.update(.3,std::span{&ship,1},1)==still,"Unchanged wake snapshot rebuilt paused frame");
    for(bool future:{false,true}){
        OceanSimulation excluded(calm);excluded.update(0);auto source=impulse;source.lifetime=2;
        if(future)source.startTime=3;else source.position.y=source.radius+1;
        for(unsigned i=1;i<=5;++i)excluded.update(i*.02,std::span{&source,1});
        check(energy(*excluded.frame(),12)==0&&foamSum(*excluded.frame(),12)==0,"Future or elevated wake source was not suppressed");
    }
    OceanSimulation coarse(calm),fine(calm);coarse.update(0);fine.update(0);
    impulse.lifetime=2;coarse.update(.1,std::span{&impulse,1});
    for(unsigned i=1;i<=10;++i)fine.update(i*.01,std::span{&impulse,1});
    float error=0,reference=0;
    for(int z=-8;z<=8;++z)for(int x=-8;x<=8;++x){
        const Vec2 p{x*.2f,z*.2f};const float aHeight=coarse.frame()->sample(p).displacement.y,bHeight=fine.frame()->sample(p).displacement.y;
        error+=(aHeight-bHeight)*(aHeight-bHeight);reference+=bHeight*bHeight;
    }
    check(reference>0&&std::sqrt(error/reference)<.2f,"Wake propagation varies excessively with frame partition");
    // Frames retain complete data after reconfiguration and runtime destruction.
    const auto saved=a->sample({2,3});ocean.configure(calm);check(distance(a->sample({2,3}).displacement,saved.displacement)==0,"Reconfiguration mutated a published frame");
    std::shared_ptr<const OceanFrame> retained;{OceanSimulation temporary(settings);retained=temporary.update(1);}check(distance(retained->sample({2,3}).displacement,saved.displacement)==0,"Frame depended on runtime lifetime");
    // Both resolution extremes remain real-valued and bounded.
    for(unsigned resolution:{16u,128u}){auto limit=settings;limit.resolution=resolution;OceanSimulation test(limit);check(test.update(2)->diagnostics().maxImaginaryResidual<1e-8,"Resolution boundary broke FFT symmetry");}
    auto extreme=settings;extreme.amplitude=5;extreme.choppiness=2;extreme.windSpeed=50;extreme.current={20,-20};extreme.foamGain=20;extreme.foamDecay=0;
    OceanSimulation stressed(extreme);stressed.update(-1e6);auto farTime=stressed.update(1e6);
    for(Vec2 p:{Vec2{0,0},Vec2{1e6,-1e6}}){const auto value=farTime->sample(p);check(std::isfinite(value.displacement.x)&&std::isfinite(value.displacement.y)&&std::isfinite(value.displacement.z)&&std::isfinite(value.normal.y)&&std::isfinite(value.foam),"Extreme valid ocean state produced nonfinite values");}
    const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    std::cout<<"Ocean spectral/cascade/foam/wake/atomicity tests passed ("<<elapsed<<" ms).\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
