#include "../examples/facial_stream_receiver.hpp"
#include <iostream>
#include <stdexcept>

using namespace engine;
namespace {
void check(bool condition,const char* text){if(!condition)throw std::runtime_error(text);}
template<class F>void invalid(F&& fn){bool threw=false;try{fn();}catch(const std::invalid_argument&){threw=true;}check(threw,"Invalid stream accepted");}
struct Device final:AudioBackend {
    struct Voice {AudioPcmQueueOptions format;std::uint64_t accepted=0;bool finished=false;};
    std::map<std::uint32_t,Voice> voices;
    bool block=false,running=false;
    AudioPlaybackSnapshot snapshot{AudioPlaybackState::Pending,0,0};
    bool start(std::uint32_t,const SoundAsset&,const AudioPlayOptions&,float)override{return false;}
    bool startPcmQueue(std::uint32_t id,const AudioPcmQueueOptions& q,const AudioPlayOptions&,float)override{voices.emplace(id,Voice{q});return true;}
    bool appendPcm(std::uint32_t id,std::uint64_t first,std::span<const float> pcm)override{
        if(block)return false;auto& v=voices.at(id);check(first==v.accepted,"Backend received noncontiguous frames");v.accepted+=pcm.size();return true;
    }
    bool finishPcm(std::uint32_t id)noexcept override{auto i=voices.find(id);if(i==voices.end())return false;i->second.finished=true;return true;}
    void stop(std::uint32_t id)noexcept override{voices.erase(id);}
    bool playing(std::uint32_t id)const noexcept override{return voices.contains(id);}
    void gain(std::uint32_t,float)noexcept override{}
    void position(std::uint32_t,Vec3)noexcept override{}
    bool playbackRate(std::uint32_t id,float)noexcept override{return voices.contains(id);}
    void listener(const AudioListenerPose&)noexcept override{}
    bool active()const noexcept override{return running;}
    void activate()noexcept override{running=true;}
    void suspend(bool value)noexcept override{running=!value;}
    AudioPlaybackSnapshot playbackSnapshot(std::uint32_t id)const noexcept override{return voices.contains(id)?snapshot:AudioPlaybackSnapshot{};}
};
std::string header(int id){return "{\"type\":\"begin\",\"utterance\":"+std::to_string(id)+",\"channels\":[\"jawOpen\"],\"sampleRate\":16000,\"channelsAudio\":1}";}
std::string end(int id){return "{\"type\":\"end\",\"utterance\":"+std::to_string(id)+"}";}
}
int main(){try{
    Scene scene;auto backend=std::make_unique<Device>();auto& device=*backend;
    facial_demo::Demo demo(scene,std::move(backend));facial_demo::StreamReceiver stream(demo);
    stream.expect(1);
    invalid([&]{stream.receive(R"({"type":"audio","utterance":1,"time":0,"pcm16":"AAA="})");});
    check(device.voices.empty(),"Audio began before header");
    check(stream.receive(header(1)),"Header rejected");
    check(device.voices.size()==1&&demo.live,"Header did not create a voice");
    invalid([&]{stream.receive(header(1));});
    invalid([&]{stream.receive(end(1));});
    invalid([&]{stream.receive(R"({"type":"frames","utterance":1,"frames":[{"time":0,"weights":[0,0]}]})");});
    check(demo.incoming.size()==0,"Invalid frame width published partial state");
    check(stream.receive(R"({"type":"frames","utterance":1,"frames":[{"time":0,"weights":[0]},{"time":0.1,"weights":[1]}]})"),"Valid frames rejected");
    invalid([&]{stream.receive(R"({"type":"frames","utterance":1,"frames":[{"time":0.05,"weights":[0]}]})");});
    check(demo.incoming.size()==2,"Out of order frame damaged buffer");
    device.block=true;
    const auto pcm=R"({"type":"audio","utterance":1,"time":0,"pcm16":"AAA="})";
    check(!stream.receive(pcm),"Backpressure not propagated");
    check(device.voices.begin()->second.accepted==0,"Backpressure advanced cursor");
    device.block=false;check(stream.receive(pcm),"Retry rejected");
    check(device.voices.begin()->second.accepted==1,"Retry duplicated samples");
    invalid([&]{stream.receive(pcm);});
    check(stream.receive(R"({"type":"audio","utterance":1,"time":0.0000625,"pcm16":"AAA="})"),"Second contiguous frame rejected");
    check(device.voices.begin()->second.accepted==2,"Contiguous audio lost");
    device.snapshot={AudioPlaybackState::Pending,.05,0};demo.update(0);
    check(demo.character->morphWeight(0)==0,"Pending audio animated face");
    device.snapshot={AudioPlaybackState::Playing,.05,0};demo.update(0);
    check(std::abs(demo.character->morphWeight(0)-.5f)<.001f,"Face did not sample audio clock");
    device.snapshot={AudioPlaybackState::Buffering,.09,0};demo.update(0);
    check(std::abs(demo.character->morphWeight(0)-.5f)<.001f,"Underrun advanced face");
    check(!stream.ended(),"EOF mistaken for protocol completion");
    check(stream.receive(end(1))&&stream.ended(),"End not accepted");
    check(device.voices.begin()->second.finished,"End did not seal PCM queue");
    invalid([&]{stream.receive(pcm);});
    stream.cancel();check(device.voices.empty()&&!demo.live,"Cancel retained voice");
    check(demo.character->morphWeight(0)==0,"Cancel retained mouth pose");
    check(stream.receive(pcm)&&device.voices.empty(),"Canceled generation restarted voice");
    invalid([&]{stream.expect(1);});invalid([&]{stream.expect(0);});invalid([&]{stream.expect(9007199254740992ULL);});
    stream.expect(2);check(stream.receive(header(1))&&device.voices.empty(),"Stale header superseded new request");
    check(stream.receive(header(2)),"Second generation rejected");
    check(stream.receive(R"({"type":"audio","utterance":2,"time":0,"pcm16":"AAA="})"),"New generation PCM rejected");
    invalid([&]{stream.receive(end(2));}); // Audio alone is not a completed facial utterance.
    check(!stream.ended(),"Missing face stream completed");
    check(stream.receive(R"({"type":"frames","utterance":2,"frames":[{"time":0,"weights":[0]}]})"),"New generation frames rejected");
    check(stream.receive(end(2)),"Second valid end rejected");
    stream.cancel();check(demo.incoming.size()==0,"Cancel retained facial frames");

    stream.expect(3);
    check(stream.receive(R"({"type":"begin","utterance":3,"channels":["JawOpen","MouthPucker","MouthSmileLeft","EyeBlinkLeft"],"sampleRate":16000,"channelsAudio":1})"),
          "NVIDIA channel header rejected");
    demo.expressions(.1f, 0);
    check(stream.receive(R"({"type":"frames","utterance":3,"frames":[{"time":0,"weights":[0.6,0.3,0.4,0.2]}]})"),
          "NVIDIA frame rejected");
    device.snapshot = {AudioPlaybackState::Playing, 0, 0};
    demo.update(0);
    const auto near = [&](std::size_t target, float value) {
        return std::abs(demo.character->morphWeight(target) - value) < .001f;
    };
    check(near(0,.6f) && near(1,.3f) && near(2,.5f) && near(3,.2f),
          "NVIDIA channels did not animate all four targets and combine with expressions");
    demo.mapping(.5f);
    demo.update(0);
    check(near(0,.3f), "Jaw strength lost automatic mapping during playback");
    device.snapshot = {AudioPlaybackState::Finished, .1, 0};
    demo.update(0);
    check(near(0,0) && demo.face->mapping()->morphs()[0].channel == "jawOpen",
          "Completion did not restore recorded speech mapping");
    demo.expressions(0, 0);
    stream.expect(4);
    check(stream.receive(R"({"type":"begin","utterance":4,"channels":["JawOpen","jawOpen","MouthPucker","MOUTHPUCKER"],"sampleRate":16000,"channelsAudio":1})"),
          "Mixed case stream header rejected");
    check(stream.receive(R"({"type":"frames","utterance":4,"frames":[{"time":0,"weights":[0.7,0.4,0.8,0.9]}]})"),
          "Mixed case frame rejected");
    device.snapshot = {AudioPlaybackState::Playing, 0, 0};
    demo.update(0);
    check(near(0,.2f) && near(1,0), "Exact match did not win or ambiguous match was applied");
    demo.mapChannel("jawOpen", "JawOpen");
    demo.update(0);
    check(near(0,.35f), "Explicit mapping did not override the exact-name match");
    stream.cancel();
    check(near(0,0) && demo.face->mapping()->morphs()[0].channel == "JawOpen",
          "Cancellation retained the live pose or lost an explicit mapping");

    auto imported = std::make_shared<Mesh>(*demo.character->mesh);
    for (auto& target : imported->morphTargets) target.name = "Character/" + target.name;
    demo.replaceModel(imported);
    stream.expect(5);
    check(stream.receive(R"({"type":"begin","utterance":5,"channels":["JawOpen","MouthPucker","MouthSmileLeft","EyeBlinkLeft"],"sampleRate":16000,"channelsAudio":1})"),
          "Imported character could not bind NVIDIA channels");
    check(stream.receive(R"({"type":"frames","utterance":5,"frames":[{"time":0,"weights":[0.8,0.3,0.2,0.1]}]})"),
          "Imported character frame rejected");
    demo.update(0);
    check(near(0,.4f) && near(1,.3f) && near(2,.2f) && near(3,.1f),
          "Imported GLB node prefixes prevented automatic facial motion");
    check(std::abs(demo.morphWeight("jawOpen") - .4f) < .001f,
          "The jaw diagnostic did not resolve the imported target");
    stream.cancel();
    check(demo.face->mapping()->morphs()[0].channel == "jawOpen" && near(0,0),
          "Ending inference did not restore the imported model's recording binding");

    auto multipart = std::make_shared<Mesh>(*imported);
    multipart->morphTargets[0].name = "EdrinVale/jawOpen";
    for (const auto name : {"LowerTeeth/jawOpen", "Tongue/jawOpen", "EdrinVale/mouthClose", "MouthCavity/mouthClose"}) {
        auto shape = multipart->morphTargets[0];
        shape.name = name;
        multipart->morphTargets.push_back(std::move(shape));
    }
    demo.replaceModel(multipart, true);
    stream.expect(6);
    check(stream.receive(R"({"type":"begin","utterance":6,"channels":["JawOpen","MouthClose"],"sampleRate":16000,"channelsAudio":1})"),
          "Separate mouth meshes could not bind NVIDIA channels");
    check(stream.receive(R"({"type":"frames","utterance":6,"frames":[{"time":0,"weights":[0.6,0.9]},{"time":0.1,"weights":[0,1]}]})"),
          "Separate mouth meshes rejected NVIDIA frames");
    device.snapshot = {AudioPlaybackState::Playing, 0, 0};
    demo.update(0);
    check(near(0,.3f) && near(4,.3f) && near(5,.3f),
          "Face, teeth and tongue did not share the jaw channel and gain");
    check(near(6,.3f) && near(7,.3f), "Excess lip or cavity closure exceeded the evaluated jaw opening");
    check(std::abs(demo.morphWeight("jawOpen") - .3f) < .001f,
          "Separate jaw targets made the jaw diagnostic disappear");
    device.snapshot = {AudioPlaybackState::Playing, .1, 0};
    demo.update(0);
    check(near(6,0) && near(7,0), "MouthClose alone inverted neutral lips or cavity");
    stream.cancel();
    check(near(0,0) && near(4,0) && near(5,0) && near(6,0) && near(7,0),
          "Stopping left a separate mouth piece animated");
    std::cout<<"facial_stream_receiver_tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
