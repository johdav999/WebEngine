#include "metahuman_studio.hpp"
#include "engine/audio_browser.hpp"
#include "engine/metahuman_dialogue.hpp"
#include "engine/application.hpp"
#include "engine/renderer.hpp"
#include <emscripten.h>
#include <emscripten/html5.h>

using namespace engine;
namespace {
Application app;
std::unique_ptr<metahuman_studio::Studio> studio;
std::unique_ptr<Renderer> renderer;
std::vector<MetaHumanDialogueLine> dialogueLines;
int activeDialogue=-1;
MetaHumanDialogueLine& selectedDialogue(){
    if(activeDialogue<0) throw std::invalid_argument("Select a baked dialogue line first");
    return dialogueLines.at(std::size_t(activeDialogue));
}
void publishTimeline(){
    EM_ASM({window.metahumanTimelineReset($0);},activeDialogue<0?0.:studio->recordingDuration());
    if(activeDialogue<0)return;
    for(const auto& key:selectedDialogue().emotionTimeline.keys()){
        const auto name=metaHumanEmotionName(key.emotion);
        EM_ASM({window.metahumanTimelineKey($0,UTF8ToString($1),$2);},key.time,name.data(),key.intensity);
    }
}
void error(const std::exception& e){EM_ASM({window.metahumanError(UTF8ToString($0));},e.what());}
EM_BOOL frame(double timestamp,void*){
    try{
        renderer->serviceRecovery();ApplicationFrameCallbacks callbacks;
        callbacks.present=[](Scene&,const ApplicationFrame& f){studio->update(f.presentation.delta);};
        app.advance(timestamp*.001,callbacks);if(renderer->ready())renderer->render();
        std::size_t vertices=0,strandVertices=0,strandCount=0,partIndex=0;double checksum=0,strandChecksum=0,faceChecksum=0;
        if(studio->asset)for(const auto& part:studio->asset->strands)strandCount+=part.binding->geometry()->curveCount();
        if(studio->head&&studio->head->frame())for(const auto& part:studio->head->frame()->meshes){
            vertices+=part->vertices.size();const auto stride=std::max<std::size_t>(1,part->vertices.size()/64);
            const bool face=partIndex==0;const bool strands=partIndex++>=studio->asset->meshes.size()+studio->asset->hair.size();if(strands)strandVertices+=part->vertices.size();
            for(std::size_t i=0;i<part->vertices.size();i+=stride){const auto& p=part->vertices[i].position;const auto v=(p.x*3+p.y*5+p.z*7)*double(i%17+1);checksum+=v;if(face)faceChecksum+=v;if(strands)strandChecksum+=v;}
        }
        const auto playback=studio->snapshot();
        EM_ASM({window.metahumanReport({ready:!!$0,loaded:!!$1,vertices:$2,hairParts:$3,meshes:$4,evaluationMs:$5,state:$6,time:$7,buffered:$8,checksum:$9,strandParts:$10,strandCount:$11,strandVertices:$12,strandChecksum:$13,cardParts:$14,hairVisible:!!$15,controls:{}});},
            renderer->ready(),bool(studio->head),vertices,studio->asset?studio->asset->hair.size()+studio->asset->strands.size():0,
            studio->asset?studio->asset->meshes.size():0,studio->evaluationMs,int(playback.state),studio->sourceSeconds,playback.bufferedSeconds,checksum,
            studio->asset?studio->asset->strands.size():0,strandCount,strandVertices,strandChecksum,studio->asset?studio->asset->hair.size():0,studio->hairVisible);
        for(const auto& control:studio->output)EM_ASM({window.metahumanSnapshot.controls[UTF8ToString($0)]=$1;},control.channel.c_str(),control.value);
        EM_ASM({Object.assign(window.metahumanSnapshot,{emotionPreset:$0,emotionIntensity:$1,speechArticulation:$2});},
            studio->emotionPreset(),studio->emotionIntensity(),studio->speechArticulation());
        const auto& mix=studio->emotionMix();
        EM_ASM({window.metahumanSnapshot.emotionWeights=Array.of($0,$1,$2,$3,$4,$5,$6,$7);},
            mix[0],mix[1],mix[2],mix[3],mix[4],mix[5],mix[6],mix[7]);
        const auto body=studio->bodyStatus();
        EM_ASM({Object.assign(window.metahumanSnapshot,{
            characterView:$0,bodyTime:$1,bodyRevision:$2,headPosition:[$3,$4,$5],
            headForward:[$6,$7,$8],attachmentError:$9,faceChecksum:$10,neckFlex:$11
        });},int(studio->characterView()),body.time,double(body.poseRevision),
            body.headPosition.x,body.headPosition.y,body.headPosition.z,
            body.headForward.x,body.headForward.y,body.headForward.z,body.attachmentError,faceChecksum,body.neckFlex);
        if(studio->head){const auto d=studio->head->hairDiagnostics();EM_ASM({Object.assign(window.metahumanSnapshot,{hairPhysics:!!$0,hairSimulationSteps:$1,hairDisplacement:$2,hairDroppedSeconds:$3});},studio->hairPhysics,double(d.simulatedSteps),d.maxDisplacement,d.droppedSeconds);}
    }catch(const std::exception& e){error(e);}return EM_TRUE;
}
}
extern "C" {
EMSCRIPTEN_KEEPALIVE int metahuman_model(const unsigned char* bytes,int size){try{
    if(size<=0||size>512*1024*1024)throw std::invalid_argument("Head package must be 1..512 MiB");
    studio->loadHead({reinterpret_cast<const std::byte*>(bytes),std::size_t(size)});
    EM_ASM({window.metahumanName(UTF8ToString($0),!!$1);},studio->asset->name.c_str(),studio->supportsBody());return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_body(const std::byte* bytes,int size){try{
    if(size<=0||size>16*1024*1024)throw std::invalid_argument("Invalid Edrin FBX size");
    studio->loadBody({bytes,std::size_t(size)});
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_speech(const char* json,const float* samples,int frames,int rate){try{
    if(frames<=0||frames>48000*300||rate<8000||rate>192000)throw std::invalid_argument("Invalid recording size or sample rate");
    studio->loadSpeech(SoundAsset::create(rate,1,{samples,std::size_t(frames)}),FacialAnimationClip::fromJson(json));
    activeDialogue=-1;
    publishTimeline();
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_dialogue_catalog(const char* json,int size){try{
    if(size<=0||size>512*1024)throw std::invalid_argument("Invalid dialogue catalog size");
    auto lines=parseMetaHumanDialogueCatalog({json,std::size_t(size)});
    for(const auto& line:lines){
        const auto stem=line.assetStem();
        EM_ASM({window.metahumanDialogueLine(UTF8ToString($0),UTF8ToString($1),
                UTF8ToString($2),$3,UTF8ToString($4));},
            stem.c_str(),line.id.c_str(),line.locale.c_str(),line.take,line.text.c_str());
    }
    dialogueLines=std::move(lines);
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_dialogue(int index,const std::byte* wav,int wavSize,
                                           const std::byte* curves,int curvesSize){try{
    if(index<0||std::size_t(index)>=dialogueLines.size()||wavSize<=0||curvesSize<=0)
        throw std::invalid_argument("Invalid dialogue selection");
    auto performance=MetaHumanDialoguePerformance::load(dialogueLines[index],{wav,std::size_t(wavSize)},
                                                         {curves,std::size_t(curvesSize)});
    studio->loadSpeech(std::move(performance.audio),std::move(performance.clip),dialogueLines[index].emotionTimeline);
    activeDialogue=index;
    publishTimeline();
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_command(int action,double value){try{
    switch(action){
        case 0:studio->play();break;case 1:studio->stop();break;case 2:studio->suspend(value!=0);break;
        case 3:studio->expressions(float(value),studio->blink);break;
        case 4:studio->expressions(studio->smile,float(value));break;
        case 5:studio->gaze(float(value),studio->gazeY,studio->gazeEnabled);break;
        case 6:studio->gaze(studio->gazeX,float(value),studio->gazeEnabled);break;
        case 7:studio->gaze(studio->gazeX,studio->gazeY,value!=0);break;
        case 8:studio->automaticBlink(value!=0);break;
        case 9:if(!std::isfinite(value)||value<1||value>9007199254740991.0||std::floor(value)!=value)throw std::invalid_argument("Invalid utterance");studio->expect(std::uint64_t(value));break;
        case 10:studio->setHairVisible(value!=0);break;
        case 11:studio->orbit(float(value));break;
        case 12:studio->setHairPhysics(value!=0);break;
        case 13:studio->setHairWind(float(value));break;
        case 14:
            if(value!=0&&value!=1&&value!=2)throw std::invalid_argument("Invalid character view");
            studio->setCharacterView(static_cast<metahuman_studio::CharacterView>(int(value)));
            break;
        case 15:studio->setBodyMotion(value!=0);break;
        case 16:
            if(!EM_ASM_INT({return new URLSearchParams(location.search).get('bodyReview')==='1';}))
                throw std::invalid_argument("Body pose review is disabled");
            studio->seekBody(value);
            break;
        default:throw std::invalid_argument("Unknown studio command");
    }return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_stream(const char* line){try{return studio->receive(line)?1:2;}catch(const std::exception& e){error(e);studio->stop();return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_stream_end(){return studio->ended()?1:0;}
EMSCRIPTEN_KEEPALIVE int metahuman_emotion(int preset,double intensity){try{
    if(preset<0||!std::isfinite(intensity)||intensity<0||intensity>1)
        throw std::invalid_argument("Invalid emotion preset or intensity");
    studio->setEmotion(std::size_t(preset),float(intensity));
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_timeline_enable(int enabled){
    studio->useEmotionTimeline(enabled!=0);
    return 1;
}
EMSCRIPTEN_KEEPALIVE int metahuman_timeline_edit(double time,int remove){try{
    studio->editEmotionKey(selectedDialogue(),time,remove!=0);
    publishTimeline();
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_timeline_import(const char* json,int size){try{
    if(size<=0||size>MetaHumanEmotionTimeline::maxFileBytes) throw std::invalid_argument("Invalid emotion timeline size");
    studio->importEmotionTimeline(selectedDialogue(),{json,std::size_t(size)});
    publishTimeline();
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int metahuman_timeline_export(){try{
    const auto& line=selectedDialogue();
    const auto json=encodeMetaHumanEmotionTimeline(line);
    const auto filename=line.assetStem()+".emotion.json";
    EM_ASM({window.metahumanTimelineDownload(UTF8ToString($0),UTF8ToString($1));},filename.c_str(),json.c_str());
    return 1;
}catch(const std::exception& e){error(e);return 0;}}
}
int main(){
    auto scene=std::make_unique<Scene>("MetaHuman head studio");studio=std::make_unique<metahuman_studio::Studio>(*scene,std::make_unique<BrowserAudioBackend>());
    auto id=app.loadScene(std::move(scene));app.start(id);renderer=std::make_unique<Renderer>(*app.activeScene(),*studio->camera);
    const int backend=EM_ASM_INT({return new URLSearchParams(location.search).get('renderer')==='webgl2'?2:1;});
    renderer->initialize(backend==2?RenderBackendPreference::WebGl2:RenderBackendPreference::WebGpu);
    auto quality=renderer->quality();quality.webGlPbr=true;quality.anisotropicMaterialFiltering=true;quality.msaaSamples=4;quality.resolution.scale=2;renderer->setQuality(quality);
    for(std::size_t i=0;i<metahuman_studio::emotionPresetCount();++i){
        const auto name=metahuman_studio::emotionPresetName(i);
        EM_ASM({window.metahumanEmotionPreset($0,UTF8ToString($1));},i,name.data());
    }
    EM_ASM({window.metahumanReady();});emscripten_request_animation_frame_loop(frame,nullptr);return 0;
}
