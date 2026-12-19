#pragma once
#include "engine/render_quality.hpp"
#include "engine/render_view.hpp"
#include "engine/scene.hpp"
#include <map>
#include <tuple>

namespace engine {
// Owned by one renderer. Render surfaces never enter the window history.
class ScreenAaFrame {
public:
    struct MotionDraw {
        Mat4 viewProjection, model, previous;
        std::array<float,4> scaleAndJitter{};
    };
    struct SkinMotion {
        std::shared_ptr<const SkinPose> source;
        std::uint64_t revision=0;
        std::vector<BoneUniform> bones;
    };
private:
    struct ViewStamp {
        ComponentId camera;
        PixelViewport viewport;
        Mat4 transform;
        std::uint32_t mask;
    };
    std::vector<ViewStamp> previous_;
    ScreenAntiAliasing mode_=ScreenAntiAliasing::Off;
    unsigned phase_=0;
    bool valid_=false;
    struct ObjectStamp {
        std::weak_ptr<const Mesh> mesh;
        Mat4 model;
        std::shared_ptr<const SkinMotion> skin;
        std::uint32_t first=0,count=0;
    };
    using ObjectKey=std::tuple<std::uint64_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint64_t>;
    std::map<ObjectKey,ObjectStamp> oldObjects_,objects_;
    std::map<const SkinPose*,std::shared_ptr<const SkinMotion>> skins_;
    std::size_t paletteBytes_=0;
    Mat4 previousProjection_{};
    bool motionView_=false;
public:
    Vec2 jitter{};
    bool reuse=false;
    static constexpr std::size_t motionDrawBudget=32768;
    static constexpr std::size_t motionUploadBudget=32*1024*1024;
    void reset() {
        previous_.clear();oldObjects_.clear();objects_.clear();skins_.clear();
        valid_=motionView_=false;phase_=0;jitter={};reuse=false;
    }
    void begin(ScreenAntiAliasing mode,std::span<const RenderView> views,std::span<const ResolvedRenderView> resolved,
               bool integerViewport=false) {
        if(mode!=mode_) {reset();mode_=mode;}
        if(mode!=ScreenAntiAliasing::Taa && mode!=ScreenAntiAliasing::Taau) return;
        // Lens programs can fetch other scene pixels after the motion pass.
        const bool motionView=resolved.size()==1&&!views[resolved.front().index].camera->lens().active();
        reuse=valid_ && previous_.size()==resolved.size() && motionView_==motionView;
        motionView_=motionView;
        if(motionView_&&reuse)previousProjection_=previous_.front().transform;
        previous_.resize(resolved.size());
        for(std::size_t i=0;i<resolved.size();++i) {
            const auto& v=resolved[i];
            const auto* camera=views[v.index].camera;
            const float aspect=integerViewport?float(v.width)/v.height:v.viewport.width/v.viewport.height;
            const auto& vp=camera->viewProjection(aspect);
            const auto& p=previous_[i];
            if(reuse) {
                reuse=p.camera==camera->id() && p.mask==camera->visibilityMask() &&
                    p.viewport.x==v.viewport.x && p.viewport.y==v.viewport.y &&
                    p.viewport.width==v.viewport.width && p.viewport.height==v.viewport.height;
                // A sudden projection/pose change is a cut.
                for(unsigned j=0;j<16 && reuse;++j)
                    reuse=std::abs(vp.m[j]-p.transform.m[j]) < .25f;
            }
            previous_[i]={camera->id(),v.viewport,vp,camera->visibilityMask()};
        }
        if(!reuse) phase_=0;
        objects_.swap(oldObjects_);objects_.clear();skins_.clear();paletteBytes_=0;
        if(!reuse||!motionView_)oldObjects_.clear();
        // Eight centered Halton (2,3) samples. The mean of each axis is zero.
        constexpr std::array<Vec2,8> samples{{{.0546875f,-1.f/6},{-.1953125f,1.f/6},
            {.3046875f,-7.f/18},{-.3203125f,-1.f/18},{.1796875f,5.f/18},
            {-.0703125f,-5.f/18},{.4296875f,1.f/18},{-.3828125f,7.f/18}}};
        jitter=samples[phase_];phase_=(phase_+1)%samples.size();valid_=true;
    }
    bool motionView() const {return motionView_;}
    static bool motionDrawEligible(const MeshDraw& draw) {
        // The motion pass uses the same depth attachment as the opaque World pass.
        // Materials that offset geometry or composite other scene pixels use image correspondence.
        return draw.cameraVisible && draw.layer==RenderLayer::World && draw.component &&
            draw.blend==BlendMode::Opaque && (draw.material.alphaMode==AlphaMode::Opaque||
            draw.material.alphaMode==AlphaMode::Mask) && draw.material.shader!=MaterialShader::Water &&
            !draw.wind && !draw.bend && !draw.morphPose && !draw.mesh->clusterLod &&
            draw.material.advanced.windAmplitude==0 && !draw.material.advanced.usesSceneInputs();
    }
    static bool reactiveDrawEligible(const MeshDraw& draw) {
        return draw.cameraVisible&&draw.layer==RenderLayer::World&&draw.component&&draw.blend==BlendMode::Opaque&&
            draw.material.alphaMode==AlphaMode::Opaque&&!draw.skinPose&&!draw.wind&&!draw.bend&&!draw.mesh->clusterLod&&
            draw.material.advanced.windAmplitude==0&&
            (draw.material.shader==MaterialShader::Water?draw.material.water.spectralSurface:bool(draw.morphPose))&&
            !draw.material.advanced.usesSceneInputs();
    }
    std::pair<MotionDraw,std::shared_ptr<const SkinMotion>> motionDraw(
        const MeshDraw& draw,const Mat4& current,PixelViewport viewport,RenderExtent extent,bool glOrigin=false) {
        const ObjectKey key{draw.component.scene,draw.component.index,draw.component.generation,draw.part,draw.instanceKey};
        const auto previous=oldObjects_.find(key);
        std::shared_ptr<const SkinMotion> pose;
        if(draw.skinPose) {
            const auto [it,inserted]=skins_.try_emplace(draw.skinPose.get());
            if(inserted) {
                const auto bytes=draw.skinPose->bones.size()*sizeof(BoneUniform);
                if(bytes<=motionUploadBudget-paletteBytes_) {
                    if(previous!=oldObjects_.end() && previous->second.skin &&
                       previous->second.skin->source==draw.skinPose &&
                       previous->second.skin->revision==draw.skinPose->revision) {
                        it->second=previous->second.skin;
                    } else {
                        it->second=std::make_shared<SkinMotion>(SkinMotion{
                            draw.skinPose,draw.skinPose->revision,draw.skinPose->bones});
                    }
                    paletteBytes_+=bytes;
                }
            }
            pose=it->second;
        }
        const float vertical=glOrigin?1.f:-1.f;
        MotionDraw constants{current,draw.model,Mat4{},
            {.5f*viewport.width/extent.width,vertical*.5f*viewport.height/extent.height,
             jitter.x/extent.width,vertical*jitter.y/extent.height}};
        std::shared_ptr<const SkinMotion> oldPose;
        if(previous!=oldObjects_.end()) {
            const auto& stamp=previous->second;
            const bool sameRig=(!draw.skinPose&&!stamp.skin)||(draw.skinPose&&stamp.skin&&
                draw.skinPose==stamp.skin->source&&draw.skinPose->bones.size()==stamp.skin->bones.size());
            if(sameRig&&stamp.mesh.lock()==draw.mesh&&stamp.first==draw.firstIndex&&stamp.count==draw.indexCount) {
                constants.previous=previousProjection_*stamp.model;
                oldPose=stamp.skin;
            }
        }
        if(!draw.skinPose||pose)
            objects_.insert_or_assign(key,ObjectStamp{draw.mesh,draw.model,pose,draw.firstIndex,draw.indexCount});
        return {constants,std::move(oldPose)};
    }
    Mat4 projection(Mat4 matrix,float width,float height,bool surface=false) const {
        if(surface || (jitter.x==0 && jitter.y==0)) return matrix;
        for(unsigned col=0;col<4;++col) {
            matrix.m[4*col]+=matrix.m[4*col+3]*(2*jitter.x/width);
            matrix.m[4*col+1]+=matrix.m[4*col+3]*(2*jitter.y/height);
        }
        return matrix;
    }
    std::array<float,8> parameters(RenderExtent output,bool glOrigin=false,bool motion=false) const {
        return {1.f/output.width,1.f/output.height,float(mode_),reuse?1.f:0.f,
                jitter.x,glOrigin?jitter.y:-jitter.y,motion?1.f:0.f,0};
    }
};
}
