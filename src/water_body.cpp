#include "engine/water_body.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace engine {
namespace {
bool range(float n,float lo,float hi) {return std::isfinite(n)&&n>=lo&&n<=hi;}
bool bounded(Vec2 p,float bound) {return range(p.x,-bound,bound)&&range(p.y,-bound,bound);}
void validateQuery(Vec2 point,double seconds) {
    validateWaterTime(seconds);
    if(!bounded(point,1e6f))throw std::invalid_argument("Invalid water body query");
}
float signedDistance(const std::array<float,4>& p,Vec2 point) {return p[0]*point.x+p[1]*point.y+p[2];}
using Polygon=std::vector<Vec2>;
Polygon clip(const Polygon& polygon,const std::array<float,4>& plane,bool inside=true) {
    Polygon output;
    if(polygon.empty())return output;
    output.reserve(polygon.size()+1);
    auto distance=[&](Vec2 p){return signedDistance(plane,p)*(inside?1.f:-1.f);};
    auto a=polygon.back();auto da=distance(a);
    for(auto b:polygon) {
        const auto db=distance(b);
        if((da<0)!=(db<0)) {
            const auto t=da/(da-db);
            output.push_back({std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)});
        }
        if(db>=0)output.push_back(b);
        a=b;da=db;
    }
    return output;
}
bool intersects(Vec2 low,Vec2 high,Vec2 a,Vec2 b) {
    return low.x<=b.x&&a.x<=high.x&&low.y<=b.y&&a.y<=high.y;
}
std::vector<float> gridAxis(float low,float high,float focus,const WaterBodyDetail& detail) {
    const auto anchor=std::clamp(std::floor(focus/detail.nearSpacing)*detail.nearSpacing,low,high);
    std::vector<float> coords{low,anchor,high};
    for(float side:{-1.f,1.f}) {
        float current=anchor;
        const auto limit=side<0?low:high;
        while(std::abs(current-limit)>1e-5f) {
            const auto distance=std::abs(current-anchor);
            const auto exponent=std::floor(std::log2(std::max(1.f,distance/detail.nearRadius)));
            const auto spacing=std::min(detail.farSpacing,std::ldexp(detail.nearSpacing,int(exponent)));
            current=side<0?std::max(limit,current-spacing):std::min(limit,current+spacing);
            if(current!=limit)coords.push_back(current);
            if(coords.size()>257)throw std::invalid_argument("Water body grid axis exceeds 257 samples");
        }
    }
    std::sort(coords.begin(),coords.end());
    coords.erase(std::unique(coords.begin(),coords.end()),coords.end());
    return coords;
}
}

WaterBodyField WaterBodyField::create(std::span<const WaterBodyProfile> profiles,float meanElevation) {
    if(profiles.empty()||profiles.size()>16||!range(meanElevation,-1e5f,1e5f))
        throw std::invalid_argument("Invalid water body field");
    WaterBodyField field;
    field.elevation_=meanElevation;
    field.minimum_={1e6f,1e6f};field.maximum_={-1e6f,-1e6f};
    for(const auto& profile:profiles) {
        profile.region.validate();
        if(!bounded(profile.flow,100)||!range(profile.blendDistance,.01f,10000)||
           !range(profile.waveAmplitude,0,10)||!range(profile.wavelength,.1f,1000)||!range(profile.foamStrength,0,1))
            throw std::invalid_argument("Invalid water body profile");
        Vec2 low{1e6f,1e6f},high{-1e6f,-1e6f};
        std::vector<std::array<float,4>> planes;
        for(std::size_t edge=0;edge<profile.region.outline.size();++edge) {
            const auto p=profile.region.outline[edge];
            low={std::min(low.x,p.x),std::min(low.y,p.y)};
            high={std::max(high.x,p.x),std::max(high.y,p.y)};
            planes.push_back(profile.region.plane(edge));
        }
        field.minimum_={std::min(field.minimum_.x,low.x),std::min(field.minimum_.y,low.y)};
        field.maximum_={std::max(field.maximum_.x,high.x),std::max(field.maximum_.y,high.y)};
        field.bodies_.push_back({profile,low,high,std::move(planes)});
    }
    if(field.maximum_.x-field.minimum_.x>10000||field.maximum_.y-field.minimum_.y>10000)
        throw std::invalid_argument("Water body bounds exceed 10000 metres");
    return field;
}

