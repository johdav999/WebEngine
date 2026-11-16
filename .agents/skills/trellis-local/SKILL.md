---
name: trellis-local
description: Generate textured static 3D assets on the local NVIDIA GPU from PNG or JPEG references with TRELLIS.2. Use for a local TRELLIS generation job, its preview, or adding its reviewed GLB to a WebEngine game.
---

# Local TRELLIS.2 generation

Use the WebEngine checkout that contains `tools/trellis/trellis.py`. From other
game repositories on Johan's machine, use
`C:/Users/Johan/source/repos/WebEngine` for the tool and the game's repository
for the destination. Read [the WebEngine TRELLIS guide](C:/Users/Johan/source/repos/WebEngine/docs/trellis.md)
or `docs/trellis.md` from the selected checkout for setup and usage.

1. Determine the reference image, intended asset, and target game. Use the
   provided local PNG or JPEG as input. If the request calls for creating a
   reference, use the requested image tool and save a single complete subject
   on a plain background or transparency. Tell the user when the reference
   was made using a remote service.
2. Run `doctor` with the local runtime and model configuration. On this
   Windows machine pass `--config H:/TrellisLocal/setup.json` to `doctor` and
   `generate` when that configuration exists. Use `--jobs-root
   H:/TrellisLocal/jobs` before each subcommand when that drive is available.
   The default profile runs at 512.
   Pass explicit destination and quality settings when the game requires
   them. Use one job store for this GPU. Implementations and weights are
   installed by `tools/trellis/setup_windows.py` when setup is needed.
3. Run `generate --image <image> --name <slug>` and keep the job ID. Use
   `status <job>` from another process while it runs, or `cancel <job>` if
   requested. Inspect `manifest.json` and `worker.log` for failures before
   retrying. A successful job stages `model.glb` with embedded PNG textures.
4. Open the model with WebEngine's existing GLB import. The guide gives
   commands to collect browser orbit screenshots and Windows render evidence.
   Inspect several sides,
   silhouette, materials, triangle count, texture dimensions, intended size,
   and pivot. Generate or adjust another candidate if the result misses the
   brief. Treat rigging, collision, and LODs as separate asset work.
5. When the asset meets the request, link the staged GLB and manifest. If the
   requested task includes integrating the asset, use `promote <job>
   --output <game asset .glb>` and the game's existing asset loading path.
   If the user asked to review before integration, show the previews first.
