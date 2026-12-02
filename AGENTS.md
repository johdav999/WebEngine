# Repository instructions

## Architecture

- Read [architecture.md](architecture.md) before planning or changing engine code, public APIs, platform integration, build boundaries or application/demo behaviour.
- Check each proposed change against its architectural boundaries. Keep reusable mechanisms generic, optional and composable; keep game-specific rules in application/example code.
- Use the current architecture sections to locate existing responsibilities. Treat the intended extensions as design directions, not implemented features or a requirement to implement unrelated systems.
- Update `architecture.md` in the same change when module responsibilities, ownership/lifetimes, frame execution, dependencies, platform boundaries or extension status change. Distinguish current implementation from future work.
- Maintain [engine.md](engine.md) and the affected feature contracts when engine functionality or architecture changes. Update the shared `engine-skill` and its affected references on this PC when the change alters how a consumer selects an API, integrates it, or validates it. Consumer projects keep their pin, build commands, and runtime checks in their own project instructions.
- Read the relevant feature contracts in [README.md](README.md) and `docs/` before extending existing systems. Verify the current source rather than relying on older feature inventories.

## Implementation

- Implement every engine update and new feature for both the browser and native Windows targets in the same change. Keep shared functionality in portable engine code and provide the required platform-specific integrations for both targets; do not treat either target as a later follow-up.
- Preserve unrelated work in the shared checkout. Inspect its current state before editing; do not reset or clean changes belonging to other work.
- Reuse the scene hierarchy, actor/component handles, input actions and existing resource representations. Preserve deferred destruction, guarded traversal and cache invalidation contracts.
- Keep browser APIs and renderer implementation types out of new portable interfaces. Put game-specific examples outside reusable systems; existing demo placement is documented in `architecture.md`.
- Make ownership, callback/subscription lifetimes and cancellation explicit. Reject invalid data without publishing partial state or replacing valid state.
- Keep simulation state independent of interpolation, culling, LOD and other presentation choices.

## Validation and handoff

- Run checks appropriate to the changed contracts. Use focused native tests for core logic and relevant browser smoke scripts for input, adapters and rendering. Documentation-only changes need content/link checks rather than runtime builds.
- Validate engine updates and new features on both browser and native Windows targets, including affected platform integrations and user-facing behaviour. Report evidence for each target separately and explicitly record any validation that could not be completed; passing checks on one target does not establish support on the other.
- Follow the setup/build commands in `README.md` and the Emscripten version in `.emscripten-version`; use the repository-local SDK.
- Record what was actually verified and any remaining limitations. Desktop browser checks and Chromium mobile emulation do not establish physical Android/iOS acceptance or sustained mobile performance.
- Keep feature contracts and architecture documentation consistent with delivered code. Do not report planned capabilities as implemented or existing evidence as a new test run.

## Codex skill routing

Use `engine-skill` for engine development and consumer integration. For a local
TRELLIS.2 run from an existing reference image, use `trellis-local` and the
[repository procedure](docs/trellis.md). Use `trellis-asset` for the complete
workflow from a text brief through Blender review.
