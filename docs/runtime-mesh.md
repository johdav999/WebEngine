# Runtime mesh edits

`RuntimeMeshComponent` publishes rigid triangle geometry through the same
mesh draw, culling, shadow and triangle-picking paths as an ordinary
`MeshComponent`. Create it from an existing mesh, such as a primitive or
a spline sweep.

```cpp
auto& deformable = scene.spawn("Deformable platform").addComponent<engine::RuntimeMeshComponent>(
    "Surface", *engine::Mesh::plane(3), true);
auto vertex = deformable.mesh->vertices.at(1);
vertex.position.y += .2f;
const std::array vertices{vertex};
deformable.updateGeometry({.firstVertex=1, .vertices=vertices});
scene.synchronize(); // Commit the new static body before post-edit physics queries.
```

Edits run on the idle scene owner. `updateGeometry` can replace one contiguous
vertex range and one contiguous index range in a single transaction.
`replaceGeometry` replaces the buffers and material parts, retaining material
definitions. The caller supplies updated normals, tangents and UVs if needed.
Geometry has limits of 262,144 vertices, 786,432 indices and 1,024 parts.
Static collision further limits geometry to 100,000 vertices and 300,000
indices. Rejected edits preserve the previous immutable mesh and collider.

Each successful edit publishes new bounds and a monotonically increasing
revision. The component retains its immediate predecessor for incremental
uploads. Given a resident predecessor, WebGPU, WebGL2, Dawn and direct D3D12
reuse unchanged streams where possible, copy unchanged ranges on the GPU
and transfer only changed ranges from the CPU. Initial uploads, skipped
revisions without a resident predecessor, topology-size changes, and recovery
rebuild from the complete resource. Rendering a previously retained snapshot
remains valid.

Opt-in collision uses the existing static triangle-mesh body contract.
Use an identity-local component on a scene-root actor with one body and
collider, then let the next update or `Scene::synchronize` reconcile physics.
Geometry publication and collision preparation are synchronous. Material data,
collider participation and the accepted mesh snapshot remain independent of
camera LOD and draw visibility.

For a supplied breakable prop, a game can replace the intact static mesh with
its remaining geometry, then enable prepared scene-root piece actors using
their own meshes and convex rigid-body shapes. Synchronize before applying
impulses to those bodies. The engine fixture exercises this composition with
one detachable panel. Games choose when the prop breaks and save its state.

The application owns the edit commands and save policy. Use a component codec
for edited geometry if it needs to survive a save, or reconstruct it from saved
game state. Bone deformation, clustered derived geometry and asynchronous
re-cooking are outside this component's current scope.

## Verification

`runtime_mesh_tests` exercises valid and rejected edits, snapshot identity,
collision refresh, spline replacement and the supplied-panel example.
`runtime_mesh_render_tests` and `scripts/runtime-mesh-smoke.py` compare frame
captures before and after a vertex patch and an index patch. The fixture
draws the original snapshot at the same time to catch buffer aliasing.
The pixel checks passed on browser WebGPU and WebGL2 and native Windows Dawn
and direct D3D12.
