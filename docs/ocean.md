# Spectral ocean

`engine/ocean.hpp` supplies an optional portable CPU FFT ocean. It adapts
Wicked Engine's spectral construction and Dagor's cascade, foam and retained-wake
structure; see [pinned provenance](ocean-donor-provenance.md) and
[licences](../third_party/ocean/README.md). Neither donor engine is a dependency.
Browser WebGPU and WebGL2 and Windows Dawn and direct D3D12 consume identical
ordinary mesh/texture snapshots. Existing Gerstner water remains the default.

## Ownership and usage

```cpp
engine::OceanSimulation ocean;
// Call on the owning thread, at an application-chosen simulation interval.
auto frame = ocean.update(simulationSeconds, localContacts);
auto surface = engine::makeOceanSurface(*frame, 128, 128);
auto material = std::make_shared<engine::Material>();
material->shader = engine::MaterialShader::Water;
material->baseColor = {.018f, .11f, .16f};
material->water.spectralSurface = true;
material->water.amplitude = 0;
material->water.spectralFoamStrength = 1;
material->baseColorTexture = surface.foam;
material->doubleSided = true;
water.setMaterial(0, engine::MaterialInstance(material));
water.mesh = surface.mesh;
```

Prepare the complete output before publishing at the ordinary idle scene
boundary. Published frames, meshes and textures are immutable and independently
owned. `configure` stages replacement spectra and clears history only on success.
Invalid settings, times or contact snapshots preserve the previous runtime state.
Identical time and contact inputs return the same frame; avoid rebuilding render
resources in that case. The gallery simulates at fixed 60 Hz, publishes render meshes at up to 30 Hz and retains its
resources while paused. This implementation creates replacement GPU resources
through the existing asset path; it is not a streaming texture API.

The runtime owns no scene, render device, callback, job, collision object or clock.
Rendering never steps it. Samples use ocean-local XZ coordinates in metres.
Applications transform world contact positions and directions into this space
before calling `update`. `sample` evaluates the parametric displaced surface.
`surfaceAt(localXZ)` inverts horizontal displacement with a bounded Newton solve
and returns physical local position, normal, original parameter and foam. It
returns `nullopt` on a nonpositive Jacobian or nonconvergence, rather than a guessed
height. Queries accept finite coordinates within +/-100000 metres; convergence
requires horizontal residual below 1 mm with at most 20 iterations and eight
backtracking candidates per iteration. Folded/overturned surfaces are not a
general multi-hit raycast; games must decide what to do on a miss.
Geometry subdivision, culling and camera LOD do not change the simulation fields.
Applications decide whether and how the samples affect their physics.

## Spectra and cascades

Seeded Gaussian complex amplitudes use a directional Phillips spectrum. Hermitian
time evolution produces real height and horizontal displacement through a
portable radix-2 inverse FFT. Dispersion is quantised to `loopPeriod`, so spectral
waves loop exactly; foam and wakes depend on update history and do not loop.
The authored amplitude controls overall spectral RMS scale, not a maximum crest
height. The finite mesh's bounds include the actual generated displacement.

One to three periodic fields cover disjoint radial frequency bands. The first
cascade contains long waves, and each following one begins at the preceding
field's Nyquist limit. Their displacement and derivatives are combined at sample
time. `diagnostics()` reports wavelength bands, sample budgets, wake substeps and
the largest imaginary FFT residual. Resolution and cascade configuration are
explicit simulation settings; they must not be silently changed by render LOD.

Defaults: resolution 64, three periods 128/32/8 metres, seed 17, wind direction
(1,.3), wind speed 12 m/s, amplitude .65, choppiness 1, loop period 120 seconds.
Resolution must be a power of two from 16 through 128. Active periods must decrease
strictly and leave nonempty bands. Surface grids allow 2..256 divisions; their
size and origin are independent of spectral tile periods. Choose enough mesh
subdivisions to resolve the smallest visible wavelengths.

Accepted ranges include periods 1..8192 m, wind speed .1..50 m/s, amplitude
0..5, choppiness 0..2, foam threshold 0..2, foam gain/decay 0..20, current
components -20..20 m/s and loop period 1..3600 seconds. Wake extent is 4..4096 m,
speed .1..20 m/s and damping 0..20/s. Settings must be finite.

## Persistent foam and wakes

