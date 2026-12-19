ID3D12PipelineState* screenSpaceAoPipeline() {
    const std::array<UINT,2> key{sampleCount_,hdr_?1u:0u};
    if(auto it=screenSpaceAoPipelines_.find(key);it!=screenSpaceAoPipelines_.end()) return it->second.Get();
    auto pipeline=fullPipeline();
    pipeline.VS={d3d12_shaders::fullVS,sizeof(d3d12_shaders::fullVS)};
    pipeline.PS=sampleCount_>1
        ? D3D12_SHADER_BYTECODE{d3d12_shaders::screenSpaceAoMsPS,sizeof(d3d12_shaders::screenSpaceAoMsPS)}
        : D3D12_SHADER_BYTECODE{d3d12_shaders::screenSpaceAoPS,sizeof(d3d12_shaders::screenSpaceAoPS)};
    pipeline.SampleDesc.Count=sampleCount_;
    pipeline.RTVFormats[0]=colorFormat();
    auto& blend=pipeline.BlendState.RenderTarget[0];
    blend.BlendEnable=TRUE;
    blend.SrcBlend=D3D12_BLEND_ZERO;
    blend.DestBlend=D3D12_BLEND_SRC_COLOR;
    blend.SrcBlendAlpha=D3D12_BLEND_ZERO;
    blend.DestBlendAlpha=D3D12_BLEND_ONE;
    ComPtr<ID3D12PipelineState> result;
    checked(device_->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&result)),"Create ambient occlusion pipeline");
    return screenSpaceAoPipelines_.emplace(key,std::move(result)).first->second.Get();
}

void drawScreenSpaceAo(Frame& frame,D3D12_CPU_DESCRIPTOR_HANDLE target,
                       const ResolvedRenderView& resolved,const Mat4& projection,ProjectionMode mode,
                       const D3D12_RECT& rect,const D3D12_VIEWPORT& viewport) {
    auto* pipeline=screenSpaceAoPipeline();
    auto active=resolved;
    active.viewport={viewport.TopLeftX,viewport.TopLeftY,viewport.Width,viewport.Height};
    const auto parameters=prepareScreenSpaceAo(quality_.screenSpaceAmbientOcclusion,projection,mode,active);
    const auto first=reserveDescriptors(frame,4);
    for(UINT slot=0;slot<4;++slot) {
        const bool multisampled=slot>=2, isDepth=slot%2!=0;
        const bool useDepth=isDepth&&(multisampled==(sampleCount_>1));
        imageView(frame,first+slot,useDepth?depth_.Get():nullptr,
                  isDepth?DXGI_FORMAT_R32_FLOAT:colorFormat(),multisampled);
    }

    list_->OMSetRenderTargets(1,&target,FALSE,nullptr);
    transition(*list_.Get(),depth_.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    list_->SetGraphicsRootDescriptorTable(13,srvGpu(frame,first));
    list_->SetGraphicsRootConstantBufferView(14,upload(frame,&parameters,sizeof(parameters)));
    fullViewport();list_->RSSetScissorRects(1,&rect);
    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list_->SetPipelineState(pipeline);list_->DrawInstanced(3,1,0,0);
    transition(*list_.Get(),depth_.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    ++screenSpaceAmbientOcclusionPasses_;
}
