#pragma once
#include "facial_demo.hpp"
#include "engine/facial_stream.hpp"
#include <cmath>

namespace facial_demo {
// Owner-thread protocol state; transports retain bytes only and honor backpressure.
class StreamReceiver {
public:
    explicit StreamReceiver(Demo& demo):demo_(demo){}
    void expect(std::uint64_t id){if(!id||id>9007199254740991ULL||id<=watermark_)throw std::invalid_argument("Utterance ID must increase within [1,2^53-1]");cancel();expected_=watermark_=id;}
    void cancel(){expected_=0;begun_=ended_=hasFacialFrames_=false;frames_=0;demo_.stop();}
    bool receive(std::string_view line){
        const auto message=engine::decodeFacialStreamMessage(line);
        if(!expected_||message.utterance!=expected_)return true; // canceled/stale transport
        using Type=engine::FacialStreamMessage::Type;
        if(ended_)throw std::invalid_argument("Message after stream end");
        if(message.type==Type::Error)throw std::runtime_error(message.error);
        if(message.type==Type::Begin){if(begun_)throw std::invalid_argument("Duplicate stream header");demo_.startLive(expected_,message.channels,message.sampleRate);rate_=message.sampleRate;begun_=true;return true;}
        if(!begun_)throw std::invalid_argument("Missing stream header");
        if(message.type==Type::Frames){if(demo_.incoming.size()+message.frames.size()>4096)return false;const bool accepted=demo_.incoming.push(expected_,message.frames);if(accepted)hasFacialFrames_=true;return accepted;}
        if(message.type==Type::Audio){const auto sourceFrame=std::uint64_t(std::llround(message.time*rate_));if(sourceFrame!=frames_)throw std::invalid_argument("Non-contiguous speech samples");
            if(frames_+message.samples.size()>std::uint64_t(rate_)*300)throw std::invalid_argument("Speech stream exceeds 300 seconds");
            if(!demo_.appendAudio(expected_,frames_,message.samples))return false;frames_+=message.samples.size();return true;}
        if(message.type==Type::End){if(!frames_||!hasFacialFrames_)throw std::invalid_argument("Speech stream requires audio and facial frames");demo_.endLive(expected_);ended_=true;return true;}
        throw std::invalid_argument("Unknown stream message");
    }
    bool ended()const{return ended_;}
private:
    Demo& demo_;std::uint64_t expected_=0,watermark_=0,frames_=0;std::uint32_t rate_=0;bool begun_=false,ended_=false,hasFacialFrames_=false;
};
}
