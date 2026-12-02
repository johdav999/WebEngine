// Spectral construction adapted from Wicked Engine (MIT); cascade separation,
// folding foam and bounded wake stepping informed by Dagor (BSD-3-Clause).
// See third_party/ocean and docs/ocean-donor-provenance.md for exact provenance.
#include "engine/ocean.hpp"
#include <algorithm>
#include <complex>
#include <limits>
#include <utility>

namespace engine {
namespace {
using Complex=std::complex<double>;
constexpr double tau=6.283185307179586476925286766559;
bool range(double x,double a,double b){return std::isfinite(x)&&x>=a&&x<=b;}
struct Spectrum { std::vector<Complex> h0;std::vector<double> omega;float period=0; };
struct Cascade { std::vector<Vec3> displacement;std::vector<float> foam;float period=0; };
struct Random {
    std::uint32_t state;
    double unit(){state=1664525u*state+1013904223u;return (double(state)+.5)/4294967296.;}
    Complex gaussian(){const double r=std::sqrt(-2*std::log(unit())),a=tau*unit();return {r*std::cos(a),r*std::sin(a)};}
};
void fft(std::vector<Complex>& a){
    const auto n=a.size();
    for(std::size_t i=1,j=0;i<n;++i){std::size_t bit=n>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(a[i],a[j]);}
    for(std::size_t len=2;len<=n;len<<=1){const Complex step=std::polar(1.,tau/double(len));
        for(std::size_t i=0;i<n;i+=len){Complex w=1;for(std::size_t j=0;j<len/2;++j){const auto u=a[i+j],v=a[i+j+len/2]*w;a[i+j]=u+v;a[i+j+len/2]=u-v;w*=step;}}}
    for(auto& x:a)x/=double(n);
}
void fft2(std::vector<Complex>& field,unsigned n){
    std::vector<Complex> row(n);
    for(unsigned z=0;z<n;++z){for(unsigned x=0;x<n;++x)row[x]=field[z*n+x];fft(row);for(unsigned x=0;x<n;++x)field[z*n+x]=row[x];}
    for(unsigned x=0;x<n;++x){for(unsigned z=0;z<n;++z)row[z]=field[z*n+x];fft(row);for(unsigned z=0;z<n;++z)field[z*n+x]=row[z];}
}
int frequency(unsigned x,unsigned n){return x<=n/2?int(x):int(x)-int(n);}
unsigned wrap(int x,unsigned n){const int m=x%int(n);return unsigned(m<0?m+int(n):m);}
template<class T> T mix(T a,T b,float t){return a*(1-t)+b*t;}
template<class T> T periodic(const std::vector<T>& a,unsigned n,float period,Vec2 p){
    const double gx=std::fmod(double(p.x),period)/period*n,gz=std::fmod(double(p.y),period)/period*n;
    const int x=int(std::floor(gx)),z=int(std::floor(gz));const float tx=float(gx-x),tz=float(gz-z);
    return mix(mix(a[wrap(z,n)*n+wrap(x,n)],a[wrap(z,n)*n+wrap(x+1,n)],tx),
        mix(a[wrap(z+1,n)*n+wrap(x,n)],a[wrap(z+1,n)*n+wrap(x+1,n)],tx),tz);
}
float finiteField(const std::vector<float>& a,unsigned n,float extent,Vec2 p){
    const float gx=(p.x/extent+.5f)*(n-1),gz=(p.y/extent+.5f)*(n-1);
    if(gx<0||gz<0||gx>float(n-1)||gz>float(n-1))return 0;
    const unsigned x=std::min(unsigned(gx),n-2),z=std::min(unsigned(gz),n-2);const float tx=gx-x,tz=gz-z;
    return mix(mix(a[z*n+x],a[z*n+x+1],tx),mix(a[(z+1)*n+x],a[(z+1)*n+x+1],tx),tz);
}
bool sameSource(const WaterInteraction& a,const WaterInteraction& b){
    return a.position.x==b.position.x&&a.position.y==b.position.y&&a.position.z==b.position.z
        &&a.direction.x==b.direction.x&&a.direction.y==b.direction.y&&a.direction.z==b.direction.z
        &&a.startTime==b.startTime&&a.strength==b.strength&&a.radius==b.radius&&a.wavelength==b.wavelength
        &&a.speed==b.speed&&a.lifetime==b.lifetime&&a.wakeLength==b.wakeLength&&a.visibilityMask==b.visibilityMask;
}
// A local forcing footprint. Propagation is performed by the finite-difference
// wave field, not by re-evaluating a V-shaped surface in the shader.
float sourceForce(const WaterInteraction& source,Vec2 p,double time,std::uint32_t mask){
    const double age=time-source.startTime;
    if(age<0||age>source.lifetime||!(source.visibilityMask&mask)||std::abs(source.position.y)>source.radius)return 0;
    const float dx=p.x-source.position.x,dz=p.y-source.position.z;
    const float fade=float(1-age/source.lifetime),r=std::max(source.radius,.1f);
    float envelope=0,phase=0;
    if(source.wakeLength>0){
        const float length=std::hypot(source.direction.x,source.direction.z);if(length<1e-6f)return 0;
        const float along=-(dx*source.direction.x+dz*source.direction.z)/length;
        if(along<0||along>source.wakeLength)return 0;
        const float across=std::abs((-dx*source.direction.z+dz*source.direction.x)/length);
        const float arm=across-along*.354f; // Kelvin cusp half-angle, tan(19.47 degrees).
        envelope=std::exp(-arm*arm/(r*r))*std::pow(1-along/source.wakeLength,2.f);
        phase=float(tau)*arm/source.wavelength;
    }else{
        const float radius=std::hypot(dx,dz);envelope=std::exp(-radius*radius/(r*r))*float(std::exp(-age*12));
        phase=0;
    }
    return source.strength*fade*fade*envelope*std::cos(phase)*12.f;
}
}
struct OceanFrame::Data {
    OceanSettings settings;double seconds=0;std::uint64_t revision=0;
    OceanDiagnostics diagnostics;
    std::vector<Cascade> cascades;
    unsigned wakeResolution=0;
    std::vector<float> wakeHeight,wakeVelocity,wakeFoam;
};
struct OceanSimulation::State {
    OceanSettings settings;std::vector<Spectrum> spectra;
    std::shared_ptr<const OceanFrame> frame;
    std::vector<WaterInteraction> sources;std::uint32_t mask=0xffffffffu;
    std::uint64_t revision=0;
};
void OceanSettings::validate() const {
    if(resolution<16||resolution>128||(resolution&(resolution-1))||cascadeCount<1||cascadeCount>3
        ||!range(windSpeed,.1,50)||!range(amplitude,0,5)||!range(choppiness,0,2)
        ||!range(foamThreshold,0,2)||!range(foamGain,0,20)||!range(foamDecay,0,20)
        ||!range(loopPeriod,1,3600)||!range(wakeExtent,4,4096)||!range(wakeSpeed,.1,20)||!range(wakeDamping,0,20)
        ||!range(windDirection.x,-10000,10000)||!range(windDirection.y,-10000,10000)
        ||std::hypot(windDirection.x,windDirection.y)<1e-6f
        ||!range(current.x,-20,20)||!range(current.y,-20,20))throw std::invalid_argument("Invalid ocean settings");
    for(unsigned c=0;c<cascadeCount;++c){
        if(!range(periods[c],1,8192)||(c&&periods[c]>=periods[c-1])
            ||(c&&periods[c]<=2*periods[c-1]/resolution))throw std::invalid_argument("Ocean periods must decrease with nonempty frequency bands");
    }
}
OceanSimulation::OceanSimulation(const OceanSettings& settings){configure(settings);}
OceanSimulation::~OceanSimulation()=default;
OceanSimulation::OceanSimulation(OceanSimulation&&) noexcept=default;
OceanSimulation& OceanSimulation::operator=(OceanSimulation&&) noexcept=default;
void OceanSimulation::configure(const OceanSettings& settings){
    settings.validate();auto next=std::make_unique<State>();next->settings=settings;
    const unsigned n=settings.resolution;Random random{settings.seed};
    const double wl=std::hypot(settings.windDirection.x,settings.windDirection.y);
    const double wx=settings.windDirection.x/wl,wz=settings.windDirection.y/wl;
    const double largest=settings.windSpeed*settings.windSpeed/9.81,damping=largest/1000.;
    double variance=0;
    for(unsigned c=0;c<settings.cascadeCount;++c){
        Spectrum s;s.period=settings.periods[c];s.h0.resize(n*n);s.omega.resize(n*n);
        const double dk=tau/s.period,minK=c?tau/(2*settings.periods[c-1]/n):0,maxK=tau/(2*s.period/n);
        for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x){
            const auto index=z*n+x;const double kx=frequency(x,n)*dk,kz=frequency(z,n)*dk,k2=kx*kx+kz*kz,k=std::sqrt(k2);
            // Nyquist rows/columns cannot represent the odd displacement spectra.
            if(k<1e-9||k<minK||k>=maxK||x==n/2||z==n/2)continue;
            const double directional=kx*wx+kz*wz;
            double phillips=std::exp(-1/(largest*largest*k2))*directional*directional/(k2*k2*k2)*std::exp(-k2*damping*damping);
            if(directional<0)phillips*=.07;
            s.h0[index]=random.gaussian()*std::sqrt(phillips*dk*dk*.5);
            s.omega[index]=std::floor(std::sqrt(9.81*k)*settings.loopPeriod/tau)*tau/settings.loopPeriod;
            variance+=2*std::norm(s.h0[index]);
        }
        next->spectra.push_back(std::move(s));
    }
    const double factor=variance>1e-20?settings.amplitude/std::sqrt(variance)*n*n:0;
    for(auto& s:next->spectra)for(auto& h:s.h0)h*=factor;
    if(state_)next->revision=state_->revision;
    state_.swap(next);
}
const OceanSettings& OceanSimulation::settings() const{return state_->settings;}
std::shared_ptr<const OceanFrame> OceanSimulation::frame() const{return state_->frame;}
OceanFrame::OceanFrame(std::shared_ptr<const Data> d):data_(std::move(d)){}
double OceanFrame::time() const{return data_->seconds;}
std::uint64_t OceanFrame::revision() const{return data_->revision;}
const OceanSettings& OceanFrame::settings() const{return data_->settings;}
const OceanDiagnostics& OceanFrame::diagnostics() const{return data_->diagnostics;}
std::shared_ptr<const OceanFrame> OceanSimulation::update(double seconds,std::span<const WaterInteraction> sources,std::uint32_t mask){
    validateWaterTime(seconds);
    if(sources.size()>maxWaterInteractions)throw std::invalid_argument("At most 16 ocean interaction sources are supported");
    for(const auto& source:sources)source.validate();
    if(state_->frame&&seconds==state_->frame->time()&&mask==state_->mask&&sources.size()==state_->sources.size()
        &&std::equal(sources.begin(),sources.end(),state_->sources.begin(),sameSource))return state_->frame;
    auto inputCopy=std::vector<WaterInteraction>(sources.begin(),sources.end());
    auto out=std::make_shared<OceanFrame::Data>();out->settings=state_->settings;out->seconds=seconds;out->revision=state_->revision+1;
    const auto& settings=out->settings;const unsigned n=settings.resolution;
    const auto* old=state_->frame?state_->frame->data_.get():nullptr;
    const double elapsed=old?seconds-old->seconds:0;const bool retain=old&&elapsed>=0;
    const float dt=float(std::clamp(elapsed,0.,.25)),decay=float(std::exp(-settings.foamDecay*std::max(0.,elapsed)));
    std::vector<Complex> height(n*n),dx(n*n),dz(n*n);
    for(unsigned c=0;c<settings.cascadeCount;++c){
        const auto& spectrum=state_->spectra[c];const double dk=tau/spectrum.period;
        for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x){
            const auto i=z*n+x,j=((n-z)%n)*n+(n-x)%n;
            const auto phase=std::polar(1.,spectrum.omega[i]*std::remainder(seconds,double(settings.loopPeriod)));
            const auto h=spectrum.h0[i]*phase+std::conj(spectrum.h0[j])*std::conj(phase);
            const double kx=frequency(x,n)*dk,kz=frequency(z,n)*dk,k=std::hypot(kx,kz);
            height[i]=h;dx[i]=k>1e-9?Complex(0,-kx/k)*h:Complex{};dz[i]=k>1e-9?Complex(0,-kz/k)*h:Complex{};
        }
        fft2(height,n);fft2(dx,n);fft2(dz,n);
        out->diagnostics.wavelengthBands[c]={2*spectrum.period/n,c?2*settings.periods[c-1]/n:spectrum.period};
        out->diagnostics.fieldSamples+=n*n;
        Cascade cascade;cascade.period=spectrum.period;cascade.displacement.resize(n*n);cascade.foam.resize(n*n);
        for(unsigned i=0;i<n*n;++i){
            cascade.displacement[i]={float(dx[i].real())*settings.choppiness,float(height[i].real()),float(dz[i].real())*settings.choppiness};
            out->diagnostics.maxImaginaryResidual=std::max({out->diagnostics.maxImaginaryResidual,std::abs(height[i].imag()),std::abs(dx[i].imag()),std::abs(dz[i].imag())});
        }
        const float cell=spectrum.period/n;
        for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x){
            const unsigned i=z*n+x;
            const auto ddx=(cascade.displacement[z*n+(x+1)%n]-cascade.displacement[z*n+(x+n-1)%n])*(.5f/cell);
            const auto ddz=(cascade.displacement[((z+1)%n)*n+x]-cascade.displacement[((z+n-1)%n)*n+x])*(.5f/cell);
            const float jacobian=(1+ddx.x)*(1+ddz.z)-ddx.z*ddz.x;
            const float emission=std::max(0.f,1-jacobian-settings.foamThreshold)*settings.foamGain;
            float history=0;
            if(retain){const Vec2 p{float(x)*cell-settings.current.x*float(elapsed),float(z)*cell-settings.current.y*float(elapsed)};history=periodic(old->cascades[c].foam,n,cascade.period,p)*decay;}
            cascade.foam[i]=std::clamp(history+emission*dt,0.f,1.f);
        }
        out->cascades.push_back(std::move(cascade));
    }
    // Finite, nonperiodic wake field. The absorbing edge band avoids wrapping
    // a ship wake to an unrelated coast; callers choose the region explicitly.
    const unsigned wn=std::min(256u,n*2);out->wakeResolution=wn;
    const auto count=std::size_t(wn)*wn;out->wakeHeight.resize(count);out->wakeVelocity.resize(count);out->wakeFoam.resize(count);
    if(retain){
        for(unsigned z=0;z<wn;++z)for(unsigned x=0;x<wn;++x){
            const Vec2 p{(float(x)/(wn-1)-.5f)*settings.wakeExtent-settings.current.x*float(elapsed),
                (float(z)/(wn-1)-.5f)*settings.wakeExtent-settings.current.y*float(elapsed)};
            out->wakeFoam[z*wn+x]=finiteField(old->wakeFoam,wn,settings.wakeExtent,p)*decay;
        }
        if(elapsed<=.25){out->wakeHeight=old->wakeHeight;out->wakeVelocity=old->wakeVelocity;}
    }
    // Reject unschedulable work rather than violating the CFL stability bound.
    const float cell=settings.wakeExtent/(wn-1),stepLimit=std::min(.02f,.4f*cell/settings.wakeSpeed);
    const unsigned steps=unsigned(std::ceil(dt/stepLimit));
    if(steps>512)throw std::invalid_argument("Ocean wake time step exceeds the bounded integration budget");
    out->diagnostics.wakeSteps=steps;out->diagnostics.fieldSamples+=wn*wn;
    const float step=steps?dt/steps:0,c2=settings.wakeSpeed*settings.wakeSpeed/(cell*cell);
    std::vector<float> nextHeight(count),nextVelocity(count);
    for(unsigned iteration=0;iteration<steps;++iteration){
        const double sampleTime=seconds-dt+(iteration+1)*step;
        for(unsigned z=1;z+1<wn;++z)for(unsigned x=1;x+1<wn;++x){
            const unsigned i=z*wn+x;const float h=out->wakeHeight[i];
            const float lap=out->wakeHeight[i-1]+out->wakeHeight[i+1]+out->wakeHeight[i-wn]+out->wakeHeight[i+wn]-4*h;
            const Vec2 p{(float(x)/(wn-1)-.5f)*settings.wakeExtent,(float(z)/(wn-1)-.5f)*settings.wakeExtent};
            float force=0;for(const auto& source:sources)force+=sourceForce(source,p,sampleTime,mask);
            const float edge=float(std::min({x,z,wn-1-x,wn-1-z}));const float damping=settings.wakeDamping+std::max(0.f,6-edge)*1.5f;
            const float velocity=(out->wakeVelocity[i]+(c2*lap+force)*step)*std::exp(-damping*step);
            nextVelocity[i]=std::clamp(velocity,-20.f,20.f);nextHeight[i]=std::clamp(h+nextVelocity[i]*step,-4.f,4.f);
            const float turbulent=std::max(0.f,std::abs(velocity)*.25f-settings.foamThreshold)+std::abs(force)*.03f;
            out->wakeFoam[i]=std::clamp(out->wakeFoam[i]+turbulent*settings.foamGain*step,0.f,1.f);
        }
        out->wakeHeight.swap(nextHeight);out->wakeVelocity.swap(nextVelocity);
    }
    auto published=std::shared_ptr<const OceanFrame>(new OceanFrame(out));
    state_->sources.swap(inputCopy);state_->mask=mask;state_->revision=out->revision;state_->frame=published;
    return published;
}
OceanSample OceanFrame::sample(Vec2 p) const {
    if(!range(p.x,-1e6,1e6)||!range(p.y,-1e6,1e6))throw std::invalid_argument("Invalid ocean sample position");
    const auto& d=*data_;const auto n=d.settings.resolution;OceanSample result;Vec3 derivativeX{},derivativeZ{};
    float unfoamed=1;
    for(const auto& cascade:d.cascades){
        result.displacement=result.displacement+periodic(cascade.displacement,n,cascade.period,p);
        const float e=cascade.period/n*.5f;
        derivativeX=derivativeX+(periodic(cascade.displacement,n,cascade.period,{p.x+e,p.y})-periodic(cascade.displacement,n,cascade.period,{p.x-e,p.y}))*(.5f/e);
        derivativeZ=derivativeZ+(periodic(cascade.displacement,n,cascade.period,{p.x,p.y+e})-periodic(cascade.displacement,n,cascade.period,{p.x,p.y-e}))*(.5f/e);
        unfoamed*=1-periodic(cascade.foam,n,cascade.period,p);
    }
    const auto wn=d.wakeResolution;const float extent=d.settings.wakeExtent,e=extent/(wn-1);
    result.displacement.y+=finiteField(d.wakeHeight,wn,extent,p);
    derivativeX.y+=(finiteField(d.wakeHeight,wn,extent,{p.x+e,p.y})-finiteField(d.wakeHeight,wn,extent,{p.x-e,p.y}))*(.5f/e);
    derivativeZ.y+=(finiteField(d.wakeHeight,wn,extent,{p.x,p.y+e})-finiteField(d.wakeHeight,wn,extent,{p.x,p.y-e}))*(.5f/e);
    result.normal=normalized(cross(Vec3{0,0,1}+derivativeZ,Vec3{1,0,0}+derivativeX));
    if(result.normal.y<0)result.normal=result.normal*-1;
    if(dot(result.normal,result.normal)<.5f)result.normal={0,1,0};
    result.foam=std::clamp(1-unfoamed*(1-finiteField(d.wakeFoam,wn,extent,p)),0.f,1.f);
    return result;
}
std::optional<OceanSurfaceSample> OceanFrame::surfaceAt(Vec2 target) const {
    if(!range(target.x,-1e5,1e5)||!range(target.y,-1e5,1e5))throw std::invalid_argument("Invalid ocean surface query");
    Vec2 p=target;
    const auto residual=[&](Vec2 q){const auto s=sample(q);return Vec2{q.x+s.displacement.x-target.x,q.y+s.displacement.z-target.y};};
    for(int i=0;i<20;++i) {
        const auto r=residual(p);const float error=r.x*r.x+r.y*r.y;
        constexpr float e=.01f;
        const auto rx=residual({p.x+e,p.y}),rz=residual({p.x,p.y+e});
        const float a=(rx.x-r.x)/e,b=(rz.x-r.x)/e,c=(rx.y-r.y)/e,d=(rz.y-r.y)/e,det=a*d-b*c;
        // Nonpositive Jacobian is a folded surface, not a single-valued water height.
        if(!std::isfinite(det)||det<=1e-5f)return {};
        if(error<1e-6f) {const auto s=sample(p);return OceanSurfaceSample{{target.x,s.displacement.y,target.y},s.normal,p,s.foam};}
        const Vec2 delta{(d*r.x-b*r.y)/det,(-c*r.x+a*r.y)/det};
        bool improved=false;
        for(float scale=1;scale>=1.f/128;scale*=.5f) {
            const Vec2 q{p.x-delta.x*scale,p.y-delta.y*scale};
            if(!range(q.x,-2e5,2e5)||!range(q.y,-2e5,2e5))continue;
            const auto next=residual(q);
            if(next.x*next.x+next.y*next.y<error){p=q;improved=true;break;}
        }
        if(!improved)return {};
    }
    return {};
}
OceanSurface makeOceanSurface(const OceanFrame& frame,float size,std::uint32_t divisions,Vec2 origin){
    if(!range(size,.1,8192)||divisions<2||divisions>256||!range(origin.x,-1e5,1e5)||!range(origin.y,-1e5,1e5))throw std::invalid_argument("Invalid ocean surface grid");
    auto mesh=std::make_shared<Mesh>();auto foam=std::make_shared<Texture>();foam->name="Ocean foam";
    foam->width=foam->height=divisions+1;foam->wrapU=foam->wrapV=TextureWrap::Clamp;
    mesh->vertices.reserve(std::size_t(divisions+1)*(divisions+1));foam->pixels.reserve(std::size_t(divisions+1)*(divisions+1)*4);
    for(unsigned z=0;z<=divisions;++z)for(unsigned x=0;x<=divisions;++x){
        const Vec2 fraction{float(x)/divisions,float(z)/divisions},p{origin.x+(fraction.x-.5f)*size,origin.y+(fraction.y-.5f)*size};const auto sample=frame.sample(p);
        // The foam image includes both grid endpoints. Match each vertex to its
        // texel centre so bilinear filtering follows the same surface samples.
        const Vec2 uv{(float(x)+.5f)/foam->width,(float(z)+.5f)/foam->height};
        const auto tangent=normalized(Vec3{1,0,0}-sample.normal*sample.normal.x);
        mesh->vertices.push_back({Vec3{p.x,0,p.y}+sample.displacement,sample.normal,uv,{tangent.x,tangent.y,tangent.z,-1}});
        const auto value=std::uint8_t(std::lround(sample.foam*255));foam->pixels.insert(foam->pixels.end(),{value,value,value,255});
    }
    mesh->indices.reserve(std::size_t(divisions)*divisions*6);
    for(unsigned z=0;z<divisions;++z)for(unsigned x=0;x<divisions;++x){const auto a=z*(divisions+1)+x,b=a+1,c=a+divisions+1,d=c+1;mesh->indices.insert(mesh->indices.end(),{a,c,b,b,c,d});}
    return {mesh,foam};
}
} // namespace engine
