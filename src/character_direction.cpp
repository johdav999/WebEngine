#include "engine/character_direction.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace engine {
namespace {
constexpr double maxDuration=86400.;

void require(bool valid, const char* reason) {
    if (!valid) throw std::invalid_argument(reason);
}
std::string token(std::istream& row) {
    std::string result;
    require(bool(row >> result) && result.size()<=128, "Missing or oversized direction token");
    return result;
}
double number(std::istream& row, double low, double high) {
    double value=0;
    require(bool(row>>value) && std::isfinite(value) && value>=low && value<=high,
            "Invalid direction number");
    return value;
}
bool more(std::istream& row) {
    row>>std::ws;
    return row.peek()!=std::istream::traits_type::eof();
}
float facing(Vec2 a, Vec2 b) { return std::atan2(a.x-b.x,a.y-b.y); }
float distance(Vec2 a, Vec2 b) { return std::hypot(a.x-b.x,a.y-b.y); }
Vec2 between(Vec2 a, Vec2 b, float t) {return {std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)};}

enum class StepKind { Play, Turn, Walk };
struct RouteStep {
    StepKind kind;
    std::string clip;
    double rate;
    Vec2 from, to;
    float yaw;
};
struct Gesture {
    std::string clip, focus;
    double duration;
};
struct Event {
    bool finish;
    std::string framing;
    std::vector<Gesture> gestures;
};
float displacement(const DirectionMotion& motion, double time) {
    const auto& values=motion.travel;
    const double index=std::clamp(time/motion.duration,0.,1.)*(values.size()-1);
    const auto i=static_cast<std::size_t>(index);
    return std::lerp(values[i],values[std::min(i+1,values.size()-1)],float(index-i))-values.front();
}
}

struct CharacterDirectionPlayer::Score {
    DirectionBindings bindings;
    std::vector<RouteStep> route;
    std::map<std::string,std::size_t,std::less<>> ids;
    std::vector<Event> events;
    std::string idle,speech,listener;
    double brake=0,resume=0;

    const DirectionMotion& motion(std::string_view name) const {
        const auto it=bindings.motions.find(name);
        if(it==bindings.motions.end()) throw std::invalid_argument("Unknown direction clip: "+std::string(name));
        return it->second;
    }
    Vec2 mark(std::string_view name) const {
        const auto it=bindings.marks.find(name);
        if(it==bindings.marks.end()) throw std::invalid_argument("Unknown direction mark: "+std::string(name));
        return it->second;
    }
};

