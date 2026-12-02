#include "engine/facial_animation.hpp"
#include "engine/mesh_component.hpp"
#include "engine/skeletal_mesh_component.hpp"
#include "engine/scene.hpp"
#include "material_delivery.hpp"
#include <charconv>
#include <iomanip>
#include <locale>
#include <map>
#include <set>
#include <sstream>

namespace engine {
namespace {
constexpr std::size_t maxChannels=128,maxFrames=65536,maxValues=2097152,maxBytes=32*1024*1024;
void require(bool value,const char* message) { if(!value)throw std::invalid_argument(std::string("Facial animation: ")+message); }
void timeValid(double time) { require(std::isfinite(time)&&time>=0&&time<=86400,"time must be finite in [0,86400]"); }
void weightValid(float value) { require(std::isfinite(value)&&value>=-8&&value<=8,"channel weight must be finite in [-8,8]"); }
std::string quoted(std::string_view text) {
    std::string out="\"";
    for(unsigned char c:text) {
        if(c=='\"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c<32){out+="\\u00";out+="0123456789abcdef"[c>>4];out+="0123456789abcdef"[c&15];}
        else out+=char(c);
    }
    out+='\"';return out;
}
void nameValid(std::string_view name) {
    require(!name.empty()&&name.size()<=128,"name length must be 1..128 UTF-8 bytes");
    for(unsigned char c:name)require(c>=32,"control character in name");
    (void)material_delivery::Parser(quoted(name)).parse(); // Reuse strict UTF-8 validation.
}
void channelsValid(std::span<const std::string> channels) {
    require(!channels.empty()&&channels.size()<=maxChannels,"channel count must be 1..128");
    std::set<std::string_view> unique;
    for(const auto& channel:channels){nameValid(channel);require(unique.insert(channel).second,"duplicate channel");}
}
void frameValid(const FacialFrame& frame,std::size_t channels,double previous) {
    timeValid(frame.time);require(frame.time>previous,"frame times must strictly increase");
    require(frame.weights.size()==channels,"frame channel count mismatch");
    for(float w:frame.weights)weightValid(w);
}
std::vector<float> interpolate(const FacialFrame& a,const FacialFrame& b,double time) {
    const float alpha=float(std::clamp((time-a.time)/(b.time-a.time),0.0,1.0));
    std::vector<float> result(a.weights.size());
    for(std::size_t i=0;i<result.size();++i)result[i]=a.weights[i]+(b.weights[i]-a.weights[i])*alpha;
    return result;
}
// Streaming schema reader avoids a multi-million-node intermediate JSON DOM.
// Individual strings reuse the existing strict JSON escape/Unicode parser.
class ClipReader {
public:
    explicit ClipReader(std::string_view source):source_(source){require(source.size()<=maxBytes,"JSON byte budget exceeded");}
    std::shared_ptr<const FacialAnimationClip> read() {
        expect('{');std::set<std::string> fields;std::vector<std::string> channels;std::vector<FacialFrame> frames;double duration=0;
        require(!take('}'),"empty clip document");
        do {
            const auto key=string();require(fields.insert(key).second,"duplicate clip field");expect(':');
            if(key=="version")require(number()==1,"unsupported clip version");
            else if(key=="duration")duration=number();
            else if(key=="channels") {
                expect('[');if(!take(']')){do{require(channels.size()<maxChannels,"too many channels");channels.push_back(string());}while(take(','));expect(']');}
            } else if(key=="frames") {
                expect('[');std::size_t values=0;
                if(!take(']')){do {
                    require(frames.size()<maxFrames,"too many frames");FacialFrame frame;std::set<std::string> keys;expect('{');
                    require(!take('}'),"empty frame");
                    do {
                        auto field=string();require(keys.insert(field).second,"duplicate frame field");expect(':');
                        if(field=="time")frame.time=number();
                        else if(field=="weights"){
                            expect('[');if(!take(']')){do{require(frame.weights.size()<maxChannels&&++values<=maxValues,"weight budget exceeded");const auto value=number();require(value>=-8&&value<=8,"weight out of range");frame.weights.push_back(float(value));}while(take(','));expect(']');}
                        } else require(false,"unknown frame field");
                    }while(take(','));expect('}');require(keys.size()==2,"missing frame field");frames.push_back(std::move(frame));
                }while(take(','));expect(']');}
            } else require(false,"unknown clip field");
        }while(take(','));expect('}');whitespace();require(position_==source_.size(),"trailing JSON data");require(fields.size()==4,"missing clip field");
        return FacialAnimationClip::create(std::move(channels),std::move(frames),duration);
    }
private:
    std::string_view source_;std::size_t position_=0;
    void whitespace(){while(position_<source_.size()&&(source_[position_]==' '||source_[position_]=='\t'||source_[position_]=='\r'||source_[position_]=='\n'))++position_;}
    bool take(char c){whitespace();if(position_<source_.size()&&source_[position_]==c){++position_;return true;}return false;}
    void expect(char c){require(take(c),"invalid JSON structure");}
    std::string string(){
        whitespace();const auto start=position_;expect('"');bool closed=false;
        while(position_<source_.size()) {
            const char c=source_[position_++];if(c=='"'){closed=true;break;}
            if(c=='\\'){require(position_<source_.size(),"truncated string escape");++position_;}
            require(position_-start<=2048,"encoded name exceeds limit");
        }
        require(closed,"unterminated string");return material_delivery::Parser(source_.substr(start,position_-start)).parse().string;
    }
    double number(){
        whitespace();const auto start=position_;
        while(position_<source_.size()&&std::string_view("0123456789-+.eE").find(source_[position_])!=std::string_view::npos)++position_;
        require(position_>start&&position_-start<=64,"invalid number");
        return material_delivery::Parser(source_.substr(start,position_-start)).parse().value();
    }
};
template<class Binding>void bindingValid(const Binding& binding) {
    nameValid(binding.channel);
    require(std::isfinite(binding.scale)&&std::abs(binding.scale)<=8&&std::isfinite(binding.offset)&&std::abs(binding.offset)<=8,"mapping scale/offset out of range");
    require(std::isfinite(binding.minimum)&&std::isfinite(binding.maximum)&&binding.minimum>=-8&&binding.maximum<=8&&binding.minimum<=binding.maximum,"invalid mapping limits");
}
float mapped(float weight,const auto& binding) {
    return float(std::clamp(double(weight)*binding.scale+binding.offset,double(binding.minimum),double(binding.maximum)));
}
}
std::shared_ptr<const FacialAnimationClip> FacialAnimationClip::create(std::vector<std::string> channels,std::vector<FacialFrame> frames,double duration) {
    channelsValid(channels);timeValid(duration);require(!frames.empty()&&frames.size()<=maxFrames,"frame count must be 1..65536");
    require(frames.size()<=maxValues/channels.size(),"clip weight budget exceeded");double previous=-1;
    for(const auto& frame:frames){frameValid(frame,channels.size(),previous);require(frame.time<=duration,"frame exceeds clip duration");previous=frame.time;}
    auto result=std::shared_ptr<FacialAnimationClip>(new FacialAnimationClip);result->channels_=std::move(channels);result->frames_=std::move(frames);result->duration_=duration;return result;
}
std::shared_ptr<const FacialAnimationClip> FacialAnimationClip::fromJson(std::string_view source){return ClipReader(source).read();}
std::string FacialAnimationClip::toJson() const {
    std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(17)<<"{\"version\":1,\"channels\":[";
    for(std::size_t i=0;i<channels_.size();++i){if(i)out<<',';out<<quoted(channels_[i]);}
    out<<"],\"duration\":"<<duration_<<",\"frames\":[";
    for(std::size_t i=0;i<frames_.size();++i){if(i)out<<',';const auto& f=frames_[i];out<<"{\"time\":"<<f.time<<",\"weights\":[";for(std::size_t j=0;j<f.weights.size();++j){if(j)out<<',';out<<std::setprecision(9)<<f.weights[j];}out<<std::setprecision(17)<<"]}";}
    out<<"]}";auto text=out.str();require(text.size()<=maxBytes,"encoded clip byte budget exceeded");return text;
}
std::vector<float> FacialAnimationClip::sample(double time) const {
    timeValid(time);if(time<frames_.front().time)return std::vector<float>(channels_.size(),0);
    const auto next=std::upper_bound(frames_.begin(),frames_.end(),time,[](double t,const FacialFrame& frame){return t<frame.time;});
    if(next==frames_.end())return frames_.back().weights;
    return interpolate(*(next-1),*next,time);
}
std::shared_ptr<const FacialRigMapping> FacialRigMapping::create(std::vector<FacialMorphBinding> morphs,std::vector<FacialBoneBinding> bones) {
    require(!morphs.empty()||!bones.empty(),"empty rig mapping");require(morphs.size()<=128&&bones.size()<=128,"mapping binding budget exceeded");
    std::set<std::string> names;
    for(const auto& m:morphs){bindingValid(m);nameValid(m.target);require(names.insert(m.target).second,"duplicate morph destination");}
    names.clear();for(const auto& b:bones){bindingValid(b);nameValid(b.joint);require(names.insert(b.joint).second,"duplicate bone destination");require(b.minimum>=0&&b.maximum<=1,"bone weights must be in [0,1]");b.delta.matrix();require(b.delta.scale.x>0&&b.delta.scale.y>0&&b.delta.scale.z>0,"bone delta scale must be positive");}
    auto result=std::shared_ptr<FacialRigMapping>(new FacialRigMapping);result->morphs_=std::move(morphs);result->bones_=std::move(bones);return result;
}
FacialAnimationComponent::FacialAnimationComponent(std::string name):Component(std::move(name)){}
FacialAnimationComponent::~FacialAnimationComponent(){stop();}
MeshComponent* FacialAnimationComponent::resolve() const {
    if(!scene()||!target_)return nullptr;
    return dynamic_cast<MeshComponent*>(const_cast<Scene*>(scene())->findComponent(target_));
}
void FacialAnimationComponent::bind(ComponentId target,std::shared_ptr<const FacialRigMapping> mapping) {
    require(scene()&&isRegistered()&&isInitialized()&&mapping,"binding requires an initialized facial component and mapping; synchronize the scene first");
    auto* mesh=dynamic_cast<MeshComponent*>(scene()->findComponent(target));require(mesh&&mesh->mesh,"facial target is not a mesh in this scene");
    require(!mesh->isPendingRemoval(),"facial target is being removed");mesh->mesh->validateMorphTargets();
    // A second facial writer cannot silently race this component.
    const auto checkWriter=[&](const auto& self,const Node& node)->void {
        if(auto* face=dynamic_cast<const FacialAnimationComponent*>(&node);face&&face!=this&&!face->isPendingRemoval())require(face->target()!=target,"mesh already has a facial writer");
        for(const auto& child:node.children())self(self,*child);
    };checkWriter(checkWriter,*scene());
    std::vector<std::size_t> morphs,bones;std::vector<float> original;
    for(const auto& binding:mapping->morphs()){
        std::size_t found=mesh->mesh->morphTargets.size(),matches=0;
        for(std::size_t i=0;i<mesh->mesh->morphTargets.size();++i)if(mesh->mesh->morphTargets[i].name==binding.target){found=i;++matches;}
        require(matches==1,"mapping morph is missing or ambiguous");morphs.push_back(found);original.push_back(mesh->morphWeight(found));
    }
    auto* skeletal=dynamic_cast<SkeletalMeshComponent*>(mesh);
    require(mapping->bones().empty()||skeletal,"bone mapping requires a skeletal mesh");
    if(!mapping->bones().empty()){
        const auto skeleton=skeletal->skeleton().skeleton();require(bool(skeleton),"bone mapping requires a skeleton");
        for(const auto& binding:mapping->bones()){
            std::size_t found=skeleton->joints.size(),matches=0;
            for(std::size_t i=0;i<skeleton->joints.size();++i)if(skeleton->joints[i].name==binding.joint){found=i;++matches;}
            require(matches==1&&skeleton->joints[found].parent>=0,"mapping joint missing, ambiguous or hierarchy root");bones.push_back(found);
        }
    }
    // Rebinding the same mesh must retain the original neutral values, not the live pose.
    if(target==target_&&boundMesh_.lock()==mesh->mesh)for(std::size_t i=0;i<morphs.size();++i)for(std::size_t j=0;j<morphIndices_.size();++j)if(morphs[i]==morphIndices_[j])original[i]=originalWeights_[j];
    stop();target_=target;mapping_=std::move(mapping);boundMesh_=mesh->mesh;morphIndices_=std::move(morphs);boneIndices_=std::move(bones);originalWeights_=std::move(original);
}
void FacialAnimationComponent::play(std::shared_ptr<const FacialAnimationClip> clip) {
    require(bool(clip)&&bool(mapping_)&&resolve(),"play requires a clip and valid binding");
    clip_=std::move(clip);playing_=true;
}
void FacialAnimationComponent::setExpressions(std::vector<FacialExpression> expressions) {
    require(expressions.size()<=16,"expression budget exceeded");
    for(const auto& expression:expressions){
        require(std::isfinite(expression.weight)&&expression.weight>=0&&expression.weight<=1,"expression weight must be [0,1]");
        require(expression.mode==FacialBlendMode::Additive||expression.mode==FacialBlendMode::Override,"invalid expression blend mode");
        require(expression.channels.size()<=128,"expression channel budget exceeded");std::set<std::string_view> names;
        for(const auto& c:expression.channels){nameValid(c.channel);weightValid(c.value);require(names.insert(c.channel).second,"duplicate expression channel");}
    }
    std::stable_sort(expressions.begin(),expressions.end(),[](const auto& a,const auto& b){return a.priority<b.priority;});expressions_=std::move(expressions);
}
bool FacialAnimationComponent::sample(double time) {
    timeValid(time);if(!playing_||!clip_)return false;
    const auto values=clip_->sample(time);return apply(clip_->channels(),values);
}
bool FacialAnimationComponent::apply(std::span<const std::string> channels,std::span<const float> weights) {
    channelsValid(channels);require(channels.size()==weights.size(),"source channel count mismatch");
    for(float value:weights)weightValid(value);
    auto* mesh=resolve();
    if(!mesh||!isActiveInHierarchy()||!mesh->isActiveInHierarchy()||isPendingRemoval()||mesh->isPendingRemoval()||mesh->mesh!=boundMesh_.lock()){
        stop();if(!mesh||mesh->mesh!=boundMesh_.lock()){target_={};mapping_.reset();boundMesh_.reset();}return false;
    }
    if(!mapping_)return false;
    std::map<std::string_view,float,std::less<>> values;
    for(std::size_t i=0;i<channels.size();++i)values.emplace(channels[i],weights[i]);
    for(const auto& expression:expressions_)for(const auto& channel:expression.channels){
        auto& value=values[channel.channel];value=expression.mode==FacialBlendMode::Additive?value+channel.value*expression.weight:value+(channel.value-value)*expression.weight;
    }
    std::vector<float> morphs;for(std::size_t i=0;i<mesh->mesh->morphTargets.size();++i)morphs.push_back(mesh->morphWeight(i));
    for(std::size_t i=0;i<morphIndices_.size();++i){const auto& binding=mapping_->morphs()[i];morphs[morphIndices_[i]]=mapped(values[binding.channel],binding);}
    std::vector<AnimationPoseContribution> bones;
    for(std::size_t i=0;i<boneIndices_.size();++i){const auto& binding=mapping_->bones()[i];bones.push_back({boneIndices_[i],binding.delta,mapped(values[binding.channel],binding)});}
    if(!bones.empty())static_cast<SkeletalMeshComponent*>(mesh)->animation().setPoseContributions(bones);
    mesh->setMorphWeights(morphs);playing_=true;return true;
}
void FacialAnimationComponent::stop() noexcept {
    playing_=false;clip_.reset();
    try {
        if(auto* mesh=resolve();mesh){
            if(mesh->mesh==boundMesh_.lock())for(std::size_t i=0;i<morphIndices_.size();++i)mesh->setMorphWeight(morphIndices_[i],originalWeights_[i]);
            if(!boneIndices_.empty())if(auto* skeletal=dynamic_cast<SkeletalMeshComponent*>(mesh))skeletal->animation().clearPoseContributions();
        }
    }catch(...){} // Teardown cannot throw; a replaced/invalid asset owns its reset.
}
void FacialAnimationComponent::onDetach() noexcept {stop();target_={};mapping_.reset();boundMesh_.reset();}
FacialFrameBuffer::FacialFrameBuffer(std::size_t capacity):capacity_(capacity){require(capacity>=2&&capacity<=4096,"live frame capacity must be 2..4096");}
void FacialFrameBuffer::begin(std::uint64_t utterance,std::vector<std::string> channels) {
    channelsValid(channels);require(utterance>watermark_,"utterance IDs must strictly increase");
    channels_=std::move(channels);frames_.clear();utterance_=watermark_=utterance;lastTime_=sampledTime_=-1;finished_=false;
}
bool FacialFrameBuffer::push(std::uint64_t utterance,std::span<const FacialFrame> frames) {
    if(!utterance_||utterance!=utterance_)return false;
    require(!finished_,"stream already finished");require(frames.size()<=capacity_-frames_.size(),"live frame buffer full");
    double previous=lastTime_;for(const auto& frame:frames){frameValid(frame,channels_.size(),previous);previous=frame.time;}
    // Copy off to the side; allocation failure cannot partially append a batch.
    auto candidate=frames_;for(const auto& frame:frames)candidate.push_back(frame);frames_.swap(candidate);lastTime_=previous;return true;
}
bool FacialFrameBuffer::finish(std::uint64_t utterance){if(!utterance_||utterance!=utterance_)return false;finished_=true;return true;}
void FacialFrameBuffer::cancel() noexcept {utterance_=0;frames_.clear();channels_.clear();lastTime_=sampledTime_=-1;finished_=false;}
std::vector<float> FacialFrameBuffer::sample(double time) {
    timeValid(time);require(time>=sampledTime_,"live audio time cannot move backwards");sampledTime_=time;
    if(frames_.empty()||time<frames_.front().time)return {};
    while(frames_.size()>1&&frames_[1].time<=time)frames_.pop_front();
    return frames_.size()>1?interpolate(frames_[0],frames_[1],time):frames_.front().weights;
}
} // namespace engine