std::optional<WaterBodySample> WaterBodyField::evaluate(Vec2 p,double seconds,const OceanFrame* spectrum) const {
    WaterBodySample sample;sample.height=elevation_;
    float total=0,amplitude=0,wavelength=0,foam=0,edge=0;
    for(const auto& body:bodies_) {
        if(!intersects(body.minimum,body.maximum,p,p))continue;
        auto distance=std::numeric_limits<float>::max();
        for(const auto& plane:body.planes)distance=std::min(distance,signedDistance(plane,p));
        if(distance< -1e-4f)continue;
        const auto weight=std::clamp(distance/body.profile.blendDistance,1e-5f,1.f);
        const auto shallow=std::max(0.f,distance);
        sample.depth+=std::min(-body.profile.region.bottom,shallow)*weight;
        edge=std::max(edge,shallow);
        total+=weight;
        sample.flow.x+=body.profile.flow.x*weight;sample.flow.y+=body.profile.flow.y*weight;
        amplitude+=body.profile.waveAmplitude*weight;wavelength+=body.profile.wavelength*weight;foam+=body.profile.foamStrength*weight;
    }
    if(!total)return std::nullopt;
    sample.depth/=total;sample.flow.x/=total;sample.flow.y/=total;
    amplitude/=total;wavelength/=total;foam/=total;
    const auto attenuation=std::clamp(sample.depth/wavelength,0.f,1.f);
    const auto speed=std::hypot(sample.flow.x,sample.flow.y);
    const auto ax=speed>1e-5f?sample.flow.x/speed:.8f,az=speed>1e-5f?sample.flow.y/speed:.6f;
    const auto frequency=2*pi/wavelength;
    const double phase=frequency*(double(p.x)*ax+double(p.y)*az-seconds*(.7+speed));
    const auto slope=attenuation*amplitude*frequency*float(std::cos(phase));
    sample.height+=attenuation*amplitude*float(std::sin(phase));
    Vec3 normal{-slope*ax,1,-slope*az};
    const double pattern=.9*(p.x-seconds*sample.flow.x)+1.2*(p.y-seconds*sample.flow.y);
    sample.foam=foam*std::clamp(1-edge/1.5f,0.f,1.f)*float(.5+.5*std::sin(pattern));
    if(spectrum) {
        const auto ocean=spectrum->sample(p);
        const auto influence=attenuation*std::clamp(amplitude/.4f,0.f,1.f);
        sample.height+=ocean.displacement.y*influence;
        normal.x+=ocean.normal.x*influence;normal.z+=ocean.normal.z*influence;
        sample.foam=std::min(1.f,sample.foam+ocean.foam*influence);
    }
    sample.normal=normalized(normal);
    return sample;
}

std::optional<WaterBodySample> WaterBodyField::sample(Vec2 p,double seconds,const OceanFrame* spectrum) const {
    validateQuery(p,seconds);
    return evaluate(p,seconds,spectrum);
}

