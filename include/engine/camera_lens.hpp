#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace engine {
// Small, portable fragment programs. r0 holds the processed color, r1 holds
// top-left view UV, presentation time and 1. Other registers begin at zero.
enum class LensOp : std::uint8_t { Constant, Add, Subtract, Multiply, Mix, Sine, Fraction, DotRgb, SampleScene, Saturate };
struct LensInstruction {
    LensOp op=LensOp::Constant;
    std::uint8_t destination=0,left=0,right=0;
    std::array<float,4> value{}; // Constant or Mix weight.
};
struct CameraLens {
    static constexpr std::size_t maxInstructions=16;
    float vignette=0,filmGrain=0,chromaticAberration=0,scanlines=0;
    float focusDistance=10,focusBlur=0; // World-space focus and maximum blur radius in render pixels.
    float diffusion=0; // Soft highlight halo in render pixels.
    std::vector<LensInstruction> program;
    static CameraLens camcorder() {
        CameraLens lens;lens.vignette=.45f;lens.filmGrain=.13f;lens.chromaticAberration=2;lens.scanlines=.2f;return lens;
    }
    static CameraLens dreamscape() {
        CameraLens lens;lens.vignette=.18f;lens.chromaticAberration=1.25f;lens.diffusion=5;return lens;
    }
    bool active() const {return vignette||filmGrain||chromaticAberration||scanlines||focusBlur||diffusion||!program.empty();}
    void validate() const {
        const auto range=[](float v,float lo,float hi){return std::isfinite(v)&&v>=lo&&v<=hi;};
        if(!range(vignette,0,1)||!range(filmGrain,0,1)||!range(scanlines,0,1)||!range(chromaticAberration,0,12)||
           !range(focusDistance,.001f,1000000)||!range(focusBlur,0,24)||!range(diffusion,0,12)||program.size()>maxInstructions)
            throw std::invalid_argument("Invalid camera lens settings");
        for(const auto& i:program) {
            if(i.op>LensOp::Saturate||i.destination>=8||i.left>=8||i.right>=8)
                throw std::invalid_argument("Invalid lens instruction or register");
            for(float v:i.value)if(!range(v,-1024,1024))throw std::invalid_argument("Invalid lens constant");
        }
    }
};
}
