#include "../examples/windows_vehicle_app.hpp"
#include <SDL3/SDL.h>
#include <cmath>
#include <iostream>

namespace {
using namespace engine;

void require(bool condition,const char* message) {
    if(!condition)throw std::runtime_error(message);
}

void click(GuiRect bounds) {
    int count=0;
    auto** windows=SDL_GetWindows(&count);
    require(windows&&count==1,"Expected one native window");
    const auto window=SDL_GetWindowID(windows[0]);
    SDL_free(windows);
    for(const auto type:{SDL_EVENT_MOUSE_BUTTON_DOWN,SDL_EVENT_MOUSE_BUTTON_UP}) {
        SDL_Event event{};
        event.type=type;
        event.button.windowID=window;
        event.button.button=SDL_BUTTON_LEFT;
        event.button.x=bounds.x+bounds.width/2;
        event.button.y=bounds.y+bounds.height/2;
        event.button.down=type==SDL_EVENT_MOUSE_BUTTON_DOWN;
        require(SDL_PushEvent(&event),"Could not send native pointer input");
    }
}

void run(DesktopBackend backend,const std::filesystem::path& evidence) {
    require(!std::filesystem::exists(evidence/"user"),"Use a new evidence directory");
    DesktopSettings settings;
    settings.hidden=true;
    settings.backend=backend;
    settings.width=1000;
    settings.height=700;
    DesktopHost host(settings);
    auto files=vehicle_example::vehicleFileSettings();
    files.userDirectory=evidence/"user";
    vehicle_example::VehicleDesktopDemo demo(host,{},files);
    auto& marker=host.gui().root().add<Panel>();
    marker.setPosition({780,80});
    marker.setSize({140,110});
    marker.style.background={0,0,1,1};
    marker.style.border={0,0,0,0};
    double simulation=0;
    const auto step=[&] {
        require(host.step(demo.callbacks(),simulation+=1./60),"Native host stopped early");
        SDL_Delay(2);
    };
    const auto runFor=[&](double seconds) {
        const auto end=host.nowSeconds()+seconds;
        while(host.nowSeconds()<end)step();
    };
    const auto gpuDeadline=host.nowSeconds()+30;
    while(!host.diagnostics().ready) {
        require(host.nowSeconds()<gpuDeadline,"Native GPU startup timed out");
        step();
    }
    SDL_FlushEvents(SDL_EVENT_FIRST,SDL_EVENT_LAST);
    runFor(.5);
    click(demo.clipButton().bounds());
    step();
    require(host.clipRecordingStatus().state==ClipRecordingState::Recording,"Record clip button did not start capture");
    runFor(.7);
    host.captureFrame(evidence/"screenshot.ppm");
    std::vector<float> tone(24000);
    for(std::size_t i=0;i<tone.size();++i)tone[i]=.6f*std::sin(float(i)*2*pi*440/48000);
    require(bool(demo.audio().play(SoundAsset::create(48000,1,tone))),"Could not play synchronized test tone");
    marker.style.background={1,0,0,1};
    runFor(1.5);
    click(demo.clipButton().bounds());
    step();
    const auto stopDeadline=host.nowSeconds()+30;
    while(host.clipRecordingStatus().state==ClipRecordingState::Finalizing) {
        require(host.nowSeconds()<stopDeadline,"MP4 finalization timed out");
        step();
    }
    const auto status=host.clipRecordingStatus();
    if(status.state!=ClipRecordingState::Saved)throw std::runtime_error("Clip did not save: "+status.error);
    require(!host.capturePending()&&host.captureError().empty()&&std::filesystem::exists(evidence/"screenshot.ppm"),
        "Screenshot failed during recording");
    std::filesystem::path clip;
    for(const auto& entry:std::filesystem::directory_iterator(demo.files().saveDirectory())) {
        if(entry.path().extension()==".mp4") {
            require(clip.empty(),"Expected exactly one published MP4");
            clip=entry.path();
        }
    }
    require(!clip.empty()&&std::filesystem::file_size(clip)>1024,"Recorded MP4 missing or empty");
    bool rejected=false;
    try {host.startClipRecording(clip);} catch(const std::exception&) {rejected=true;}
    require(rejected&&host.clipRecordingStatus().state==ClipRecordingState::Saved,"Existing MP4 was accepted as a destination");

    const auto cancelled=evidence/"cancelled.mp4";
    host.startClipRecording(cancelled);
    runFor(.3);
    host.cancelClipRecording();
    const auto cancelDeadline=host.nowSeconds()+15;
    while(host.clipRecordingStatus().state!=ClipRecordingState::Cancelled) {
        require(host.nowSeconds()<cancelDeadline,"Cancellation timed out");
        step();
    }
    require(!std::filesystem::exists(cancelled),"Cancellation published a file");
    std::cout<<"Saved "<<clip<<" after "<<status.elapsedSeconds<<" seconds; "
             <<status.droppedVideoFrames<<" video frames dropped\n";
}
}

int main(int argc,char** argv) {
    try {
        if(argc!=3)throw std::invalid_argument("Usage: windows_clip_smoke dawn|d3d12 EVIDENCE_DIR");
        const std::string_view backend=argv[1];
        if(backend!="d3d12"&&backend!="dawn")throw std::invalid_argument("Unknown renderer");
        run(backend=="d3d12"?DesktopBackend::Direct3D12:DesktopBackend::Dawn,argv[2]);
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
