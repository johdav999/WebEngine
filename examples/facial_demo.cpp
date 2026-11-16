#include "facial_demo.hpp"
#include "engine/light_component.hpp"
#include <algorithm>
#include <chrono>
#include <utility>

namespace facial_demo {
namespace {
using ChannelOverrides=std::map<std::string,std::pair<std::string,float>,std::less<>>;

char lowerAscii(char ch) {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

bool sameChannelIgnoringCase(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, {}, lowerAscii, lowerAscii);
}

std::string_view morphChannel(std::string_view target) {
    const auto slash = target.rfind('/');
    return slash == std::string_view::npos ? target : target.substr(slash + 1);
}

// Exact names take precedence. An ambiguous spelling needs an explicit mapping.
std::string_view streamChannel(std::string_view name, std::span<const std::string> channels) {
    if (std::ranges::find(channels, name) != channels.end()) return name;
    std::string_view match;
    for (const auto& channel : channels) {
        if (!sameChannelIgnoringCase(name, channel)) continue;
        if (!match.empty()) return name;
        match = channel;
    }
    return match.empty() ? name : match;
}

std::shared_ptr<const FacialRigMapping> makeMapping(
    const Mesh& mesh, float gain, const ChannelOverrides& overrides,
    std::span<const std::string> channels = {}) {
    if(!std::isfinite(gain)||gain<0||gain>3)throw std::invalid_argument("Jaw strength must be 0..3");
    std::vector<FacialMorphBinding> bindings;
    for(const auto& morph:mesh.morphTargets){
        const auto override=overrides.find(morph.name);
        // The GLB importer prefixes targets with the node name. Preserve that
        // target identity and match the authored clip or live source separately.
        const auto channel = morphChannel(morph.name);
        auto source = streamChannel(morph.name, channels);
        if (source == morph.name && std::ranges::find(channels, source) == channels.end()) {
            source = streamChannel(channel, channels);
        }
        if (override != overrides.end()) source = override->second.first;
        const float scale=override==overrides.end()?1:override->second.second;
        bindings.push_back({std::string(source),morph.name,(sameChannelIgnoringCase(channel,"jawOpen")?gain:1)*scale});
    }
    return FacialRigMapping::create(std::move(bindings));
}

FacialExpression makeExpression(float smile, float blink, std::span<const std::string> channels) {
    FacialExpression expression;
    expression.priority = 10;
    expression.mode = FacialBlendMode::Additive;
    for (auto [name, value] : { std::pair{"mouthSmileLeft", smile}, {"mouthSmileRight", smile},
                               {"eyeBlinkLeft", blink}, {"eyeBlinkRight", blink} }) {
        expression.channels.push_back({std::string(streamChannel(name, channels)), value});
    }
    return expression;
}
}
std::shared_ptr<const Mesh> makeCharacter() {
    auto mesh=std::make_shared<Mesh>();
    auto rig=std::make_shared<Skeleton>();
    rig->joints={{"Body",-1,{}},{"Head",0,{{0,2,0},{1,1,1},{}}},{"Jaw",1,{}}};
    rig->bindings={{0,Mat4::identity()},{0,Mat4::identity()},{1,Transform{{0,-2,0}}.matrix()},{2,Transform{{0,-2,0}}.matrix()}};
    AnimationClip idle;idle.name="Breathing";idle.duration=4;idle.frameCount=5;
    for(int i=0;i<5;++i){const float phase=float(i)*pi*.5f;JointPose body,head=rig->joints[1].bindPose,jaw;
        body.translation={std::sin(phase)*.025f,std::sin(phase)*.025f,0};
        head.rotation={0,0,std::sin(phase)*.015f,1};idle.frames.insert(idle.frames.end(),{body,head,jaw});}
    rig->clips.push_back(std::move(idle));rig->validate();mesh->skeleton=rig;
    for(const char* name:{"jawOpen","mouthPucker","mouthSmileLeft","eyeBlinkLeft"})mesh->morphTargets.push_back(MorphTarget{name});
    auto add=[&](Vec3 position,Vec3 scale,Vec3 color,int kind=0,std::uint32_t joint=2) {
        auto source=Mesh::sphere(32,18);auto material=std::make_shared<Material>();material->baseColor=color;material->roughness=.75f;
        const auto first=std::uint32_t(mesh->indices.size()),base=std::uint32_t(mesh->vertices.size());
        const auto materialIndex=std::uint32_t(mesh->materials.size());mesh->materials.push_back(material);
        for(auto vertex:source->vertices){const auto unit=vertex.position*2.f;vertex.position={position.x+unit.x*scale.x,position.y+unit.y*scale.y,position.z+unit.z*scale.z};
            vertex.normal=normalized(Vec3{unit.x/scale.x,unit.y/scale.y,unit.z/scale.z});mesh->vertices.push_back(vertex);
            mesh->skin.push_back({{joint,0,0,0},{1,0,0,0}});
            Vec3 jaw{},pucker{},smile{},blink{};
            if(kind==1){jaw.y=unit.y*.24f-.10f;pucker.x=-unit.x*.14f;pucker.z=.05f;smile.x=unit.x*.13f;smile.y=std::abs(unit.x)*.10f;}
            if(kind==2){jaw.y=-.15f;pucker.x=-unit.x*.08f;}
            if(kind==3){blink.y=-unit.y*scale.y*.94f;}
            const Vec3 deltas[]{jaw,pucker,smile,blink};for(int k=0;k<4;++k)mesh->morphTargets[k].positions.push_back(deltas[k]);}
        for(auto index:source->indices)mesh->indices.push_back(base+index);
        mesh->parts.push_back({first,std::uint32_t(source->indices.size()),materialIndex});
    };
    add({0,.75f,0},{.65f,.85f,.35f},{.12f,.36f,.48f},0,1);
    add({0,1.65f,0},{.22f,.4f,.23f},{.64f,.36f,.24f});
    add({0,2.15f,0},{.69f,.82f,.58f},{.78f,.49f,.32f});
    add({-.7f,2.14f,0},{.13f,.23f,.13f},{.72f,.40f,.27f});add({.7f,2.14f,0},{.13f,.23f,.13f},{.72f,.40f,.27f});
    add({0,2.72f,-.07f},{.69f,.34f,.56f},{.10f,.065f,.06f});
    for(float x:{-.25f,.25f}){add({x,2.35f,.51f},{.18f,.13f,.1f},{.96f,.94f,.87f},3);add({x,2.35f,.61f},{.07f,.08f,.035f},{.05f,.14f,.16f},3);
        add({x,2.55f,.52f},{.20f,.035f,.055f},{.15f,.08f,.07f});}
    add({0,2.14f,.58f},{.12f,.17f,.17f},{.74f,.43f,.28f});
    add({0,1.90f,.56f},{.28f,.072f,.09f},{.38f,.12f,.11f},1);
    add({0,1.90f,.635f},{.235f,.036f,.027f},{.045f,.02f,.025f},1);
    add({0,1.91f,.66f},{.17f,.02f,.02f},{.95f,.9f,.78f},2);
    mesh->generateTangents();mesh->validateMorphTargets();return mesh;
}
std::shared_ptr<const SoundAsset> pcm16(std::span<const std::byte> bytes,std::uint32_t rate){
    if(bytes.empty()||bytes.size()%2||bytes.size()>32*1024*1024)throw std::invalid_argument("Invalid PCM16 fixture");
    std::vector<float> samples; samples.reserve(bytes.size()/2);
    for(std::size_t i=0;i<bytes.size();i+=2){const auto word=std::uint16_t(std::to_integer<unsigned>(bytes[i])|(std::to_integer<unsigned>(bytes[i+1])<<8));samples.push_back(float(static_cast<std::int16_t>(word))/32768.f);}
    return SoundAsset::create(rate,1,samples);
}
Demo::Demo(Scene& scene,std::unique_ptr<AudioBackend> backend):audio(std::move(backend)),scene_(scene){
    scene.ambient={.30f,.32f,.38f};
    camera=&scene.spawn("Camera").addComponent<CameraComponent>();camera->transform.position={0,1.8f,6};camera->lookAt({0,1.6f,0});
    auto& light=scene.spawn("Key light").addComponent<LightComponent>("Key",LightType::Directional);light.direction={-.4f,-.7f,-1};light.intensity=2.1f;
    auto& actor=scene.spawn("Speaker");character=&actor.addComponent<SkeletalMeshComponent>("Character",makeCharacter());character->color={1,1,1};
    face=&actor.addComponent<FacialAnimationComponent>();scene.synchronize();mapping(1);character->animation().play(0);
}
// Hosts may have already shut down/destroyed the scene before this owner dies.
// FacialAnimationComponent performs its own teardown; never borrow it here.
Demo::~Demo(){audio.stopAll();}
void Demo::load(std::shared_ptr<const SoundAsset> s,std::shared_ptr<const FacialAnimationClip> c){
    if(!s||!c||std::abs(s->duration()-c->duration())>.25)throw std::invalid_argument("Speech and facial clip durations must match within 250 ms");
    auto map = makeMapping(*character->mesh, jawGain, channelOverrides_, c->channels());
    stop();
    face->bind(character->id(), std::move(map));
    face->setExpressions({makeExpression(smile, blink, c->channels())});
    sound=std::move(s);clip=std::move(c);error.clear();
}
std::span<const std::string> Demo::sourceChannels() const {
    if (live) return incoming.channels();
    if (clip) return clip->channels();
    return {};
}
void Demo::mapping(float gain){
    auto map=makeMapping(*character->mesh,gain,channelOverrides_,sourceChannels());face->bind(character->id(),map);jawGain=gain;
    if(clip&&!live)face->play(clip);
}
void Demo::mapChannel(std::string target,std::string source,float scale){
    if(std::none_of(character->mesh->morphTargets.begin(),character->mesh->morphTargets.end(),[&](const auto& morph){return morph.name==target;}))throw std::invalid_argument("Unknown target morph");
    auto candidate=channelOverrides_;candidate.insert_or_assign(std::move(target),std::pair{std::move(source),scale});
    auto map=makeMapping(*character->mesh,jawGain,candidate,sourceChannels());face->bind(character->id(),std::move(map));channelOverrides_=std::move(candidate);
    if(clip&&!live){face->play(clip);if(!voice)preview=true;if(!voice||snapshot().state==AudioPlaybackState::Playing)face->sample(sourceTime);}
    constrainMouthClosure();
}
void Demo::replaceModel(std::shared_ptr<const Mesh> asset, bool portrait){
    if(!asset||asset->morphTargets.empty())throw std::invalid_argument("Choose a model with named facial morph targets");
    asset->validateMorphTargets();if(asset->skeleton)asset->skeleton->validate();
    const auto bounds = asset->localBounds();
    const Vec3 size = bounds.maximum - bounds.minimum;
    const float extent = std::max({size.x, size.y, size.z});
    if (!bounds.valid || !std::isfinite(extent) || extent <= .00001f) {
        throw std::invalid_argument("The character has invalid mesh bounds");
    }
    const auto recordedChannels = clip ? std::span<const std::string>{clip->channels()} : std::span<const std::string>{};
    auto candidateMapping=makeMapping(*asset,jawGain,channelOverrides_,recordedChannels);
    stop();character->mesh=std::move(asset);character->synchronizeSkeleton();face->bind(character->id(),std::move(candidateMapping));
    mouthClosureTargets_.reset();
    if (portrait) {
        const auto& targets = character->mesh->morphTargets;
        const auto jaw = std::ranges::find(targets, "EdrinVale/jawOpen", &MorphTarget::name);
        if (jaw != targets.end()) {
            std::vector<std::size_t> closure;
            for (std::size_t i = 0; i < targets.size(); ++i) {
                if (sameChannelIgnoringCase(morphChannel(targets[i].name), "mouthClose")) closure.push_back(i);
            }
            mouthClosureTargets_ = std::pair{std::size_t(jaw - targets.begin()), std::move(closure)};
        }
    }
    if(character->mesh->skeleton&&!character->mesh->skeleton->clips.empty())character->animation().play(0);

    // The bundled full figure uses an upper-body portrait so the facial motion is visible.
    // Imported alternatives use the complete mesh bounds.
    Vec3 focus = (bounds.minimum + bounds.maximum) * .5f;
    float viewHeight = extent * 1.35f;
    if (portrait) {
        focus.y = bounds.maximum.y - size.y * .09f;
        viewHeight = size.y * .30f;
    }
    constexpr float verticalFov = pi / 4;
    const float distance = viewHeight / (2 * std::tan(verticalFov * .5f));
    camera->setPerspective(verticalFov, extent * .01f, extent * 10.f);
    camera->transform.position = {focus.x, focus.y, bounds.maximum.z + distance};
    camera->lookAt(focus);
}
float Demo::morphWeight(std::string_view target) const {
    const auto& morphs = character->mesh->morphTargets;
    const auto shape = std::ranges::find(morphs, target, &MorphTarget::name);
    if (shape != morphs.end()) return character->morphWeight(static_cast<std::size_t>(shape - morphs.begin()));
    float weight = 0.0f;
    for (std::size_t i = 0; i < morphs.size(); ++i) {
        if (!sameChannelIgnoringCase(morphChannel(morphs[i].name), target)) continue;
        weight = std::max(weight, character->morphWeight(i));
    }
    return weight;
}
void Demo::constrainMouthClosure() {
    if (!mouthClosureTargets_) return;
    const auto& [jaw, closure] = *mouthClosureTargets_;
    // Edrin's corrective shape cancels jaw-driven lip separation. Limit it to
    // the evaluated jaw weight so excess closure cannot turn the lips inside out.
    for (const auto close : closure) {
        character->setMorphWeight(close, std::min(character->morphWeight(close), character->morphWeight(jaw)));
    }
}
void Demo::expressions(float s,float b){
    if(!std::isfinite(s)||!std::isfinite(b)||s<0||s>1||b<0||b>1)throw std::invalid_argument("Expression values must be 0..1");
    face->setExpressions({makeExpression(s,b,sourceChannels())});smile=s;blink=b;
    if(!voice&&clip){preview=true;face->play(clip);face->sample(sourceTime);}
    constrainMouthClosure();
}
void Demo::play(double offset,bool activate){
    if(!sound||!clip)throw std::runtime_error("Load matching speech and facial curves first");
    stop();face->play(clip);AudioPlayOptions options;options.offsetSeconds=offset;options.playbackRate=rate;
    voice=audio.play(sound,options);if(!voice){face->stop();throw std::runtime_error("Audio voice could not start");}
    sourceTime=offset;audio.backend().suspend(false);if(activate)audio.backend().activate();
}
void Demo::clearSpeech() {
    voice = {};
    incoming.cancel();
    face->stop();
    if (std::exchange(live, false)) {
        face->bind(character->id(), makeMapping(*character->mesh, jawGain, channelOverrides_, sourceChannels()));
        face->setExpressions({makeExpression(smile, blink, sourceChannels())});
    }
}
void Demo::stop(){audio.stopAll();clearSpeech();preview=false;suspended=false;sourceTime=0;}
void Demo::suspend(bool value){audio.backend().suspend(value);if(!value)audio.backend().activate();suspended=value;}
void Demo::previewAt(double seconds){if(!clip)return;stop();preview=true;sourceTime=seconds;face->play(clip);face->sample(seconds);constrainMouthClosure();}
void Demo::update(double delta){
    const auto snapshot=audio.playbackSnapshot(voice);
    if(voice){sourceTime=snapshot.sourceSeconds;
        if(snapshot.state==AudioPlaybackState::Finished||snapshot.state==AudioPlaybackState::Invalid){clearSpeech();}
        else if(snapshot.state==AudioPlaybackState::Playing){
            if(live){const auto weights=incoming.sample(sourceTime);if(!weights.empty())face->apply(incoming.channels(),weights);}
            else face->sample(sourceTime);
        }
    }else if(preview)face->sample(sourceTime);
    constrainMouthClosure();
    audio.update(delta,&scene_);
    const auto started=std::chrono::steady_clock::now();(void)character->morphPose();
    peakMorphMs=std::max(peakMorphMs,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count());
}
void Demo::startLive(std::uint64_t id,std::vector<std::string> channels,std::uint32_t sampleRate){
    if(id<=utterance)throw std::invalid_argument("Stale utterance");
    auto map = makeMapping(*character->mesh, jawGain, channelOverrides_, channels);
    auto expression = makeExpression(smile, blink, channels);
    stop();
    incoming.begin(id, std::move(channels));
    utterance = id;
    AudioPcmQueueOptions queue;queue.sampleRate=sampleRate;queue.channels=1;queue.maxBufferedFrames=sampleRate*8;
    AudioPlayOptions options;
    options.playbackRate = rate;
    live = true;
    try {
        face->bind(character->id(), std::move(map));
        face->setExpressions({std::move(expression)});
        voice = audio.playPcmQueue(queue, options);
        if (!voice) throw std::runtime_error("PCM streaming unsupported or audio voice unavailable");
    } catch (...) {
        clearSpeech();
        throw;
    }
}
bool Demo::appendAudio(std::uint64_t id,std::uint64_t frame,std::span<const float> samples){return live&&id==utterance&&audio.appendPcm(voice,frame,samples);}
void Demo::endLive(std::uint64_t id){if(live&&id==utterance){incoming.finish(id);audio.finishPcm(voice);}}
}
