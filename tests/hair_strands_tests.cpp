#include "engine/hair_strands.hpp"
#include <bit>
#include <iostream>
#include <limits>

using namespace engine;
namespace {
void check(bool value,const char* text){if(!value)throw std::runtime_error(text);}
template<class F>void rejects(F f){bool caught=false;try{f();}catch(const std::exception&){caught=true;}check(caught,"Invalid strand input was accepted");}
bool close(Vec3 a,Vec3 b,float tolerance=1e-5f){const auto d=a-b;return dot(d,d)<=tolerance*tolerance;}
struct Source {std::vector<HairStrandCurve> curves;std::vector<HairStrandPoint> points;};
Source source(unsigned count=1){
    Source out;for(unsigned i=0;i<count;++i){out.curves.push_back({std::uint32_t(out.points.size()),4,{.2f,.4f},i*7919u});
        for(unsigned p=0;p<4;++p)out.points.push_back({{float(i)*.01f,0,float(p)*.02f},p==3?0.f:.0001f});
    }return out;
}
using Bytes=std::vector<std::byte>;
void u32(Bytes& out,std::uint32_t n){for(unsigned i=0;i<4;++i)out.push_back(std::byte((n>>(i*8))&255));}
void f32(Bytes& out,float f){u32(out,std::bit_cast<std::uint32_t>(f));}
Bytes encode(const Source& s){Bytes out;for(char c:std::string_view("WEHS0001"))out.push_back(std::byte(c));u32(out,std::uint32_t(s.curves.size()));u32(out,std::uint32_t(s.points.size()));
    for(auto c:s.curves){u32(out,c.firstPoint);u32(out,c.pointCount);f32(out,c.rootUv.x);f32(out,c.rootUv.y);u32(out,c.seed);}
    for(auto p:s.points){f32(out,p.position.x);f32(out,p.position.y);f32(out,p.position.z);f32(out,p.radius);}return out;
}
Mesh surface(){Mesh out;out.vertices={{{-1,-1,0},{0,0,1},{}},{{1,-1,0},{0,0,1},{}},{{-1,1,0},{0,0,1},{}}};out.indices={0,1,2};return out;}
void binaryAndBudgets(){
    const auto s=source();const auto data=encode(s);auto loaded=HairStrandAsset::load(data);check(loaded->curves().size()==1&&loaded->points().size()==4,"Binary counts retained");
    check(loaded->points().back().radius==0&&loaded->curves()[0].rootUv.x==.2f,"Zero tip and source attributes retained");
    for(std::size_t n=0;n<16;++n)rejects([&]{HairStrandAsset::load(std::span(data).first(n));});
    auto bad=data;bad[7]=std::byte('2');rejects([&]{HairStrandAsset::load(bad);});
    bad=data;bad.pop_back();rejects([&]{HairStrandAsset::load(bad);});
    bad=data;bad.push_back(std::byte(0));rejects([&]{HairStrandAsset::load(bad);});
    bad=data;for(unsigned i=8;i<12;++i)bad[i]=std::byte(255);rejects([&]{HairStrandAsset::load(bad);});
    HairStrandLimits limits;limits.maxPoints=3;rejects([&]{HairStrandAsset::load(data,limits);});
    limits={};limits.maxFileBytes=32;rejects([&]{HairStrandAsset::load(data,limits);});
    limits={};limits.maxPointsPerCurve=3;rejects([&]{HairStrandAsset::load(data,limits);});
}
void sourceRejection(){
    const auto original=source(2);
    auto bad=original;bad.curves[1].firstPoint=0;rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    bad=original;bad.curves[0].pointCount=1;rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    bad=original;bad.points.push_back(bad.points.back());rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    bad=original;bad.points[1].position=bad.points[0].position;rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    bad=original;bad.points[0].radius=-.1f;rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    bad=original;for(auto& p:bad.points)p.radius=0;rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    bad=original;bad.points[0].position.x=std::numeric_limits<float>::quiet_NaN();rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    bad=original;bad.curves[0].rootUv.y=std::numeric_limits<float>::infinity();rejects([&]{HairStrandAsset::create(bad.curves,bad.points);});
    auto s=source();auto immutable=HairStrandAsset::create(s.curves,s.points);s.points[0].position.x=1;check(immutable->points()[0].position.x==0,"Source owns immutable snapshot");
}
void geometry(){
    auto s=source();auto asset=HairStrandAsset::create(s.curves,s.points);auto g=HairStrandGeometry::create(asset);
    check(g->curveCount()==1&&g->pointCount()==4&&g->vertexCount()==14&&g->mesh()->indices.size()==72,"Tube and cap counts");
    check(g->mesh()->materials[0]->alphaMode==AlphaMode::Opaque&&g->mesh()->materials[0]->advanced.anisotropyRotation==0,"Opaque strand-axis anisotropic material");
    const auto& vertices=g->mesh()->vertices;
    for(const auto& v:vertices){Vec3 tangent{v.tangent[0],v.tangent[1],v.tangent[2]};check(std::abs(dot(v.normal,v.normal)-1)<1e-5f&&std::abs(dot(tangent,tangent)-1)<1e-5f&&std::abs(dot(v.normal,tangent))<1e-5f,"Orthonormal strand vertex basis");}
    for(std::size_t i=0;i<12;++i)check(vertices[i].tangent[2]>.999f,"Tube tangent follows strand");
    for(std::size_t i=0;i<g->mesh()->indices.size();i+=3){const auto& a=vertices[g->mesh()->indices[i]];const auto& b=vertices[g->mesh()->indices[i+1]];const auto& c=vertices[g->mesh()->indices[i+2]];
        check(dot(cross(b.position-a.position,c.position-a.position),a.normal+b.normal+c.normal)>0,"Tube triangles wind outward, including caps");}
    HairStrandGeometryOptions o;o.maxVertices=13;rejects([&]{HairStrandGeometry::create(asset,o);});o={};o.maxIndices=71;rejects([&]{HairStrandGeometry::create(asset,o);});
    o={};o.density=0;rejects([&]{HairStrandGeometry::create(asset,o);});o={};o.tubeSides=2;rejects([&]{HairStrandGeometry::create(asset,o);});o={};o.radiusScale=std::numeric_limits<float>::infinity();rejects([&]{HairStrandGeometry::create(asset,o);});
    auto material=std::make_shared<Material>();material->roughness=.7f;auto owned=HairStrandGeometry::create(asset,{},material);material->roughness=.1f;check(owned->mesh()->materials[0]->roughness==.7f,"Geometry snapshots material factors");
}
void selectionAndTransport(){
    auto s=source(100);auto a=HairStrandAsset::create(s.curves,s.points);HairStrandGeometryOptions o;o.density=.1f;o.maxPointsPerCurve=3;
    auto x=HairStrandGeometry::create(a,o),y=HairStrandGeometry::create(a,o);check(x->curveCount()==10&&x->pointCount()==30&&x->selectedCurveIndices()==y->selectedCurveIndices(),"Density selection deterministic");
    check(x->selectedCurveIndices().front()==5&&x->selectedCurveIndices().back()==95,"Density covers complete source distribution");
    s=source();s.points[1].position={0,.01f,.02f};s.points[2].position={.01f,.02f,.04f};s.points[3].position={.01f,.025f,.06f};
    auto bent=HairStrandGeometry::create(HairStrandAsset::create(s.curves,s.points));
    for(std::size_t i=0;i<9;i+=3)check(dot(bent->mesh()->vertices[i].normal,bent->mesh()->vertices[i+3].normal)>.8f,"Transported frames avoid arbitrary normal flips");
    // A positive interior radius must remain renderable even when reduced to
    // endpoint samples with zero authored endpoint radii.
    s=source();s.points.front().radius=0;s.points[2].radius=0;o={};o.maxPointsPerCurve=2;
    auto tips=HairStrandGeometry::create(HairStrandAsset::create(s.curves,s.points),o);check(tips->vertexCount()==8,"Zero-radius endpoint reduction retains finite geometry");
    // More than 2^32 intermediate strata arithmetic must also work in Wasm32.
    Source large;large.curves.reserve(200000);large.points.reserve(400000);
    for(std::uint32_t i=0;i<200000;++i){large.curves.push_back({i*2,2,{},i});large.points.push_back({{0,0,0},.0001f});large.points.push_back({{0,0,.01f},0});}
    auto distributed=HairStrandGeometry::create(HairStrandAsset::create(large.curves,large.points),o);
    check(distributed->selectedCurveIndices().back()>199900,"Large source selection covers last stratum on 32-bit platforms");
    for(std::size_t i=1;i<distributed->curveCount();++i)check(distributed->selectedCurveIndices()[i]>distributed->selectedCurveIndices()[i-1],"Large source selection remains ordered and unique");
}
void binding(){
    auto s=source();auto g=HairStrandGeometry::create(HairStrandAsset::create(s.curves,s.points));auto neutral=surface();
    const std::array<HairStrandRootBinding,1> roots{{{0,{0,.5f,.5f}}}};
    auto b=HairStrandBinding::create(g,neutral,roots);auto original=b->deform(neutral.vertices,neutral.indices,1);
    for(std::size_t i=0;i<g->vertexCount();++i)check(close(original->vertices[i].position,g->mesh()->vertices[i].position,1e-6f),"Neutral root binding preserves strand geometry");
    auto translated=neutral.vertices;const Vec3 shift{.3f,.2f,.1f};for(auto& v:translated)v.position=v.position+shift;
    auto moved=b->deform(translated,neutral.indices,2);check(moved!=original&&moved->revision==2,"Independent immutable pose candidate");
    for(std::size_t i=0;i<g->vertexCount();++i)check(close(moved->vertices[i].position,original->vertices[i].position+shift),"Whole strand follows root translation");
    auto rotated=neutral.vertices;for(auto& v:rotated)v.position={-v.position.y,v.position.x,v.position.z};auto turned=b->deform(rotated,neutral.indices,3);
    for(std::size_t i=0;i<g->vertexCount();++i){const auto p=original->vertices[i].position;check(close(turned->vertices[i].position,{-p.y,p.x,p.z}),"Whole strand follows root rotation");}
    auto indices=neutral.indices;std::swap(indices[0],indices[1]);rejects([&]{b->deform(neutral.vertices,indices,4);});
    auto degenerate=neutral.vertices;degenerate[1].position=degenerate[0].position;rejects([&]{b->deform(degenerate,neutral.indices,4);});
    rejects([&]{b->deform(neutral.vertices,neutral.indices,0);});
    check(close(original->vertices[0].position,g->mesh()->vertices[0].position,1e-6f),"Failed deformation never mutates prior pose");
    auto wrong=roots;wrong[0].barycentric={1,1,1};rejects([&]{HairStrandBinding::create(g,neutral,wrong);});
    wrong=roots;wrong[0].triangle=1;rejects([&]{HairStrandBinding::create(g,neutral,wrong);});
    auto distant=neutral;for(auto& v:distant.vertices)v.position.z=1;rejects([&]{HairStrandBinding::create(g,distant,roots);});
    HairStrandBindingLimits limit;limit.maxStrandOffset=.01f;rejects([&]{HairStrandBinding::create(g,neutral,roots,limit);});
    auto independent=HairStrandBinding::create(g,neutral,roots)->deform(neutral.vertices,neutral.indices,9);check(close(independent->vertices[0].position,original->vertices[0].position),"Shared geometry does not share mutable instance pose");
}
}
int main(){try{binaryAndBudgets();sourceRejection();geometry();selectionAndTransport();binding();std::cout<<"hair_strands tests passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