CharacterDirectionPlayer CharacterDirectionPlayer::load(std::string_view text, DirectionBindings bindings) {
    require(text.size()<=256*1024 && !text.empty(),"Invalid direction score size");
    require(bindings.motions.size()<=1024 && bindings.marks.size()<=1024,"Excess direction bindings");
    for(const auto& [name,point]:bindings.marks)
        require(std::isfinite(point.x)&&std::isfinite(point.y),"Nonfinite direction mark");
    for(const auto& [name,motion]:bindings.motions) {
        require(std::isfinite(motion.duration) && motion.duration>=.001 && motion.duration<=maxDuration &&
                motion.travel.size()<=65536, "Invalid direction motion");
        for(float sample:motion.travel) require(std::isfinite(sample),"Nonfinite direction motion curve");
    }
    auto score=std::make_shared<Score>();
    score->bindings=std::move(bindings);
    std::istringstream input{std::string(text)};
    std::string line;
    bool version=false,started=false;
    Vec2 home{},current{};
    float initialYaw=0,yaw=0;
    std::size_t lineNumber=0;
    while(std::getline(input,line)) {
        ++lineNumber;
        const auto comment=line.find('#');
        std::istringstream row(line.substr(0,comment));
        if(!more(row)) continue;
        try {
            const auto type=token(row);
            if(!version) {
                require(type=="WEDIRECTION" && token(row)=="1","Expected WEDIRECTION 1");
                version=true;
            } else if(type=="start") {
                require(!started,"Duplicate start");
                home=current=score->mark(token(row));
                const auto aim=score->mark(token(row));
                require(distance(home,aim)>.001f,"Coincident starting marks");
                initialYaw=yaw=facing(home,aim)+float(number(row,-360,360))*pi/180;
                started=true;
            } else if(type=="hold") {
                require(score->idle.empty(),"Duplicate hold");
                score->idle=token(row);
                score->speech=token(row);
                score->listener=token(row);
                score->motion(score->idle);
                score->motion(score->speech);
                score->brake=number(row,.01,5);
                score->resume=number(row,.01,5);
            } else if(type=="route") {
                require(started,"Define starting marks before the route");
                const auto action=token(row);
                if(action=="play" || action=="turn") {
                    const auto clip=token(row);
                    const auto& motion=score->motion(clip);
                    const bool turn=action=="turn";
                    score->route.push_back({turn?StepKind::Turn:StepKind::Play,clip,1.,current,current,yaw});
                    if(turn) {
                        require(motion.travel.size()>=2,"Missing turn curve");
                        yaw+=motion.travel.back()-motion.travel.front();
                    }
                } else {
                    require(action=="walk","Unknown direction route action");
                    const auto target=score->mark(token(row));
                    require(distance(current,target)>.001f,"Coincident walking marks");
                    require(std::abs(std::remainder(yaw-facing(current,target),2*pi))<.08f,
                            "A walking departure needs a facing turn");
                    const double rate=number(row,.01,8);
                    const auto start=score->route.size();
                    double length=0;
                    while(more(row)) {
                        const auto clip=token(row);
                        const auto& curve=score->motion(clip).travel;
                        require(curve.size()>=2 && curve.back()-curve.front()>.0001f,"Missing forward walk curve");
                        length+=double(curve.back())-curve.front();
                        score->route.push_back({StepKind::Walk,clip,rate,current,target,yaw});
                    }
                    require(start<score->route.size(),"Walk needs at least one clip");
                    double travelled=0;
                    for(std::size_t i=start;i<score->route.size();++i) {
                        auto& step=score->route[i];
                        step.from=between(current,target,float(travelled/length));
                        const auto& curve=score->motion(step.clip).travel;
                        travelled+=double(curve.back())-curve.front();
                        step.to=between(current,target,float(travelled/length));
                    }
                    current=target;
                }
                require(score->route.size()<=1024,"Excess direction route steps");
            } else if(type=="cue") {
                const auto id=token(row), policy=token(row);
                require(policy=="finish"||policy=="cancel","Invalid cue dismissal");
                require(score->events.size()<1024 && score->ids.emplace(id,score->events.size()).second,
                        "Too many or duplicate direction cues");
                Event event{policy=="finish",token(row),{}};
                while(more(row)) {
                    Gesture gesture{token(row),token(row),0};
                    const auto duration=score->motion(gesture.clip).duration;
                    gesture.duration=number(row,0,duration+.0001);
                    if(gesture.duration==0) gesture.duration=duration;
                    event.gestures.push_back(std::move(gesture));
                    require(event.gestures.size()<=128,"Excess gestures in cue");
                }
                require(!event.gestures.empty(),"Empty direction cue");
                score->events.push_back(std::move(event));
            } else throw std::invalid_argument("Unknown direction directive");
            require(!more(row),"Extra direction tokens");
        } catch(const std::invalid_argument& error) {
            throw std::invalid_argument("Direction line "+std::to_string(lineNumber)+": "+error.what());
        }
    }
    require(started && !score->route.empty() && !score->idle.empty(),"Incomplete direction score");
    require(distance(current,home)<.001f && std::abs(std::remainder(yaw-initialYaw,2*pi))<.08f,
            "Repeating direction route does not return to its initial pose");
    return CharacterDirectionPlayer(std::move(score));
}

