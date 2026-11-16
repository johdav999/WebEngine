#pragma once
#include "engine/facial_animation.hpp"

namespace engine {
// Portable wire decoder. Transport, buffering, utterance ownership and audio
// scheduling belong to the caller; decoding has no side effects or network IO.
struct FacialStreamMessage {
    enum class Type { Begin,Frames,Audio,End,Error };
    Type type=Type::Error;
    std::uint64_t utterance=0;
    std::vector<std::string> channels;
    std::uint32_t sampleRate=0;
    std::vector<FacialFrame> frames;
    double time=0;
    std::vector<float> samples; // Interleaved mono PCM, normalized from PCM16 LE.
    std::string error;
};
// One complete NDJSON line, <=1 MiB. Rejects duplicate keys, bad UTF-8,
// nonfinite/range-invalid data, malformed base64 and unknown fields/types.
// IDs are 1..2^53-1 for exact browser JSON interchange. Frames: 1..128 per
// message, 1..128 weights; audio <=24576 mono samples per message.
// Caller must check active utterance BEFORE applying, ensure channel counts,
// strictly increasing frames and contiguous round(time*sampleRate) audio offsets.
FacialStreamMessage decodeFacialStreamMessage(std::string_view line);
} // namespace engine
