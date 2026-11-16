#include "facial_demo.hpp"
#include "facial_stream_receiver.hpp"
#include "engine/audio_browser.hpp"
#include "engine/application.hpp"
#include "engine/renderer.hpp"
#include <emscripten.h>
#include <emscripten/html5.h>
#include <utility>

using namespace engine;
namespace {
Application app;
std::unique_ptr<facial_demo::Demo> demo;
std::unique_ptr<facial_demo::StreamReceiver> stream;
std::unique_ptr<Renderer> renderer;
std::string lastError;
void reportError(const std::exception& e){lastError=e.what();EM_ASM({window.facialError(UTF8ToString($0));},lastError.c_str());}
void reportChannels(){EM_ASM({window.facialChannels([],[]);});for(const auto& shape:demo->character->mesh->morphTargets)EM_ASM({window.facialChannel('target',UTF8ToString($0));},shape.name.c_str());if(demo->clip)for(const auto& name:demo->clip->channels())EM_ASM({window.facialChannel('source',UTF8ToString($0));},name.c_str());}
EM_BOOL frame(double timestamp,void*){
    try {renderer->serviceRecovery();ApplicationFrameCallbacks callbacks;
        callbacks.present=[](Scene&,const ApplicationFrame& f){demo->update(f.presentation.delta);};app.advance(timestamp*.001,callbacks);
        if(renderer->ready())renderer->render();const auto snapshot=demo->snapshot();
        EM_ASM({window.facialReport({state:$0,time:$1,jaw:$2,peakMorphMs:$3,ready:!!$4,vertices:$5,buffered:$6,mouthClose:$7,teethJaw:$8,tongue:$9});},int(snapshot.state),demo->sourceTime,demo->morphWeight("jawOpen"),demo->peakMorphMs,renderer->ready(),demo->character->mesh->vertices.size(),snapshot.bufferedSeconds,demo->morphWeight("mouthClose"),demo->morphWeight("LowerTeeth/jawOpen"),demo->morphWeight("tongueDown"));
    }catch(const std::exception& e){reportError(e);}return EM_TRUE;
}
}
extern "C" {
EMSCRIPTEN_KEEPALIVE int facial_load(const char* json,const float* samples,int frames,int sampleRate){try{
    if(frames<=0||frames>24000*120||sampleRate<8000||sampleRate>192000)throw std::invalid_argument("Speech fixture too large or invalid");
    demo->load(SoundAsset::create(sampleRate,1,{samples,std::size_t(frames)}),FacialAnimationClip::fromJson(json));reportChannels();return 1;
}catch(const std::exception& e){reportError(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int facial_model(const unsigned char* data, int size, int portrait) {
    try {
        if (size <= 0 || size > 32 * 1024 * 1024) throw std::invalid_argument("Model must be a GLB up to 32 MiB");
        auto model = GlbImporter::loadMemory({reinterpret_cast<const std::byte*>(data), std::size_t(size)});
        demo->replaceModel(std::move(model), portrait != 0);
        reportChannels();
        return 1;
    } catch (const std::exception& e) {
        reportError(e);
        return 0;
    }
}
EMSCRIPTEN_KEEPALIVE int facial_map(const char* target,const char* source,float scale){try{demo->mapChannel(target,source,scale);return 1;}catch(const std::exception& e){reportError(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int facial_stream_end(){return stream->ended()?1:0;}
EMSCRIPTEN_KEEPALIVE int facial_command(int action,double value){try{
    switch(action){case 0:demo->play(0,value!=0);break;case 1:stream->cancel();demo->stop();break;
        case 2:demo->suspend(value!=0);break;case 3:demo->rate=float(value);if(demo->voice)demo->audio.setVoicePlaybackRate(demo->voice,float(value));break;
        case 4:demo->mapping(float(value));break;case 5:demo->expressions(float(value),demo->blink);break;
        case 6:demo->expressions(demo->smile,float(value));break;case 7:demo->previewAt(value);break;
        case 8:demo->audio.backend().suspend(false);demo->audio.backend().activate();break;
        case 9:stream->expect(std::uint64_t(value));break;
        default:throw std::invalid_argument("Unknown facial command");}return 1;
}catch(const std::exception& e){reportError(e);return 0;}}
EMSCRIPTEN_KEEPALIVE int facial_stream(const char* line){try{return stream->receive(line)?1:2;}catch(const std::exception& e){reportError(e);stream->cancel();demo->stop();return 0;}}
}
int main(){auto scene=std::make_unique<Scene>("Facial animation studio");demo=std::make_unique<facial_demo::Demo>(*scene,std::make_unique<BrowserAudioBackend>());stream=std::make_unique<facial_demo::StreamReceiver>(*demo);
    const auto id=app.loadScene(std::move(scene));app.start(id);renderer=std::make_unique<Renderer>(*app.activeScene(),*demo->camera);
    const int backend=EM_ASM_INT({return new URLSearchParams(location.search).get('renderer')==='webgl2'?2:1;});
    renderer->initialize(backend==2?RenderBackendPreference::WebGl2:RenderBackendPreference::WebGpu);
    EM_ASM({window.facialReady();});emscripten_request_animation_frame_loop(frame,nullptr);return 0;
}