Horizontal-displacement derivatives yield the compression determinant
`J=(1+dDx/dx)*(1+dDz/dz)-dDx/dz*dDz/dx`. Compressed crests generate bounded foam
coverage. Each field retains previous foam, advects it with the authored current
and applies exponential decay. Defaults are threshold .15, gain 2, decay .6/s,
current (0,0). Coverage is clamped to [0,1]. The foam texture contains **linear
coverage in red**, not albedo or opacity. Spectral water samples it as Data,
retains material tint/opacity, and blends `foamColor` after refraction. A missing
foam map gives zero coverage. `spectralFoamStrength=0` hides foam without clearing
the simulation. Contact foam remains independent. Use
[ShorelineMask](water.md#choosing-a-foam-source) to supply shoreline coverage in
green alongside spectral crest coverage in red. The stock `makeOceanSurface`
output initializes green to zero.

Up to 16 existing `WaterInteraction` values force a finite local wake region.
The runtime evolves retained height/velocity fields with a damped wave equation,
CFL-limited steps and absorbing edges. Rings and directed trailing footprints
drive geometry, slopes and foam; waves continue travelling after an emitter is
removed. Contacts remain application-owned and explicitly mask-filtered. The
region defaults to 128 metres, propagation speed 4 m/s and damping .8/s; its
resolution is twice the FFT resolution, capped at 256. Sources do not wrap across
the region. A moving source should carry its actual emission time, covering the
interval being integrated; the gallery uses the preceding 1/30-second interval.
This solver uses `wakeSpeed` for propagation rather than the analytic shader's
`WaterInteraction::speed`. Ring inputs supply a short radial forcing footprint;
their wavelength is not a separately imposed travelling-wave wavelength.
Directed footprints do use the source wavelength to shape their oscillation.

Time must be finite and within +/-1,000,000 seconds. Rewinding clears retained
foam and wakes and evaluates the requested spectral phase. A forward gap over
.25 seconds resets wake height/velocity, decays foam over the full gap and bounds
new integration to .25 seconds. Substeps are no larger than .02 seconds and also
obey the spatial stability bound; updates exceeding 512 substeps reject before
publication. Applications needing continuous wakes should step regularly rather
than seeking the clock. The first update establishes a frame with zero elapsed
history; it does not invent earlier foam or wake activity.

## Rendering, persistence and limits

`WaterSettings::spectralSurface` defaults false. When true all three shader
languages preserve incoming mesh geometry and derivatives, skipping Gerstner
displacement. Existing fine ripples, lighting, refraction, shoreline foam,
planar captures and underwater composition remain available. Shadows use the
same generated geometry. Planar reflection and underwater membership still use
the mean surface plane; they do not follow individual crests.

Scene archive version 42 introduced the spectral material settings. Version 43
adds the optional shoreline mask mode. Generated geometry and foam textures
can be archived as ordinary resources. This saves a static snapshot, not the
runtime spectrum settings, seed/clock policy, contact history or live foam/wake
state. Applications recreate and schedule the runtime when loading a live ocean.

This is a bounded spectral surface and local wake model, not a general fluid
solver. It has no automatic boat tracking, obstacle boundary solver, shallow-water
shoaling, breaking-wave overturning, spray, moving wake-region origin or automatic
infinite ocean mesh/LOD. GPU FFT acceleration and persistent GPU texture updates
remain future optimisations. Mobile hardware performance is not established by
desktop browser tests.

## Floating boat

Both gallery hosts use `examples/ocean_boat.hpp::FloatingBoat`, an application-owned
root actor with a dynamic Jolt body and a box displacement hull. The yellow hull
is 1.1 x .6 x 2.2 m, mass 120 kg, with center of mass lowered .18 m. Its white cabin
makes pitch and roll visible. Jolt owns the actor pose; no animation writes height
or orientation. The visual lakebed, pier and landmarks are not collision geometry.

Each fixed tick advances the shared ocean, samples the physical XZ locations at
the center and four hull-footprint points, fits an upward fluid plane and applies
the Jolt buoyancy command. Buoyancy ratio 2 targets half-submerged equilibrium;
fluid linear/angular drag are .7/.3, with ordinary body damping .04/.12. Fluid
velocity uses the configured horizontal current and a bounded vertical finite
difference of consecutive ocean frames. Failed surface queries skip buoyancy for
that step. This small-hull plane approximation does not integrate curved water
against hull triangles or simulate flooding, slamming or lift from a planing hull.

Propulsion applies bounded horizontal force toward an oval route and yaw torque.
It never commands heave, pitch or roll. Turn **Boat propulsion** off to drift.
Wake sources follow actual body position and horizontal velocity, with strength
scaled by speed; they no longer follow an independent scripted boat transform.
Physics runs independently of renderer, mesh subdivision, visibility and render
publication rate. Browser WebGPU/WebGL2 and Windows Dawn/D3D12 share this code.

Pause holds ocean and rigid-body state. Reset recreates the ocean history and
resets boat pose and velocities. Leaving the browser water demo destroys its
boat; changing spectral presets recreates it except the foam visibility toggle.
The demo-only exact-time inspection hook replays fixed steps for seeks in 0..120 s;
rewinding clears history and momentum. Normal playback uses Application's fixed
scheduler. Saved scenes capture ordinary body/geometry state, not this demo's
executable controller; recreate live demo policy explicitly on load.

Run native `buoyancy_tests` and Wasm `buoyancy_wasm.js` for flotation, drag,
validation, inverse queries, wave response and teardown. `scripts/buoyancy-smoke.cjs`
checks both browser renderers, actual scheduler advancement, pause, reset and restart.
The native `scripts/ocean-smoke.cjs windows ...` also checks floating/drifting captures
and actual host-scheduled buoyancy. See [buoyancy validation](buoyancy-validation.md).

## Demonstrations and verification

Browser: open `?scene=water&renderer=webgpu` or `renderer=webgl2`; select the
spectral ocean, one-cascade, foam-off or wake-only preset. Existing interaction,
underwater, pause and reset controls operate on the live scene.
Windows: `webengine_water_windows --backend dawn|d3d12 --ocean`.

Build native `ocean_tests`, `water_tests`, `material_tests`, `scene_archive_tests`,
`persistence_tests` and `webengine_water_windows`. Build browser `webengine`,
`web_assets` and `ocean_wasm` with repository Emscripten 6.0.11. Run the Wasm
suite under Node. Run `node scripts/ocean-smoke.cjs browser` against the staged
build and `node scripts/ocean-smoke.cjs windows <water-executable>` for both
native backends. The scripts use Playwright/pngjs through `NODE_PATH`, optional
`BROWSER_EXECUTABLE`, `DEMO_URL` and `EVIDENCE_DIR`.

See [actual validation](ocean-validation.md), which distinguishes numerical,
shader compilation and rendered evidence.
