#include "metahuman_dna_fixture.hpp"
#include "engine/metahuman_dna.hpp"
#include <iostream>
#include <limits>
using namespace engine;
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F>void rejects(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}check(rejected,"expected rejection");}
int main(){try{
    auto bytes=makeMetaHumanDnaFixture();auto a=MetaHumanDnaAsset::load(bytes);check(a->meshes().size()==5,"all meshes");check(a->jointCount()==4,"joints");check(a->rawControlNames().size()==13,"controls");
    MetaHumanDnaInstance instance(a),second(a);auto neutral=instance.frame();
    check(std::abs(neutral.meshes[0]->vertices[0].position.y-1.74f)<1e-5f,"cm to meters");
    std::vector<FacialChannelValue> controls{{"jawOpen",1},{"mouthSmileLeft",.5f},{"eyeLookOutLeft",.8f}};
    auto animated=instance.evaluate(controls);double moved=0;for(std::size_t i=0;i<animated.meshes[0]->vertices.size();++i){auto d=animated.meshes[0]->vertices[i].position-neutral.meshes[0]->vertices[i].position;moved+=dot(d,d);}check(moved>.001,"jaw and corrective deformation");
    check(second.frame().revision==1,"instance isolation");check(neutral.meshes[0]->revision==1,"old frame immutable");
    double eyeMoved=0;for(std::size_t i=0;i<animated.meshes[3]->vertices.size();++i){auto d=animated.meshes[3]->vertices[i].position-neutral.meshes[3]->vertices[i].position;eyeMoved+=dot(d,d);}check(eyeMoved>1e-5,"eye gaze");
    auto revision=instance.frame().revision;
    rejects([&]{const FacialChannelValue c[]{ {"bogus",1} };instance.evaluate(c);});
    rejects([&]{const FacialChannelValue c[]{{"jawOpen",1},{"jawOpen",0}};instance.evaluate(c);});
    rejects([&]{const FacialChannelValue c[]{{"jawOpen",std::numeric_limits<float>::quiet_NaN()}};instance.evaluate(c);});
    check(instance.frame().revision==revision,"failed evaluation preserves frame");
    auto reset=instance.evaluate({});for(std::size_t i=0;i<reset.meshes[0]->vertices.size();++i){auto d=reset.meshes[0]->vertices[i].position-neutral.meshes[0]->vertices[i].position;check(dot(d,d)<1e-10,"controls reset each frame");}
    rejects([&]{MetaHumanDnaAsset::load({});});rejects([&]{MetaHumanDnaAsset::load(std::span(bytes).first(32));});
    rejects([&]{MetaHumanDnaOptions o;o.lod=9;MetaHumanDnaAsset::load(bytes,o);});
    rejects([&]{MetaHumanDnaOptions o;o.maxVertices=10;MetaHumanDnaAsset::load(bytes,o);});
    rejects([&]{MetaHumanDnaOptions o;o.maxFileBytes=10;MetaHumanDnaAsset::load(bytes,o);});
    rejects([&]{MetaHumanDnaOptions o;o.maxMemoryBytes=1024;MetaHumanDnaAsset::load(bytes,o);});
    rejects([&]{MetaHumanDnaOptions o;o.maxWorkingBytes=1024;MetaHumanDnaAsset::load(bytes,o);});
    rejects([&]{MetaHumanDnaAsset::load(makeMetaHumanDnaFixture(true));});
    std::cout<<"MetaHuman DNA import/evaluation tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
