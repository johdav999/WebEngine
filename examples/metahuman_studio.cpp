#include "metahuman_studio.hpp"
#include "engine/light_component.hpp"
#include "engine/fbx_importer.hpp"
#include "engine/skeletal_mesh_component.hpp"
#include <algorithm>
#include <chrono>

namespace metahuman_studio {
namespace {
struct EmotionChannel {
    std::string_view name;
    float weight;
    float speechScale=1;
};
struct EmotionPreset {
    std::vector<EmotionChannel> channels;
};

// Neutral calibration in the DNA coordinate space, aligned to Edrin's socket.
constexpr Vec3 edrinNeck{0,1.495f,0};
constexpr Vec3 gavinNeck{0,1.48f,-.007f};

std::optional<Vec3> edrinHeadAnchor(const MetaHumanDnaAsset& dna) {
    if(dna.lod()!=0) return {};
    if(dna.name()=="Gavin")return gavinNeck;
    // Ada’s chin starts approximately 12 cm below Gavin’s in her source rig.
    if(dna.name()=="Ada")return Vec3{0,1.358f,-.004f};
    return {};
}

class EdrinHeadSkin final : public MeshComponent {
public:
    EdrinHeadSkin(std::shared_ptr<MetaHumanHeadInstance> instance,std::size_t part,Vec3 neckAnchor)
        :MeshComponent("Edrin fitted head skin",instance->asset()->meshes[part].mesh),
         instance_(std::move(instance)),part_(part),neckAnchor_(neckAnchor),heightOffset_(neckAnchor.y-gavinNeck.y),
         portrait_(mesh),fitted_(crop(*mesh,heightOffset_)) {
        color={1,1,1};
        for(std::size_t i=0;i<mesh->vertices.size();++i) {
            const auto y=mesh->vertices[i].position.y-heightOffset_;
            if(y>=1.43f && y<1.54f) neckVertices_.push_back(i);
        }
    }
    void fitToBody(bool fitted) { mesh=fitted?fitted_:portrait_; }
    std::shared_ptr<const MorphPose> morphPose() const override {
        return mesh==fitted_ && bodyPose_ ? bodyPose_ : instance_->frame()->meshes[part_];
    }
    float neckFlex() const { return neckFlex_; }
    Vec3 neckAnchor() const { return neckAnchor_; }
    Mat4 neutralPlacement() const {
        Transform pose;
        pose.position=edrinNeck-neckAnchor_;
        return pose.matrix();
    }

    void updateFit(const Mat4& chestInHead) {
        const auto& face=instance_->frame()->meshes[part_];
        if(face==sourcePose_ && chestInHead.m==chestInHead_.m) return;
        auto fitted=std::make_shared<MorphPose>(*face);
        fitted->revision=bodyPose_?bodyPose_->revision+1:1;
        float flex=0;
        for(auto index:neckVertices_) {
            auto& vertex=fitted->vertices[index];
            const auto point=vertex.position;
            const auto fit=[&](Vec3 p) {
                const auto shaped=fitNeckShape(p);
                const auto chestWeight=1.f-smooth(1.477f,1.527f,p.y-heightOffset_);
                return shaped+(transformPoint(chestInHead,shaped)-shaped)*chestWeight;
            };
            vertex.position=fit(point);
            const auto difference=vertex.position-fitNeckShape(point);
            flex=std::max(flex,dot(difference,difference));

            // Transport the evaluated tangent frame through the same neck deformation.
            const auto& t=vertex.tangent;
            const Vec3 tangent{t[0],t[1],t[2]};
            const Vec3 bitangent=cross(vertex.normal,tangent)*t[3];
            constexpr float epsilon=.0002f;
            const auto alongTangent=normalized((fit(point+tangent*epsilon)-fit(point-tangent*epsilon))*(.5f/epsilon));
            const auto alongBitangent=normalized((fit(point+bitangent*epsilon)-fit(point-bitangent*epsilon))*(.5f/epsilon));
            const auto normal=normalized(cross(alongTangent,alongBitangent)*t[3]);
            if(dot(normal,normal)>.5f) {
                vertex.normal=normal;
                vertex.tangent={alongTangent.x,alongTangent.y,alongTangent.z,t[3]};
            }
        }
        bodyPose_=std::move(fitted);
        sourcePose_=face;
        chestInHead_=chestInHead;
        neckFlex_=std::sqrt(flex);
    }

private:
    static float smooth(float low,float high,float y) {
        const auto t=std::clamp((y-low)/(high-low),0.f,1.f);
        return t*t*(3.f-2.f*t);
    }

