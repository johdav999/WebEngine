// The prototype is private to the direct renderer. A device replacement
// recreates the factory, PSO, immutable weights and feature-query result.
void initializeNeuralRuntime() {
    const auto* request=SDL_getenv("WEBENGINE_D3D12_TAAU");
    neuralRequest_=request?request:"";
    if(neuralRequest_!="linalg"&&neuralRequest_!="auto")return;
    auto query=reinterpret_cast<PFN_D3D12_GET_INTERFACE>(
        GetProcAddress(GetModuleHandleW(L"d3d12.dll"),"D3D12GetInterface"));
    ComPtr<ID3D12SDKConfiguration1> configuration;
    if(query&&SUCCEEDED(query(CLSID_D3D12SDKConfiguration,IID_PPV_ARGS(&configuration))))
        configuration->CreateDeviceFactory(D3D12_SDK_VERSION,".\\D3D12\\",IID_PPV_ARGS(&neuralFactory_));
}

bool supportsNeuralOperation() {
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_10};
    if(FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&model,sizeof(model)))||
       model.HighestShaderModel<D3D_SHADER_MODEL_6_10) {
        neuralStatus_="fallback-shader-model";return false;
    }
    D3D12_FEATURE_DATA_LINEAR_ALGEBRA_SUPPORT tier{};
    D3D12_FEATURE_DATA_LINEAR_ALGEBRA_MATRIX_OPERATION_SUPPORT op{};
    op.OperationType=D3D12_LINEAR_ALGEBRA_OPERATION_TYPE_THREAD_VECTOR_MATRIX_MULTIPLY;
    auto& multiply=op.ThreadVectorMatrixMultiply;
    multiply.VectorInputType=multiply.MatrixInputType=multiply.VectorResultType=D3D12_LINEAR_ALGEBRA_DATATYPE_FLOAT16;
    multiply.BiasInputType=D3D12_LINEAR_ALGEBRA_DATATYPE_NONE;
    if(FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_LINEAR_ALGEBRA_SUPPORT,&tier,sizeof(tier)))||
       tier.LinearAlgebraTier<D3D12_LINEAR_ALGEBRA_TIER_1_0||
       FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_LINEAR_ALGEBRA_MATRIX_OPERATION_SUPPORT,&op,sizeof(op)))||
       !(multiply.SupportFlags&D3D12_LINEAR_ALGEBRA_MULTIPLICATION_SUPPORT_FLAG_SUPPORTED)) {
        neuralStatus_="fallback-matrix-operation";return false;
    }
    return true;
}

void prepareNeuralResolve(Frame& frame) {
    if(neuralAttempted_)return;
    neuralAttempted_=true;
    const bool automatic=neuralRequest_=="auto";
    if(!automatic&&neuralRequest_!="linalg"&&neuralRequest_!="scalar")return;
    bool matrix=neuralRequest_!="scalar"&&supportsNeuralOperation();
    if(!matrix&&neuralRequest_=="linalg")return;
    auto p=fullPipeline();
    p.VS={d3d12_shaders::fullVS,sizeof(d3d12_shaders::fullVS)};
    p.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12PipelineState> candidate;
    if(matrix) {
        p.PS={temporal_linalg,sizeof(temporal_linalg)};
        if(FAILED(device_->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&candidate)))) {
            checked(device_->GetDeviceRemovedReason(),"Create LinAlg resolve pipeline");
            if(!automatic){neuralStatus_="fallback-pipeline";return;}
            matrix=false;
        }
    }
    if(!matrix) {
        p.PS={temporal_scalar,sizeof(temporal_scalar)};
        if(FAILED(device_->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&candidate)))) {
            checked(device_->GetDeviceRemovedReason(),"Create scalar resolve pipeline");
            neuralStatus_="fallback-pipeline";return;
        }
    }
    static constexpr std::uint32_t weights[]={
#include "temporal_weights.inc"
    };
    static_assert(sizeof(weights)==288);
    neuralWeights_=uploadStatic(frame,weights,sizeof(weights),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    neuralPipeline_=std::move(candidate);
    neuralStatus_=matrix?"linalg":"scalar";
}