OceanSurface WaterBodyField::buildSurface(Vec2 focus,double seconds,const WaterBodyDetail& detail,const OceanFrame* spectrum) const {
    validateQuery(focus,seconds);
    if(!range(detail.nearSpacing,.05f,100)||!range(detail.farSpacing,detail.nearSpacing,500)||
       !range(detail.nearRadius,detail.nearSpacing,1000)||detail.foamResolution<2||detail.foamResolution>256)
        throw std::invalid_argument("Invalid water body detail settings");
    const auto xs=gridAxis(minimum_.x,maximum_.x,focus.x,detail);
    const auto zs=gridAxis(minimum_.y,maximum_.y,focus.y,detail);
    const auto dx=maximum_.x-minimum_.x,dz=maximum_.y-minimum_.y;
    auto mesh=std::make_shared<Mesh>();
    auto addTriangle=[&](Vec2 low,Vec2 high,const Polygon& triangle) {
        std::array<WaterBodySample,3> corners;
        for(std::size_t i=0;i<corners.size();++i)
            corners[i]=evaluate(triangle[i],seconds,spectrum).value_or(WaterBodySample{.height=elevation_});
        // All clipped pieces in this grid triangle share one interpolated
        // surface. A cut vertex on a shared edge evaluates the same line
        // as the adjacent triangle even if their clipping topology differs.
        const auto origin=triangle.front(),endU=triangle[1],endV=triangle[2];
        const auto denominator=(endU.x-origin.x)*(endV.y-origin.y)-(endU.y-origin.y)*(endV.x-origin.x);
        auto append=[&](const Polygon& piece) {
            for(std::size_t i=1;i+1<piece.size();++i) {
                const auto a=piece[0],b=piece[i],c=piece[i+1];
                if((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)>=-1e-9f)continue;
                if(mesh->vertices.size()>600000-3)throw std::invalid_argument("Water body geometry budget exceeded");
                for(auto p:{a,b,c}) {
                    const auto u=((p.x-origin.x)*(endV.y-origin.y)-(p.y-origin.y)*(endV.x-origin.x))/denominator;
                    const auto v=((endU.x-origin.x)*(p.y-origin.y)-(endU.y-origin.y)*(p.x-origin.x))/denominator;
                    const auto w=1-u-v;
                    const auto y=corners[0].height*w+corners[1].height*u+corners[2].height*v;
                    const auto n=normalized(corners[0].normal*w+corners[1].normal*u+corners[2].normal*v);
                    const auto tangent=normalized(Vec3{n.y,-n.x,0});
                    mesh->indices.push_back(std::uint32_t(mesh->vertices.size()));
                    mesh->vertices.push_back({{p.x,y,p.y},n,
                        {(p.x-minimum_.x)/dx,(p.y-minimum_.y)/dz},{tangent.x,tangent.y,tangent.z,-1}});
                }
            }
        };
        std::vector<const Body*> earlier;
        for(const auto& body:bodies_) {
            if(!intersects(low,high,body.minimum,body.maximum))continue;
            auto candidate=triangle;
            for(const auto& plane:body.planes)candidate=clip(candidate,plane);
            std::vector<Polygon> pieces;
            if(candidate.size()>=3)pieces.push_back(std::move(candidate));
            for(const auto* previous:earlier) {
                std::vector<Polygon> outside;
                for(auto& piece:pieces) {
                    for(const auto& plane:previous->planes) {
                        auto out=clip(piece,plane,false);
                        if(out.size()>=3)outside.push_back(std::move(out));
                        piece=clip(piece,plane);
                        if(piece.size()<3)break;
                    }
                }
                pieces=std::move(outside);
                if(pieces.size()>64)throw std::invalid_argument("Overlapping water bodies exceed the local clipping budget");
            }
            for(const auto& piece:pieces)append(piece);
            earlier.push_back(&body);
        }
    };
    for(std::size_t z=1;z<zs.size();++z)for(std::size_t x=1;x<xs.size();++x) {
        const Vec2 a{xs[x-1],zs[z-1]},b{xs[x],zs[z-1]},c{xs[x-1],zs[z]},d{xs[x],zs[z]};
        addTriangle(a,d,{a,c,b});addTriangle(a,d,{b,c,d});
    }
    auto foam=std::make_shared<Texture>();
    foam->name="Water body foam";foam->width=foam->height=detail.foamResolution;
    foam->wrapU=foam->wrapV=TextureWrap::Clamp;
    foam->pixels.resize(std::size_t(foam->width)*foam->height*4);
    for(std::uint32_t z=0;z<foam->height;++z)for(std::uint32_t x=0;x<foam->width;++x) {
        const Vec2 p{minimum_.x+dx*(float(x)+.5f)/foam->width,minimum_.y+dz*(float(z)+.5f)/foam->height};
        const auto sample=evaluate(p,seconds,spectrum);
        const auto i=(std::size_t(z)*foam->width+x)*4;
        foam->pixels[i]=sample?std::uint8_t(std::lround(255*sample->foam)):0;
        foam->pixels[i+3]=255;
    }
    return {std::move(mesh),std::move(foam)};
}
}
