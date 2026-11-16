#include "engine/facial_performance.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace engine {
namespace {
constexpr std::size_t maxChannels=1024,maxLayers=32;
void require(bool condition,const char* message) { if(!condition)throw std::invalid_argument(message); }
bool finite(Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
void range(double value,double low,double high,const char* message){require(std::isfinite(value)&&value>=low&&value<=high,message);}
std::string channelName(std::string name){
    require(!name.empty()&&name.size()<=128,"Invalid facial performance channel name");
    for(unsigned char c:name)require(c>=33&&c<=126,"Facial performance channels must be printable ASCII identifiers");
    if(name[0]>='a'&&name[0]<='z')name[0]=char(name[0]-'a'+'A');
    return name;
}
void validateValues(std::span<const FacialChannelValue> values){
    require(values.size()<=maxChannels,"Too many facial performance channels");
    std::set<std::string> names;
    for(const auto& value:values){
        require(names.insert(channelName(value.channel)).second,"Duplicate facial performance channel");
        range(value.value,-8,8,"Invalid facial performance value");
    }
}
void validate(const FacialPerformanceSettings& settings){
    const auto& g=settings.gaze;
    require(finite(g.leftEye)&&finite(g.rightEye)&&finite(g.right)&&finite(g.up)&&finite(g.forward),"Invalid gaze frame");
    for(Vec3 p:{g.leftEye,g.rightEye})require(dot(p,p)<=10000,"Gaze eye origin out of bounds");
    for(Vec3 axis:{g.right,g.up,g.forward})require(std::abs(dot(axis,axis)-1)<1e-4f,"Gaze axes must be unit vectors");
    require(std::abs(dot(g.right,g.up))<1e-4f&&std::abs(dot(g.up,g.forward))<1e-4f&&std::abs(dot(g.forward,g.right))<1e-4f,
            "Gaze axes must be orthogonal");
    range(g.horizontalLimit,.01,1.3,"Invalid horizontal gaze limit");
    range(g.verticalLimit,.01,1.3,"Invalid vertical gaze limit");
    range(g.convergenceLimit,.01,g.horizontalLimit,"Invalid convergence gaze limit");
    range(g.minimumForwardDistance,.01,100,"Invalid gaze minimum distance");
    range(g.responseSeconds,0,10,"Invalid gaze response time");
    require(settings.blinkOwner==FacialBlinkOwner::Source||settings.blinkOwner==FacialBlinkOwner::Procedural||settings.blinkOwner==FacialBlinkOwner::Disabled,"Invalid blink owner");
    range(settings.blinkInterval,.5,60,"Invalid blink interval");
    range(settings.blinkDuration,.04,std::min(.5,settings.blinkInterval*.5),"Invalid blink duration");
    range(settings.blinkPhase,0,settings.blinkInterval,"Invalid blink phase");
}
float blink(double seconds,const FacialPerformanceSettings& settings){
    const double phase=std::fmod(seconds+settings.blinkPhase,settings.blinkInterval);
    const double start=settings.blinkInterval-settings.blinkDuration;
    if(phase<start)return 0;
    const double x=(phase-start)/settings.blinkDuration;
    // Close quickly and reopen more slowly; both endpoints are exactly neutral.
    const double y=x<.35?x/.35:(1-x)/.65;
    return float(y*y*(3-2*y));
}
}
FacialPerformance::FacialPerformance(const FacialPerformanceSettings& settings){configure(settings);}
void FacialPerformance::configure(const FacialPerformanceSettings& settings){validate(settings);settings_=settings;reset();}
void FacialPerformance::reset() noexcept{previousSeconds_=-1;gazeAngles_={};}
void FacialPerformance::setExpressions(std::vector<FacialExpression> expressions){
    require(expressions.size()<=maxLayers,"Too many facial expression layers");
    std::set<std::string> combined;
    for(auto& expression:expressions){
        range(expression.weight,0,1,"Invalid facial expression weight");
        require(expression.mode==FacialBlendMode::Additive||expression.mode==FacialBlendMode::Override,"Invalid expression mode");
        validateValues(expression.channels);
        for(auto& value:expression.channels){value.channel=channelName(std::move(value.channel));combined.insert(value.channel);}
    }
    require(combined.size()<=maxChannels,"Too many combined expression channels");
    std::stable_sort(expressions.begin(),expressions.end(),[](const auto& a,const auto& b){return a.priority<b.priority;});
    expressions_=std::move(expressions);
}
std::vector<FacialChannelValue> FacialPerformance::sample(double seconds,std::span<const FacialChannelValue> speech,
    float speechWeight,std::optional<Vec3> target,std::optional<float> blinkOverride){
    range(seconds,0,1e9,"Invalid facial presentation time");
    require(previousSeconds_<0||seconds>=previousSeconds_,"Facial presentation time moved backwards; reset first");
    range(speechWeight,0,1,"Invalid speech blend weight");validateValues(speech);
    if(target)require(finite(*target)&&dot(*target,*target)<=1e12f,"Invalid gaze target");
    if(blinkOverride)range(*blinkOverride,0,1,"Invalid blink override");
    std::map<std::string,float> combined;
    for(const auto& value:speech)combined.emplace(channelName(value.channel),value.value*speechWeight);
    for(const auto& expression:expressions_)for(const auto& value:expression.channels){
        auto& output=combined[value.channel];
        if(expression.mode==FacialBlendMode::Override)output+=(value.value-output)*expression.weight;
        else output+=value.value*expression.weight;
    }
    auto nextAngles=gazeAngles_;
    if(target){
        const auto& g=settings_.gaze;
        const double dt=previousSeconds_<0?0:seconds-previousSeconds_;
        const float response=previousSeconds_<0||g.responseSeconds==0?1:float(-std::expm1(-dt/g.responseSeconds));
        for(std::size_t eye=0;eye<2;++eye){
            const Vec3 offset=*target-(eye==0?g.leftEye:g.rightEye);
            const float forward=dot(offset,g.forward);
            const float distance=std::max(forward,g.minimumForwardDistance);
            float yaw=forward>0?std::atan2(dot(offset,g.right),distance):0;
            float pitch=forward>0?std::atan2(dot(offset,g.up),std::hypot(distance,dot(offset,g.right))):0;
            yaw=std::clamp(yaw,eye==0?-g.horizontalLimit:-g.convergenceLimit,eye==0?g.convergenceLimit:g.horizontalLimit);
            pitch=std::clamp(pitch,-g.verticalLimit,g.verticalLimit);
            nextAngles[eye*2]+=(yaw-nextAngles[eye*2])*response;
            nextAngles[eye*2+1]+=(pitch-nextAngles[eye*2+1])*response;
            const float horizontal=nextAngles[eye*2]/g.horizontalLimit,vertical=nextAngles[eye*2+1]/g.verticalLimit;
            const std::string suffix=eye==0?"Left":"Right";
            const float inward=eye==0?horizontal:-horizontal;
            combined["EyeLookIn"+suffix]=std::max(0.0f,inward);
            combined["EyeLookOut"+suffix]=std::max(0.0f,-inward);
            combined["EyeLookUp"+suffix]=std::max(0.0f,vertical);
            combined["EyeLookDown"+suffix]=std::max(0.0f,-vertical);
        }
    }else nextAngles={};
    if(blinkOverride||settings_.blinkOwner!=FacialBlinkOwner::Source){
        const float value=blinkOverride?*blinkOverride:(settings_.blinkOwner==FacialBlinkOwner::Procedural?blink(seconds,settings_):0);
        combined["EyeBlinkLeft"]=value;combined["EyeBlinkRight"]=value;
    }
    require(combined.size()<=maxChannels,"Too many combined facial performance channels");
    std::vector<FacialChannelValue> output;output.reserve(combined.size());
    for(const auto& [name,value]:combined){require(std::isfinite(value),"Nonfinite combined facial value");output.push_back({name,std::clamp(value,0.0f,1.0f)});}
    // All validation/allocation precedes publication of the temporal state.
    gazeAngles_=nextAngles;previousSeconds_=seconds;return output;
}
} // namespace engine
