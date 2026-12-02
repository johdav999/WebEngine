#include "engine/hair_cards.hpp"
#include <iostream>
#include <limits>

using namespace engine;
namespace {
void check(bool condition,const char* message) { if(!condition)throw std::runtime_error(message); }
bool near(float a,float b) { return std::abs(a-b)<1e-5f; }
bool near(Vec3 a,Vec3 b) { return near(a.x,b.x)&&near(a.y,b.y)&&near(a.z,b.z); }
template<class F>void rejects(F f) { bool rejected=false;try{f();}catch(const std::invalid_argument&){rejected=true;}check(rejected,"Expected rejection"); }
Mesh surface() {
    Mesh mesh;mesh.vertices={{{0,0,0},{0,0,1},{0,0}},{{1,0,0},{0,0,1},{1,0}},{{0,1,0},{0,0,1},{0,1}}};
    mesh.indices={0,1,2};return mesh;
}
std::shared_ptr<Mesh> cards() {
    auto mesh=std::make_shared<Mesh>();mesh->vertices={{{.2f,.2f,.01f},{0,0,1},{0,0}},{{.4f,.2f,.01f},{0,0,1},{1,0}},{{.2f,.6f,.01f},{0,0,1},{0,1}}};
    mesh->indices={0,1,2};return mesh;
}
std::vector<HairCardVertexBinding> roots() { return std::vector<HairCardVertexBinding>(3,{0,{.6f,.2f,.2f}}); }
void deformation() {
    auto neutral=surface();auto card=cards();const auto original=card->vertices;
    auto binding=HairCardBinding::create(card,neutral,roots());
    auto pose=binding->deform(neutral.vertices,neutral.indices,1);
    for(std::size_t i=0;i<original.size();++i)check(near(pose->vertices[i].position,original[i].position),"Neutral surface exactly reproduces cards");
    // Caller geometry mutation cannot change the private card snapshot.
    card->vertices[0].position={20,20,20};check(near(binding->mesh()->vertices[0].position,original[0].position),"Immutable card snapshot");
    auto animated=neutral.vertices;for(auto& v:animated)v.position=v.position+Vec3{2,3,4};
    auto moved=binding->deform(animated,neutral.indices,2);
    check(near(moved->vertices[0].position,original[0].position+Vec3{2,3,4}),"Beard roots follow jaw translation");
    check(near(pose->vertices[0].position,original[0].position)&&pose->revision==1&&moved->revision==2,"Published snapshot remains unchanged");
    // Rotation around X: +Y becomes +Z; +Z becomes -Y.
    for(std::size_t i=0;i<animated.size();++i) {auto p=neutral.vertices[i].position;animated[i].position={p.x,-p.z,p.y};}
    auto rotated=binding->deform(animated,neutral.indices,3);
    check(near(rotated->vertices[2].position,Vec3{.2f,-.01f,.6f}),"Root frame rotates entire card");
    check(near(rotated->vertices[0].normal,Vec3{0,-1,0}),"Card normals follow attachment rotation");
    check(near(rotated->vertices[0].tangent[0],1)&&near(rotated->vertices[0].tangent[3],1),"Tangent and handedness retained");
    auto stretched=neutral.vertices;stretched[1].position.x=2;
    auto stretch=binding->deform(stretched,neutral.indices,4);
    check(near(stretch->vertices[0].position,Vec3{.4f,.2f,.01f}),"Barycentric root follows facial stretch");
    check(near(stretch->vertices[1].position-stretch->vertices[0].position,Vec3{.2f,0,0}),"Shared root preserves hair card shape without stretching strands");
}
void validation() {
    auto neutral=surface();auto card=cards();auto bindings=roots();
    auto binding=HairCardBinding::create(card,neutral,bindings);
    auto good=binding->deform(neutral.vertices,neutral.indices,7);
    auto wrong=neutral.indices;std::swap(wrong[1],wrong[2]);rejects([&]{binding->deform(neutral.vertices,wrong,8);});
    auto malformed=neutral.vertices;malformed[1].position=malformed[0].position;rejects([&]{binding->deform(malformed,neutral.indices,8);});
    malformed=neutral.vertices;malformed[2].position.x=std::numeric_limits<float>::quiet_NaN();rejects([&]{binding->deform(malformed,neutral.indices,8);});
    rejects([&]{binding->deform(neutral.vertices,neutral.indices,0);});
    check(good->revision==7&&near(good->vertices[0].position,card->vertices[0].position),"Rejected output preserves published pose");
    bindings[0].triangle=1;rejects([&]{HairCardBinding::create(card,neutral,bindings);});
    bindings=roots();bindings[0].barycentric={-.1f,.5f,.6f};rejects([&]{HairCardBinding::create(card,neutral,bindings);});
    bindings=roots();bindings.pop_back();rejects([&]{HairCardBinding::create(card,neutral,bindings);});
    HairCardLimits limits;limits.maxRootOffset=.1f;rejects([&]{HairCardBinding::create(card,neutral,roots(),limits);});
    limits={};limits.maxCardVertices=2;rejects([&]{HairCardBinding::create(card,neutral,roots(),limits);});
    card->skin.resize(3);rejects([&]{HairCardBinding::create(card,neutral,roots());});card->skin.clear();
    neutral.indices[2]=3;rejects([&]{HairCardBinding::create(card,neutral,roots());});
}
void projection() {
    auto neutral=surface();auto card=cards();std::vector<Vec3> positions(3,{.2f,.2f,.005f});
    auto binding=HairCardBinding::project(card,neutral,positions);
    check(near(binding->roots()[0].barycentric,Vec3{.6f,.2f,.2f}),"Nearest triangle projection preserves authored root");
    auto pose=binding->deform(neutral.vertices,neutral.indices,1);
    check(near(pose->vertices[2].position,card->vertices[2].position),"Projected roots retain rest card shape");
    positions[0].z=1;rejects([&]{HairCardBinding::project(card,neutral,positions);});
    positions[0].z=.006f;positions[1].z=.007f;rejects([&]{HairCardBinding::project(card,neutral,positions,.02f,2);});
    positions.pop_back();rejects([&]{HairCardBinding::project(card,neutral,positions);});
    neutral.vertices[1]=neutral.vertices[0];positions.resize(3);rejects([&]{HairCardBinding::project(card,neutral,positions);});
}
void separateRegions() {
    auto neutral=surface();const auto first=neutral.vertices;
    for(auto v:first){v.position.z+=.1f;neutral.vertices.push_back(v);}neutral.indices={0,1,2,3,4,5};
    auto card=cards();auto bindings=roots();bindings[2].triangle=1;
    auto attachment=HairCardBinding::create(card,neutral,bindings);
    auto finalVertices=neutral.vertices;for(std::size_t i=3;i<6;++i)finalVertices[i].position.y+=.3f;
    auto pose=attachment->deform(finalVertices,neutral.indices,1);
    check(near(pose->vertices[0].position,card->vertices[0].position),"Stationary facial region retains its roots");
    check(near(pose->vertices[2].position,card->vertices[2].position+Vec3{0,.3f,0}),"Independent eyelid/brow region follows its own triangle");
}
}
int main() {try{deformation();validation();projection();separateRegions();std::cout<<"hair_cards tests passed\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
