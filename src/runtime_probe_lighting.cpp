#include "engine/dynamic_reflections.hpp"
#include "engine/scene.hpp"
#include <algorithm>
#include <limits>

namespace engine {
struct RuntimeProbeLighting::Room {
    std::uint32_t id;
    DiffuseGiVolume volume;
    float prewarm;
    std::int32_t priority;
    DynamicDiffuseGi diffuse;
    std::unique_ptr<DynamicReflectionCapture> reflection;
    std::shared_ptr<const DiffuseGiSnapshot> complete;

    explicit Room(const RuntimeProbeRoom& settings,const std::shared_ptr<const Environment>& brdf)
        :id(settings.id),volume(settings.diffuse),prewarm(settings.prewarmDistance),priority(settings.priority) {
        diffuse.configure(volume);
        diffuse.replaceStatic(settings.geometry);
        if(settings.reflection) {
            reflection=std::make_unique<DynamicReflectionCapture>();
            reflection->configure(*settings.reflection,brdf);
        }
    }

    float distance(Vec3 point) const {
        return std::hypot(std::max({volume.minimum.x-point.x,0.f,point.x-volume.maximum.x}),
                          std::max({volume.minimum.y-point.y,0.f,point.y-volume.maximum.y}),
                          std::max({volume.minimum.z-point.z,0.f,point.z-volume.maximum.z}));
    }
    bool advance(std::span<const SceneLight> lights,Vec3 sky) {
        bool worked=diffuse.update(lights,sky);
        if(auto snapshot=diffuse.completedSnapshot())complete=std::move(snapshot);
        if(reflection)worked|=reflection->update(diffuse,lights,sky,complete);
        return worked;
    }
};

RuntimeProbeLighting::RuntimeProbeLighting()=default;
RuntimeProbeLighting::~RuntimeProbeLighting()=default;

void RuntimeProbeLighting::setRooms(std::vector<RuntimeProbeRoom> rooms,std::shared_ptr<const Environment> brdf) {
    if(rooms.size()>maxRooms)throw std::invalid_argument("Too many runtime probe rooms");
    if(!brdf)brdf=Environment::studio();
    std::vector<std::unique_ptr<Room>> candidate;
    candidate.reserve(rooms.size());
    for(const auto& room:rooms) {
        if(!room.id||!std::isfinite(room.prewarmDistance)||room.prewarmDistance<0||room.prewarmDistance>10000||
           std::ranges::any_of(candidate,[&](const auto& current){return current->id==room.id;}))
            throw std::invalid_argument("Invalid or repeated runtime probe room");
        candidate.push_back(std::make_unique<Room>(room,brdf));
    }
    std::stable_sort(candidate.begin(),candidate.end(),[](const auto& a,const auto& b){return a->priority>b->priority;});
    rooms_=std::move(candidate);
}

bool RuntimeProbeLighting::replaceDynamic(std::uint32_t id,std::span<const DiffuseGiTriangle> geometry,Vec3 position) {
    const auto room=std::ranges::find_if(rooms_,[&](const auto& value){return value->id==id;});
    if(room==rooms_.end())return false;
    (*room)->diffuse.replaceDynamic(geometry,position);
    return true;
}

void RuntimeProbeLighting::update(Scene& scene,Vec3 focus,std::span<const SceneLight> lights,Vec3 sky) {
    if(!std::isfinite(focus.x)||!std::isfinite(focus.y)||!std::isfinite(focus.z))
        throw std::invalid_argument("Invalid runtime probe focus");
    Room* active=nullptr;
    Room* next=nullptr;
    float nearest=std::numeric_limits<float>::max();
    for(const auto& room:rooms_) {
        const auto distance=room->distance(focus);
        if(distance==0&&!active)active=room.get();
        else if(distance>0&&distance<=room->prewarm&&distance<nearest) {
            next=room.get();
            nearest=distance;
        }
    }
    if(!active) {
        if(next)next->advance(lights,sky);
        scene.setDiffuseGi({});
        scene.setReflectionProbe({});
        activeRoom_=0;
        return;
    }
    if(!active->advance(lights,sky)&&next)next->advance(lights,sky);
    if(active->complete) {
        scene.setDiffuseGi(active->complete);
        const auto reflection=active->reflection?active->reflection->snapshot():nullptr;
        // While a capture is pending, the current room uses its ordinary
        // environment. A capture from a different room is never reused here.
        scene.setReflectionProbe(reflection);
        activeRoom_=active->id;
    }
}
}
