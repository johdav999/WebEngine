#include "metahuman_studio.hpp"
#include "facial_http.hpp"
#include "engine/audio_desktop.hpp"
#include "engine/desktop.hpp"
#include "engine/metahuman_dialogue.hpp"
#include <charconv>
#include <fstream>
#include <iostream>

using namespace engine;
using metahuman_studio::CharacterView;
namespace {
std::vector<std::byte> read(const std::filesystem::path& path,std::size_t limit=512u*1024u*1024u){std::ifstream in(path,std::ios::binary|std::ios::ate);if(!in||in.tellg()<0||std::uint64_t(in.tellg())>limit)throw std::runtime_error("Cannot read bounded asset: "+path.string());std::vector<std::byte> bytes(std::size_t(in.tellg()));in.seekg(0);if(!in.read(reinterpret_cast<char*>(bytes.data()),bytes.size()))throw std::runtime_error("Incomplete asset");return bytes;}
std::string text(const std::vector<std::byte>& b){return {reinterpret_cast<const char*>(b.data()),b.size()};}
double delta(const MetaHumanHeadFrame& a,const MetaHumanHeadFrame& b,std::size_t first,std::size_t end){double d=0;for(auto m=first;m<end;++m)for(std::size_t v=0;v<a.meshes[m]->vertices.size();++v){auto p=a.meshes[m]->vertices[v].position-b.meshes[m]->vertices[v].position;d+=dot(p,p);}return d;}
std::size_t pixelDifference(const std::filesystem::path& a,const std::filesystem::path& b){auto load=[](const auto& p){std::ifstream f(p,std::ios::binary);std::string magic;int w,h,max;f>>magic>>w>>h>>max;f.get();if(magic!="P6"||w<=0||h<=0||std::uint64_t(w)*h>16*1024*1024||max!=255)throw std::runtime_error("Bad capture");std::vector<unsigned char> out(std::size_t(w)*h*3);if(!f.read(reinterpret_cast<char*>(out.data()),out.size()))throw std::runtime_error("Short capture");return out;};auto x=load(a),y=load(b);if(x.size()!=y.size())throw std::runtime_error("Capture size changed");std::size_t n=0;for(std::size_t i=0;i<x.size();i+=3)if(std::abs(int(x[i])-y[i])+std::abs(int(x[i+1])-y[i+1])+std::abs(int(x[i+2])-y[i+2])>24)++n;return n;}
}
int main(int argc,char** argv){try{
    DesktopSettings settings;settings.title="WebEngine | MetaHuman Studio";settings.width=1280;settings.height=1000;settings.quality.anisotropicMaterialFiltering=true;settings.quality.msaaSamples=4;settings.quality.resolution.scale=2;
    std::filesystem::path model,evidence,wav,clip;std::string bridge="http://127.0.0.1:8766";bool liveSmoke=false,inference=false,dialogueSmoke=false,bodySmoke=false,fullBody=false,silenceSmoke=false;
    for(int i=1;i<argc;++i){std::string arg=argv[i];if(arg=="--backend"&&i+1<argc){std::string b=argv[++i];if(b=="d3d12")settings.backend=DesktopBackend::Direct3D12;else if(b=="dawn")settings.backend=DesktopBackend::Dawn;else throw std::invalid_argument("Unknown backend");}else if(arg=="--head"&&i+1<argc)model=argv[++i];else if(arg=="--smoke"&&i+1<argc)evidence=argv[++i];else if(arg=="--wav"&&i+1<argc)wav=argv[++i];else if(arg=="--clip"&&i+1<argc)clip=argv[++i];else if(arg=="--bridge"&&i+1<argc)bridge=argv[++i];else if(arg=="--live-smoke")liveSmoke=true;else if(arg=="--inference-smoke")liveSmoke=inference=true;else if(arg=="--dialogue-smoke")dialogueSmoke=true;else if(arg=="--full-body")fullBody=true;else if(arg=="--silence-smoke")silenceSmoke=true;else if(arg=="--body-smoke")bodySmoke=fullBody=true;else{std::cout<<"--head character.wemh --backend dawn|d3d12 --wav speech.wav --clip curves.json --bridge URL --smoke directory [--live-smoke|--inference-smoke|--dialogue-smoke|--body-smoke] [--full-body] [--silence-smoke]\n";return arg=="--help"?0:1;}}
    if(silenceSmoke&&!bodySmoke)throw std::invalid_argument("--silence-smoke requires --body-smoke");
    if(bodySmoke&&evidence.empty())throw std::invalid_argument("--body-smoke requires --smoke directory");
    const bool defaultHead=model.empty();settings.hidden=!evidence.empty();DesktopHost host(settings);DesktopFiles files;
    if(defaultHead)model=host.baseDirectory()/"assets"/"metahuman"/"GavinStrands.wemh";
    auto scene=std::make_unique<Scene>("MetaHuman studio");metahuman_studio::Studio studio(*scene,std::make_unique<DesktopAudioBackend>());facial_demo::HttpStream http;
    studio.loadHead(read(model));
    const auto assets=host.baseDirectory()/"assets";
    const auto setCharacterView=[&](CharacterView view){
        if(view!=CharacterView::Portrait&&!studio.hasBody())
            studio.loadBody(read(assets/"metahuman"/"EdrinBody.fbx",16*1024*1024));
        studio.setCharacterView(view);
    };
    if(fullBody)setCharacterView(CharacterView::FullBody);
    if(bodySmoke)studio.setBodyMotion(false);
    const auto dialogueRoot=assets/"metahuman-dialogue";
    const bool custom=!wav.empty()||!clip.empty();
    if(wav.empty())wav=assets/"facial-demo"/"welcome.wav";
    if(clip.empty())clip=assets/"facial-demo"/"welcome.face.json";
    std::vector<MetaHumanDialogueLine> dialogueLines;
    std::size_t activeDialogue=0;
    const auto loadDialogue=[&](std::size_t index){
        const auto& line=dialogueLines.at(index);
        const auto stem=line.assetStem();
        constexpr auto limit=MetaHumanDialoguePerformance::maxAssetBytes;
        return MetaHumanDialoguePerformance::load(line,read(dialogueRoot/(stem+".face.wav"),limit),
                                                  read(dialogueRoot/(stem+".face.json"),limit));
    };
    std::shared_ptr<const FacialAnimationClip> dialogueClip;
    const auto installDialogue=[&](std::size_t index){
        auto performance=loadDialogue(index);
        dialogueClip=performance.clip;
        studio.loadSpeech(std::move(performance.audio),std::move(performance.clip),dialogueLines[index].emotionTimeline);
    };
    if(custom){
        studio.loadSpeech(decodeDesktopWav(read(wav,32*1024*1024)),
                          FacialAnimationClip::fromJson(text(read(clip,32*1024*1024))));
    }else{
        dialogueLines=parseMetaHumanDialogueCatalog(text(read(dialogueRoot/"catalog.json",512*1024)));
        const auto welcome=std::find_if(dialogueLines.begin(),dialogueLines.end(),[](const auto& line){
            return line.id=="welcome"&&line.locale=="en-us"&&line.take==1;
        });
        if(welcome!=dialogueLines.end())activeDialogue=std::size_t(welcome-dialogueLines.begin());
        installDialogue(activeDialogue);
    }
    const auto id=host.application().loadScene(std::move(scene));const DesktopView view{studio.camera->id()};host.setViews(id,{&view,1});host.application().start(id);
    host.gui().setFont(GuiFont::loadTrustedTrueType(files.readAsset("fonts/NotoSans-Regular.ttf",16*1024*1024),16));
    auto& panel=host.gui().root().add<ScrollPanel>();panel.setPosition({12,12});panel.setSize({300,980});panel.setPadding(10);panel.setLayout(VerticalLayout{4});panel.add<TextLabel>("METAHUMAN STUDIO").setSize({280,25});
    auto& status=panel.add<TextLabel>(studio.asset?studio.asset->name:"Load a prepared head package");status.setSize({280,26});
    auto& path=panel.add<TextInput>();path.setSize({280,30});path.setText(model.string());path.setAccessibleName("Head package path");
    std::string error;std::uint64_t serial=0;bool requesting=false,paused=false;
    auto guard=[&](auto fn){try{fn();error.clear();}catch(const std::exception& e){error=e.what();}};
    auto button=[&](const char* label,auto fn){auto& b=panel.add<Button>(label);b.setSize({280,30});b.onClick([&,fn]{guard(fn);});};
    auto cancel=[&]{http.cancel();studio.stop();requesting=false;};
    auto& import=panel.add<Button>("Import head package");import.setSize({280,30});
    auto& viewButton=panel.add<Button>(fullBody?"View: Full body":"View: Portrait");
    viewButton.setSize({280,30});
    const auto refreshViewLabel=[&]{
        const auto view=studio.characterView();
        viewButton.setText(view==CharacterView::FullBody?"View: Full body":
                           view==CharacterView::UpperBody?"View: Upper body":"View: Portrait");
    };
    viewButton.setEnabled(studio.supportsBody());
    viewButton.onClick([&]{guard([&]{
        const auto next=(int(studio.characterView())+1)%3;
        setCharacterView(static_cast<CharacterView>(next));
        refreshViewLabel();
    });});
    button("Pause / resume body",[&]{studio.setBodyMotion(!studio.bodyMotion());});
    auto& dialogueLabel=panel.add<TextLabel>("");dialogueLabel.setSize({280,22});
    const auto setDialogueLabel=[&]{
        if(custom){dialogueLabel.setText("Custom recording");return;}
        const auto& line=dialogueLines[activeDialogue];
        dialogueLabel.setText(line.id+"  •  "+line.locale+"  •  take "+std::to_string(line.take));
    };
    setDialogueLabel();
    Button* nextDialogueButton=nullptr;
    if(!custom){
        nextDialogueButton=&panel.add<Button>("Next dialogue line");
        nextDialogueButton->setSize({280,30});
    }
    const auto play=[&]{cancel();paused=false;studio.play();};
    button("Play recording",play);button("Pause / resume",[&]{paused=!paused;studio.suspend(paused);});button("Stop speech",cancel);
    auto start=[&](bool infer){cancel();paused=false;studio.expect(++serial);auto url=bridge+(infer?"/infer":"/replay")+"?utterance="+std::to_string(serial);http.start(std::wstring(url.begin(),url.end()),infer?read(wav,32*1024*1024):std::vector<std::byte>{},infer&&bridge=="http://127.0.0.1:8766");requesting=true;};
    button("Run Audio2Face inference",[&]{start(true);});
    panel.add<TextLabel>("Inference input: "+wav.filename().string()).setSize({280,22});
    auto& diagnostics=panel.add<TextLabel>("");diagnostics.setSize({280,28});
    auto slider=[&](const char* label,float low,float high,float value,auto fn)->Slider&{panel.add<TextLabel>(label).setSize({280,20});auto& s=panel.add<Slider>();s.setSize({280,23});s.setRange(low,high,.01f);s.setValue(value);s.setAccessibleName(label);s.onChange([&,fn](float v){guard([&]{fn(v);});});return s;};
    auto& emotionLabel=panel.add<TextLabel>("Emotion: Neutral");emotionLabel.setSize({280,20});
    const auto selectEmotion=[&](std::size_t preset){
        studio.setEmotion(preset,studio.emotionIntensity());
        emotionLabel.setText("Emotion: "+std::string(metahuman_studio::emotionPresetName(preset)));
    };
    auto& emotionButtons=panel.add<Panel>();emotionButtons.setSize({280,30});emotionButtons.setLayout(HorizontalLayout{8});
    auto& previousEmotion=emotionButtons.add<Button>("Previous emotion");previousEmotion.setSize({136,30});
    auto& nextEmotion=emotionButtons.add<Button>("Next emotion");nextEmotion.setSize({136,30});
    previousEmotion.onClick([&]{guard([&]{
        const auto count=metahuman_studio::emotionPresetCount();
        selectEmotion((studio.emotionPreset()+count-1)%count);
    });});
    nextEmotion.onClick([&]{guard([&]{
        selectEmotion((studio.emotionPreset()+1)%metahuman_studio::emotionPresetCount());
    });});
    auto& intensitySlider=slider("Emotion intensity",0,1,1,[&](float value){
        studio.setEmotion(studio.emotionPreset(),value);
    });
    auto& timelineSummary=panel.add<TextLabel>("");
    auto& timelineEnabled=panel.add<Checkbox>("Use emotion timeline");
    timelineEnabled.setSize({280,26});
    timelineEnabled.setChecked(true);
    timelineEnabled.onChange([&](bool enabled){studio.useEmotionTimeline(enabled);});
    auto& timeRow=panel.add<Panel>();timeRow.setSize({280,30});timeRow.setLayout(HorizontalLayout{8});
    auto& tagTime=timeRow.add<TextInput>();tagTime.setSize({136,30});
    tagTime.setPlaceholder("Tag time (s)");tagTime.setAccessibleName("Tag time (seconds)");
    auto& usePlayhead=timeRow.add<Button>("Use playhead");usePlayhead.setSize({136,30});
    usePlayhead.onClick([&]{
        const double time=std::floor(std::min(studio.sourceSeconds,studio.recordingDuration())*1000)/1000;
        tagTime.setText(std::to_string(time));
    });
    const auto refreshTimeline=[&]{
        if(custom)return;
        const auto count=dialogueLines[activeDialogue].emotionTimeline.keys().size();
        timelineSummary.setText("Emotion timeline · "+std::to_string(count)+" tags");
    };
    const auto selectDialogue=[&](std::size_t index){
        installDialogue(index);
        cancel();activeDialogue=index;setDialogueLabel();
        tagTime.setText("");
        refreshTimeline();
    };
    if(nextDialogueButton) nextDialogueButton->onClick([&]{guard([&]{
        selectDialogue((activeDialogue+1)%dialogueLines.size());
    });});
    const auto editTag=[&](bool remove){
        const auto& input=tagTime.text();
        double time=0;
        const auto parsed=std::from_chars(input.data(),input.data()+input.size(),time);
        if(parsed.ec!=std::errc{}||parsed.ptr!=input.data()+input.size()||!std::isfinite(time))
            throw std::invalid_argument("Enter an emotion tag time in seconds");
        studio.editEmotionKey(dialogueLines.at(activeDialogue),time,remove);
        refreshTimeline();
    };
    const auto timelineFile=[&](bool save){
        auto& line=dialogueLines.at(activeDialogue);
        DesktopFileDialogOptions options;
        options.kind=save?DesktopDialogKind::Save:DesktopDialogKind::Open;
        options.title=save?"Save emotion timeline":"Open emotion timeline";
        options.defaultExtension="json";
        options.filters={{"Emotion timeline","json"}};
        if(save)options.initialPath=line.assetStem()+".emotion.json";
        const auto result=host.showFileDialog(options);
        if(result.status==DesktopDialogStatus::Failed)throw std::runtime_error(result.error);
        if(result.status!=DesktopDialogStatus::Selected)return;
        constexpr auto limit=MetaHumanEmotionTimeline::maxFileBytes;
        if(save){
            const auto json=encodeMetaHumanEmotionTimeline(line);
            writeDesktopFileAtomic(result.path,std::as_bytes(std::span(json.data(),json.size())),limit);
        }else{
            studio.importEmotionTimeline(line,text(read(result.path,limit)));
            refreshTimeline();
        }
    };
    const auto timelineButtonRow=[&](const char* left,const char* right,auto action){
        auto& row=panel.add<Panel>();row.setSize({280,30});row.setLayout(HorizontalLayout{8});
        auto& a=row.add<Button>(left);a.setSize({136,30});a.onClick([&,action]{guard([&]{action(false);});});
        auto& b=row.add<Button>(right);b.setSize({136,30});b.onClick([&,action]{guard([&]{action(true);});});
        row.setVisible(!custom);
    };
    timelineSummary.setSize({280,22});timelineSummary.setVisible(!custom);
    timelineEnabled.setVisible(!custom);
    timeRow.setVisible(!custom);
    timelineButtonRow("Tag emotion","Remove tag at time",editTag);
    timelineButtonRow("Open timeline","Save timeline",timelineFile);
    refreshTimeline();
    slider("Smile",0,1,0,[&](float v){studio.expressions(v,studio.blink);});slider("Blink",0,1,0,[&](float v){studio.expressions(studio.smile,v);});
    slider("Look left / right",-1,1,0,[&](float v){studio.gaze(v,studio.gazeY,true);});slider("Look down / up",-1,1,0,[&](float v){studio.gaze(studio.gazeX,v,true);});
    button("Release gaze",[&]{studio.gaze(0,0,false);});button("Automatic blinks",[&]{studio.automaticBlink(true);});button("Use recording blinks",[&]{studio.automaticBlink(false);});
    button("Stream recording",[&]{start(false);});
    button("Show / hide hair",[&]{studio.setHairVisible(!studio.hairVisible);});
    slider("View angle",-180,180,0,[&](float v){studio.orbit(v);});
    button("Toggle hair physics",[&]{studio.setHairPhysics(!studio.hairPhysics);});
    slider("Hair wind",0,4,.2f,[&](float v){studio.setHairWind(v);});
    import.onClick([&]{guard([&]{
        studio.loadHead(read(std::filesystem::path(path.text())));
        http.cancel();requesting=false;status.setText(studio.asset->name);
        emotionLabel.setText("Emotion: Neutral");
        intensitySlider.setValue(1);
        viewButton.setEnabled(studio.supportsBody());
        refreshViewLabel();
    });});
    host.setEventHandler([&](const DesktopEvent& e){if(e.type==DesktopEventType::Control&&e.down&&e.control==DesktopControl::Escape){host.requestClose();return true;}if(e.type==DesktopEventType::FocusChanged)studio.suspend(!e.focused||paused);return false;});
    ApplicationFrameCallbacks callbacks;callbacks.present=[&](Scene&,const ApplicationFrame& f){for(int n=0;n<8;++n){auto line=http.front();if(line.empty())break;try{if(!studio.receive(line))break;http.pop();}catch(const std::exception& e){error=e.what();cancel();break;}}if(!http.error().empty()){error=http.error();cancel();}if(requesting&&http.done()){requesting=false;if(!studio.ended()){error="Bridge closed before end";cancel();}}studio.update(f.presentation.delta);diagnostics.setText(error.empty()?(requesting&&!studio.voice?"Waiting for Audio2Face…":"Face: "+std::to_string(studio.evaluationMs).substr(0,5)+" ms"):error);};
    if(evidence.empty()){auto result=host.run(callbacks);http.cancel();host.setEventHandler({});return result;}
    std::filesystem::create_directories(evidence);const auto deadline=host.nowSeconds()+150;auto step=[&]{if(host.nowSeconds()>deadline)throw std::runtime_error("Smoke timeout");if(!host.step(callbacks))throw std::runtime_error("Host closed");if(!error.empty())throw std::runtime_error(error);if(!host.diagnostics().error.empty())throw std::runtime_error(host.diagnostics().error);};
    auto capture=[&](const char* name){host.captureFrame(evidence/name);while(host.capturePending())step();if(!host.captureError().empty())throw std::runtime_error(host.captureError());};studio.setHairPhysics(false);while(host.diagnostics().presentedFrames<5)step();capture("neutral.ppm");auto neutral=studio.head->frame();
    const auto valueAt=[](const auto& controls,std::string_view channel){
            const auto found=std::find_if(controls.begin(),controls.end(),
                [channel](const auto& control){return control.channel==channel;});
            return found==controls.end()?0.f:found->value;
        };
    const auto checkControl=[&](std::string_view channel,float bias=0){
            const auto& names=dialogueClip->channels();
            const auto index=std::find(names.begin(),names.end(),channel);
            if(index==names.end())throw std::runtime_error("Baked clip has no "+std::string(channel)+" channel");
            const auto samples=dialogueClip->sample(studio.sourceSeconds);
            const auto oral=channel.starts_with("Jaw")||channel.starts_with("Mouth")||channel.starts_with("Tongue");
            const float articulation=oral?studio.speechArticulation():1.f;
            const float expected=std::clamp(samples[index-names.begin()]*articulation+bias,0.f,1.f);
            if(std::abs(valueAt(studio.output,channel)-expected)>1e-6f)
                throw std::runtime_error("Composed "+std::string(channel)+" does not match the baked clip and preset");
        };
    if(bodySmoke){
        if(!dialogueClip)throw std::runtime_error("Body smoke requires the baked dialogue");
        const auto neutralBody=studio.bodyStatus();
        studio.setBodyMotion(true);
        while(studio.bodyStatus().time<1.25)step();
        studio.setBodyMotion(false);
        const auto posedBody=studio.bodyStatus();
        capture("animated.ppm");
        const auto bodyPixels=pixelDifference(evidence/"neutral.ppm",evidence/"animated.ppm");
        const auto forwardDelta=posedBody.headForward-neutralBody.headForward;
        const auto headTurn=std::sqrt(dot(forwardDelta,forwardDelta));
        if(posedBody.poseRevision<=neutralBody.poseRevision||bodyPixels<300||headTurn<.025f||
           posedBody.attachmentError>.001f||neutralBody.attachmentError>.001f)
            throw std::runtime_error("The rendered body or attached head did not match the animated pose");
        setCharacterView(CharacterView::UpperBody);refreshViewLabel();
        capture("upper-neutral.ppm");
        studio.setBodyMotion(true);
        play();
        const auto jaw=[&]{return valueAt(studio.output,"JawOpen");};
        const auto checkSilentIntervals=[&] {
            for(const auto [begin,end]:{std::pair{1.58,1.92},std::pair{9.01,9.35}}) {
                while(studio.voice&&studio.sourceSeconds<begin)step();
                if(!studio.voice||studio.sourceSeconds>end||jaw()!=0.f||
                   valueAt(studio.output,"TongueDown")!=0.f)
                    throw std::runtime_error("Speech articulation remained active in the silent welcome WAV");
            }
        };
        while(studio.sourceSeconds<.6 || jaw()<.10f)step();
        checkControl("JawOpen");
        checkControl("MouthFunnel");
        const double sample=studio.sourceSeconds;
        const auto speakingBody=studio.bodyStatus();
        const auto faceMotion=delta(*neutral,*studio.head->frame(),0,1);
        if(speakingBody.poseRevision<=posedBody.poseRevision||speakingBody.time==posedBody.time||
           speakingBody.attachmentError>.001f||faceMotion<=1e-8)
            throw std::runtime_error("Body animation, head attachment and lip sync were not active together");
        studio.suspend(true);
        const auto heldFace=studio.head->frame();
        capture("speaking.ppm");
        if(studio.bodyStatus().time!=speakingBody.time||studio.head->frame()!=heldFace)
            throw std::runtime_error("Paused character pose advanced");
        const auto speechPixels=pixelDifference(evidence/"upper-neutral.ppm",evidence/"speaking.ppm");
        if(speechPixels<300)throw std::runtime_error("Combined playback did not change rendered pixels");
        studio.suspend(false);
        if(silenceSmoke)checkSilentIntervals();
        while(studio.voice)step();
        if(!studio.output.empty()||std::abs(studio.sourceSeconds-dialogueClip->duration())>.04)
            throw std::runtime_error("Dialogue did not finish at its baked audio endpoint");
        studio.setBodyMotion(false);
        studio.seekBody(0);
        const auto reference=studio.bodyStatus();
        capture("neck-neutral.ppm");
        struct PoseReview { const char* captureName; double time; bool turn; };
        const PoseReview reviews[]={
            {"neck-turn-a.ppm",20./30,true}, {"neck-turn-b.ppm",64./30,true},
            {"neck-nod-a.ppm",38./30,false}, {"neck-nod-b.ppm",137./30,false}
        };
        float minimumNeckFlex=1.f;
        for(const auto& review:reviews) {
            studio.seekBody(review.time);
            const auto poseStatus=studio.bodyStatus();
            const auto direction=poseStatus.headForward-reference.headForward;
            const auto motion=review.turn?direction.x:direction.y;
            capture(review.captureName);
            if(std::abs(poseStatus.time-review.time)>.001 || std::abs(motion)<.04f ||
               poseStatus.attachmentError>.001f || poseStatus.neckFlex<.002f ||
               pixelDifference(evidence/"neck-neutral.ppm",evidence/review.captureName)<300)
                throw std::runtime_error(std::string("Neck did not follow the requested pose: ")+review.captureName);
            minimumNeckFlex=std::min(minimumNeckFlex,poseStatus.neckFlex);
        }
        studio.orbit(40);
        studio.seekBody(38./30);
        capture("neck-nod-profile.ppm");
        studio.orbit(-40);
        studio.seekBody(64./30);
        capture("neck-turn-profile.ppm");
        studio.orbit(0);
        const auto bakedEnd=studio.sourceSeconds;
        double inferredSample=0,inferredEnd=0;
        if(inference){
            studio.setBodyMotion(true);
            const auto priorBody=studio.bodyStatus();
            start(true);
            while(studio.sourceSeconds<.5 || valueAt(studio.output,"JawOpen")<.05f)step();
            inferredSample=studio.sourceSeconds;
            if(studio.bodyStatus().poseRevision<=priorBody.poseRevision ||
               delta(*neutral,*studio.head->frame(),0,1)<=1e-8)
                throw std::runtime_error("Live inference did not animate the moving character");
            capture("nvidia-speaking.ppm");
            if(silenceSmoke)checkSilentIntervals();
            while(requesting||studio.voice)step();
            inferredEnd=studio.sourceSeconds;
            if(!studio.ended()||inferredEnd<=inferredSample||(silenceSmoke&&std::abs(inferredEnd-9.7)>.01))
                throw std::runtime_error("Live inference did not complete");
        }
        std::ofstream(evidence/"report.json")<<"{\"passed\":true,\"bodyPixels\":"<<bodyPixels
            <<",\"speechPixels\":"<<speechPixels<<",\"headTurn\":"<<headTurn
            <<",\"attachmentErrorMetres\":"<<speakingBody.attachmentError
            <<",\"bodyTime\":"<<speakingBody.time<<",\"speechSample\":"<<sample
            <<",\"neckPoses\":"<<std::size(reviews)<<",\"minimumNeckFlexMetres\":"<<minimumNeckFlex
            <<",\"faceMotion\":"<<faceMotion<<",\"finishTime\":"<<bakedEnd
            <<",\"inference\":"<<(inference?"true":"false")<<",\"inferenceSample\":"<<inferredSample
            <<",\"inferenceEnd\":"<<inferredEnd
            <<",\"welcomeSilenceChecked\":"<<(silenceSmoke?"true":"false")<<"}\n";
        host.application().shutdown();std::cout<<"MetaHuman body and dialogue smoke passed\n";return 0;
    }
    if(dialogueSmoke){
        if(dialogueLines.size()<2)throw std::runtime_error("Dialogue smoke requires two baked lines");
        const auto checkSpeaking=[&]{
            while(studio.sourceSeconds<.5)step();
            checkControl("JawOpen");
            if(delta(*neutral,*studio.head->frame(),0,studio.asset->meshes.size())<=1e-12)
                throw std::runtime_error("Speech did not deform the face");
            return studio.sourceSeconds;
        };
        play();
        const double welcomeTime=checkSpeaking();
        const auto weight=[&](MetaHumanEmotion emotion){return studio.emotionMix()[std::size_t(emotion)];};
        const auto ease=[](double t){return t*t*(3-2*t);};
        if(welcomeTime>=.8||std::abs(weight(MetaHumanEmotion::Skepticism)-.6*ease(welcomeTime/.8))>1e-5)
            throw std::runtime_error("Welcome did not ease into the first emotion tag");
        checkControl("BrowOuterUpLeft",.82f*weight(MetaHumanEmotion::Skepticism));
        studio.suspend(true);
        const auto frozen=studio.snapshot().sourceSeconds;
        const auto frozenFrame=studio.head->frame();
        capture("welcome-speaking.ppm");
        if(studio.head->frame()!=frozenFrame||std::abs(studio.snapshot().sourceSeconds-frozen)>.001)
            throw std::runtime_error("Paused dialogue advanced");
        studio.suspend(false);
        while(studio.sourceSeconds<=welcomeTime+.15)step();
        const auto welcomeVoice=studio.voice;
        selectEmotion(std::size_t(MetaHumanEmotion::Surprise));
        intensitySlider.setValue(.88f);
        tagTime.setText("1.9");
        editTag(false);
        const auto saved=encodeMetaHumanEmotionTimeline(dialogueLines[0]);
        auto savedPath=evidence/"welcome.emotion.json";
        writeDesktopFileAtomic(savedPath,std::as_bytes(std::span(saved.data(),saved.size())),MetaHumanEmotionTimeline::maxFileBytes);
        editTag(true);
        studio.importEmotionTimeline(dialogueLines[0],text(read(savedPath,MetaHumanEmotionTimeline::maxFileBytes)));
        while(studio.sourceSeconds<1.3)step();
        const auto sample=studio.sourceSeconds;
        const auto blend=ease((sample-.8)/1.1);
        if(studio.voice!=welcomeVoice||sample>=1.9||
           std::abs(weight(MetaHumanEmotion::Surprise)-.88*blend)>1e-5||
           std::abs(weight(MetaHumanEmotion::Skepticism)-.6*(1-blend))>1e-5)
            throw std::runtime_error("Tagged emotion did not crossfade on the active audio clock");
        checkControl("EyeWideLeft",.75f*weight(MetaHumanEmotion::Surprise));
        checkControl("JawOpen");
        capture("timeline-speaking.ppm");
        timelineEnabled.setChecked(false);
        struct EmotionCheck { std::string_view name,channel;float weight; };
        const EmotionCheck checks[]={
            {"Anger","BrowDownLeft",.82f}, {"Sadness","BrowInnerUp",.75f},
            {"Surprise","EyeWideLeft",.75f}, {"Fear","MouthStretchLeft",.54f*.25f},
            {"Disgust","NoseSneerLeft",.85f}, {"Skepticism","BrowOuterUpLeft",.82f},
            {"Tension","MouthPressLeft",.80f*.25f}
        };
        for(std::size_t i=0;i<std::size(checks);++i){
            const auto& check=checks[i];
            if(metahuman_studio::emotionPresetName(i+1)!=check.name)
                throw std::runtime_error("Unexpected preset order");
            selectEmotion(i+1);
            for(float strength:{.5f,1.f}){
                const auto before=studio.sourceSeconds;
                intensitySlider.setValue(strength);
                while(studio.sourceSeconds<=before&&studio.voice==welcomeVoice)step();
                if(studio.voice!=welcomeVoice)throw std::runtime_error("Emotion changed the audio voice");
                checkControl(check.channel,check.weight*strength);
                checkControl("JawOpen");
                checkControl("MouthFunnel");
            }
            if(check.name=="Surprise")capture("surprise-speaking.ppm");
        }
        intensitySlider.setValue(0);
        step();
        checkControl("MouthPressLeft");
        selectEmotion(0);
        intensitySlider.setValue(1);
        selectDialogue(1);
        timelineEnabled.setChecked(true);
        step();
        if(studio.voice||studio.sourceSeconds!=0||!studio.output.empty())
            throw std::runtime_error("Line change retained the previous speech");
        play();
        const double followUpTime=checkSpeaking();
        if(followUpTime>=1||std::abs(weight(MetaHumanEmotion::Surprise)-.7*ease(followUpTime))>1e-5||
           weight(MetaHumanEmotion::Skepticism)!=0)
            throw std::runtime_error("Second line did not use its own emotion timeline");
        capture("follow-up-speaking.ppm");
        while(studio.voice)step();
        if(!studio.output.empty()||std::abs(studio.sourceSeconds-dialogueClip->duration())>.04)
            throw std::runtime_error("Dialogue did not finish at its audio endpoint");
        std::ofstream(evidence/"report.json")<<"{\"passed\":true,\"defaultHead\":"<<(defaultHead?"true":"false")
            <<",\"welcomeSample\":"<<welcomeTime<<",\"followUpSample\":"<<followUpTime
            <<",\"finishTime\":"<<studio.sourceSeconds<<",\"emotionPresets\":"<<std::size(checks)
            <<",\"timelineSample\":"<<sample<<",\"tagRoundTrip\":true}\n";
        host.application().shutdown();return 0;
    }
    std::size_t strandCount=0,strandVertices=0;for(const auto& part:studio.asset->strands){strandCount+=part.binding->geometry()->curveCount();strandVertices+=part.binding->geometry()->vertexCount();}
    std::size_t strandPixels=0,sideStrandPixels=0,backStrandPixels=0;
    if(strandCount){
        // Keep diagnostics fixed during image comparisons so only the scene can
        // satisfy the visible-hair threshold.
        auto compareHair=[&](const char* visible,const char* hidden){studio.setHairVisible(true);step();diagnostics.setVisible(false);capture(visible);auto frame=studio.head->frame();studio.setHairVisible(false);capture(hidden);if(studio.head->frame()!=frame)throw std::runtime_error("Hair visibility changed the pose");auto pixels=pixelDifference(evidence/visible,evidence/hidden);if(pixels<=50)throw std::runtime_error("No visible strands from this angle");studio.setHairVisible(true);return pixels;};
        strandPixels=compareHair("hair-front.ppm","hair-hidden.ppm");
        studio.orbit(70);sideStrandPixels=compareHair("side.ppm","side-hidden.ppm");
        studio.orbit(180);backStrandPixels=compareHair("back.ppm","back-hidden.ppm");
        studio.orbit(0);step();diagnostics.setVisible(true);
    }
    studio.expressions(1,0);step();capture("smile.ppm");auto smile=studio.head->frame();auto faceMotion=delta(*neutral,*smile,0,studio.asset->meshes.size());auto hairMotion=delta(*neutral,*smile,studio.asset->meshes.size(),smile->meshes.size());auto strandMotion=delta(*neutral,*smile,studio.asset->meshes.size()+studio.asset->hair.size(),smile->meshes.size());auto pixels=pixelDifference(evidence/"neutral.ppm",evidence/"smile.ppm");if(faceMotion<=1e-12||pixels<5)throw std::runtime_error("No visible expression deformation");if(strandCount&&strandMotion<=1e-12)throw std::runtime_error("Expression did not move attached strands");
    studio.expressions(0,1);step();capture("blink.ppm");auto blinkMotion=delta(*neutral,*studio.head->frame(),0,studio.asset->meshes.size());if(blinkMotion<=1e-12)throw std::runtime_error("No blink deformation");studio.expressions(0,0);studio.gaze(.7f,.3f,true);for(int i=0;i<20;++i)step();capture("gaze.ppm");auto gazeMotion=delta(*neutral,*studio.head->frame(),0,studio.asset->meshes.size());if(gazeMotion<=1e-12)throw std::runtime_error("No gaze deformation");studio.gaze(0,0,false);
    float physicsMotion=0;std::uint64_t physicsSteps=0;
    if(std::any_of(studio.asset->strands.begin(),studio.asset->strands.end(),[](const auto& h){return h.dynamics.has_value();})){
        studio.setHairPhysics(true);studio.setHairWind(3);
        for(int i=0;i<30;++i)step();auto d=studio.head->hairDiagnostics();physicsMotion=d.maxDisplacement;physicsSteps=d.simulatedSteps;
        if(physicsMotion<=1e-6f||!physicsSteps)throw std::runtime_error("Hair dynamics did not respond to wind");capture("wind.ppm");
        studio.suspend(true);auto frozen=studio.head->frame();for(int i=0;i<5;++i)step();if(studio.head->frame()!=frozen)throw std::runtime_error("Paused hair physics advanced");studio.suspend(false);studio.setHairWind(.2f);
    }
    auto before=studio.head;try{studio.loadHead(std::span<const std::byte>{});throw std::runtime_error("Malformed package accepted");}catch(const std::invalid_argument&){}if(studio.head!=before)throw std::runtime_error("Failed import changed head");
    if(liveSmoke)start(inference);else studio.play();while(studio.sourceSeconds<.5)step();capture("speech.ppm");auto speechMotion=delta(*neutral,*studio.head->frame(),0,studio.asset->meshes.size());if(speechMotion<=1e-12)throw std::runtime_error("No speech deformation");studio.suspend(true);auto frozen=studio.snapshot().sourceSeconds;for(int i=0;i<8;++i)step();if(std::abs(studio.snapshot().sourceSeconds-frozen)>.001)throw std::runtime_error("Paused audio advanced");studio.suspend(false);cancel();step();
    if(liveSmoke){start(inference);while(studio.sourceSeconds<.5)step();while(studio.voice)step();}
    std::ofstream report(evidence/"report.json");report<<"{\"passed\":true,\"defaultHead\":"<<(defaultHead?"true":"false")<<",\"physicsMotion\":"<<physicsMotion<<",\"physicsSteps\":"<<physicsSteps<<",\"strandCount\":"<<strandCount<<",\"strandVertices\":"<<strandVertices<<",\"strandPixels\":"<<strandPixels<<",\"sideStrandPixels\":"<<sideStrandPixels<<",\"backStrandPixels\":"<<backStrandPixels<<",\"cardParts\":"<<studio.asset->hair.size()<<",\"strandParts\":"<<studio.asset->strands.size()<<",\"effectiveMsaaSamples\":"<<host.diagnostics().effectiveMsaaSamples<<",\"expressionPixels\":"<<pixels<<",\"faceMotion\":"<<faceMotion<<",\"hairMotion\":"<<hairMotion<<",\"strandMotion\":"<<strandMotion<<",\"blinkMotion\":"<<blinkMotion<<",\"gazeMotion\":"<<gazeMotion<<",\"speechMotion\":"<<speechMotion<<",\"live\":"<<(liveSmoke?"true":"false")<<",\"inference\":"<<(inference?"true":"false")<<",\"evaluationMs\":"<<studio.evaluationMs<<"}\n";http.cancel();host.application().shutdown();std::cout<<"MetaHuman studio smoke passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
