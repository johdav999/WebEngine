// Private D3D12Graphics resource helpers. Included inside the implementation class.
D3D12_CPU_DESCRIPTOR_HANDLE srvCpu(Frame& frame,UINT slot) const {
    auto h=frame.descriptors->GetCPUDescriptorHandleForHeapStart();h.ptr+=std::size_t(slot)*srvStride_;return h;
}
D3D12_GPU_DESCRIPTOR_HANDLE srvGpu(Frame& frame,UINT slot) const {
    auto h=frame.descriptors->GetGPUDescriptorHandleForHeapStart();h.ptr+=std::size_t(slot)*srvStride_;return h;
}
UINT reserveDescriptors(Frame& frame,UINT count) {
    if(count>descriptorCount-frame.descriptorUsed)throw std::runtime_error("Direct D3D12 descriptor budget exceeded");
    const auto slot=frame.descriptorUsed;frame.descriptorUsed+=count;return slot;
}
template<class MipRanges>
void copyImageRange(Frame& frame,ID3D12Resource& image,const MipRanges& pixels,UINT first,bool initialFullUpload) {
    const auto desc=image.GetDesc();
    const auto count=UINT(pixels.size());
    if(!count||first+count>UINT(desc.MipLevels)*desc.DepthOrArraySize)
        throw std::invalid_argument("Invalid D3D12 image upload range");
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(count);UINT64 bytes=0;
    std::vector<UINT> rows(count);std::vector<UINT64> rowBytes(count);
    device_->GetCopyableFootprints(&desc,first,count,0,layouts.data(),rows.data(),rowBytes.data(),&bytes);
    if(bytes>256*1024*1024)throw std::runtime_error("Direct D3D12 image upload exceeds 256 MiB");
    auto staging=buffer(bytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    unsigned char* mapped=nullptr;D3D12_RANGE empty{};
    checked(staging->Map(0,&empty,reinterpret_cast<void**>(&mapped)),"Map image upload");
    for(UINT i=0;i<count;++i){
        const auto& layout=layouts[i];const std::size_t row=std::size_t(rowBytes[i]);
        if(pixels[i].size()!=row*rows[i]){staging->Unmap(0,nullptr);throw std::invalid_argument("Invalid image subresource size");}
        for(UINT y=0;y<rows[i];++y)
            std::memcpy(mapped+layout.Offset+std::size_t(y)*layout.Footprint.RowPitch,pixels[i].data()+y*row,row);
    }
    staging->Unmap(0,nullptr);
    frame.retained.push_back(staging);
    for(UINT i=0;i<count;++i){
        const auto subresource=first+i;
        if(!initialFullUpload) transition(*list_.Get(),&image,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST,subresource);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=staging.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;from.PlacedFootprint=layouts[i];
        to.pResource=&image;to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.SubresourceIndex=subresource;list_->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        if(!initialFullUpload) transition(*list_.Get(),&image,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,subresource);
    }
    if(initialFullUpload) transition(*list_.Get(),&image,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}
template<class ByteRange>
ComPtr<ID3D12Resource> uploadImage(Frame& frame,const D3D12_RESOURCE_DESC& desc,
                                  const std::vector<ByteRange>& pixels,UINT first=0) {
    if(pixels.size()+first!=UINT(desc.MipLevels)*desc.DepthOrArraySize)
        throw std::invalid_argument("Incomplete D3D12 image payload");
    auto properties=heap(D3D12_HEAP_TYPE_DEFAULT);
    ComPtr<ID3D12Resource> image;
    const auto state=first?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_COPY_DEST;
    checked(device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&image)),"Create image");
    copyImageRange(frame,*image.Get(),pixels,first,first==0);
    return image;
}
ComPtr<ID3D12Resource> allocateMaterialImage(Frame& frame,const Texture& source,GpuTexture& gpu,TextureSemantic semantic) {
    const auto base=gpu.mips.allocationFirst;
    const auto mips=textureUploadLevels(source,semantic,gpu.variant,gpu.generated);
    std::vector<std::span<const std::uint8_t>> pixels;
    pixels.reserve(mips.size()-gpu.mips.first);
    for(auto i=gpu.mips.first;i<gpu.mips.count;++i)pixels.push_back(mips[i].pixels);
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=std::max(1u,source.width>>base);
    desc.Height=std::max(1u,source.height>>base);
    desc.DepthOrArraySize=1;
    desc.MipLevels=UINT16(gpu.mips.count-base);
    desc.Format=gpu.compressed?DXGI_FORMAT_BC7_TYPELESS:DXGI_FORMAT_R8G8B8A8_TYPELESS;
    desc.SampleDesc.Count=1;
    return uploadImage(frame,desc,pixels,gpu.mips.first-base);
}
GpuTexture& prepareTexture(Frame& frame,const std::shared_ptr<const Texture>& source,
                           TextureSemantic semantic,bool rgbaOnly,bool streamed) {
    const TextureKey key{source.get(),semantic,rgbaOnly,streamed};
    auto found=textures_.find(key);
    if(found==textures_.end()){
        if(textures_.size()>=4096)throw std::runtime_error("Direct D3D12 texture cache budget exceeded");
        const CompressedTexture* compressed=nullptr;
        if(!rgbaOnly)for(const auto& variant:source->compressed){variant.validate(source->width,source->height);if(!compressed&&quality_.compressedTextures&&capabilities_.compressionBC&&variant.format==TextureCompression::BC7&&variant.semantic==semantic)compressed=&variant;}
        GpuTexture next;next.source=source;next.compressed=compressed!=nullptr;next.variant=compressed;
        next.mips.initialize(*source,streamed,next.compressed,quality_.textureMipResidency);
        const auto ceiling=streamed?quality_.textureMipResidency.maxResidentBytes:0;
        if(ceiling)materialTextureBudget_.admit(next.mips,*source,next.compressed,ceiling);
        next.format=compressed?(semantic==TextureSemantic::Color?DXGI_FORMAT_BC7_UNORM_SRGB:DXGI_FORMAT_BC7_UNORM):(semantic==TextureSemantic::Color?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM);
        next.bytes=next.mips.fullBytes;
        next.image=allocateMaterialImage(frame,*source,next,semantic);
        if(!next.mips.first) next.generated.clear();
        textureUploadBytes_+=next.mips.uploadedBytes;
        found=textures_.emplace(key,std::move(next)).first;
        if(ceiling)materialTextureBudget_.replace(0,found->second.mips.allocationBytes);
    }
    return found->second;
}
void writeTextureSrv(Frame& frame,UINT slot,const GpuTexture& gpu) {
    D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=gpu.format;
    view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    view.Texture2D.MostDetailedMip=gpu.mips.first-gpu.mips.allocationFirst;
    view.Texture2D.MipLevels=gpu.mips.count-gpu.mips.first;
    device_->CreateShaderResourceView(gpu.image.Get(),&view,srvCpu(frame,slot));
}
void promoteTextureMips(Frame& frame) {
    textureMipPromotions_={};
    if(!quality_.textureMipResidency.enabled) return;
    const auto ceiling=quality_.textureMipResidency.maxResidentBytes;
    if(ceiling&&materialTextureBudget_.pressure&&(!renderPreparation_||renderPreparation_->terminal())) {
        materialTextureBudget_.pressure=false;
        std::erase_if(textures_,[&](const auto& entry) {
            if(!std::get<3>(entry.first)||textureMipRequests_.contains(std::get<0>(entry.first)))return false;
            frame.retained.push_back(entry.second.image);
            materialTextureBudget_.replace(entry.second.mips.allocationBytes,0);
            return true;
        });
    }
    for(auto& [key,gpu]:textures_) {
        if(!gpu.mips.first) continue;
        const auto source=gpu.source.lock();
        if(!source||!textureMipRequests_.requestsFiner(*source,gpu.mips.first)) continue;
        const auto level=gpu.mips.first-1;
        auto next=gpu.mips;
        next.sizeTail(*source,gpu.compressed,level,ceiling!=0);
        const bool relocate=next.allocationFirst!=gpu.mips.allocationFirst;
        const auto bytes=relocate?next.uploadedBytes:textureMipBytes(*source,level,gpu.compressed);
        if(!textureMipPromotions_.allows(bytes,quality_.textureMipResidency)) continue;
        if(ceiling&&!materialTextureBudget_.fits(materialTextureBudget_.bytes-gpu.mips.allocationBytes+next.allocationBytes,ceiling))continue;
        if(relocate) {
            GpuTexture replacement;
            replacement.compressed=gpu.compressed;
            replacement.variant=gpu.variant;
            replacement.mips=next;
            auto image=allocateMaterialImage(frame,*source,replacement,std::get<1>(key));
            frame.retained.push_back(gpu.image);
            gpu.image=std::move(image);
            gpu.generated=std::move(replacement.generated);
        }else {
            const auto levels=textureUploadLevels(*source,std::get<1>(key),gpu.variant,gpu.generated);
            const std::array pixels{levels[level].pixels};
            copyImageRange(frame,*gpu.image.Get(),pixels,level-next.allocationFirst,false);
        }
        if(ceiling)materialTextureBudget_.replace(gpu.mips.allocationBytes,next.allocationBytes);
        gpu.mips=next;
        if(!gpu.mips.first) gpu.generated.clear();
        textureMipPromotions_.admit(bytes);
        textureUploadBytes_+=bytes;
    }
    textureMipRequests_.clear();
}
D3D12_GPU_DESCRIPTOR_HANDLE texture(Frame& frame,std::shared_ptr<const Texture> source,bool srgb,bool rgbaOnly=false) {
    if(!source) source=Texture::white();
    const auto semantic=srgb?TextureSemantic::Color:TextureSemantic::Data;
    const TextureKey key{source.get(),semantic,rgbaOnly,false};
    if(const auto it=frame.textureSlots.find(key);it!=frame.textureSlots.end()) return srvGpu(frame,it->second);
    const auto& gpu=prepareTexture(frame,source,semantic,rgbaOnly,false);
    const auto slot=reserveDescriptors(frame,1);
    writeTextureSrv(frame,slot,gpu);
    frame.textureSlots.emplace(key,slot);
    return srvGpu(frame,slot);
}
std::array<std::shared_ptr<const Texture>,9> drawTextures(const MeshDraw& draw) const {
    auto sources=materialTextures(draw.material);
    if(!draw.material.layers.enabled&&!draw.material.baseColorTexture&&draw.texture&&!(draw.material.shader==MaterialShader::Water&&draw.material.water.usesFoamTexture()))sources[0]=draw.texture;
    return sources;
}
D3D12_GPU_DESCRIPTOR_HANDLE materialBinding(Frame& frame,const MeshDraw& draw,const std::shared_ptr<SurfaceTarget>& surface,
                                             const std::array<std::shared_ptr<const Texture>,9>& sources) {
    std::array<const Texture*,9> identities{};
    for(UINT i=0;i<9;++i)identities[i]=sources[i].get();
    const MaterialKey key{identities,draw.material.layers.enabled,draw.material.shader==MaterialShader::Water&&draw.material.water.usesFoamTexture(),surface.get()};
    if(auto it=frame.materialSlots.find(key);it!=frame.materialSlots.end())return srvGpu(frame,it->second);
    const auto semantics=materialTextureSemantics(draw.material);
    if(quality_.desktopStaticUploadMiB) {
        for(UINT i=surface?1:0;i<sources.size();++i) {
            const auto& source=sources[i];
            const bool streamed=streamsMaterialTexture(*source,quality_.textureMipResidency);
            if(textures_.contains({source.get(),semantics[i],false,streamed}))continue;
            if(!admitStaticUpload(std::uint64_t(source->pixels.size())*4/3))return {};
            prepareTexture(frame,source,semantics[i],false,streamed);
        }
    }
    const auto first=reserveDescriptors(frame,9);
    for(UINT i=0;i<9;++i){
        if(i==0&&surface){
            imageView(frame,first,surface->color.Get(),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
            frame.retainedSurfaces.push_back(surface);
            continue;
        }
        const auto& source=sources[i];
        const bool streamed=streamsMaterialTexture(*source,quality_.textureMipResidency);
        const auto& gpu=prepareTexture(frame,source,semantics[i],false,streamed);
        writeTextureSrv(frame,first+i,gpu);
    }
    frame.materialSlots.emplace(key,first);return srvGpu(frame,first);
}
D3D12_GPU_DESCRIPTOR_HANDLE environmentBinding(Frame& frame) {
    static const auto fallback=Environment::studio();const auto source=scene_->environment?scene_->environment:fallback;
    const auto& zones=scene_->lightingZones();
    const auto zoneSources=lightingZoneSources(zones);
    const auto& probe=scene_->reflectionProbe();
    const auto reflectionSource=probe?probe->environment:std::shared_ptr<const Environment>{};
    if(environment_.source.lock()!=source||environment_.zoneSources!=zoneSources||environment_.reflectionSource!=reflectionSource){
        GpuEnvironment next;next.source=source;next.zoneSources=zoneSources;next.reflectionSource=reflectionSource;
        next.levels=UINT(source->specular.size());next.cubeCount=UINT(1+zones.size()+(reflectionSource?1:0));
        const bool packedRequired=!zones.empty()||bool(reflectionSource);
        const auto packed=packedRequired?packLightingEnvironments(*source,zones,reflectionSource.get()):LightingEnvironmentArray{};
        const auto& specular=packedRequired?packed.specular:source->specular;
        const auto& diffuse=packedRequired?packed.diffuse:source->diffuse;
        auto halfPixels=[](const std::array<float,4>* data,std::size_t count){
            std::vector<unsigned char> bytes(count*8);for(std::size_t i=0;i<count;++i)for(UINT c=0;c<4;++c){const auto h=floatToHalf(data[i][c]);std::memcpy(bytes.data()+i*8+c*2,&h,2);}return bytes;
        };
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.SampleDesc.Count=1;desc.DepthOrArraySize=UINT16(next.cubeCount*6);
        desc.Width=desc.Height=specular.front().size;desc.MipLevels=UINT16(next.levels);
        std::vector<std::vector<unsigned char>> pixels;
        for(UINT face=0;face<desc.DepthOrArraySize;++face)for(const auto& level:specular){const std::size_t count=std::size_t(level.size)*level.size;pixels.push_back(halfPixels(level.pixels.data()+face*count,count));}
        next.images[0]=uploadImage(frame,desc,pixels);
        desc.Width=desc.Height=diffuse.size;desc.MipLevels=1;pixels.clear();
        const auto count=std::size_t(diffuse.size)*diffuse.size;
        for(UINT face=0;face<desc.DepthOrArraySize;++face)pixels.push_back(halfPixels(diffuse.pixels.data()+face*count,count));
        next.images[1]=uploadImage(frame,desc,pixels);
        desc.Width=desc.Height=source->lutSize;desc.DepthOrArraySize=1;pixels={halfPixels(source->brdf.data(),source->brdf.size())};next.images[2]=uploadImage(frame,desc,pixels);
        for(auto& image:environment_.images)if(image)frame.retained.push_back(std::move(image));environment_=std::move(next);
    }
    const auto first=reserveDescriptors(frame,3);
    for(UINT i=0;i<3;++i){D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if(i<2){view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;view.TextureCubeArray.MipLevels=i==0?environment_.levels:1;view.TextureCubeArray.NumCubes=environment_.cubeCount;}
        else {view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Texture2D.MipLevels=1;}
        device_->CreateShaderResourceView(environment_.images[i].Get(),&view,srvCpu(frame,first+i));}
    return srvGpu(frame,first);
}
void prepareShadowTargets() {
    const bool cloudShadows=scene_&&std::any_of(views_.views().begin(),views_.views().end(),[&](const RenderView& view) {
        return !view.target&&view.camera&&view.camera->enabled&&
            prepareRenderClouds(scene_->sky(),*view.camera,quality_,view.skyEnabled,quality_.shadowResolution,shadowsEnabled_).sun[3]>0;
    });
    const UINT resolution=quality_.shadowResolution,layers=cloudShadows?5u:std::max(1u,quality_.maxShadowMaps);
    if(resolution==shadowResolution_&&layers==shadowLayers_)return;idle();
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=resolution;desc.DepthOrArraySize=UINT16(layers);desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    auto properties=heap(D3D12_HEAP_TYPE_DEFAULT);D3D12_CLEAR_VALUE clear{};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
    ComPtr<ID3D12Resource> next;checked(device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,&clear,IID_PPV_ARGS(&next)),"Create shadow array");
    shadowMaps_=std::move(next);shadowResolution_=resolution;shadowLayers_=layers;
    for(UINT i=0;i<layers;++i){D3D12_DEPTH_STENCIL_VIEW_DESC view{};view.Format=DXGI_FORMAT_D32_FLOAT;view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2DARRAY;view.Texture2DArray.FirstArraySlice=i;view.Texture2DArray.ArraySize=1;
        auto handle=dsv_->GetCPUDescriptorHandleForHeapStart();handle.ptr+=(i+1)*dsvStride_;device_->CreateDepthStencilView(shadowMaps_.Get(),&view,handle);}
}
D3D12_GPU_DESCRIPTOR_HANDLE shadowBinding(Frame& frame) {
    const auto slot=reserveDescriptors(frame,1);D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R32_FLOAT;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2DArray.MipLevels=1;view.Texture2DArray.ArraySize=shadowLayers_;
    device_->CreateShaderResourceView(shadowMaps_.Get(),&view,srvCpu(frame,slot));return srvGpu(frame,slot);
}
