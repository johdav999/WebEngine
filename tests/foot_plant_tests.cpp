#include "engine/foot_plant.hpp"
#include <iostream>

using namespace engine;
namespace {
void check(bool ok,const char* why) { if(!ok) throw std::runtime_error(why); }
bool close(Vec3 a,Vec3 b) { const auto d=a-b;return dot(d,d)<1e-8f; }
}
int main() {
    try {
        FootPlant plant;
        FootSupport support;
        std::array<Vec3,2> sole{{{0,.02f,0},{0,.02f,.2f}}};
        std::array<SoleSurface,2> ground{{{{0,0,0}},{{0,0,.2f}}}};
        const auto initial=plant.advance(SoleContact::Heel,support,sole,ground);
        auto heel=plant.measure(0,support,transformPoint(initial,sole[0]),ground[0]);
        check(heel.plant && heel.drift<.0001f && heel.gap<.0001f,"Heel strike");
        const auto serial=heel.plant;
        sole[0].x+=.1f;sole[1].x+=.1f;
        const auto flat=plant.advance(SoleContact::Flat,support,sole,ground);
        const auto ball=plant.measure(1,support,transformPoint(flat,sole[1]),ground[1]);
        heel=plant.measure(0,support,transformPoint(flat,sole[0]),ground[0]);
        check(heel.plant==serial && ball.plant && close(heel.world,ground[0].point) &&
              close(ball.world,ground[1].point),"Flat contacts survived animated drift");
        // Carry the contacts by the platform's translation AND rotation.
        support.localToWorld=Transform{{2,.3f,-1},{0,pi*.5f,0},{1,1,1}}.matrix();
        for(auto& g:ground) g.point=transformPoint(support.localToWorld,g.point);
        const auto ride=plant.advance(SoleContact::Flat,support,sole,ground);
        heel=plant.measure(0,support,transformPoint(ride,sole[0]),ground[0]);
        check(heel.plant==serial && close(heel.world,ground[0].point) && close(heel.supportLocal,{}),"Moving support");
        auto drift=plant.measure(0,support,heel.world+Vec3{.03f,-.01f,0},ground[0]);
        check(std::abs(drift.drift-.03f)<1e-4f && std::abs(drift.gap+.01f)<1e-4f,"Rendered diagnostic");
        plant.advance(SoleContact::Ball,support,sole,ground);
        check(!plant.active(0) && plant.measure(1,support,ground[1].point,ground[1]).plant==ball.plant,"Toe-off");
        auto invalid=support;invalid.localToWorld.m[0]=10;
        bool rejected=false;
        try {plant.advance(SoleContact::Swing,invalid,sole,ground);} catch(const std::invalid_argument&) {rejected=true;}
        check(rejected && plant.active(1),"Invalid sample modified plant");
        ++support.id;
        plant.advance(SoleContact::Ball,support,sole,ground);
        check(plant.measure(1,support,ground[1].point,ground[1]).plant!=ball.plant,"Support replacement");
        plant.release();
        check(!plant.active(0)&&!plant.active(1),"Release");
        std::cout<<"Foot plant heel, flat, toe-off, moving support and measurement checks passed.\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
