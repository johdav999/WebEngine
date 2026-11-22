#include "engine/character_direction.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace engine;
namespace {
void check(bool passed,const char* message) {if(!passed) throw std::runtime_error(message);}
DirectionBindings bindings() {
    DirectionBindings result;
    result.marks={{"door",{0,0}},{"desk",{0,-2}}};
    result.motions={{"Walk",{1.,{0,.25f,1.f}}},{"Turn",{.5,{0,pi}}},{"Idle",{1.,{}}},
                    {"Talk",{1.,{}}},{"Receive",{.25,{}}},{"Signal",{.25,{}}}};
    return result;
}
constexpr auto score=R"(WEDIRECTION 1
start door desk 0
hold Idle Talk partner .2 .2
route walk desk 1 Walk
route turn Turn
route walk door 1 Walk
route turn Turn
cue accept finish wide Receive partner 0 Signal crew 0
cue ask cancel portrait Talk partner .2
)";
}
int main() {
    auto player=CharacterDirectionPlayer::load(score,bindings());
    player.advance(.25,false);
    check(std::abs(player.frame().position.y+.25f)<1e-5f,"walk did not follow its authored stride");
    player.trigger("accept");
    player.advance(.1,true);
    check(player.frame().mode==DirectionMode::Braking&&player.frame().clip=="Walk","interruption skipped braking");
    player.advance(.1,true);
    const auto stop=player.frame().position;
    check(player.frame().clip=="Receive"&&player.frame().focus=="partner","wrong initial cue");
    player.dismiss();
    player.advance(.25,false);
    check(player.frame().clip=="Signal"&&player.frame().focus=="crew","dismiss lost the handover");
    player.advance(.25,true,true,3.6);
    check(player.frame().clip=="Talk"&&std::abs(player.frame().time-.6)<1e-6,"speech clock mismatch");
    player.advance(.25,true);
    check(player.frame().clip=="Idle"&&player.frame().position.y==stop.y,"actor moved through hold");
    player.advance(.1,false);
    check(player.frame().mode==DirectionMode::Resuming&&player.frame().position.y<stop.y,"route failed to resume");
    for(int i=0;i<7;++i)player.advance(.1,false);
    check(player.frame().clip=="Turn"&&std::abs(player.frame().position.y+2.f)<1e-5,"actor missed its mark");
    player.trigger("ask");
    player.dismiss();
    check(!player.performing(),"interruptible cue survived dismissal");
    try { player.trigger("unknown"); throw std::logic_error("accepted unknown cue"); }
    catch(const std::invalid_argument&) {}
    try { CharacterDirectionPlayer::load(std::string(score)+"route walk missing 1 Walk",bindings());
          throw std::logic_error("accepted unresolved mark"); }
    catch(const std::invalid_argument&) {}
    std::cout<<"Character direction marks, branched gestures, braking, hold and resume passed.\n";
}
