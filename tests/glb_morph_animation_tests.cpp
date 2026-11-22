#include "engine/skeletal_mesh_component.hpp"
#include "engine/scene_archive.hpp"
#include "engine/cinematic_runtime.hpp"
#include <cstring>
#include <iostream>
#include <sstream>

using namespace engine;
namespace {
void check(bool condition,const char* message) {
    if(!condition) throw std::runtime_error(message);
}
void close(float actual,float expected,const char* message) {
    check(std::abs(actual-expected)<.0001f,message);
}

// A real two-node GLB with two mesh shape keys. Both instances share geometry,
// but the four animation takes address only the first node.
std::vector<std::byte> fixture(int weightComponent=5126) {
    std::vector<float> buffer;
    std::ostringstream views,accessors;
    std::size_t viewCount=0;
    auto add=[&](std::initializer_list<float> values,const char* type,int count) {
        if(!buffer.empty()) {views<<',';accessors<<',';}
        views<<"{\"buffer\":0,\"byteOffset\":"<<buffer.size()*4<<",\"byteLength\":"<<values.size()*4<<"}";
        const bool pack=weightComponent!=5126&&viewCount==4;
        accessors<<"{\"bufferView\":"<<viewCount++<<",\"componentType\":"<<(pack?weightComponent:5126)<<",\"count\":"<<count
                 <<",\"normalized\":"<<(pack?"true":"false")<<",\"type\":\""<<type<<"\"}";
        const auto first=buffer.size();
        buffer.insert(buffer.end(),values);
        if(pack) {
            const std::array<unsigned char,4> weights{128,64,255,191};
            std::memcpy(buffer.data()+first,weights.data(),weights.size());
        }
    };
    add({0,0,0, 1,0,0, 0,1,0},"VEC3",3);
    add({0,0,0, .5f,0,0, 0,0,0},"VEC3",3);
    add({0,0,0, 0,0,0, 0,.4f,0},"VEC3",3);
    add({0,1},"SCALAR",2);
    add({0,.25f,1,.75f},"SCALAR",4);
    add({0,0, 0,.25f, 2,0, 0,0, 0,.75f, 0,0},"SCALAR",12);
    add({0,0,0, 0,1,0},"VEC3",2);
    std::ostringstream json;
    json<<R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":)"<<buffer.size()*4
        <<"}],\"bufferViews\":["<<views.str()<<"],\"accessors\":["<<accessors.str();
    json<<R"(],"nodes":[{"name":"Speaker","mesh":0},{"name":"Other","mesh":0}],"scenes":[{"nodes":[0,1]}],"scene":0,
    "meshes":[{"extras":{"targetNames":["Jaw","Brow"]},"weights":[0.1,0.2],"primitives":[{"attributes":{"POSITION":0},"targets":[{"POSITION":1},{"POSITION":2}]}]}],
    "animations":[)";
    const char* names[]={"Talk","Pause","Cubic","Idle"};
    const char* modes[]={"LINEAR","STEP","CUBICSPLINE","LINEAR"};
    for(int i=0;i<4;++i) {
        if(i) json<<',';
        json<<"{\"name\":\""<<names[i]<<"\",\"samplers\":[{\"input\":3,\"output\":"<<(i<2?4:i==2?5:6)
            <<",\"interpolation\":\""<<modes[i]<<"\"}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\""
            <<(i==3?"translation":"weights")<<"\"}}]}";
    }
    json<<"]}";
    auto document=json.str();while(document.size()%4) document+=' ';
    std::vector<std::byte> output;
    auto append=[&](const void* data,std::size_t size) {
        const auto* first=static_cast<const std::byte*>(data);
        output.insert(output.end(),first,first+size);
    };
    auto integer=[&](std::uint32_t value){append(&value,4);};
    integer(0x46546c67);integer(2);integer(static_cast<std::uint32_t>(28+document.size()+4*buffer.size()));
    integer(static_cast<std::uint32_t>(document.size()));integer(0x4e4f534a);append(document.data(),document.size());
    integer(static_cast<std::uint32_t>(4*buffer.size()));integer(0x004e4942);append(buffer.data(),4*buffer.size());
    return output;
}
}

int main() {
    try {
        auto mesh=GlbImporter::loadMemory(fixture());
        const auto& clips=mesh->skeleton->clips;
        const auto packed=GlbImporter::loadMemory(fixture(5121));
        close(*packed->skeleton->clips[0].sampleMorph("Speaker/Brow",0),64.f/255,"Unsigned normalized weights lost");
        const auto signedMesh=GlbImporter::loadMemory(fixture(5120));
        close(*signedMesh->skeleton->clips[0].sampleMorph("Speaker/Jaw",0),-1.f,"Signed normalized minimum lost");
        check(clips.size()==4 && mesh->morphTargets.size()==4,"Morph-only clips and both mesh instances must survive import");
        close(*clips[1].sampleMorph("Speaker/Jaw",.999),0,"STEP interpolated before the boundary");
        close(*clips[1].sampleMorph("Speaker/Jaw",1),1,"STEP missed its last key");
        close(*clips[2].sampleMorph("Speaker/Jaw",.5),.25f,"Cubic tangent or target indexing lost");
        close(*clips[2].sampleMorph("Speaker/Brow",4),.75f,"Cubic endpoint was not held");
        check(!clips[0].sampleMorph("Other/Jaw",.5),"A second mesh instance inherited another node's curve");
        Scene scene;
        auto& body=scene.addChild<SkeletalMeshComponent>("Character",mesh);
        body.setMorphWeight(0,.35f);body.setMorphWeight(2,.6f);
        auto& player=body.animation();
        player.play(0,true);player.update(1.5);
        close(body.morphWeight(0),.5f,"Looped jaw failed");
        close(body.morphWeight(1),.5f,"Second target did not animate");
        close(body.morphWeight(2),.6f,"Unrelated target was overwritten");
        check(bool(body.morphPose()),"Renderer did not receive morphed vertices");
        player.crossFade(3,1,false);player.update(.5);
        close(body.morphWeight(0),.425f,"Transition failed to blend the released target");
        auto restored=SceneArchive::load(SceneArchive::save(scene));
        auto& copy=static_cast<SkeletalMeshComponent&>(*restored.scene->children().front());
        close(copy.morphWeight(0),.425f,"Archive failed to restore a mid-fade curve");
        copy.animation().update(.5);close(copy.morphWeight(0),.35f,"Archive lost the original weight");
        copy.animation().play(2,false);copy.animation().seek(.5);
        close(copy.morphWeight(0),.25f,"Archive lost the cubic curve");
        copy.animation().stop();close(copy.morphWeight(0),.35f,"Stop failed to restore original weight");
        player.blend(0,3,.5f,false);player.seek(1);
        close(body.morphWeight(0),.675f,"Blend failed to preserve the undriven contribution");
        player.stop();close(body.morphWeight(1),.2f,"Stop failed to restore mesh default");
        body.setSavedId("speaker");
        CinematicSequenceData sequence;sequence.duration=1;
        CinematicTrack track;track.id="dialogue";track.target="speaker";track.resource="Talk";
        track.type=CinematicTrackType::Animation;track.end=1;
        sequence.tracks.push_back(track);
        CinematicRuntime cinematic;cinematic.start(scene,CinematicSequence::create(std::move(sequence)));
        cinematic.advance(scene,.25);close(body.morphWeight(0),.25f,"Cinematic failed to sample clip morph");
        cinematic.cancel(scene);close(body.morphWeight(0),.35f,"Cinematic failed to restore original weight");
        std::cout<<"Imported morph curves, playback, independent targets and archive recovery passed\n";
        return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
