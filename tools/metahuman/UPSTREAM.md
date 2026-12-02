# OpenRigLogic dependency

The optional MetaHuman module uses Epic Games' MIT-licensed
[OpenRigLogic](https://github.com/EpicGames/OpenRigLogic), stable `5.8`, pinned to
`d3d329bbd6992ac38adc1c1b24203ceb998f75c0` (RigLogic 13.2.9).

Run `tools/metahuman/setup-openriglogic.ps1` before configuring
`WEBENGINE_BUILD_METAHUMAN=ON`. The checkout is an ignored local dependency at
`third_party/openriglogic`; the setup refuses to overwrite a different revision.
Its `LICENSE` applies to the dependency, separately from MetaHuman character,
texture, groom and other content licenses. No character content is downloaded.

`cmake/openriglogic.cmake` compiles the dependency's bundled source inventory
directly because the upstream standalone CMake file refers to an unshipped
`CMakeModulesExtraLoader`. It does not modify the dependency. Both Windows and
Emscripten use the scalar float evaluator with runtime CPU feature detection
disabled, no SIMD-specific flags, no Python runtime, and no external build-time
dependency downloads. This is a compatibility-first implementation, not a
claim of cinematic-head or multi-character performance.

The adapter reads binary DNA from bounded memory, requests coordinate conversion
to right/up/back, XYZ rotations and CCW faces, and converts centimetres to metres.
It retains all skin influences and evaluates geometry on the CPU into ordinary
`MorphPose` streams. It does not raise the core GPU skeleton's joint limit.
Textures and hair cards are supplied separately by the head package.
