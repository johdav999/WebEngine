// The renderer owns one GPU target per registered surface. Each frame context
// retains the targets referenced by its RTVs and shader-visible descriptors.
bool ensureSurfaceDepth(SurfaceTarget& target,const RenderSurface& source) {
    if(target.depth)return true;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=source.width();
    desc.Height=source.height();
    desc.DepthOrArraySize=desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_D32_FLOAT;
    desc.SampleDesc.Count=1;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL|D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    const auto properties=heap(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_CLEAR_VALUE clear{};
    clear.Format=desc.Format;
    clear.DepthStencil.Depth=1;
    ComPtr<ID3D12Resource> depth;
    auto result=device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth));
    if(result==E_OUTOFMEMORY)return false;
    checked(result,"Create render surface depth");

    D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
    descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    descriptors.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> dsv;
    result=device_->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&dsv));
    if(result==E_OUTOFMEMORY)return false;
    checked(result,"Create render surface DSV heap");
    device_->CreateDepthStencilView(depth.Get(),nullptr,dsv->GetCPUDescriptorHandleForHeapStart());
    target.depth=std::move(depth);
    target.dsv=std::move(dsv);
    return true;
}

std::shared_ptr<SurfaceTarget> ensureSurfaceTarget(const RenderSurfaceHandle& source,bool needsDepth=true) {
    if(auto it=surfaceTargets_.find(source.get());it!=surfaceTargets_.end()) {
        if(needsDepth&&!ensureSurfaceDepth(*it->second,*source))return {};
        return it->second;
    }
    auto next=std::make_shared<SurfaceTarget>();
    next->source=source;

    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=source->width();
    desc.Height=source->height();
    desc.DepthOrArraySize=desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;
    desc.SampleDesc.Count=1;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    const auto properties=heap(D3D12_HEAP_TYPE_DEFAULT);
    auto result=device_->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&next->color));
    if(result==E_OUTOFMEMORY)return {};
    checked(result,"Create render surface color");

    D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
    descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    descriptors.NumDescriptors=1;
    result=device_->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&next->rtv));
    if(result==E_OUTOFMEMORY)return {};
    checked(result,"Create render surface RTV heap");

    // Camera and GUI shaders write SDR into the UNORM RTV. The sampled view decodes it.
    D3D12_RENDER_TARGET_VIEW_DESC colorView{};
    colorView.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    colorView.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
    device_->CreateRenderTargetView(next->color.Get(),&colorView,next->rtv->GetCPUDescriptorHandleForHeapStart());
    if(needsDepth&&!ensureSurfaceDepth(*next,*source))return {};
    return surfaceTargets_.emplace(source.get(),std::move(next)).first->second;
}

std::shared_ptr<SurfaceTarget> sampledSurface(const Material& material,bool shadow) const {
    if(surfacePass_||shadow||reflectionPass_||!material.baseColorSurface)return {};
    const auto it=surfaceTargets_.find(material.baseColorSurface.get());
    if(it==surfaceTargets_.end())return {};
    const auto& target=it->second;
    if(target->captured||std::find(recordedSurfaces_.begin(),recordedSurfaces_.end(),target.get())!=recordedSurfaces_.end())
        return target;
    return {};
}
