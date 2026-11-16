#include "engine/facial_stream.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>

int main() {
    using namespace engine;
    auto begin=decodeFacialStreamMessage(R"({"type":"begin","utterance":1,"channels":["JawOpen","MouthClose"],"sampleRate":16000,"channelsAudio":1})");
    assert(begin.type==FacialStreamMessage::Type::Begin&&begin.channels.size()==2&&begin.sampleRate==16000);
    auto frames=decodeFacialStreamMessage(R"({"type":"frames","utterance":1,"frames":[{"time":0,"weights":[0,0]},{"time":0.1,"weights":[0.8,0.2]}]})");
    FacialFrameBuffer buffer;buffer.begin(begin.utterance,begin.channels);assert(buffer.push(frames.utterance,frames.frames));
    assert(buffer.sample(.05)[0]>.39f&&buffer.sample(.05)[0]<.41f);
    auto audio=decodeFacialStreamMessage(R"({"type":"audio","utterance":1,"time":0,"pcm16":"AACA//9/"})");
    assert(audio.samples.size()==3&&audio.samples[0]==0&&audio.samples[1]==-128.0f/32768&&audio.samples[2]==32767.0f/32768);
    auto reject=[](std::string_view text) {
        bool rejected=false;try{(void)decodeFacialStreamMessage(text);}catch(const std::invalid_argument&){rejected=true;}assert(rejected);
    };
    reject(R"({"type":"end","utterance":1,"utterance":2})");
    reject(R"({"type":"end","utterance":9007199254740992})");
    reject(R"({"type":"end","utterance":1.5})");
    reject(R"({"type":"end","utterance":1,"unknown":2})");
    reject(R"({"type":"begin","utterance":1,"channels":["a","a"],"sampleRate":16000,"channelsAudio":1})");
    reject(R"({"type":"audio","utterance":1,"time":0,"pcm16":"A=== "})");
    reject(R"({"type":"audio","utterance":1,"time":0,"pcm16":"AA=="})"); // odd bytes
    reject(R"({"type":"audio","utterance":1,"time":0,"pcm16":"AAB="})"); // padding bits
    reject(R"({"type":"audio","utterance":1,"time":0,"pcm16":"AA==AAAA"})");
    reject(R"({"type":"frames","utterance":1,"frames":[{"time":0,"weights":[0]},{"time":0,"weights":[1]}]})");
    reject(R"({"type":"frames","utterance":1,"frames":[{"time":0,"weights":[1e999]}]})");
    reject(R"({"type":"frames","utterance":1,"frames":[{"time":0,"weights":[0]},{"time":1,"weights":[0,1]}]})");
    const auto error=decodeFacialStreamMessage(R"({"type":"error","utterance":1,"message":"disconnected"})");
    assert(error.type==FacialStreamMessage::Type::Error&&error.error=="disconnected");
    assert(decodeFacialStreamMessage(R"({"type":"end","utterance":9007199254740991})").utterance==9007199254740991ULL);
    std::cout<<"facial_stream_tests passed\n";
}
