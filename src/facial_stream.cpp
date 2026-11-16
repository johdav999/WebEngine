#include "engine/facial_stream.hpp"
#include "material_delivery.hpp"
#include <unordered_set>

namespace engine {
namespace {
using Json=material_delivery::Json;
void require(bool value,const char* message) {
    if(!value) throw std::invalid_argument(std::string("WebEngine facial stream: ")+message);
}
double boundedNumber(const Json& value,double low,double high) {
    const double n=value.value();require(n>=low&&n<=high,"value outside bounds");return n;
}
void keys(const Json& value,std::initializer_list<std::string_view> allowed) {
    require(value.type==Json::Type::Object,"expected object");
    for(const auto& [key,unused]:value.object) {
        (void)unused;require(std::find(allowed.begin(),allowed.end(),key)!=allowed.end(),"unknown field");
    }
}
std::vector<float> pcm(std::string_view encoded) {
    require(!encoded.empty()&&encoded.size()<=65536&&encoded.size()%4==0,"invalid PCM base64 length");
    std::vector<unsigned char> bytes;bytes.reserve(encoded.size()/4*3);
    auto digit=[](char c)->unsigned {
        const auto index=std::string_view("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/").find(c);
        require(index!=std::string_view::npos,"invalid base64 alphabet");return unsigned(index);
    };
    for(std::size_t i=0;i<encoded.size();i+=4) {
        const auto a=digit(encoded[i]),b=digit(encoded[i+1]);
        const bool p2=encoded[i+2]=='=',p3=encoded[i+3]=='=';
        require(!p2||p3,"invalid base64 padding");
        require(!(p2||p3)||i+4==encoded.size(),"interior base64 padding");
        const auto c=p2?0:digit(encoded[i+2]),d=p3?0:digit(encoded[i+3]);
        require(!p2||(b&15)==0,"noncanonical base64 padding bits");
        require(!p3||p2||(c&3)==0,"noncanonical base64 padding bits");
        bytes.push_back(static_cast<unsigned char>((a<<2)|(b>>4)));
        if(!p2)bytes.push_back(static_cast<unsigned char>((b<<4)|(c>>2)));
        if(!p3)bytes.push_back(static_cast<unsigned char>((c<<6)|d));
    }
    require(bytes.size()%2==0&&bytes.size()<=49152,"PCM16 requires complete bounded samples");
    std::vector<float> result;result.reserve(bytes.size()/2);
    for(std::size_t i=0;i<bytes.size();i+=2) {
        int value=int(bytes[i])|(int(bytes[i+1])<<8);
        if(value>=32768)value-=65536;
        result.push_back(float(value)/32768.0f);
    }
    return result;
}
}
FacialStreamMessage decodeFacialStreamMessage(std::string_view line) {
    require(!line.empty()&&line.size()<=1024*1024,"line exceeds 1 MiB");
    const auto root=material_delivery::Parser(line).parse();
    const auto type=root.at("type").text();
    const auto id=boundedNumber(root.at("utterance"),1,9007199254740991.0);
    require(std::floor(id)==id,"utterance must be an integer");
    FacialStreamMessage message;message.utterance=static_cast<std::uint64_t>(id);
    if(type=="begin") {
        keys(root,{"type","utterance","channels","sampleRate","channelsAudio"});
        message.type=FacialStreamMessage::Type::Begin;
        const auto& names=root.at("channels");
        require(names.type==Json::Type::Array&&!names.array.empty()&&names.array.size()<=128,"invalid channel count");
        std::unordered_set<std::string> seen;
        for(const auto& name:names.array) {
            const auto text=name.text();require(!text.empty()&&text.size()<=128,"invalid channel name");
            require(seen.emplace(text).second,"duplicate channel name");message.channels.emplace_back(text);
        }
        const auto rate=boundedNumber(root.at("sampleRate"),8000,48000);
        require(std::floor(rate)==rate,"fractional sample rate");message.sampleRate=std::uint32_t(rate);
        require(root.at("channelsAudio").value()==1,"only mono stream supported");
    } else if(type=="frames") {
        keys(root,{"type","utterance","frames"});message.type=FacialStreamMessage::Type::Frames;
        const auto& frames=root.at("frames");
        require(frames.type==Json::Type::Array&&!frames.array.empty()&&frames.array.size()<=128,"invalid frame batch size");
        double previous=-1;std::size_t channelCount=0;
        for(const auto& frame:frames.array) {
            keys(frame,{"time","weights"});FacialFrame out;
            out.time=boundedNumber(frame.at("time"),0,300);require(out.time>previous,"unordered frame batch");previous=out.time;
            const auto& weights=frame.at("weights");
            require(weights.type==Json::Type::Array&&!weights.array.empty()&&weights.array.size()<=128,"invalid weight count");
            require(channelCount==0||channelCount==weights.array.size(),"inconsistent frame widths");channelCount=weights.array.size();
            for(const auto& weight:weights.array)out.weights.push_back(float(boundedNumber(weight,-8,8)));
            message.frames.push_back(std::move(out));
        }
    } else if(type=="audio") {
        keys(root,{"type","utterance","time","pcm16"});message.type=FacialStreamMessage::Type::Audio;
        message.time=boundedNumber(root.at("time"),0,300);message.samples=pcm(root.at("pcm16").text());
    } else if(type=="end") {
        keys(root,{"type","utterance"});message.type=FacialStreamMessage::Type::End;
    } else if(type=="error") {
        keys(root,{"type","utterance","message"});message.type=FacialStreamMessage::Type::Error;
        const auto text=root.at("message").text();require(text.size()<=1024,"error text too long");message.error=text;
    } else require(false,"unknown message type");
    return message;
}
} // namespace engine
