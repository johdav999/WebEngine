#include "engine/facial_performance.hpp"
#include <iostream>
#include <limits>
using namespace engine;
namespace {
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
bool near(float a,float b){return std::abs(a-b)<1e-5f;}
float get(const std::vector<FacialChannelValue>& values,std::string_view key){for(const auto& value:values)if(value.channel==key)return value.value;return 0;}
template<class F> void rejects(F f){bool rejected=false;try{f();}catch(const std::invalid_argument&){rejected=true;}check(rejected,"Expected rejection");}
void composition(){
    FacialPerformance face;
    face.setExpressions({{{{"mouthSmileLeft",.6f}},1,5,FacialBlendMode::Override},{{{"mouthSmileLeft",.2f}},1,0,FacialBlendMode::Additive}});
    const std::array<FacialChannelValue,2> speech{{{"jawOpen",.8f},{"mouthSmileLeft",.1f}}};
    auto values=face.sample(0,speech);
    check(near(get(values,"JawOpen"),.8f)&&near(get(values,"MouthSmileLeft"),.6f),"Expressions respect priority and preserve unmasked articulation");
    values=face.sample(1,speech,.5f);
    check(near(get(values,"JawOpen"),.4f)&&near(get(values,"MouthSmileLeft"),.6f),"Interruption fade affects speech only");
    values=face.sample(2);
    check(near(get(values,"JawOpen"),0)&&near(get(values,"MouthSmileLeft"),.6f),"Emotion persists in silence");
    rejects([&]{face.setExpressions({{{{"JawOpen",.2f},{"jawOpen",.3f}}}});});
    check(near(get(face.sample(2),"MouthSmileLeft"),.6f),"Invalid expressions preserve existing layers");
    const std::array<FacialChannelValue,2> duplicates{{{"JawOpen",.1f},{"jawOpen",.2f}}};
    rejects([&]{face.sample(3,duplicates);});
    check(near(get(face.sample(2),"MouthSmileLeft"),.6f),"Rejected sample does not advance time");
    rejects([&]{face.sample(1);});face.reset();face.sample(0);
    face.setExpressions({{{{"BrowInnerUp",2}},1,0,FacialBlendMode::Additive}});
    check(near(get(face.sample(1),"BrowInnerUp"),1),"Final rig controls are clamped");
}
void gaze(){
    FacialPerformanceSettings settings;settings.gaze.responseSeconds=0;
    FacialPerformance face(settings);
    auto values=face.sample(0,{},1,Vec3{0,0,1});
    check(get(values,"EyeLookInLeft")>0&&near(get(values,"EyeLookInLeft"),get(values,"EyeLookInRight")),"Eyes converge independently on central target");
    check(get(values,"EyeLookOutLeft")==0&&get(values,"EyeLookOutRight")==0,"Inward gaze has no opposing channels");
    values=face.sample(1,{},1,Vec3{10,10,1});
    check(near(get(values,"EyeLookOutRight"),1)&&near(get(values,"EyeLookUpLeft"),1),"Extreme targets are angularly limited");
    check(get(values,"EyeLookInLeft")<=settings.gaze.convergenceLimit/settings.gaze.horizontalLimit+1e-5,"Near/inward convergence limited");
    values=face.sample(2,{},1,Vec3{0,0,-1});
    for(const auto& value:values)check(value.value==0,"Behind-head target returns eyes to neutral");
    const std::array<FacialChannelValue,1> source{{{"EyeLookUpLeft",.7f}}};
    values=face.sample(3,source);check(near(get(values,"EyeLookUpLeft"),.7f),"No gaze target preserves authored/source gaze");
    settings.gaze.responseSeconds=.2f;face.configure(settings);
    face.sample(0,{},1,Vec3{0,0,100});
    auto start=face.sample(0,{},1,Vec3{1,0,1});
    auto mid=face.sample(.1,{},1,Vec3{1,0,1});
    auto end=face.sample(1,{},1,Vec3{1,0,1});
    check(get(start,"EyeLookOutRight")<get(mid,"EyeLookOutRight")&&get(mid,"EyeLookOutRight")<get(end,"EyeLookOutRight"),"Gaze changes smoothly under explicit time");
    const auto before=face.settings();settings.gaze.up=settings.gaze.right;
    rejects([&]{face.configure(settings);});check(face.settings().gaze.up.y==before.gaze.up.y,"Invalid calibration preserves configuration");
    const float nan=std::numeric_limits<float>::quiet_NaN();
    rejects([&]{face.sample(2,{},1,Vec3{nan,0,1});});face.sample(1);
}
void blinking(){
    FacialPerformanceSettings settings;settings.blinkOwner=FacialBlinkOwner::Procedural;
    settings.blinkInterval=2;settings.blinkDuration=.2;
    FacialPerformance face(settings);
    const std::array<FacialChannelValue,1> source{{{"EyeBlinkLeft",.8f}}};
    check(near(get(face.sample(0,source),"EyeBlinkLeft"),0),"Procedural owner replaces source blink");
    const auto closed=face.sample(1.87,source);
    check(near(get(closed,"EyeBlinkLeft"),1)&&near(get(closed,"EyeBlinkRight"),1),"Procedural blink closes in silence without double addition");
    check(near(get(face.sample(2),"EyeBlinkLeft"),0),"Blink reopens at cycle end");
    check(near(get(face.sample(2.1,{},1,{},.35f),"EyeBlinkRight"),.35f),"Manual blink override has final ownership");
    settings.blinkOwner=FacialBlinkOwner::Source;face.configure(settings);
    check(near(get(face.sample(0,source),"EyeBlinkLeft"),.8f),"Source blink passes through under source ownership");
    settings.blinkOwner=FacialBlinkOwner::Disabled;face.configure(settings);
    check(get(face.sample(0,source),"EyeBlinkLeft")==0,"Disabled blink policy suppresses source");
}
void bounds(){
    FacialPerformance face;
    std::vector<FacialChannelValue> tooMany(1025,{"JawOpen",0});rejects([&]{face.sample(0,tooMany);});
    rejects([&]{face.sample(0,{},2);});rejects([&]{face.sample(-1);});
    rejects([&]{face.sample(0,{},1,{},std::numeric_limits<float>::infinity());});
    std::vector<FacialExpression> layers(33);rejects([&]{face.setExpressions(layers);});
    face.sample(0);
}
}
int main(){try{composition();gaze();blinking();bounds();std::cout<<"Facial performance tests passed\n";return 0;}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