    Vec3 fitNeckShape(Vec3 p) const {
        // Fit the lower neck to the oval lining authored in prepare_edrin_body.py.
        // Keep the upper neck and jaw in their evaluated DNA shape.
        constexpr float radiusX=.071f, radiusZ=.060f;
        const float centerZ=.013f+neckAnchor_.z;
        const auto radial=std::hypot(p.x/radiusX,(p.z-centerZ)/radiusZ);
        if(radial<.05f) return p;
        const Vec3 fitted{p.x/radial,p.y,centerZ+(p.z-centerZ)/radial};
        return p+(fitted-p)*(1.f-smooth(1.476f,1.495f,p.y-heightOffset_));
    }

    static std::shared_ptr<const Mesh> crop(const Mesh& source,float heightOffset) {
        // The collar conceals this edge. Keep the vertex order used by the DNA
        // stream and groom bindings, omitting only hidden lower-neck/shoulder triangles.
        auto result=std::make_shared<Mesh>(source);
        result->indices.clear();
        result->parts.clear();
        for(const auto& part:source.parts) {
            const auto first=std::uint32_t(result->indices.size());
            for(std::size_t i=part.firstIndex;i<part.firstIndex+part.indexCount;i+=3) {
                const auto triangle=std::span(source.indices).subspan(i,3);
                if(std::ranges::any_of(triangle,[&](auto index){
                    return source.vertices[index].position.y-heightOffset>=1.451f;
                })) result->indices.insert(result->indices.end(),triangle.begin(),triangle.end());
            }
            const auto count=std::uint32_t(result->indices.size())-first;
            if(count)result->parts.push_back({first,count,part.materialIndex});
        }
        if(result->indices.empty())throw std::invalid_argument("Head skin has no triangles above the collar");
        result->invalidateBounds();
        return result;
    }
    std::shared_ptr<MetaHumanHeadInstance> instance_;
    std::size_t part_;
    Vec3 neckAnchor_;
    float heightOffset_;
    std::shared_ptr<const Mesh> portrait_,fitted_;
    std::vector<std::size_t> neckVertices_;
    std::shared_ptr<const MorphPose> bodyPose_,sourcePose_;
    Mat4 chestInHead_=Mat4::identity();
    float neckFlex_=0;
};

const EmotionPreset presets[] = {
    {{}}, // Neutral
    {{{"BrowDownLeft", .82f}, {"BrowDownRight", .82f},
               {"EyeSquintLeft", .45f}, {"EyeSquintRight", .45f},
               {"MouthPressLeft", .50f, .25f}, {"MouthPressRight", .50f, .25f}}},
    {{{"BrowInnerUp", .75f}, {"EyeSquintLeft", .14f}, {"EyeSquintRight", .14f},
                 {"MouthFrownLeft", .65f, .35f}, {"MouthFrownRight", .65f, .35f}}},
    {{{"BrowInnerUp", .60f}, {"BrowOuterUpLeft", .72f}, {"BrowOuterUpRight", .72f},
                  {"EyeWideLeft", .75f}, {"EyeWideRight", .75f}, {"JawOpen", .48f, 0}}},
    {{{"BrowInnerUp", .75f}, {"BrowDownLeft", .25f}, {"BrowDownRight", .25f},
              {"EyeWideLeft", .63f}, {"EyeWideRight", .63f},
              {"MouthStretchLeft", .54f, .25f}, {"MouthStretchRight", .54f, .25f}}},
    {{{"NoseSneerLeft", .85f}, {"NoseSneerRight", .55f}, {"CheekSquintLeft", .35f},
                 {"MouthUpperUpLeft", .62f, .35f}, {"MouthUpperUpRight", .42f, .35f}}},
    {{{"BrowOuterUpLeft", .82f}, {"BrowDownRight", .27f},
                    {"EyeSquintRight", .48f}, {"MouthDimpleLeft", .45f, .30f}}},
    {{{"BrowDownLeft", .32f}, {"BrowDownRight", .32f},
                 {"EyeSquintLeft", .22f}, {"EyeSquintRight", .22f},
                 {"MouthPressLeft", .80f, .25f}, {"MouthPressRight", .80f, .25f},
                 {"MouthRollLower", .27f, .25f}}}
};
static_assert(std::size(presets)==static_cast<std::size_t>(MetaHumanEmotion::Count));
}

std::size_t emotionPresetCount() { return std::size(presets); }
std::string_view emotionPresetName(std::size_t index) {
    return metaHumanEmotionName(static_cast<MetaHumanEmotion>(index));
}

Studio::Studio(Scene& scene,std::unique_ptr<AudioBackend> backend):audio(std::move(backend)),scene_(scene){
    scene.ambient={.07f,.075f,.085f};scene.environmentIntensity=.45f;
    // Softbox reflections provide readable corneal catchlights and hair highlights.
    // This is application lighting; the imported materials retain ordinary PBR.
    static const auto portrait=Environment::bake("Portrait softboxes",[](Vec3 d){
        Vec3 c{.12f,.14f,.17f};
        const float z=std::abs(d.z);
        if(z>.25f){float x=d.x/z,y=d.y/z;
            if(x>-.65f&&x<-.18f&&y>.15f&&y<.85f)c=c+Vec3{3.f,2.8f,2.5f};
            if(x>.65f&&x<.9f&&y>-.1f&&y<.65f)c=c+Vec3{1.6f,1.85f,2.3f};
        }return c;
    });scene.environment=portrait;
    camera=&scene.spawn("Camera").addComponent<CameraComponent>();camera->transform.position={0,.1f,1};camera->lookAt({0,0,0});
    auto& light=scene.spawn("Key light").addComponent<LightComponent>("Key",LightType::Directional);light.direction={-.55f,-.55f,-1};light.intensity=2.8f;light.color={1.f,.94f,.87f};keyLight_=light.id();
    auto& fill=scene.spawn("Fill light").addComponent<LightComponent>("Fill",LightType::Directional);fill.intensity=.65f;fill.color={.78f,.86f,1.f};fillLight_=fill.id();
    auto& rim=scene.spawn("Rim light").addComponent<LightComponent>("Rim",LightType::Directional);rim.intensity=.8f;rim.color={.92f,.96f,1.f};rimLight_=rim.id();
}
void Studio::loadHead(std::span<const std::byte> bytes){
    auto candidate=MetaHumanHeadAsset::load(bytes);auto runtime=std::make_shared<MetaHumanHeadInstance>(candidate);
    FacialPerformance next(candidate->performance);auto& actor=scene_.spawn("MetaHuman head");
    std::vector<ComponentId> hairComponents;
    ComponentId fittedSkin;
    try {
        const auto anchor=edrinHeadAnchor(*candidate->dna);
        for(std::size_t i=0;i<candidate->meshes.size()+candidate->hair.size()+candidate->strands.size();++i) {
            if(anchor && i<candidate->meshes.size() && candidate->meshes[i].name=="head_lod0_mesh") {
                fittedSkin=actor.addComponent<EdrinHeadSkin>(runtime,i,*anchor).id();
                continue;
            }
            auto& part=actor.addComponent<MetaHumanMeshComponent>("Head part "+std::to_string(i),runtime,i);
            if(i>=candidate->meshes.size())hairComponents.push_back(part.id());
        }
    }
    catch(...){actor.destroy();throw;}
    if(auto* old=scene_.findActor(actor_))old->destroy();actor_=actor.id();fittedSkin_=fittedSkin;setCharacterView(CharacterView::Portrait);stop();asset=std::move(candidate);head=std::move(runtime);performance_=std::move(next);smile=blink=0;gazeEnabled=false;hairComponents_=std::move(hairComponents);hairVisible=true;hairPhysics=true;hairWind=.2f;
    emotionPreset_=0;
    emotionIntensity_=1;
    appliedEmotionMix_={};
    appliedSmile_=0;
    speakingExpression_=false;
    MeshBounds bounds;for(const auto& m:asset->meshes){const auto& b=m.mesh->localBounds();if(!b.valid)continue;if(!bounds.valid)bounds=b;else{bounds.minimum={std::min(bounds.minimum.x,b.minimum.x),std::min(bounds.minimum.y,b.minimum.y),std::min(bounds.minimum.z,b.minimum.z)};bounds.maximum={std::max(bounds.maximum.x,b.maximum.x),std::max(bounds.maximum.y,b.maximum.y),std::max(bounds.maximum.z,b.maximum.z)};}}
    const auto& gaze=asset->performance.gaze;
    if(bounds.valid){portraitCenter_=(bounds.minimum+bounds.maximum)*.5f;float size=std::max(bounds.maximum.y-bounds.minimum.y,bounds.maximum.x-bounds.minimum.x);portraitDistance_=std::max(.3f,size*1.6f);orbit(0);}
    if(auto* light=dynamic_cast<LightComponent*>(scene_.findComponent(keyLight_)))light->direction=gaze.forward*-1.f+gaze.up*-.55f+gaze.right*.55f;
    if(auto* light=dynamic_cast<LightComponent*>(scene_.findComponent(fillLight_)))light->direction=gaze.forward*-.65f+gaze.up*-.15f+gaze.right*-.8f;
    if(auto* light=dynamic_cast<LightComponent*>(scene_.findComponent(rimLight_)))light->direction=gaze.forward*.6f+gaze.up*-.4f+gaze.right*-.7f;
}
namespace {
SkeletalMeshComponent* bodyMesh(Scene& scene,ComponentId id) {
    return dynamic_cast<SkeletalMeshComponent*>(scene.findComponent(id));
}
}

bool Studio::supportsBody() const {
    return bool(fittedSkin_);
}

void Studio::loadBody(std::span<const std::byte> bytes) {
    if(!supportsBody()) throw std::invalid_argument("The selected head has no Edrin collar fit");
    if(hasBody()) return;
    if(bytes.empty() || bytes.size()>16*1024*1024)
        throw std::invalid_argument("Invalid Edrin FBX size");
    auto mesh=FbxImporter::loadMemory(bytes);
    const auto& rig=mesh->skeleton;
    if(!rig || mesh->skin.empty() || rig->clips.empty() || rig->bindings.size()<2)
        throw std::invalid_argument("Edrin FBX needs a skin and a body animation");
    const auto bindingIndex=[&](std::string_view name) {
        const auto it=std::find_if(rig->bindings.begin()+1,rig->bindings.end(),[&](const SkinBinding& value){
            return rig->joints[value.joint].name==name;
        });
        if(it==rig->bindings.end()) throw std::invalid_argument("Edrin FBX needs a "+std::string(name)+" skin binding");
        return std::size_t(it-rig->bindings.begin());
    };
    const auto index=bindingIndex("HeadSocket"),chestIndex=bindingIndex("Chest");
    const auto bindingToJoint=inverseAffine(rig->bindings[index].inverseBind);
    auto& actor=scene_.spawn("Edrin FBX body");
    actor.setEnabled(false);
    try {
        auto& body=actor.addComponent<SkeletalMeshComponent>("Skinned Edrin body",std::move(mesh));
        const auto bindJoint=body.skinPose()->bones[index].transform*bindingToJoint;
        const auto bindHeadJointInverse=inverseAffine(bindJoint);
        const auto chestBindInverse=inverseAffine(body.skinPose()->bones[chestIndex].transform);
        body.animation().play(0);
        body.animation().pause();
        bodyActor_=actor.id();
        bodyMesh_=body.id();
        headBinding_=index;
        chestBinding_=chestIndex;
        chestBindInverse_=chestBindInverse;
        headBindingToJoint_=bindingToJoint;
        bindHeadJointInverse_=bindHeadJointInverse;
    } catch(...) {
        actor.destroy();
        throw;
    }
}

void Studio::setCharacterView(CharacterView view) {
    if(view!=CharacterView::Portrait && (!supportsBody() || !hasBody()))
        throw std::invalid_argument("Load the Edrin body and a fitted head first");
    view_=view;
    if(auto* skin=dynamic_cast<EdrinHeadSkin*>(scene_.findComponent(fittedSkin_)))
        skin->fitToBody(view!=CharacterView::Portrait);
    if(auto* actor=scene_.findActor(bodyActor_)) actor->setEnabled(view!=CharacterView::Portrait);
    updateBodyPlayback();
    if(view==CharacterView::Portrait) {
        if(auto* actor=scene_.findActor(actor_)) actor->setLocalTransform({});
    } else {
        updateBodyAttachment();
    }
    orbit(viewAngle_);
}

void Studio::setBodyMotion(bool enabled) {
    bodyMotion_=enabled;
    updateBodyPlayback();
}

void Studio::seekBody(double seconds) {
    auto* body=bodyMesh(scene_,bodyMesh_);
    if(!body || view_==CharacterView::Portrait || bodyMotion_ ||
       !std::isfinite(seconds) || seconds<0 || seconds>body->mesh->skeleton->clips.front().duration)
        throw std::invalid_argument("Pause the visible body and seek within its clip");
    body->animation().seek(seconds);
    updateBodyAttachment();
}

void Studio::updateBodyPlayback() {
    if(auto* body=bodyMesh(scene_,bodyMesh_)) {
        if(bodyMotion_ && !suspended_ && view_!=CharacterView::Portrait) body->animation().resume();
        else body->animation().pause();
    }
}

void Studio::updateBodyAttachment() {
    if(view_==CharacterView::Portrait) return;
    auto* body=bodyMesh(scene_,bodyMesh_);
    auto* actor=scene_.findActor(actor_);
    auto* skin=dynamic_cast<EdrinHeadSkin*>(scene_.findComponent(fittedSkin_));
    if(!body || !actor || !skin) return;
    const auto palette=body->skinPose();
    const auto bodyWorld=body->worldMatrix();
    const auto neutral=skin->neutralPlacement();
    const auto headWorld=bodyWorld*palette->bones[headBinding_].transform*headBindingToJoint_*bindHeadJointInverse_*neutral;
    actor->setWorldTransform(headWorld);
    const auto chestWorld=bodyWorld*palette->bones[chestBinding_].transform*chestBindInverse_*neutral;
    skin->updateFit(inverseAffine(headWorld)*chestWorld);
}

BodyStatus Studio::bodyStatus() const {
    if(view_==CharacterView::Portrait) return {};
    auto* body=bodyMesh(scene_,bodyMesh_);
    auto* actor=scene_.findActor(actor_);
    auto* fitted=dynamic_cast<EdrinHeadSkin*>(scene_.findComponent(fittedSkin_));
    if(!body || !actor || !fitted) return {};
    const auto skin=body->skinPose();
    const auto world=actor->worldMatrix();
    const auto socket=transformPoint(body->worldMatrix()*skin->bones[headBinding_].transform,edrinNeck);
    const auto anchor=transformPoint(world,fitted->neckAnchor());
    const auto error=anchor-socket;
    return {body->animation().time(),skin->revision,anchor,
            transformDirection(world,asset->performance.gaze.forward),std::sqrt(dot(error,error)),fitted->neckFlex()};
}

void Studio::setHairVisible(bool visible){for(auto id:hairComponents_)if(auto* part=dynamic_cast<MeshComponent*>(scene_.findComponent(id)))part->visibilityMask=visible?1u:0u;hairVisible=visible;}
void Studio::setHairPhysics(bool enabled){if(head)head->setHairPhysicsEnabled(enabled);hairPhysics=enabled;}
void Studio::setHairWind(float acceleration){if(!std::isfinite(acceleration)||acceleration<0||acceleration>4)throw std::invalid_argument("Invalid hair wind");if(head)head->setHairWind({acceleration,0,acceleration*.4f});hairWind=acceleration;}
void Studio::orbit(float degrees) {
    if(!std::isfinite(degrees)||degrees< -180||degrees>180) throw std::invalid_argument("Invalid view angle");
    viewAngle_=degrees;
    if(!asset) return;
    auto center=portraitCenter_;
    float distance=portraitDistance_;
    if(view_==CharacterView::FullBody) {
        center={0,.89f,0};
        distance=2.56f;
    } else if(view_==CharacterView::UpperBody) {
        center={0,1.53f,0};
        distance=.83f;
    }
    const auto& gaze=asset->performance.gaze;
    const float angle=degrees*pi/180;
    camera->transform.position=center+(gaze.forward*std::cos(angle)+gaze.right*std::sin(angle))*distance;
    camera->lookAt(center);
}

void Studio::SpeechActivity::reset(std::uint32_t rate,std::size_t maxFrames) {
    rate_=rate;
    binFrames_=std::max(1u,rate/100);
    framesInBin_=0;
    energy_=0;
    bins_.clear();
    bins_.reserve(maxFrames/binFrames_+1);
}

void Studio::SpeechActivity::append(std::span<const float> samples,std::uint32_t channels) {
    // Ten-millisecond RMS bins on the source timeline. About -66 dBFS
    // separates digital silence from quiet consonants in the dialogue signal.
    constexpr double silenceRms=.0005;
    const auto markBin=[&] {
        bins_.back()=energy_>=silenceRms*silenceRms*framesInBin_*channels;
    };
    for(std::size_t frame=0;frame<samples.size();frame+=channels) {
        if(!framesInBin_) bins_.push_back(false);
        for(std::size_t channel=0;channel<channels;++channel) {
            const double sample=samples[frame+channel];
            energy_+=sample*sample;
        }
        if(++framesInBin_==binFrames_) {
            markBin();
            framesInBin_=0;
            energy_=0;
        }
    }
    if(framesInBin_) markBin();
}

float Studio::SpeechActivity::weightAt(double seconds) const {
    if(bins_.empty()) return 0;
    const double binsPerSecond=double(rate_)/binFrames_;
    const double position=seconds*binsPerSecond;
    const double lead=.03*binsPerSecond, release=.06*binsPerSecond;
    const auto first=std::size_t(std::max(0.,position-release));
    const auto end=std::min(bins_.size(),std::size_t(position+lead)+1);
    double weight=0;
    for(auto bin=first;bin<end;++bin) {
        if(!bins_[bin]) continue;
        const double distance=position<bin?(bin-position)/lead:(position-(bin+1))/release;
        weight=std::max(weight,std::clamp(1-distance,0.,1.));
    }
    return float(weight*weight*(3-2*weight));
}

void Studio::loadSpeech(std::shared_ptr<const SoundAsset> sound,std::shared_ptr<const FacialAnimationClip> clip,
                        MetaHumanEmotionTimeline timeline) {
    if(!sound||!clip) throw std::invalid_argument("Speech needs sound and facial curves");
    if(!timeline.keys().empty()) timeline.validateDuration(sound->duration());
    SpeechActivity activity;
    activity.reset(sound->sampleRate(),sound->samples().size()/sound->channels());
    activity.append(sound->samples(),sound->channels());
    stop();
    bakedActivity_=std::move(activity);
    sound_=std::move(sound);
    clip_=std::move(clip);
    timeline_=std::move(timeline);
}
void Studio::replaceEmotionTimeline(MetaHumanDialogueLine& line, MetaHumanEmotionTimeline timeline) {
    if(!sound_) throw std::invalid_argument("Load a dialogue line first");
    timeline.validateDuration(sound_->duration());
    timeline_=timeline;
    line.emotionTimeline=std::move(timeline);
}
void Studio::editEmotionKey(MetaHumanDialogueLine& line, double time, bool remove) {
    auto edited=line.emotionTimeline;
    if(remove) {
        if(!edited.remove(time)) throw std::invalid_argument("No emotion tag at that time");
    } else {
        edited.tag({time,static_cast<MetaHumanEmotion>(emotionPreset_),emotionIntensity_},recordingDuration());
    }
    replaceEmotionTimeline(line,std::move(edited));
}
void Studio::importEmotionTimeline(MetaHumanDialogueLine& line, std::string_view json) {
    replaceEmotionTimeline(line,parseMetaHumanEmotionTimeline(json,line,recordingDuration()));
}
void Studio::play(){if(!head||!sound_||!clip_)throw std::invalid_argument("Load a head and recording first");stop();suspend(false);voice=audio.play(sound_);if(!voice)throw std::runtime_error("Audio playback unavailable");}
void Studio::stop(){if(voice)audio.stop(voice);voice={};incoming_.cancel();expected_=0;begun_=ended_=hasFrames_=live_=false;audioFrames_=0;sourceSeconds=0;speechArticulation_=0;}
void Studio::suspend(bool paused){suspended_=paused;updateBodyPlayback();audio.backend().suspend(paused);if(!paused)audio.backend().activate();}
void Studio::applyExpressions(const MetaHumanEmotionWeights& weights, bool speaking) {
    FacialExpression layer;
    layer.mode=FacialBlendMode::Additive;
    for(std::size_t preset=1;preset<weights.size();++preset){
        if(weights[preset]==0) continue;
        for(const auto& channel:presets[preset].channels){
            const float weight=channel.weight*weights[preset]*(speaking?channel.speechScale:1.f);
            if(weight==0) continue;
            const auto existing=std::find_if(layer.channels.begin(),layer.channels.end(),
                [&](const auto& value){return value.channel==channel.name;});
            if(existing==layer.channels.end()) layer.channels.push_back({std::string(channel.name),weight});
            else existing->value+=weight;
        }
    }
    if(smile>0){
        layer.channels.push_back({"MouthSmileLeft",smile});
        layer.channels.push_back({"MouthSmileRight",smile});
    }
    if(layer.channels.empty()) performance_.setExpressions({});
    else performance_.setExpressions({std::move(layer)});
    speakingExpression_=speaking;
    appliedEmotionMix_=weights;
    appliedSmile_=smile;
}

void Studio::setEmotion(std::size_t preset, float intensity) {
    if(preset>=emotionPresetCount()||!std::isfinite(intensity)||intensity<0||intensity>1)
        throw std::invalid_argument("Invalid emotion preset or intensity");
    emotionPreset_=preset;
    emotionIntensity_=intensity;
}

void Studio::expressions(float s,float b) {
    if(!std::isfinite(s)||!std::isfinite(b)||s<0||s>1||b<0||b>1)
        throw std::invalid_argument("Invalid expression");
    smile=s;
    blink=b;
}
void Studio::gaze(float x,float y,bool enabled){if(!std::isfinite(x)||!std::isfinite(y)||std::abs(x)>1||std::abs(y)>1)throw std::invalid_argument("Invalid gaze");gazeX=x;gazeY=y;gazeEnabled=enabled;}
void Studio::automaticBlink(bool enabled){auto settings=performance_.settings();settings.blinkOwner=enabled?FacialBlinkOwner::Procedural:FacialBlinkOwner::Source;performance_.configure(settings);}
void Studio::update(double dt){
    if(!std::isfinite(dt)||dt<0)throw std::invalid_argument("Invalid presentation delta");audio.update(dt,&scene_);if(!head||(suspended_&&voice)){updateBodyAttachment();return;}
    if(suspended_)dt=0; // Stop and line changes still remove the old speech pose.
    presentationSeconds+=dt;
    auto snap=snapshot();std::vector<FacialChannelValue> speech;
    speechArticulation_=0;
    if(voice&&(snap.state==AudioPlaybackState::Playing||snap.state==AudioPlaybackState::Suspended||snap.state==AudioPlaybackState::Buffering)){
        sourceSeconds=snap.sourceSeconds;
        const auto values=live_?incoming_.sample(sourceSeconds):clip_->sample(sourceSeconds);
        const auto& names=live_?incoming_.channels():clip_->channels();
        speechArticulation_=(live_?liveActivity_:bakedActivity_).weightAt(sourceSeconds);
        for(std::size_t i=0;i<values.size();++i) {
            const auto& name=names[i];
            const auto oral=name.starts_with("Jaw")||name.starts_with("jaw")||
                            name.starts_with("Mouth")||name.starts_with("mouth")||
                            name.starts_with("Tongue")||name.starts_with("tongue");
            speech.push_back({name,oral?values[i]*speechArticulation_:values[i]});
        }
    }else if(voice&&snap.state==AudioPlaybackState::Finished){sourceSeconds=snap.sourceSeconds;voice={};live_=false;}
    MetaHumanEmotionWeights weights{};
    if(voice&&!live_&&timelineEnabled_&&!timeline_.keys().empty()) {
        weights=timeline_.sample(sourceSeconds);
    } else if(emotionPreset_!=0) {
        weights[emotionPreset_]=emotionIntensity_;
    }
    if(weights!=appliedEmotionMix_||smile!=appliedSmile_||speakingExpression_!=bool(voice))
        applyExpressions(weights,bool(voice));
    std::optional<Vec3> target;const auto& g=performance_.settings().gaze;if(gazeEnabled)target=(g.leftEye+g.rightEye)*.5f+g.forward+g.right*gazeX+g.up*gazeY;
    auto composed=performance_.sample(presentationSeconds,speech,1,target,blink>0?std::optional<float>{blink}:std::nullopt);
    const auto start=std::chrono::steady_clock::now();head->evaluate(composed,std::min(dt,1.0));evaluationMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();output=std::move(composed);
    updateBodyAttachment();
}
void Studio::expect(std::uint64_t id){if(!head)throw std::invalid_argument("Load a head first");if(!id||id<=watermark_||id>9007199254740991ULL)throw std::invalid_argument("Utterance IDs must increase");stop();expected_=watermark_=id;suspend(false);}
bool Studio::receive(std::string_view line){
    auto message=decodeFacialStreamMessage(line);if(!expected_||message.utterance!=expected_)return true;if(ended_)throw std::invalid_argument("Message after stream end");using Type=FacialStreamMessage::Type;
    if(message.type==Type::Error)throw std::runtime_error(message.error);
    if(message.type==Type::Begin) {
        if(begun_) throw std::invalid_argument("Duplicate stream header");
        liveActivity_.reset(message.sampleRate,std::size_t(message.sampleRate)*maxLiveSeconds_);
        incoming_.begin(expected_,message.channels);
        AudioPcmQueueOptions queue;
        queue.sampleRate=sampleRate_=message.sampleRate;
        queue.maxBufferedFrames=sampleRate_*8;
        voice=audio.playPcmQueue(queue);
        if(!voice) throw std::runtime_error("PCM queue unavailable");
        begun_=live_=true;
        return true;
    }
    if(!begun_)throw std::invalid_argument("Missing stream header");
    if(message.type==Type::Frames){if(incoming_.size()+message.frames.size()>4096)return false;auto ok=incoming_.push(expected_,message.frames);hasFrames_|=ok;return ok;}
    if(message.type==Type::Audio) {
        const auto first=std::uint64_t(std::llround(message.time*sampleRate_));
        if(first!=audioFrames_||audioFrames_+message.samples.size()>std::uint64_t(sampleRate_)*maxLiveSeconds_)
            throw std::invalid_argument("Invalid PCM sequence");
        if(!audio.appendPcm(voice,first,message.samples)) return false;
        liveActivity_.append(message.samples,1);
        audioFrames_+=message.samples.size();
        return true;
    }
    if(message.type==Type::End){if(!audioFrames_||!hasFrames_)throw std::invalid_argument("Empty speech stream");incoming_.finish(expected_);if(!audio.finishPcm(voice))throw std::runtime_error("Cannot finish PCM");ended_=true;return true;}
    throw std::invalid_argument("Unknown stream message");
}
}
