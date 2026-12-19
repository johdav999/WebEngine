#include "webgpu_renderer.hpp"
#include "shaders.hpp"
#include "hdr_shader.hpp"
#include "underwater_render.hpp"
#include "camera_lens_render.hpp"
#include "screen_space_ao.hpp"
#include <cstring>
#include <string_view>

namespace engine {
void WebGpuRenderer::drawScreenSpaceAo(wgpu::CommandEncoder& encoder,wgpu::TextureView target,
                                        const ResolvedRenderView& resolved,const Mat4& projection) {
    if(!screenSpaceAoPipeline_||screenSpaceAoSamples_!=sampleCount_||screenSpaceAoHdr_!=hdr_) {
        std::string source=screen_space_ao_shader;
        if(sampleCount_==4) {
            constexpr std::string_view original="texture_depth_2d";
            source.replace(source.find(original),original.size(),"texture_depth_multisampled_2d");
            constexpr std::string_view samples="const samples=1";
            source.replace(source.find(samples),samples.size(),"const samples=4");
        }
        wgpu::ShaderSourceWGSL wgsl{};wgsl.code=source.c_str();
        wgpu::ShaderModuleDescriptor shader{};shader.nextInChain=&wgsl;
        auto module=device_.CreateShaderModule(&shader);
        wgpu::BlendState blend{};
        blend.color.operation=blend.alpha.operation=wgpu::BlendOperation::Add;
        blend.color.srcFactor=wgpu::BlendFactor::Zero;
        blend.color.dstFactor=wgpu::BlendFactor::Src;
        blend.alpha.srcFactor=wgpu::BlendFactor::Zero;
        blend.alpha.dstFactor=wgpu::BlendFactor::One;
        wgpu::ColorTargetState color{};color.format=colorFormat();color.blend=&blend;
        wgpu::FragmentState fragment{};fragment.module=module;fragment.entryPoint="fragmentMain";
        fragment.targetCount=1;fragment.targets=&color;
        wgpu::RenderPipelineDescriptor pipeline{};
        pipeline.label="Opaque screen-space ambient occlusion";
        pipeline.vertex.module=module;pipeline.vertex.entryPoint="vertexMain";
        pipeline.fragment=&fragment;pipeline.multisample.count=sampleCount_;
        screenSpaceAoPipeline_=device_.CreateRenderPipeline(&pipeline);
        screenSpaceAoSamples_=sampleCount_;screenSpaceAoHdr_=hdr_;
        ++screenSpaceAoRevision_;
    }

    auto& buffer=activeView_->screenSpaceAoBuffer;
    if(!buffer) {
        wgpu::BufferDescriptor descriptor{};descriptor.label="Ambient occlusion view parameters";
        descriptor.size=sizeof(ScreenSpaceAoUniform);
        descriptor.usage=wgpu::BufferUsage::Uniform|wgpu::BufferUsage::CopyDst;
        buffer=device_.CreateBuffer(&descriptor);
    }
    const auto parameters=prepareScreenSpaceAo(quality_.screenSpaceAmbientOcclusion,projection,
                                                activeCamera_->projectionMode(),resolved);
    device_.GetQueue().WriteBuffer(buffer,0,&parameters,sizeof(parameters));
    ++counters_.uploadCalls;counters_.uploadBytes+=sizeof(parameters);
    ++counters_.frameUploadCalls;counters_.frameUploadBytes+=sizeof(parameters);

    auto& view=*activeView_;
    if(!view.screenSpaceAoBinding||view.screenSpaceAoBindingRevision_!=screenSpaceAoRevision_) {
        std::array<wgpu::BindGroupEntry,2> bindings{};
        bindings[0].binding=0;bindings[0].textureView=depthView_;
        bindings[1].binding=1;bindings[1].buffer=buffer;bindings[1].size=sizeof(parameters);
        wgpu::BindGroupDescriptor resources{};resources.layout=screenSpaceAoPipeline_.GetBindGroupLayout(0);
        resources.entryCount=bindings.size();resources.entries=bindings.data();
        view.screenSpaceAoBinding=device_.CreateBindGroup(&resources);
        view.screenSpaceAoBindingRevision_=screenSpaceAoRevision_;
    }

    wgpu::RenderPassColorAttachment color{};
    color.view=target;color.loadOp=wgpu::LoadOp::Load;color.storeOp=wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor render{};render.label="Opaque screen-space ambient occlusion";
    render.colorAttachmentCount=1;render.colorAttachments=&color;
    auto pass=encoder.BeginRenderPass(&render);
    pass.SetPipeline(screenSpaceAoPipeline_);pass.SetBindGroup(0,view.screenSpaceAoBinding);
    pass.SetScissorRect(resolved.x,resolved.y,resolved.width,resolved.height);pass.Draw(3);pass.End();
    ++counters_.screenSpaceAmbientOcclusionPasses;
    ++counters_.passes;++counters_.drawCalls;++counters_.triangles;
}

void WebGpuRenderer::createWaterPipelines() {
    wgpu::SamplerDescriptor sampler{};sampler.minFilter=sampler.magFilter=wgpu::FilterMode::Linear;
    waterSampler_=device_.CreateSampler(&sampler);
    for(unsigned mode=0;mode<2;++mode) {
        std::string source=water_capture_shader;
        if(mode) {
            auto replace=[&](const char* from,const char* to){auto p=source.find(from);source.replace(p,std::strlen(from),to);};
            replace("texture_2d<f32>","texture_multisampled_2d<f32>");
            replace("texture_depth_2d;","texture_depth_multisampled_2d;");replace("const samples=1;","const samples=4;");
        }
        wgpu::ShaderSourceWGSL code{};code.code=source.c_str();wgpu::ShaderModuleDescriptor shader{};shader.nextInChain=&code;
        auto module=device_.CreateShaderModule(&shader);
        std::array<wgpu::BindGroupLayoutEntry,2> entries{};
        for(unsigned i=0;i<2;++i) {
            entries[i].binding=i;entries[i].visibility=wgpu::ShaderStage::Fragment;
            entries[i].texture.viewDimension=wgpu::TextureViewDimension::e2D;entries[i].texture.multisampled=mode!=0;
            entries[i].texture.sampleType=i==0 ? (mode ? wgpu::TextureSampleType::UnfilterableFloat : wgpu::TextureSampleType::Float) : wgpu::TextureSampleType::Depth;
        }
        wgpu::BindGroupLayoutDescriptor binding{};binding.entryCount=entries.size();binding.entries=entries.data();captureLayouts_[mode]=device_.CreateBindGroupLayout(&binding);
        wgpu::PipelineLayoutDescriptor layout{};layout.bindGroupLayoutCount=1;layout.bindGroupLayouts=&captureLayouts_[mode];
        auto pipelineLayout=device_.CreatePipelineLayout(&layout);
        std::array<wgpu::ColorTargetState,2> targets{};targets[0].format=colorFormat();targets[1].format=wgpu::TextureFormat::R32Float;
        wgpu::FragmentState fragment{};fragment.module=module;fragment.entryPoint="captureMain";fragment.targetCount=2;fragment.targets=targets.data();
        wgpu::RenderPipelineDescriptor pipeline{};pipeline.label="Opaque water color/depth snapshot";pipeline.layout=pipelineLayout;
        pipeline.vertex.module=module;pipeline.vertex.entryPoint="vertexMain";pipeline.fragment=&fragment;
        capturePipelines_[mode]=device_.CreateRenderPipeline(&pipeline);
        if(!mode) {fragment.entryPoint="presentMain";fragment.targetCount=1;pipeline.label="Single-sample water compositor";waterPresentPipeline_=device_.CreateRenderPipeline(&pipeline);}
    }
}
void WebGpuRenderer::prepareWaterTargets(bool required) {
    const auto w=required ? width_ : 1u,h=required ? height_ : 1u;
    if(waterWidth_==w&&waterHeight_==h&&waterSamples_==sampleCount_&&waterCapture_==required) return;
    auto texture=[&](wgpu::TextureFormat format,const char* label) {
        wgpu::TextureDescriptor d{};d.label=label;d.size={w,h,1};d.format=format;
        d.usage=wgpu::TextureUsage::TextureBinding|wgpu::TextureUsage::RenderAttachment;return device_.CreateTexture(&d);
    };
    auto color=texture(colorFormat(),"Opaque scene color snapshot");auto depth=texture(wgpu::TextureFormat::R32Float,"Resolved opaque depth snapshot");
    wgpu::Texture sceneColor;
    if(required&&(sampleCount_==1||hdr_)) sceneColor=texture(colorFormat(),"Single-sample water scene target");
    if(sceneColor_) sceneColor_.Destroy();if(waterColor_) waterColor_.Destroy();if(waterDepth_) waterDepth_.Destroy();
    sceneColor_=sceneColor;waterColor_=color;waterDepth_=depth;
    sceneColorView_=sceneColor ? sceneColor.CreateView() : wgpu::TextureView{};
    waterColorView_=color.CreateView();waterDepthView_=depth.CreateView();
    waterWidth_=w;waterHeight_=h;waterSamples_=sampleCount_;waterCapture_=required;++waterTargetRevision_;
    captureBinding_=nullptr;
    if(required) {
        std::array<wgpu::BindGroupEntry,2> entries{};entries[0].binding=0;entries[0].textureView=sampleCount_>1 ? msaaColorView_ : sceneColorView_;
        entries[1].binding=1;entries[1].textureView=depthView_;
        wgpu::BindGroupDescriptor binding{};binding.layout=captureLayouts_[sampleCount_>1 ? 1 : 0];binding.entryCount=2;binding.entries=entries.data();captureBinding_=device_.CreateBindGroup(&binding);
    }
}
void WebGpuRenderer::captureWater(wgpu::CommandEncoder& encoder,int sampleSlot,std::uint32_t ordinal,SnapshotUse use) {
    std::array<wgpu::RenderPassColorAttachment,2> colors{};
    colors[0].view=waterColorView_;colors[1].view=waterDepthView_;colors[1].clearValue={1,0,0,1};
    for(auto& color:colors) {color.loadOp=wgpu::LoadOp::Clear;color.storeOp=wgpu::StoreOp::Store;}
    // Keep the World depth of earlier, disjoint lens viewports.
    colors[1].loadOp=wgpu::LoadOp::Load;
    wgpu::RenderPassDescriptor d{};
    d.label=use==SnapshotUse::ScreenReflection ? "Screen reflection opaque snapshot" : "Water opaque snapshot / depth resolve";
    d.colorAttachmentCount=2;d.colorAttachments=colors.data();
    wgpu::PassTimestampWrites times{};
    if(sampleSlot>=0) {
        auto& slot=timingSlots_[sampleSlot];
        std::uint32_t offset=14;
        switch(use) {
        case SnapshotUse::Water: slot.waterPasses[ordinal]=true;break;
        case SnapshotUse::Underwater: offset=20;slot.underwaterPasses[ordinal]=true;break;
        case SnapshotUse::ScreenReflection: offset=26;slot.screenReflectionPasses[ordinal]=true;break;
        }
        times.querySet=slot.queries;times.beginningOfPassWriteIndex=ordinal*timingQueriesPerView+offset;
        times.endOfPassWriteIndex=times.beginningOfPassWriteIndex+1;d.timestampWrites=&times;
    }
    auto pass=encoder.BeginRenderPass(&d);pass.SetPipeline(capturePipelines_[sampleCount_>1 ? 1 : 0]);pass.SetBindGroup(0,captureBinding_);
    const auto& view=resolvedViews_[ordinal];pass.SetScissorRect(view.x,view.y,view.width,view.height);pass.Draw(3);pass.End();
    ++counters_.passes;++counters_.drawCalls;++counters_.triangles;
}
void WebGpuRenderer::prepareReflectionTargets(bool required) {
    const auto w=required ? width_ : 1u,h=required ? height_ : 1u;
    if(reflectionWidth_==w&&reflectionHeight_==h) return;
    wgpu::TextureDescriptor d{};d.label="Planar reflection color";d.size={w,h,1};d.format=colorFormat();
    d.usage=wgpu::TextureUsage::TextureBinding|wgpu::TextureUsage::RenderAttachment;
    auto color=device_.CreateTexture(&d);d.label="Planar reflection depth";d.format=wgpu::TextureFormat::Depth24Plus;d.usage=wgpu::TextureUsage::RenderAttachment;
    auto depth=device_.CreateTexture(&d);
    if(reflectionColor_) reflectionColor_.Destroy();if(reflectionDepth_) reflectionDepth_.Destroy();
    reflectionColor_=color;reflectionDepth_=depth;reflectionColorView_=color.CreateView();reflectionDepthView_=depth.CreateView();
    reflectionWidth_=w;reflectionHeight_=h;++waterTargetRevision_;
}
void WebGpuRenderer::drawUnderwater(wgpu::CommandEncoder& encoder,wgpu::TextureView target,const UnderwaterView& water,int sampleSlot,std::uint32_t ordinal) {
    if(!underwaterLayout_) {
        std::array<wgpu::BindGroupLayoutEntry,3> entries{};
        for(unsigned i=0;i<2;++i) {entries[i].binding=i;entries[i].visibility=wgpu::ShaderStage::Fragment;
            entries[i].texture.viewDimension=wgpu::TextureViewDimension::e2D;entries[i].texture.sampleType=i ? wgpu::TextureSampleType::UnfilterableFloat : wgpu::TextureSampleType::Float;}
        entries[2].binding=2;entries[2].visibility=wgpu::ShaderStage::Fragment;entries[2].buffer.type=wgpu::BufferBindingType::Uniform;entries[2].buffer.minBindingSize=sizeof(UnderwaterUniform);
        wgpu::BindGroupLayoutDescriptor layout{};layout.entryCount=entries.size();layout.entries=entries.data();underwaterLayout_=device_.CreateBindGroupLayout(&layout);
    }
    if(!underwaterPipeline_||underwaterSamples_!=sampleCount_) {
        wgpu::ShaderSourceWGSL code{};const auto source=hdrShader(underwater_shader,hdr_);code.code=source.c_str();wgpu::ShaderModuleDescriptor module{};module.nextInChain=&code;auto shader=device_.CreateShaderModule(&module);
        wgpu::PipelineLayoutDescriptor layout{};layout.bindGroupLayoutCount=1;layout.bindGroupLayouts=&underwaterLayout_;auto pipelineLayout=device_.CreatePipelineLayout(&layout);
        wgpu::ColorTargetState color{};color.format=colorFormat();
        wgpu::FragmentState fragment{};fragment.module=shader;fragment.entryPoint="fragmentMain";fragment.targetCount=1;fragment.targets=&color;
        wgpu::RenderPipelineDescriptor pipeline{};pipeline.label="Depth-aware underwater fog and caustics";pipeline.layout=pipelineLayout;
        pipeline.vertex.module=shader;pipeline.vertex.entryPoint="vertexMain";pipeline.fragment=&fragment;pipeline.multisample.count=sampleCount_;
        underwaterPipeline_=device_.CreateRenderPipeline(&pipeline);underwaterSamples_=sampleCount_;
    }
    auto& view=*activeView_;
    if(!view.underwaterBuffer) {wgpu::BufferDescriptor d{};d.label="Underwater view parameters";d.size=sizeof(UnderwaterUniform);d.usage=wgpu::BufferUsage::Uniform|wgpu::BufferUsage::CopyDst;view.underwaterBuffer=device_.CreateBuffer(&d);}
    if(!view.underwaterBinding||view.underwaterRevision!=waterTargetRevision_) {
        std::array<wgpu::BindGroupEntry,3> entries{};entries[0].binding=0;entries[0].textureView=waterColorView_;
        entries[1].binding=1;entries[1].textureView=waterDepthView_;entries[2].binding=2;entries[2].buffer=view.underwaterBuffer;entries[2].size=sizeof(UnderwaterUniform);
        wgpu::BindGroupDescriptor d{};d.layout=underwaterLayout_;d.entryCount=entries.size();d.entries=entries.data();view.underwaterBinding=device_.CreateBindGroup(&d);view.underwaterRevision=waterTargetRevision_;
    }
    const auto& resolved=resolvedViews_[ordinal];const auto uniforms=prepareUnderwater(water,*activeCamera_,resolved.viewport,waterTime_);
    static_assert(sizeof(view.underwaterShadow)==sizeof(UnderwaterUniform));
    if(!view.underwaterValid||std::memcmp(&view.underwaterShadow,&uniforms,sizeof(uniforms))) {
        device_.GetQueue().WriteBuffer(view.underwaterBuffer,0,&uniforms,sizeof(uniforms));
        view.underwaterShadow=uniforms;view.underwaterValid=true;
        ++counters_.uploadCalls;counters_.uploadBytes+=sizeof(uniforms);++counters_.frameUploadCalls;counters_.frameUploadBytes+=sizeof(uniforms);
    }
    wgpu::RenderPassColorAttachment color{};color.view=target;color.loadOp=wgpu::LoadOp::Load;color.storeOp=wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor d{};d.label="Underwater fog / absorption";d.colorAttachmentCount=1;d.colorAttachments=&color;
    wgpu::PassTimestampWrites times{};if(sampleSlot>=0) {times.querySet=timingSlots_[sampleSlot].queries;times.beginningOfPassWriteIndex=ordinal*timingQueriesPerView+22;times.endOfPassWriteIndex=ordinal*timingQueriesPerView+23;d.timestampWrites=&times;}
    auto pass=encoder.BeginRenderPass(&d);pass.SetPipeline(underwaterPipeline_);pass.SetBindGroup(0,view.underwaterBinding);
    pass.SetScissorRect(resolved.x,resolved.y,resolved.width,resolved.height);pass.Draw(3);pass.End();
    ++counters_.passes;++counters_.drawCalls;++counters_.triangles;
}

void WebGpuRenderer::drawPost(wgpu::CommandEncoder& encoder,wgpu::TextureView target,double intervalMs) {
    if(!postLayout_) {
        std::array<wgpu::BindGroupLayoutEntry,6> e{};
        for(unsigned i=0;i<2;++i){e[i].binding=i;e[i].visibility=wgpu::ShaderStage::Fragment;e[i].texture.sampleType=wgpu::TextureSampleType::Float;e[i].texture.viewDimension=wgpu::TextureViewDimension::e2D;}
        e[2].binding=2;e[2].visibility=wgpu::ShaderStage::Fragment;e[2].sampler.type=wgpu::SamplerBindingType::Filtering;
        e[3].binding=3;e[3].visibility=wgpu::ShaderStage::Fragment;e[3].buffer.type=wgpu::BufferBindingType::Uniform;e[3].buffer.minBindingSize=sizeof(PostValues);
        e[4]=e[3];e[4].binding=4;e[4].buffer.minBindingSize=sizeof(LensUniform);
        e[5]=e[0];e[5].binding=5;e[5].texture.sampleType=wgpu::TextureSampleType::UnfilterableFloat;
        wgpu::BindGroupLayoutDescriptor d{};d.entryCount=e.size();d.entries=e.data();postLayout_=device_.CreateBindGroupLayout(&d);
        wgpu::BufferDescriptor b{};b.size=sizeof(PostValues);b.usage=wgpu::BufferUsage::Uniform|wgpu::BufferUsage::CopyDst;postBuffer_=device_.CreateBuffer(&b);
        b.size=sizeof(LensUniform);neutralLensBuffer_=device_.CreateBuffer(&b);
        wgpu::ShaderSourceWGSL code{};code.code=post_shader;wgpu::ShaderModuleDescriptor m{};m.nextInChain=&code;postShader_=device_.CreateShaderModule(&m);
        wgpu::PipelineLayoutDescriptor l{};l.bindGroupLayoutCount=1;l.bindGroupLayouts=&postLayout_;postPipelineLayout_=device_.CreatePipelineLayout(&l);
    }
    auto pipeline=[&](wgpu::RenderPipeline& cached,const char* entry,wgpu::TextureFormat format,unsigned lensMode=0) {
        if(cached)return cached;
        wgpu::ColorTargetState color{};color.format=format;
        wgpu::FragmentState fragment{};fragment.module=postShader_;fragment.entryPoint=entry;fragment.targetCount=1;fragment.targets=&color;
        const wgpu::ConstantEntry mode{nullptr,"cameraLensMode",double(lensMode)};
        if(lensMode){fragment.constantCount=1;fragment.constants=&mode;}
        wgpu::RenderPipelineDescriptor r{};r.label=entry;r.layout=postPipelineLayout_;r.vertex.module=postShader_;r.vertex.entryPoint="vertexMain";r.fragment=&fragment;
        cached=device_.CreateRenderPipeline(&r);return cached;
    };
    const auto hdrFormat=wgpu::TextureFormat::RGBA16Float;
    const auto w=std::max(1u,(width_+3)/4),h=std::max(1u,(height_+3)/4);
    if(postWidth_!=w||postHeight_!=h) {
        if(bloomTexture_)bloomTexture_.Destroy();
        wgpu::TextureDescriptor d{};d.size={w,h,1};d.format=wgpu::TextureFormat::RGBA16Float;d.usage=wgpu::TextureUsage::TextureBinding|wgpu::TextureUsage::RenderAttachment;
        bloomTexture_=device_.CreateTexture(&d);bloomView_=bloomTexture_.CreateView();postWidth_=w;postHeight_=h;
    }
    const auto& p=quality_.post;
    const auto postValues=[&](const PostProcessing& post,const ResolvedRenderView* view=nullptr) {
        const auto local=prepareLocalExposure(post,view);
        return PostValues{std::exp2(post.exposure),post.bloomStrength,post.bloomThreshold,float(post.autoExposure),
            post.saturation,post.contrast,float(post.toneMapper),post.exposureBlend(intervalMs,meterValid_),
            local.parameters[0],local.parameters[1],local.parameters[2],local.parameters[3],
            local.rect[0],local.rect[1],local.rect[2],local.rect[3]};
    };
    const auto values=postValues(p);
    const bool viewSettings=!scene_->postProcessVolumes().empty()||p.localExposure.strength>0;
    const bool bloom=anyPostBloom(*scene_,views_,resolvedViews_,p);
    if(values!=postValues_){device_.GetQueue().WriteBuffer(postBuffer_,0,values.data(),sizeof(values));postValues_=values;++counters_.uploadCalls;counters_.uploadBytes+=sizeof(values);}
    auto binding=[&](wgpu::TextureView bloomImage,wgpu::Buffer lens=nullptr,wgpu::Buffer settings=nullptr){std::array<wgpu::BindGroupEntry,6> e{};
        e[0].binding=0;e[0].textureView=sceneColorView_;e[1].binding=1;e[1].textureView=bloomImage;e[2].binding=2;e[2].sampler=waterSampler_;e[3].binding=3;e[3].buffer=settings?settings:postBuffer_;e[3].size=sizeof(PostValues);
        e[4].binding=4;e[4].buffer=lens?lens:neutralLensBuffer_;e[4].size=sizeof(LensUniform);e[5].binding=5;e[5].textureView=waterDepthView_;
        wgpu::BindGroupDescriptor d{};d.layout=postLayout_;d.entryCount=e.size();d.entries=e.data();return device_.CreateBindGroup(&d);};
    auto pass=[&](wgpu::TextureView view,wgpu::RenderPipeline pipeline,wgpu::BindGroup group,const ResolvedRenderView* scissor=nullptr){
        wgpu::RenderPassColorAttachment c{};c.view=view;c.loadOp=scissor?wgpu::LoadOp::Load:wgpu::LoadOp::Clear;c.storeOp=wgpu::StoreOp::Store;
        wgpu::RenderPassDescriptor d{};d.colorAttachmentCount=1;d.colorAttachments=&c;
        auto r=encoder.BeginRenderPass(&d);r.SetPipeline(pipeline);r.SetBindGroup(0,group);
        if(scissor)r.SetScissorRect(scissor->x,scissor->y,scissor->width,scissor->height);
        r.Draw(3);r.End();++counters_.passes;++counters_.drawCalls;++counters_.triangles;};
    auto metered=sceneColorView_;
    if(p.autoExposure) {
        if(!meterTextures_[0]) {
            wgpu::TextureDescriptor desc{};desc.size={1,1,1};desc.format=wgpu::TextureFormat::RGBA16Float;
            desc.usage=wgpu::TextureUsage::RenderAttachment|wgpu::TextureUsage::TextureBinding;
            for(unsigned i=0;i<2;++i){meterTextures_[i]=device_.CreateTexture(&desc);meterViews_[i]=meterTextures_[i].CreateView();}
        }
        const auto next=1u-meterIndex_;
        pass(meterViews_[next],pipeline(meterPipeline_,"meterMain",hdrFormat),binding(meterValid_?meterViews_[meterIndex_]:sceneColorView_));
        meterIndex_=next;metered=meterViews_[next];
    }
    meterValid_=p.autoExposure;
    if(bloom)pass(bloomView_,pipeline(bloomPipeline_,"extractMain",hdrFormat),binding(metered));
    pass(target,pipeline(postPipeline_,"compositeMain",format_),binding(bloom?bloomView_:metered));
    forLensViews(views_,resolvedViews_,waterTime_,[&](const auto& view,const LensUniform& lens) {
        auto& buffer=viewResources_[view.index]->lensBuffer;
        if(!buffer) {
            wgpu::BufferDescriptor d{};d.size=sizeof(lens);d.usage=wgpu::BufferUsage::Uniform|wgpu::BufferUsage::CopyDst;
            buffer=device_.CreateBuffer(&d);
        }
        device_.GetQueue().WriteBuffer(buffer,0,&lens,sizeof(lens));++counters_.uploadCalls;counters_.uploadBytes+=sizeof(lens);
        const unsigned mode=lens.options[2]>0?2:1;
        auto selected=lens.rect[2]>0?pipeline(lensPipelines_[mode-1],"compositeMain",format_,mode):postPipeline_;
        auto& settings=viewResources_[view.index]->postVolumeBuffer;
        if(viewSettings) {
            if(!settings) {
                wgpu::BufferDescriptor d{};d.size=sizeof(PostValues);d.usage=wgpu::BufferUsage::Uniform|wgpu::BufferUsage::CopyDst;
                settings=device_.CreateBuffer(&d);
            }
            const auto viewValues=postValues(cameraPostProcessing(*scene_,views_,view,p),&view);
            device_.GetQueue().WriteBuffer(settings,0,viewValues.data(),sizeof(viewValues));
            ++counters_.uploadCalls;counters_.uploadBytes+=sizeof(viewValues);
        }
        pass(target,selected,binding(bloom?bloomView_:metered,buffer,viewSettings?settings:nullptr),&view);
    },viewSettings);
    counters_.gpuTextureBytes+=std::uint64_t(w)*h*8;counters_.gpuBufferBytes+=sizeof(PostValues);
}
} // namespace engine
