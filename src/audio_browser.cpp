#include "engine/audio_browser.hpp"
#include <emscripten.h>

namespace engine {
EM_JS(unsigned, audio_device_create, (), { return window.EngineAudioDevices.create(); });
EM_JS(void, audio_device_destroy, (unsigned device), { window.EngineAudioDevices.dispose(device); });
EM_JS(int, audio_device_start, (unsigned device,unsigned voice,unsigned sound,unsigned rate,unsigned channels,
    const float* samples,unsigned count,int loop,double offset,int spatial,float x,float y,float z,float ref,float max,float rolloff,float gain,float playbackRate,int occlusion,float send,double targetFrame), {
    const pcm=new Float32Array(HEAPU8.buffer,samples,count);
    return window.EngineAudioDevices.get(device).start(voice,sound,rate,channels,pcm,
        {loop:!!loop,offset,spatial:!!spatial,position:[x,y,z],referenceDistance:ref,maxDistance:max,rolloff,playbackRate,occlusion:!!occlusion,reverbSend:send},gain,targetFrame<0?undefined:targetFrame);
});
EM_JS(int, audio_device_clock, (unsigned device,double* out), {
    const clock=window.EngineAudioDevices.get(device).deviceClock();
    if(!clock)return 0;
    HEAPF64[out>>3]=clock.frame;HEAPF64[(out>>3)+1]=clock.sampleRate;HEAPF64[(out>>3)+2]=clock.minimumLeadFrames;
    return 1;
});
EM_JS(int, audio_device_stream, (unsigned device,unsigned voice,const char* uri,int loop,double offset,int spatial,float x,float y,float z,float ref,float max,float rolloff,float gain,float rate,int occlusion,float send), {
    return window.EngineAudioDevices.get(device).startStream(voice,UTF8ToString(uri),{loop:!!loop,offset,spatial:!!spatial,position:[x,y,z],referenceDistance:ref,maxDistance:max,rolloff,playbackRate:rate,occlusion:!!occlusion,reverbSend:send},gain);
});
EM_JS(int, audio_device_reverb, (unsigned device,float wet,float decay,float delay), {return window.EngineAudioDevices.get(device).reverb({wet,decaySeconds:decay,preDelaySeconds:delay});});
EM_JS(void, audio_device_environment, (unsigned device,unsigned voice,float cutoff,float send), {window.EngineAudioDevices.get(device).environment(voice,cutoff,send);});
EM_JS(void, audio_device_mute_output, (unsigned device,int muted), {window.EngineAudioDevices.get(device).muteOutput(!!muted);});
EM_JS(void, audio_device_clear_effects, (unsigned device), {window.EngineAudioDevices.get(device).clearEffects();});
EM_JS(int, audio_device_seek_stream, (unsigned device,unsigned voice,double seconds), {return window.EngineAudioDevices.get(device).seekStream(voice,seconds);});
EM_JS(double, audio_device_stream_position, (unsigned device,unsigned voice), {return window.EngineAudioDevices.get(device).streamPosition(voice);});
EM_JS(void, audio_device_snapshot, (unsigned device,unsigned voice,double* out), {
    const value=window.EngineAudioDevices.get(device).playbackSnapshot(voice);
    HEAPF64[out>>3]=value.state;HEAPF64[(out>>3)+1]=value.sourceSeconds;HEAPF64[(out>>3)+2]=value.bufferedSeconds;
});
EM_JS(int, audio_device_queue, (unsigned device,unsigned voice,unsigned rate,unsigned channels,unsigned frames,int spatial,float x,float y,float z,float ref,float max,float rolloff,float gain,float speed,int occlusion,float send), {
    return window.EngineAudioDevices.get(device).startPcmQueue(voice,{sampleRate:rate,channels,maxBufferedFrames:frames},
      {loop:false,offset:0,spatial:!!spatial,position:[x,y,z],referenceDistance:ref,maxDistance:max,rolloff,playbackRate:speed,occlusion:!!occlusion,reverbSend:send},gain);
});
EM_JS(int, audio_device_append, (unsigned device,unsigned voice,double first,const float* samples,unsigned count), {
    return window.EngineAudioDevices.get(device).appendPcm(voice,first,new Float32Array(HEAPU8.buffer,samples,count));
});
EM_JS(int, audio_device_finish, (unsigned device,unsigned voice), {return window.EngineAudioDevices.get(device).finishPcm(voice);});
EM_JS(void, audio_device_stop, (unsigned device,unsigned voice), { window.EngineAudioDevices.get(device).stop(voice); });
EM_JS(int, audio_device_playing, (unsigned device,unsigned voice), { return window.EngineAudioDevices.get(device).voices.has(voice); });
EM_JS(void, audio_device_gain, (unsigned device,unsigned voice,float gain), { window.EngineAudioDevices.get(device).gain(voice,gain); });
EM_JS(int, audio_device_rate, (unsigned device,unsigned voice,float value), { return window.EngineAudioDevices.get(device).playbackRate(voice,value); });
EM_JS(void, audio_device_position, (unsigned device,unsigned voice,float x,float y,float z), {
    window.EngineAudioDevices.get(device).position(voice,[x,y,z]);
});
EM_JS(void, audio_device_listener, (unsigned device,float x,float y,float z,float fx,float fy,float fz,float ux,float uy,float uz), {
    window.EngineAudioDevices.get(device).listener({position:[x,y,z],forward:[fx,fy,fz],up:[ux,uy,uz]});
});
EM_JS(int, audio_device_active, (unsigned device), { return window.EngineAudioDevices.get(device).active; });
EM_JS(void, audio_device_activate, (unsigned device), { window.EngineAudioDevices.get(device).activate(); });
EM_JS(void, audio_device_suspend, (unsigned device,int value), { window.EngineAudioDevices.get(device).suspend(!!value); });
BrowserAudioBackend::BrowserAudioBackend():device_(audio_device_create()) {}
BrowserAudioBackend::~BrowserAudioBackend() { audio_device_destroy(device_); }
namespace {
bool startBrowserPcm(std::uint32_t device,std::uint32_t id,const SoundAsset& s,const AudioPlayOptions& o,float g,double frame) {
    return audio_device_start(device,id,s.identity(),s.sampleRate(),s.channels(),s.samples().data(),unsigned(s.samples().size()),
        o.loop,o.offsetSeconds,o.spatial,o.position.x,o.position.y,o.position.z,o.referenceDistance,o.maxDistance,o.rolloff,g,o.playbackRate,o.occlusion,o.reverbSend,frame)!=0;
}
}
bool BrowserAudioBackend::start(std::uint32_t id,const SoundAsset& s,const AudioPlayOptions& o,float g) {
    return startBrowserPcm(device_,id,s,o,g,-1);
}
std::optional<AudioDeviceClock> BrowserAudioBackend::deviceClock() const noexcept {
    double data[3]{};
    if(!audio_device_clock(device_,data))return {};
    return AudioDeviceClock{std::uint64_t(data[0]),std::uint32_t(data[1]),std::uint32_t(data[2])};
}
bool BrowserAudioBackend::startAtFrame(std::uint32_t id,const SoundAsset& s,const AudioPlayOptions& o,float g,std::uint64_t frame) {
    if(frame>9007199254740991ULL)return false;
    return startBrowserPcm(device_,id,s,o,g,double(frame));
}
bool BrowserAudioBackend::startStream(std::uint32_t id,const AudioStreamAsset& s,const AudioPlayOptions& o,float g) {
    return audio_device_stream(device_,id,s.uri().c_str(),o.loop,o.offsetSeconds,o.spatial,o.position.x,o.position.y,o.position.z,o.referenceDistance,o.maxDistance,o.rolloff,g,o.playbackRate,o.occlusion,o.reverbSend)!=0;
}
bool BrowserAudioBackend::reverb(const AudioReverbSettings& value) {return audio_device_reverb(device_,value.wet,value.decaySeconds,value.preDelaySeconds)!=0;}
void BrowserAudioBackend::environment(std::uint32_t id,float cutoff,float send) noexcept {audio_device_environment(device_,id,cutoff,send);}
void BrowserAudioBackend::muteOutput(bool value) noexcept {audio_device_mute_output(device_,value);}
void BrowserAudioBackend::clearEffects() noexcept {audio_device_clear_effects(device_);}
bool BrowserAudioBackend::seekStream(std::uint32_t id,double seconds) noexcept {return audio_device_seek_stream(device_,id,seconds)!=0;}
double BrowserAudioBackend::streamPosition(std::uint32_t id) const noexcept {return audio_device_stream_position(device_,id);}
AudioPlaybackSnapshot BrowserAudioBackend::playbackSnapshot(std::uint32_t id) const noexcept {
    double data[3]{};audio_device_snapshot(device_,id,data);return {AudioPlaybackState(int(data[0])),data[1],data[2]};
}
bool BrowserAudioBackend::startPcmQueue(std::uint32_t id,const AudioPcmQueueOptions& q,const AudioPlayOptions& o,float g) {
    return audio_device_queue(device_,id,q.sampleRate,q.channels,q.maxBufferedFrames,o.spatial,o.position.x,o.position.y,o.position.z,o.referenceDistance,o.maxDistance,o.rolloff,g,o.playbackRate,o.occlusion,o.reverbSend)!=0;
}
bool BrowserAudioBackend::appendPcm(std::uint32_t id,std::uint64_t first,std::span<const float> samples) {
    if(first>9007199254740991ULL)return false;
    return audio_device_append(device_,id,double(first),samples.data(),unsigned(samples.size()))!=0;
}
bool BrowserAudioBackend::finishPcm(std::uint32_t id) noexcept {return audio_device_finish(device_,id)!=0;}
void BrowserAudioBackend::stop(std::uint32_t id) noexcept { audio_device_stop(device_,id); }
bool BrowserAudioBackend::playing(std::uint32_t id) const noexcept { return audio_device_playing(device_,id)!=0; }
void BrowserAudioBackend::gain(std::uint32_t id,float value) noexcept { audio_device_gain(device_,id,value); }
bool BrowserAudioBackend::playbackRate(std::uint32_t id,float value) noexcept { return audio_device_rate(device_,id,value)!=0; }
void BrowserAudioBackend::position(std::uint32_t id,Vec3 p) noexcept { audio_device_position(device_,id,p.x,p.y,p.z); }
void BrowserAudioBackend::listener(const AudioListenerPose& p) noexcept {
    audio_device_listener(device_,p.position.x,p.position.y,p.position.z,p.forward.x,p.forward.y,p.forward.z,p.up.x,p.up.y,p.up.z);
}
bool BrowserAudioBackend::active() const noexcept { return audio_device_active(device_)!=0; }
void BrowserAudioBackend::activate() noexcept { audio_device_activate(device_); }
void BrowserAudioBackend::suspend(bool value) noexcept { audio_device_suspend(device_,value); }
} // namespace engine
