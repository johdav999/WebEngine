#pragma once

#include "engine/math.hpp"
#include <array>
#include <cstdint>

namespace engine::desktop_light_clusters {

inline constexpr unsigned columns=12, rows=8, slices=16, maxLights=64;
using Mask=std::array<std::uint32_t,2>;

struct Grid {
    std::array<Mask,columns*rows*slices> cells{};
    std::array<float,4> viewDepth;
    float nearPlane, farPlane, depthScale;
    bool perspective;

    Grid(const Mat4& view,float nearDistance,float farDistance,bool isPerspective)
        : viewDepth{-view.m[2],-view.m[6],-view.m[10],-view.m[14]},
          nearPlane(nearDistance),farPlane(farDistance),perspective(isPerspective) {
        const double span=perspective?std::log2(double(farPlane))-std::log2(double(nearPlane)):
                                     double(farPlane)-nearPlane;
        depthScale=float(slices/span);
    }

    bool valid() const { return std::isfinite(depthScale)&&depthScale>0; }

    unsigned depthSlice(double distance) const {
        const auto depth=std::clamp(distance,double(nearPlane),double(farPlane));
        const auto offset=perspective?std::log2(depth)-std::log2(double(nearPlane)):depth-nearPlane;
        return unsigned(std::clamp(offset*depthScale,0.,double(slices-1)));
    }

    // Conservative screen/depth bounds for a sphere in world units. The view
    // rows scale its extents even when the camera inherits a nonuniform scale.
    bool insert(unsigned light,Vec3 center,double radius,const Mat4& view,const Mat4& projection) {
        if(light>=maxLights) return false;
        const auto coordinate=[&](unsigned row){
            return double(view.m[row])*center.x+double(view.m[row+4])*center.y+
                   double(view.m[row+8])*center.z+view.m[row+12];
        };
        const auto extent=[&](unsigned row){
            return radius*std::hypot(double(view.m[row]),double(view.m[row+4]),double(view.m[row+8]));
        };
        const double depth=-coordinate(2), depthExtent=extent(2);
        const double firstDepth=std::max(double(nearPlane),depth-depthExtent);
        const double lastDepth=std::min(double(farPlane),depth+depthExtent);
        if(firstDepth>lastDepth) return false;

        const auto projectedBounds=[&](unsigned row) {
            const double middle=coordinate(row), half=extent(row), scale=projection.m[row*5];
            const double offset=perspective?-projection.m[8+row]:projection.m[12+row];
            const double close=perspective?firstDepth:1., distant=perspective?lastDepth:1.;
            const double low=(middle-half)*scale, high=(middle+half)*scale;
            return std::array{std::min(low/close,low/distant)+offset,std::max(high/close,high/distant)+offset};
        };
        const auto x=projectedBounds(0), y=projectedBounds(1);
        if(x[0]>1||x[1]<-1||y[0]>1||y[1]<-1) return false;
        const auto tile=[](double ndc,unsigned count){
            return unsigned(std::clamp((ndc+1)*.5*count,0.,double(count-1)));
        };
        const unsigned x0=tile(x[0],columns), x1=tile(x[1],columns);
        const unsigned y0=tile(-y[1],rows), y1=tile(-y[0],rows);
        const unsigned z0=depthSlice(firstDepth), z1=depthSlice(lastDepth);
        // A one-cell border covers CPU/GPU rounding at slice and tile boundaries.
        for(unsigned z=z0?z0-1:0;z<=std::min(z1+1,slices-1);++z)
            for(unsigned r=y0?y0-1:0;r<=std::min(y1+1,rows-1);++r)
                for(unsigned c=x0?x0-1:0;c<=std::min(x1+1,columns-1);++c)
                    cells[(z*rows+r)*columns+c][light/32]|=std::uint32_t(1)<<(light%32);
        return true;
    }
};

} // namespace engine::desktop_light_clusters