CharacterDirectionPlayer::CharacterDirectionPlayer(std::shared_ptr<const Score> score):score_(std::move(score)) {
    sampleRoute();
}
bool CharacterDirectionPlayer::hasCue(std::string_view event) const {return score_->ids.contains(event);}
void CharacterDirectionPlayer::trigger(std::string_view event) {
    const auto it=score_->ids.find(event);
    if(it==score_->ids.end()) throw std::invalid_argument("Unknown direction cue: "+std::string(event));
    cue_=it->second; gesture_=0; cueTime_=0; hasEvent_=true; dismissed_=false;
}
bool CharacterDirectionPlayer::performing() const {
    return hasEvent_ && gesture_<score_->events[cue_].gestures.size();
}
void CharacterDirectionPlayer::dismiss() {
    dismissed_=true;
    if(!performing() || !score_->events[cue_].finish) cancel();
}
void CharacterDirectionPlayer::cancel() {hasEvent_=false; dismissed_=false; gesture_=0; cueTime_=0;}

void CharacterDirectionPlayer::advanceRoute(double seconds) {
    while(seconds>0) {
        const auto& step=score_->route[step_];
        const double remaining=(score_->motion(step.clip).duration-routeTime_)/step.rate;
        if(seconds<remaining) {routeTime_+=seconds*step.rate;return;}
        seconds-=remaining;
        routeTime_=0;
        step_=(step_+1)%score_->route.size();
    }
}
void CharacterDirectionPlayer::sampleRoute() {
    const auto& step=score_->route[step_];
    const auto& motion=score_->motion(step.clip);
    frame_.clip=step.clip; frame_.time=routeTime_; frame_.loop=false; frame_.focus={}; frame_.framing={};
    frame_.position=step.from; frame_.yaw=step.yaw;
    if(step.kind==StepKind::Walk) {
        const float fraction=displacement(motion,routeTime_)/(motion.travel.back()-motion.travel.front());
        frame_.position=between(step.from,step.to,std::clamp(fraction,0.f,1.f));
    } else if(step.kind==StepKind::Turn) frame_.yaw+=displacement(motion,routeTime_);
}
void CharacterDirectionPlayer::sampleHold(double seconds, bool speaking, double speechSeconds) {
    frame_.mode=DirectionMode::Held;
    holdTime_+=seconds;
    while(performing()) {
        const auto& gesture=score_->events[cue_].gestures[gesture_];
        const double remaining=gesture.duration-cueTime_;
        if(seconds<remaining) {
            cueTime_+=seconds;
            frame_.clip=gesture.clip; frame_.time=cueTime_; frame_.loop=false;
            frame_.focus=gesture.focus; frame_.framing=score_->events[cue_].framing;
            return;
        }
        seconds-=remaining; ++gesture_; cueTime_=0;
    }
    if(dismissed_) cancel();
    frame_.clip=speaking?score_->speech:score_->idle;
    frame_.time=std::fmod(speaking?speechSeconds:holdTime_,score_->motion(frame_.clip).duration);
    frame_.focus=score_->listener; frame_.loop=true;
    frame_.framing=hasEvent_?std::string_view(score_->events[cue_].framing):std::string_view{};
}
void CharacterDirectionPlayer::advance(double delta, bool hold, bool speaking, double speechSeconds) {
    require(std::isfinite(delta)&&delta>=0&&delta<=.25&&std::isfinite(speechSeconds)&&speechSeconds>=0,
            "Invalid direction clock");
    if(delta==0) return;
    if(hold || speaking || performing()) {
        // Integrate speed on the route clock so feet and the actor slow together.
        // A stationary step is already a valid stop.
        if(score_->route[step_].kind==StepKind::Play) pace_=0;
        const double braking=std::min(delta,pace_*score_->brake);
        const double next=std::max(0.,pace_-braking/score_->brake);
        advanceRoute(braking*(pace_+next)*.5);
        pace_=next;
        sampleRoute();
        if(pace_>1e-8) {frame_.mode=DirectionMode::Braking;return;}
        pace_=0;
        sampleHold(delta-braking,speaking,speechSeconds);
        return;
    }
    holdTime_=0;
    const double ramp=std::min(delta,(1-pace_)*score_->resume);
    const double next=std::min(1.,pace_+ramp/score_->resume);
    advanceRoute(ramp*(pace_+next)*.5+delta-ramp);
    pace_=next;
    sampleRoute();
    frame_.mode=pace_>=1-1e-8?DirectionMode::Route:DirectionMode::Resuming;
}
}
