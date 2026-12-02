#include "facial_demo.hpp"
#include "facial_stream_receiver.hpp"
#include "facial_http.hpp"
#include "engine/audio_desktop.hpp"
#include "engine/desktop.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace engine;
namespace {
std::vector<std::byte> read(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary|std::ios::ate);if(!in||in.tellg()>32*1024*1024||in.tellg()<0)throw std::runtime_error("Cannot read bounded asset: "+path.string());std::vector<std::byte> bytes(std::size_t(in.tellg()));in.seekg(0);if(!in.read(reinterpret_cast<char*>(bytes.data()),bytes.size()))throw std::runtime_error("Incomplete asset");return bytes;}
std::string string(const std::vector<std::byte>& bytes){return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};}
std::size_t changedPixels(const std::filesystem::path& a,const std::filesystem::path& b){
    auto image=[](const auto& path){std::ifstream in(path,std::ios::binary);std::string magic;std::size_t w=0,h=0;int maximum=0;in>>magic>>w>>h>>maximum;in.get();if(magic!="P6"||maximum!=255||!w||!h||w*h>4*1024*1024)throw std::runtime_error("Invalid captured PPM");std::vector<unsigned char> pixels(w*h*3);if(!in.read(reinterpret_cast<char*>(pixels.data()),pixels.size()))throw std::runtime_error("Incomplete captured PPM");return std::tuple{w,h,std::move(pixels)};};
    auto [aw,ah,ap]=image(a);auto [bw,bh,bp]=image(b);if(aw!=bw||ah!=bh)throw std::runtime_error("Capture dimensions changed");
    std::size_t changed=0;for(std::size_t y=0;y<ah;++y)for(std::size_t x=aw/3;x<aw*2/3;++x){const auto i=(y*aw+x)*3;if(std::abs(int(ap[i])-bp[i])+std::abs(int(ap[i+1])-bp[i+1])+std::abs(int(ap[i+2])-bp[i+2])>24)++changed;}return changed;
}
}
int main(int argc,char** argv){try{
    DesktopSettings settings;settings.title="WebEngine | Facial studio";settings.width=1200;settings.height=800;
    std::filesystem::path evidence,model,clipPath,wavPath;std::string bridge="http://127.0.0.1:8766";
    bool smokeLive=false,smokeInference=false;
    for(int i=1;i<argc;++i){const std::string key=argv[i];
        if(key=="--backend"&&i+1<argc){const std::string v=argv[++i];if(v=="d3d12")settings.backend=DesktopBackend::Direct3D12;else if(v=="dawn")settings.backend=DesktopBackend::Dawn;else throw std::invalid_argument("Expected dawn or d3d12");}
        else if(key=="--smoke"&&i+1<argc)evidence=argv[++i];else if(key=="--model"&&i+1<argc)model=argv[++i];
        else if(key=="--clip"&&i+1<argc)clipPath=argv[++i];else if(key=="--wav"&&i+1<argc)wavPath=argv[++i];
        else if(key=="--bridge"&&i+1<argc)bridge=argv[++i];else if(key=="--live-smoke")smokeLive=true;
        else if(key=="--inference-smoke")smokeLive=smokeInference=true;
        else {std::cout<<"--backend dawn|d3d12 --model character.glb --clip speech.face.json --wav speech.wav --bridge URL --smoke directory [--live-smoke|--inference-smoke]\n";return key=="--help"?0:1;}}
    if(smokeLive&&evidence.empty())throw std::invalid_argument("Streaming smoke modes require --smoke directory");
    settings.hidden=!evidence.empty();DesktopHost host(settings);DesktopFiles files;
    auto scene=std::make_unique<Scene>("Facial studio");auto& world=*scene;
    facial_demo::Demo demo(world,std::make_unique<DesktopAudioBackend>());facial_demo::StreamReceiver stream(demo);facial_demo::HttpStream http;
    const bool bundledModel = model.empty();
    if (bundledModel) {
        auto bytes = files.readAsset("facial-demo/EdrinVale.face.glb", 32 * 1024 * 1024);
        demo.replaceModel(GlbImporter::loadMemory(bytes), true);
    } else {
        demo.replaceModel(GlbImporter::loadFile(model));
    }
    const auto assets=host.baseDirectory()/"assets"/"facial-demo";
    if(clipPath.empty())clipPath=assets/"welcome.face.json";if(wavPath.empty())wavPath=assets/"welcome.wav";
    demo.load(decodeDesktopWav(read(wavPath)),FacialAnimationClip::fromJson(string(read(clipPath))));
    const auto id=host.application().loadScene(std::move(scene));const DesktopView view{demo.camera->id()};host.setViews(id,{&view,1});host.application().start(id);
    host.gui().setFont(GuiFont::loadTrustedTrueType(files.readAsset("fonts/NotoSans-Regular.ttf",16*1024*1024),17));
    auto& panel=host.gui().root().add<Panel>();panel.setPosition({18,18});panel.setSize({302,650});panel.setPadding(12);panel.setLayout(VerticalLayout{5});
    panel.add<TextLabel>("FACIAL STUDIO").setSize({276,28});auto& status=panel.add<TextLabel>("Ready");status.setSize({276,28});
    panel.add<TextLabel>(bundledModel ? "Edrin Vale" : "Custom character").setSize({276,25});
    std::uint64_t serial=0;std::string error;bool paused=false,requesting=false,waitingForInference=false;
    auto guard=[&](auto action){try{action();error.clear();}catch(const std::exception& e){error=e.what();}};
    auto button=[&](const char* label,auto action){auto& b=panel.add<Button>(label);b.setSize({276,32});b.onClick([&,action]{guard(action);});};
    auto cancel=[&]{http.cancel();stream.cancel();demo.stop();requesting=false;paused=false;};
    button("Play speech",[&]{cancel();demo.play();paused=false;});button("Pause / resume",[&]{paused=!paused;demo.suspend(paused);});button("Stop",cancel);
    auto slider=[&](const char* label,float low,float high,float value,auto action){panel.add<TextLabel>(label).setSize({276,23});auto& s=panel.add<Slider>();s.setSize({276,25});s.setRange(low,high,.01f);s.setValue(value);s.onChange([&,action](float v){guard([&]{action(v);});});};
    slider("Speech speed",.5,2,1,[&](float v){demo.rate=v;if(demo.voice)demo.audio.setVoicePlaybackRate(demo.voice,v);});
    slider("Jaw strength",0,2,1,[&](float v){demo.mapping(v);});slider("Smile",0,1,0,[&](float v){demo.expressions(v,demo.blink);});slider("Blink",0,1,0,[&](float v){demo.expressions(demo.smile,v);});
    slider("Preview position",0,float(demo.clip->duration()),0,[&](float v){cancel();demo.previewAt(v);});
    auto startLive=[&](bool infer) {
        cancel();
        stream.expect(++serial);
        demo.audio.backend().suspend(false);
        demo.audio.backend().activate();
        const auto url = bridge + (infer ? "/infer" : "/replay") + "?utterance=" + std::to_string(serial);
        http.start(std::wstring(url.begin(), url.end()), infer ? read(wavPath) : std::vector<std::byte>{},
                   infer && bridge == "http://127.0.0.1:8766");
        waitingForInference = infer;
        requesting = true;
    };
    button("Stream fixture",[&]{startLive(false);});button("Run NVIDIA inference",[&]{startLive(true);});
    panel.add<TextLabel>("Fixture: Windows speech visemes").setSize({276,25});
    auto& mappingPanel=host.gui().root().add<Panel>();mappingPanel.setPosition({880,18});mappingPanel.setSize({302,240});mappingPanel.setPadding(12);mappingPanel.setLayout(VerticalLayout{5});
    mappingPanel.add<TextLabel>("FACE CHANNEL MAPPING").setSize({276,28});
    mappingPanel.add<TextLabel>("Character morph target").setSize({276,23});auto& targetField=mappingPanel.add<TextInput>();targetField.setSize({276,32});
    const auto& morphs = demo.character->mesh->morphTargets;
    const auto exactJaw = std::find_if(morphs.begin(), morphs.end(), [](const auto& morph) { return morph.name == "jawOpen"; });
    const auto jaw = exactJaw != morphs.end() ? exactJaw : std::find_if(morphs.begin(), morphs.end(), [](const auto& morph) {
        return morph.name.ends_with("/jawOpen");
    });
    targetField.setText(jaw != morphs.end() ? jaw->name : "jawOpen");
    targetField.setAccessibleName("Character morph target");
    mappingPanel.add<TextLabel>("Animation source channel").setSize({276,23});auto& sourceField=mappingPanel.add<TextInput>();sourceField.setSize({276,32});sourceField.setText("jawOpen");sourceField.setAccessibleName("Animation source channel");
    auto& applyMapping=mappingPanel.add<Button>("Apply mapping");applyMapping.setSize({276,32});applyMapping.onClick([&]{guard([&]{demo.mapChannel(targetField.text(),sourceField.text(),1);});});
    host.setEventHandler([&](const DesktopEvent& e){if(e.type==DesktopEventType::Control&&e.down&&e.control==DesktopControl::Escape){host.requestClose();return true;}if(e.type==DesktopEventType::FocusChanged){demo.suspend(!e.focused||paused);}return false;});
    ApplicationFrameCallbacks callbacks;callbacks.present=[&](Scene&,const ApplicationFrame& f){
        for(int n=0;n<8;++n){auto line=http.front();if(line.empty())break;try{if(!stream.receive(line))break;http.pop();}catch(const std::exception& e){error=e.what();http.cancel();stream.cancel();requesting=false;break;}}
        if(!http.error().empty()){error=http.error();http.cancel();stream.cancel();requesting=false;}
        if(requesting&&http.done()){requesting=false;if(!stream.ended()){error="Bridge closed before header or end";http.cancel();stream.cancel();}}
        if (demo.voice) waitingForInference = false;
        demo.update(f.presentation.delta);
        if (!error.empty()) status.setText(error);
        else if (requesting && waitingForInference) status.setText("Waiting for Audio2Face...");
        else status.setText("Speech: " + std::to_string(demo.sourceTime).substr(0,4) + " s");
    };
    if(evidence.empty()){const auto result=host.run(callbacks);host.setEventHandler({});http.cancel();return result;}
    std::filesystem::create_directories(evidence);const auto deadline=host.nowSeconds()+90;
    auto step=[&]{if(host.nowSeconds()>deadline)throw std::runtime_error("Facial smoke timed out");if(!host.step(callbacks))throw std::runtime_error("Host closed during smoke");if(!error.empty())throw std::runtime_error(error);if(!host.diagnostics().error.empty())throw std::runtime_error(host.diagnostics().error);};
    while(host.diagnostics().presentedFrames<5)step();
    auto capture=[&](const char* name){host.captureFrame(evidence/name);while(host.capturePending())step();if(!host.captureError().empty())throw std::runtime_error(host.captureError());};
    const auto neutralJaw = demo.morphWeight("jawOpen");
    demo.character->animation().pause();demo.previewAt(0);step();capture("neutral.ppm");demo.previewAt(.5);demo.expressions(.8f,0);step();capture("expression.ppm");const auto expressionPixels=changedPixels(evidence/"neutral.ppm",evidence/"expression.ppm");if(expressionPixels<30)throw std::runtime_error("Facial expression did not change rendered pixels");demo.expressions(0,0);
    if(smokeLive)startLive(smokeInference);else demo.play();
    double maxJaw=0, maxTeethJaw=0, maxTongue=0;
    const bool detailedMouth = std::any_of(morphs.begin(), morphs.end(), [](const auto& morph) {
        return morph.name == "LowerTeeth/jawOpen";
    });
    auto sampleMouth = [&] {
        maxJaw=std::max(maxJaw,double(demo.morphWeight("jawOpen")));
        maxTeethJaw=std::max(maxTeethJaw,double(demo.morphWeight("LowerTeeth/jawOpen")));
        maxTongue=std::max(maxTongue,double(demo.morphWeight("tongueDown")));
    };
    while(demo.sourceTime<1){step();sampleMouth();}
    capture("speaking.ppm");demo.suspend(true);const auto frozen=demo.snapshot().sourceSeconds;const auto end=host.nowSeconds()+.15;while(host.nowSeconds()<end)step();if(std::abs(demo.snapshot().sourceSeconds-frozen)>.001)throw std::runtime_error("Suspended audio cursor advanced");demo.suspend(false);
    demo.audio.setVoicePlaybackRate(demo.voice,1.5f);while(demo.sourceTime<1.6)step();if(maxJaw-neutralJaw<.1)throw std::runtime_error("No facial speech motion");cancel();step();if(demo.morphWeight("jawOpen")!=neutralJaw)throw std::runtime_error("Stop did not restore neutral face");
    if(smokeLive){startLive(smokeInference);while(!stream.ended()||demo.voice){step();sampleMouth();}if(demo.morphWeight("jawOpen")!=neutralJaw)throw std::runtime_error("Completed live speech retained facial pose");}
    if(smokeInference && detailedMouth && (maxTeethJaw <= .01 || maxTongue <= .01))
        throw std::runtime_error("Real inference did not animate the teeth and tongue");
    if(detailedMouth && (demo.morphWeight("LowerTeeth/jawOpen") != 0 || demo.morphWeight("tongueDown") != 0))
        throw std::runtime_error("Completed speech retained a mouth-part pose");
    std::ofstream report(evidence/"report.json");report<<"{\"passed\":true,\"character\":\""<<(bundledModel?"Edrin Vale":"Custom character")<<"\",\"live\":"<<(smokeLive?"true":"false")<<",\"inference\":"<<(smokeInference?"true":"false")<<",\"expressionPixels\":"<<expressionPixels<<",\"maxJaw\":"<<maxJaw<<",\"maxTeethJaw\":"<<maxTeethJaw<<",\"maxTongue\":"<<maxTongue<<",\"vertices\":"<<demo.character->mesh->vertices.size()<<",\"peakMorphMs\":"<<demo.peakMorphMs<<",\"renderer\":"<<host.diagnostics().renderState<<"}";
    host.setEventHandler({});http.cancel();host.application().shutdown();std::cout<<"Facial studio smoke passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
