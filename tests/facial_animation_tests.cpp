#include "engine/facial_animation.hpp"
#include "engine/skeletal_mesh_component.hpp"
#include "engine/scene.hpp"
#include <iostream>
#include <limits>

using namespace engine;
namespace {
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
bool near(double a,double b){return std::abs(a-b)<1e-5;}
template<class F>void rejects(F f){bool failed=false;try{f();}catch(const std::exception&){failed=true;}check(failed,"Expected invalid input rejection");}
std::shared_ptr<Mesh> mesh(){
    auto result=std::make_shared<Mesh>(*Mesh::cube());
    for(const char* name:{"jawOpen","smile","blink"}){MorphTarget shape;shape.name=name;for(const auto& vertex:result->vertices)shape.positions.push_back({0,vertex.position.y<0?-.2f:0,0});result->morphTargets.push_back(std::move(shape));}
    auto rig=std::make_shared<Skeleton>();rig->joints={{"Root",-1,{}},{"Jaw",0,{}},{"Arm",0,{}}};rig->bindings={{},{0,Mat4::identity()},{1,Mat4::identity()},{2,Mat4::identity()}};
    AnimationClip walk;walk.name="Walk";walk.duration=1;walk.frameCount=2;walk.frames.resize(6);walk.frames[3].translation.x=2;walk.frames[5].translation.y=1;rig->clips.push_back(walk);
    result->skeleton=rig;result->skin.resize(result->vertices.size());for(auto& skin:result->skin)skin.joints[0]=1;return result;
}
auto clip(){return FacialAnimationClip::create({"jawOpen","smile"},{{0,{0,0}},{.5,{1,.5f}},{1,{0,0}}},1);}
void assets(){
    auto c=clip();check(near(c->sample(.25)[0],.5)&&near(c->sample(.75)[1],.25),"Linear interpolation in source seconds");
    check(c->sample(1)==c->sample(5),"End holds until host stops");
    auto round=FacialAnimationClip::fromJson(c->toJson());check(round->channels()==c->channels()&&round->sample(.25)==c->sample(.25),"JSON round trip");
    auto delayed=FacialAnimationClip::create({"mouth"},{{.5,{1}}},1);check(delayed->sample(.25)[0]==0,"Before first key is neutral");
    auto escaped=FacialAnimationClip::create({"mouth\"\\\xc3\xa5"},{{0,{.1f}}},0);check(FacialAnimationClip::fromJson(escaped->toJson())->channels()==escaped->channels(),"Escaped UTF-8 channel roundtrip");
    rejects([]{FacialAnimationClip::create({"x","x"},{{0,{0,0}}},0);});
    rejects([]{FacialAnimationClip::create({"x"},{{0,{0}},{0,{1}}},1);});
    rejects([]{FacialAnimationClip::create({"x"},{{1,{0}}},0);});
    rejects([]{FacialAnimationClip::create({"x"},{{0,{std::numeric_limits<float>::infinity()}}},0);});
    rejects([]{FacialAnimationClip::create({"x"},{{0,{0,1}}},0);});
    rejects([&]{c->sample(-1);});rejects([&]{c->sample(std::numeric_limits<double>::quiet_NaN());});
    for(const char* text:{"{}","{\"version\":1,\"version\":1}","{\"version\":1,\"channels\":[\"x\"],\"duration\":1,\"frames\":[{\"time\":0,\"weights\":[NaN]}]}","{\"version\":1,\"channels\":[\"x\"],\"duration\":1,\"frames\":[{\"time\":0,\"weights\":[01]}]}"})rejects([&]{FacialAnimationClip::fromJson(text);});
    rejects([&]{FacialAnimationClip::fromJson(c->toJson()+"x");});
    std::vector<FacialFrame> many;for(int i=0;i<3000;++i)many.push_back({i/60.0,std::vector<float>(52,.1234567f)});
    std::vector<std::string> channels;for(int i=0;i<52;++i)channels.push_back("Channel"+std::to_string(i));
    auto longClip=FacialAnimationClip::create(channels,many,50);check(FacialAnimationClip::fromJson(longClip->toJson())->frames().size()==3000,"Large realistic 52-channel clip avoids small generic JSON DOM limits");
}
void atomicMorphs(){
    MeshComponent target("Target",mesh());const std::array<float,3> weights{.4f,.2f,.1f};target.setMorphWeights(weights);
    rejects([&]{const std::array<float,3> invalid{.9f,std::numeric_limits<float>::infinity(),0};target.setMorphWeights(invalid);});
    check(near(target.morphWeight(0),.4)&&near(target.morphWeight(1),.2),"Malformed batch preserves every previous channel");
    rejects([&]{target.setMorphWeights(std::span(weights).first(2));});
}
void runtime(){
    Scene scene;auto& actor=scene.spawn("Speaker");auto& target=actor.addComponent<SkeletalMeshComponent>("Mesh",mesh());auto& face=actor.addComponent<FacialAnimationComponent>();
    target.setMorphWeight("smile",.2f);
    auto map=FacialRigMapping::create({{"jawOpen","jawOpen"},{"smile","smile"}});
    rejects([&]{face.bind(target.id(),map);});check(!face.target(),"Uninitialized component cannot acquire a facial binding");
    scene.synchronize();face.bind(target.id(),map);face.play(clip());check(face.sample(.25)&&near(target.morphWeight(0),.5),"Clip drives mapped mesh");
    auto& other=scene.spawn("Other").addComponent<FacialAnimationComponent>();scene.synchronize();rejects([&]{other.bind(target.id(),map);});
    face.setExpressions({{{{"smile",.8f}},1,3,FacialBlendMode::Override},{{{"smile",.1f}},1,1,FacialBlendMode::Additive}});
    face.sample(.25);check(near(target.morphWeight(1),.8)&&near(target.morphWeight(0),.5),"Expression priorities and channel masks compose independently");
    rejects([&]{face.bind(target.id(),FacialRigMapping::create({{"mouth","missing"}}));});face.sample(.5);check(near(target.morphWeight(0),1),"Failed binding preserves active clip");
    rejects([&]{face.setExpressions({{{{"smile",std::numeric_limits<float>::quiet_NaN()}}}});});face.sample(.5);check(near(target.morphWeight(1),.8),"Invalid expression preserves previous composition");
    face.bind(target.id(),map);face.stop();check(near(target.morphWeight(1),.2),"Rebinding same target preserves original neutral pose");
    face.play(clip());face.sample(.5);face.setEnabled(false);scene.update(0);check(!face.playing()&&near(target.morphWeight(0),0),"Disable restores owned face channels");
    face.setEnabled(true);scene.update(0);face.play(clip());face.sample(.5);
    target.mesh=mesh();check(!face.sample(.5)&&!face.target()&&near(target.morphWeight(0),0),"Mesh replacement invalidates binding rather than applying old indices");
    face.bind(target.id(),map);face.play(clip());face.sample(.5);target.destroy();check(!face.sample(.5),"Pending target destruction cancels output");scene.flushPendingDestroy();check(!face.sample(.5),"Stale component handle safe after destruction");
}
void bones(){
    Scene scene;auto& actor=scene.spawn("Speaker");auto& target=actor.addComponent<SkeletalMeshComponent>("Mesh",mesh());auto& face=actor.addComponent<FacialAnimationComponent>();
    scene.synchronize();
    JointPose delta;delta.translation.y=-1;
    auto map=FacialRigMapping::create({{"jawOpen","jawOpen"}},{{"jawOpen","Jaw",delta}});face.bind(target.id(),map);face.play(clip());
    target.animation().play(0,false);target.animation().seek(.5);face.sample(.25);
    auto pose=target.skinPose();check(near(pose->bones[1].transform.m[12],1)&&near(pose->bones[2].transform.m[13],-.5)&&near(pose->bones[3].transform.m[13],.5),"Face pose composes with locomotion and unrelated arm");
    target.animation().update(.1);check(near(target.skinPose()->bones[2].transform.m[13],-.5),"Body update retains facial contribution");
    auto controller=std::make_shared<AnimationControllerDefinition>();controller->states={{"Idle",0,true,1,{},{}}};target.animation().setController(controller);
    check(near(target.skinPose()->bones[2].transform.m[13],-.5),"Controller replacement preserves valid face contribution");
    face.stop();check(near(target.skinPose()->bones[2].transform.m[13],0),"Stop clears bone delta without resetting locomotion");
    target.animation().stop();target.animation().setPoseContributions({});
    const std::array<AnimationPoseContribution,1> jaw{{{1,delta,.5f}}};target.animation().setPoseContributions(jaw);check(near(target.skinPose()->bones[2].transform.m[13],-.5),"Contributions work over bind pose without body clip");
    rejects([&]{target.animation().enableRootMotion(1);});check(!target.animation().rootMotionEnabled(),"Root extraction cannot be enabled over a contributed joint");
    rejects([&]{auto invalid=jaw;invalid[0].joint=0;target.animation().setPoseContributions(invalid);});check(near(target.skinPose()->bones[2].transform.m[13],-.5),"Root contribution rejected atomically");
    rejects([&]{auto invalid=jaw;invalid[0].weight=std::numeric_limits<float>::quiet_NaN();target.animation().setPoseContributions(invalid);});
    target.animation().stop();check(near(target.skinPose()->bones[2].transform.m[13],0),"Animation stop clears transient contributions");
    face.play(clip());face.sample(.5);auto replacement=std::make_shared<Mesh>(*target.mesh);target.mesh=replacement;
    check(!face.sample(.5)&&near(target.skinPose()->bones[2].transform.m[13],0),"Replacing geometry with same skeleton clears owned bone contribution");
}
void stream(){
    FacialFrameBuffer stream(3);stream.begin(1,{"jawOpen"});const std::array<FacialFrame,2> batch{{{0,{0}},{1,{1}}}};
    check(stream.push(1,batch)&&near(stream.sample(.5)[0],.5),"Live frames interpolate using audio source time");
    const std::array<FacialFrame,2> bad{{{2,{.5f}},{1.5,{0}}}};rejects([&]{stream.push(1,bad);});check(stream.size()==2,"Rejected live batch does not partially append");
    check(!stream.push(2,batch),"Wrong utterance ignored");
    check(near(stream.sample(1)[0],1)&&stream.size()==1,"Consumed frames released for bounded buffering");
    const std::array<FacialFrame,1> next{{{2,{0}}}};stream.push(1,next);check(near(stream.sample(1.5)[0],.5),"Subsequent chunk preserves timeline");
    rejects([&]{stream.sample(1);});stream.finish(1);rejects([&]{stream.push(1,next);});
    stream.cancel();check(!stream.push(1,batch)&&stream.sample(0).empty(),"Cancel rejects delayed result and clears pose");
    rejects([&]{stream.begin(1,{"jawOpen"});});stream.begin(2,{"jawOpen"});check(!stream.push(1,batch),"New utterance rejects previous generation");
    const std::array<FacialFrame,1> future{{{1,{1}}}};stream.push(2,future);check(stream.sample(0).empty(),"No pose before first live frame");
}
}
int main(){try{assets();atomicMorphs();runtime();bones();stream();std::cout<<"Facial animation tests passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
