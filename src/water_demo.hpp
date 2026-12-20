#pragma once
#include "engine/renderer.hpp"
#include "engine/orbit_controller.hpp"
#include "../examples/ocean_boat.hpp"
#include "../examples/water_body_gallery.hpp"

// Playground-owned demo state; rendering mechanisms remain in the engine.
class WaterDemo {
public:
    void start(engine::Scene&,engine::OrbitController&);
    void stop(engine::Scene&,engine::OrbitController&);
    void appearance(engine::Scene&,int preset);
    void depthFixture(engine::Scene&,int mode);
    void view(engine::Scene&,engine::OrbitController&,engine::CameraComponent&,int mode);
    void update(engine::Scene&,engine::Renderer&,double time,bool exact=false);
    void interactions(int mode);
    engine::ocean_example::FloatingBoat* floatingBoat(engine::Scene& scene) const {return dynamic_cast<engine::ocean_example::FloatingBoat*>(scene.findActor(floatingBoat_));}
    void seekOcean(engine::Scene& scene,double time) {if(auto* boat=floatingBoat(scene))boat->seek(time);}
    void propulsion(engine::Scene& scene,bool value){propulsion_=value;if(auto* boat=floatingBoat(scene))boat->propulsion=value;}
    bool active() const { return active_; }
    bool showingWaterfall() const { return preset_>=waterfallPreset; }
    double oceanRevision()const {return ocean_&&ocean_->frame?double(ocean_->frame->revision()):0;}
    float oceanMaxFoam()const {return ocean_?ocean_->maxFoam():0;}
    float oceanHeight(float x,float z)const {return ocean_&&ocean_->frame?ocean_->frame->sample({x,z}).displacement.y:0;}
private:
    static constexpr int waterfallPreset=34;
    static constexpr int shortWaterfallPreset=35, tallWaterfallPreset=36, spillwayPreset=37;
    static float waterfallHeight(int preset);
    engine::ActorId waterfallGallery_;
    std::shared_ptr<engine::ocean_example::Surface> ocean_;
    std::optional<engine::water_body_example::Runtime> joined_;
    engine::ActorId floatingBoat_;
    int preset_=0;
    bool propulsion_=true;
    engine::ActorId root_;
    engine::ComponentId water_;
    engine::ComponentId foreground_,camera_,underwaterOverlay_;
    engine::ComponentId boat_,impact_;
    int interactionMode_=1;
    bool still_=false;
    engine::Transform previousCamera_;
    engine::ProjectionMode previousProjection_=engine::ProjectionMode::Perspective;
    float previousFov_=engine::pi/3,previousOrthoHeight_=10,previousNear_=.1f,previousFar_=100;
    engine::OrbitState previousOrbit_;
    std::vector<std::pair<std::string,bool>> previousNodes_;
    std::optional<engine::SkyBackground> previousSky_;
    engine::Vec3 previousAmbient_;
    float previousEnvironmentIntensity_=1;
    bool active_=false;
};
