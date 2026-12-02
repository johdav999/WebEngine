# Ocean donor provenance

Source audit: 2026-11-15. This records the upstream references and reuse boundary
for the portable spectral-ocean implementation. It is not evidence that an
upstream renderer has been ported or that the ocean has passed runtime tests.

## Pinned sources

| Project | Inspected revision | Licence retained here |
| --- | --- | --- |
| Wicked Engine | [`6464e834a0a27668066df7ab423cdb71ef45e6ea`](https://github.com/turanszkij/WickedEngine/tree/6464e834a0a27668066df7ab423cdb71ef45e6ea) | [MIT](../third_party/ocean/WickedEngine-LICENSE.txt) |
| Dagor Engine | [`9639942de5a8e5b01d91977f60ed82cda22d5f41`](https://github.com/GaijinEntertainment/DagorEngine/tree/9639942de5a8e5b01d91977f60ed82cda22d5f41) | [Upstream licence and component exceptions](../third_party/ocean/DagorEngine-LICENSE.txt) |

The Wicked licence identifies Copyright (c) 2026 Turánszki János. The Dagor
repository licence identifies Copyright (c) 2023 Gaijin Entertainment and the
selected C++ files carry Copyright (C) Gaijin Games KFT. All rights reserved.
Retain both the repository notice and the selected source attribution.

Only the mathematical kernels and algorithm structure identified below are
adaptation candidates. WebEngine owns its portable implementation, validation,
budgets, clock policy, resources and all renderer integration. Neither upstream
engine is linked, and no upstream asset pack, graphics abstraction, shader
compiler, job system or platform code is included.

## Wicked spectral waves

- [`WickedEngine/wiOcean.cpp`](https://github.com/turanszkij/WickedEngine/blob/6464e834a0a27668066df7ab423cdb71ef45e6ea/WickedEngine/wiOcean.cpp):
  `Phillips`, `Gauss` and `Ocean::initHeightMap`.
- [`WickedEngine/shaders/oceanSimulatorCS.hlsl`](https://github.com/turanszkij/WickedEngine/blob/6464e834a0a27668066df7ab423cdb71ef45e6ea/WickedEngine/shaders/oceanSimulatorCS.hlsl):
  Hermitian spectrum evolution and horizontal displacement.
- [`WickedEngine/shaders/oceanUpdateGradientFoldingCS.hlsl`](https://github.com/turanszkij/WickedEngine/blob/6464e834a0a27668066df7ab423cdb71ef45e6ea/WickedEngine/shaders/oceanUpdateGradientFoldingCS.hlsl):
  finite-difference displacement gradients and the horizontal Jacobian.

The spectrum uses wind direction `W`, wind speed `v`, wave vector `k`,
largest wind wavelength scale `L = v*v/g`, and small-wave damping `l`:

```text
P(k) = A * exp(-1/(L*L*|k|^2)) * (k dot W)^2 / |k|^6
       * exp(-|k|^2*l*l)
h0(k) = (gaussian_real + i*gaussian_imag) * sqrt(P(k)/2)
H(k,t) = h0(k)*exp(i*omega*t) + conjugate(h0(-k))*exp(-i*omega*t)
omega = sqrt(g*|k|)
Dx(k,t) = -i * k.x/|k| * H(k,t)
Dz(k,t) = -i * k.y/|k| * H(k,t)
```

Opposing wind modes receive a configurable reduction. The zero mode must be
handled explicitly. WebEngine uses metres and `g = 9.81`; Wicked's inspected
implementation uses centimetres and `g = 981`. A deterministic local random
generator replaces Wicked's global `rand()`.

The FFT implementation itself is WebEngine's portable code. Wicked's renderer
uses a specialised 512-by-512 GPU FFT and engine-specific buffer packing; neither
that fixed-size dispatch nor its graphics-resource management is copied.

## Dagor cascades

[`prog/gameLibs/fftWater/waterCommon.cpp`](https://github.com/GaijinEntertainment/DagorEngine/blob/9639942de5a8e5b01d91977f60ed82cda22d5f41/prog/gameLibs/fftWater/waterCommon.cpp)
contains `simulation_cascade_params`. It geometrically reduces tile periods and
uses radial harmonic windows to avoid giving every cascade the full spectrum.
The source deliberately keeps the first bands aligned across rendering-quality
and physics configurations.

WebEngine's adaptation retains distinct physical wavelength bands and
sums their independently sampled displacement/slope fields. FFT resolution and
visible mesh density must not implicitly change the authored spectrum.
Duplicating an unrestricted Phillips spectrum in every cascade would multiply
energy rather than add missing scales; that is not the selected design.

## Dagor persistent foam

- [`waterRender.cpp`](https://github.com/GaijinEntertainment/DagorEngine/blob/9639942de5a8e5b01d91977f60ed82cda22d5f41/prog/gameLibs/fftWater/waterRender.cpp):
  `WaterNVRender::calculateGradients`, time-dependent foam parameters.
- [`shaders/water_gradient_cs.dshl`](https://github.com/GaijinEntertainment/DagorEngine/blob/9639942de5a8e5b01d91977f60ed82cda22d5f41/prog/gameLibs/fftWater/shaders/water_gradient_cs.dshl):
  `water_gradient_cs`, `water_foam_blur_cs`, `water_gradient_foam_combine_cs`.
- [`shaders/water_gradient.dshl`](https://github.com/GaijinEntertainment/DagorEngine/blob/9639942de5a8e5b01d91977f60ed82cda22d5f41/prog/gameLibs/fftWater/shaders/water_gradient.dshl):
  corresponding fragment-pass implementation.

With derivatives of horizontal displacement, the compression determinant is:

```text
J = (1 + dDx/dx)*(1 + dDz/dz) - (dDx/dz)*(dDz/dx)
source = max(0, 1 - max(0,J) - threshold)
accumulation = generation_amount * dt * 50
fade = pow(falloff_speed, dt * 50)
energy = min(1, fade * (blur(previous_energy) + source*accumulation))
```

The upstream implementation uses two separable four-sample blur passes and
bounds its foam delta to 0..0.1 seconds. Its blur radius depends on elapsed time
and cascade period. A decay rate in inverse seconds can equivalently use
`exp(-decay*dt)`. The useful adaptation is persistent energy, compression-driven
generation, bounded spread and time-based decay. Any current-driven advection
is a WebEngine extension, not an upstream behaviour established by this audit.

## Dagor wakes

- [`wake.cpp`](https://github.com/GaijinEntertainment/DagorEngine/blob/9639942de5a8e5b01d91977f60ed82cda22d5f41/prog/gameLibs/fftWater/wake.cpp):
  retained height buffers, vertical-derivative pass, bounded explicit impulses
  and obstacles, controlled time stepping, and gradient generation.
- [`shaders/wake.dshl`](https://github.com/GaijinEntertainment/DagorEngine/blob/9639942de5a8e5b01d91977f60ed82cda22d5f41/prog/gameLibs/fftWater/shaders/wake.dshl):
  composition of local wake height and gradients with the water surface.
- [`generateShipWake.cpp`](https://github.com/GaijinEntertainment/DagorEngine/blob/9639942de5a8e5b01d91977f60ed82cda22d5f41/prog/gameLibs/fftWater/generateShipWake.cpp):
  offline Kelvin-wave integration, stern/radial fading and multiscale filtering.
  This is a reference, not a runtime module to copy.

The selected reusable concept is a bounded, persistent local height/velocity
field driven by application-owned impulses and moving-object footprints,
with damping and gradients composed with the spectral ocean. It is more than
the existing analytic V-shaped normal perturbation.

The public `wake.cpp` references `make_wake_heightmap` and
`make_derivatives` shader programs; this audit found their call sites but did
not locate their implementation in the pinned public repository. Therefore do
not describe a WebEngine finite-difference solver as a verbatim port of those
shaders. The actual recurrence, stable-step limit, boundary treatment and source
injection must be specified and tested as WebEngine code.

The offline generator assumes machine-local TGA input/output paths and invokes
process termination. None of that utility, its inputs or generated assets is
included.

## Excluded code and notices

The Dagor repository licence lists independently licensed first- and third-party
components. Its CPU FFT source also contains an Intel AMath approximation notice.
The WebEngine adaptation does not import Dagor's CPU FFT, SIMD helpers, AMath
approximations, FFTW, NVIDIA WaveWorks SDK binaries, or external asset data.
Names such as `NVWaveWorks_FFT_CPU_Simulation` in Dagor do not establish that
the separate NVIDIA SDK is included or licensed for this project.

Any later copying outside the listed adaptation boundary must inspect the
specific file and dependency notices first and extend this inventory. Keep
[the notices directory](../third_party/ocean/README.md) with source and binary
distribution attribution.
