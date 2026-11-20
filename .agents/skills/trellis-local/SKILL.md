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
2. The skill defaults to **1024 geometry** and a **4096 × 4096 texture atlas**.
   Run `doctor --resolution 1024` to check the cascade weights. On this Windows
   machine, pass `--config H:/TrellisLocal/setup.json` to `doctor` and `generate`
   when that configuration exists. Use `--jobs-root H:/TrellisLocal/jobs` before
   each subcommand when that drive is available. Use one job store for this GPU.
   If setup is needed, install the cascade weights with
   `tools/trellis/setup_windows.py --cascade`.
3. Run `generate --image <image> --name <slug> --resolution 1024 --atlas 4096 --standalone`
   and keep the job ID. Adjust the profile when the request or asset budget
   calls for it. Use `status <job>` from another process while it runs or
   `cancel <job>` if requested. Inspect `manifest.json` and `worker.log` for
   failures before retrying. A successful job stages `model.glb` with embedded
   PNG textures. The standalone master can exceed WebEngine's 32 MiB import
   limit. Preserve it and prepare a compatible copy for WebEngine when needed.
4. Inspect the master and any game copy from several sides. Check the
   silhouette, materials, triangle count, texture dimensions, intended size,
   and pivot. For close-ups, add fine surface color and normal detail to the
   asset. Mipmaps will filter that detail as the camera pulls back. Inspect the
   material at close and normal viewing distances. The guide gives commands
   to verify compatible GLBs in the browser and on Windows. Adjust the asset
   if it misses the brief. Treat rigging, collision, and mesh LODs as separate
   asset work.
5. When the asset meets the request, link the staged GLB and manifest. If the
   requested task includes integrating the asset, use `promote <job>
   --output <game asset .glb>` when the staged GLB fits the target's limits,
   or integrate the verified game copy. If the user asks to review before
   integration, show the previews first.
