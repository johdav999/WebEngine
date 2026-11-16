# Portable strand dynamics

`HairStrandDynamics` belongs to optional `engine_hair`. It advances particles in
the groom's mesh-local metre frame and returns ordinary immutable `MorphPose`
streams. Browser WebGPU/WebGL2 and Windows Dawn/D3D12 consume the same result.
No renderer, scene, camera, culling, LOD, wall clock or third-party physics API is
part of this simulation. An application owns each instance and supplies time.

```cpp
HairStrandDynamicsOptions options;
options.windAcceleration = {.12f, 0, .03f};
HairStrandDynamics dynamics(binding, options);
auto pose = dynamics.update(finalHeadVertices, headIndices, simulationDelta,
                            headPoseRevision);
```

Each selected curve's prepared tube ring is a simulation particle. Verlet
inertia, exponential damping and authored-shape attraction predict free-point
motion. Iterative distance constraints preserve segment lengths; root particles
are pinned to the current morphed/skinned attachment. Tube normals and tangents
rotate with the solved curve, and the existing mesh topology is retained. The
default zero gravity/wind preserves the authored groom at rest. Games can supply
gravity and wind acceleration explicitly with `setForces()`; automatic gusts and
world-to-head force conversion remain application policy.

Defaults: fixed step 1/120 second, at most four substeps per update, four distance
iterations, damping 8/s, shape stiffness 40/s, predictor displacement limit
0.025 m, collision friction 0.2, and at most 1,048,576 particles. The current
implementation permits fixed steps 1/1000..1/30 s, 1..32 substeps, 1..16 iterations,
damping/stiffness 0..120/s, displacement >0..2 m and friction 0..1. Acceleration
components must be finite within ±100 m/s². Delta must be finite in 0..60 seconds.
Whole catch-up steps beyond the cap are dropped and reported; the fractional
remainder is retained. This deliberately prevents unbounded hidden-tab catch-up.
Pause by supplying zero time, or do not call update; explicit `reset()` clears
inertia and accumulated time for teleport/asset replacement.

`setColliders()` copies up to 32 validated `HairStrandCollider {a,b,radius}`
proxies in the same local frame. Equal endpoints form a sphere, otherwise a
capsule. Radii must be >0..2 m. The application owns anatomical calibration and
updates proxies when their frame changes. Free particle centres are projected
outside the proxy plus strand radius after each constraint iteration; roots
remain attached even if a proxy intersects them. Collision takes precedence over
the predictor displacement limit. These are sampled sphere/capsule contacts,
not triangle-mesh continuous collision, inter-strand collision or fluid drag.
Large intersecting proxies and insufficient sampling can cause residual
constraint error; use properly fitted scalp proxies and realistic timesteps.

Instances are movable and noncopyable. Assets/bindings remain immutable and may
be shared; no particle state is shared between heads. `update()` stages changes
and publishes only after validation and allocation succeed. Invalid time,
topology, attachment positions, options or forces preserve the existing pose and
simulation clock. Previously returned poses remain valid. `pose()` accesses the
last published output; `diagnostics()` reports simulated steps, dropped seconds,
maximum current displacement and sleep state.

The implementation compares validated surface positions/topology with its last
input, allowing reuse of the attached rest pose even when an upstream revision
changes without geometry changes. Identical zero-time updates preserve the pose
pointer. A zero-force settled instance sleeps and reuses its output; camera or
hair visibility changes must not reset or advance it. Moving roots and forces
wake the solver. Active simulation uses new pose revisions independently of the
head's DNA revision. No mutable live-dynamics archive codec is provided.

`hair_dynamics_tests` covers pinned roots, force response, damping, finite output
frames, bounded substeps, timestep partition equivalence, sphere/capsule contact,
reset, instance isolation and atomic rejection. Run it natively and with the
repository-local pinned Emscripten SDK. Real-character cost, collision fitting,
silhouette stability and sustained performance need separate renderer acceptance.
