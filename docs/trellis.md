# Local 3D asset generation with TRELLIS.2

The Codex skill `$trellis-local` runs the [TRELLIS CLI](../tools/trellis/trellis.py)
as an offline authoring tool. A native CUDA subprocess turns local reference images
into a textured GLB. WebEngine loads compatible exports through its existing
importer on Windows and in the browser. Model weights, job storage and inference process
ownership belong to the tool, outside the engine build.

## Prepare the Windows backend

Use Python 3.10 or later, `curl.exe`, and an NVIDIA driver compatible with CUDA
12.9. The setup script downloads the pinned `trellis.cpp` Windows CUDA 12
release and the TRELLIS.2 Q4 GGUF files, checks their SHA-256 hashes, and writes
the runtime paths and revisions to `setup.json` in the cache. Allow at least
10 GB on the cache drive. Setup requires internet access. Inference uses the installed files and
reads the reference image locally. `--cascade` also installs the 1024 stage
weights. See the [worker release](https://github.com/pwilkin/trellis.cpp/releases/tag/v0.8.1)
and [weights card](https://huggingface.co/ilintar/trellis2-gguf) for their terms.

From WebEngine, in PowerShell:

```powershell
python tools/trellis/setup_windows.py --root H:/TrellisLocal --cascade
$env:TRELLIS_CONFIG = 'H:/TrellisLocal/setup.json'
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs doctor --resolution 1024
```

Set `TRELLIS_CONFIG` in the shell that runs the tool, or pass `--config PATH`
to `doctor` and `generate`. To use a different build or weights, pass `--exe`,
`--models`, `--runtime-revision`, and `--model-revision` where applicable.
`doctor` checks the CLI and installed weights. The
first actual generation establishes whether the machine has enough free GPU
memory, including during export.

## Generate, inspect, and promote

Use a PNG or JPEG of one fully visible object. A clean silhouette on a plain
background or a transparent cutout helps. The skill defaults to **1024 geometry**
and a **4096 × 4096 texture atlas**. Pass both flags explicitly. The bare CLI
defaults to 512 geometry, a 1024-pixel atlas, seed 42 and 12 sampling steps.
Atlas size and the worker's internal material field resolution are separate.
Check the worker log for the material field resolution actually used. The pinned worker
targets 150,000 triangles at 512 and 300,000 in cascade mode. The CLI allows up
to 165,000 and 330,000 respectively. `--faces` sets a hard cap on the finished
GLB and also passes the target to workers that expose that option. On a worker
with triangle target support the default is 25,000. Check the actual count
before adopting an asset. Use `--help` for the GPU index, background removal,
and timeout settings.

```powershell
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs generate --image C:/Art/lantern.png --name lantern --resolution 1024 --atlas 4096 --standalone
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs status
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs status JOB_ID
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs cancel JOB_ID
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs promote JOB_ID --output C:/Art/lantern-master.glb
```

Generate runs in the foreground. Use another shell for status or cancellation.
Use the global `--jobs-root PATH` before the subcommand on **each** invocation
to move jobs to a different drive. The default is `build/trellis/jobs` in
WebEngine. Each job has an ID, a copied reference image, worker log and JSON
manifest. The manifest records input and output digests, runtime and model
identity, generation settings, timing and model metrics. A failed or cancelled
job leaves diagnostics. A successful job exposes `model.glb` in its staging
directory. A job store allows one active generation at a time. Use the same
job store when working on the same GPU.

The worker embeds PNG textures in the GLB. `--standalone` raises the authoring
file limit from 32 MiB to 128 MiB while retaining the mesh, texture dimensions,
and 128 MiB combined decoded texture checks. Inspect an oversized master in a
compatible viewer such as Blender. For WebEngine's default browser and Windows
imports, preserve the master and make a separate copy within 32 MiB encoded
and 128 MiB decoded across textures. Re-encoding color or reducing map
dimensions where needed can fit that budget. Use the normal WebEngine import
action for that copy and verify its appearance on the intended renderers.

Inspect the silhouette and materials from several sides and check scale and
pivot at the intended placement. Single-image reconstruction can invent
occluded surfaces. For close-ups, add fine surface color and normal detail to
the asset. Mipmaps will filter that detail as the camera pulls back. Use a
linear normal map and inspect the material at close and typical viewing
distances. A larger atlas alone cannot restore missing surface detail. Assign
collision, mesh LODs and rigging as separate content work. The CLI verifies the
staged model digest before promotion and refuses to overwrite a destination.

Use `$trellis-local` with an existing image, the target game and the intended
asset scale. For a prompt without an image, choose how to make a reference
first. The TRELLIS step stays local regardless of how the reference was made.

## Experimental multi-image generation

Open a separate `doctor --multi-image` check to verify the pose-free worker and
the weights at the requested resolution. With the updated local `setup.json`,
repeat `--image` for two to eight ordered references of the same object. Use
consistent framing, scale and object details. The native multiview worker uses
the same TRELLIS.2 Q4 weights and needs no camera pose file.

```powershell
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs doctor --config H:/TrellisLocal/setup.json --multi-image --resolution 1024
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs generate --config H:/TrellisLocal/setup.json --name lantern-multiview --image C:/Art/lantern-front.png --image C:/Art/lantern-side.png --image C:/Art/lantern-back.png --resolution 1024 --atlas 4096 --standalone
```

`stochastic` is the default and cycles through the supplied views at each
sampling stage. Set at least one step per view. `--fusion multidiffusion`
evaluates all views at every step and blends their predictions, which takes
longer. Inspect the GLB against the view set before publishing it. Each job
archives the exact files in numbered order with one digest and dimension record
per image. Both modes share the same GPU lock, cancellation and GLB validation.

The original CUDA 12 worker is selected for one image. A multi-image job uses
`multiview_exe` and `multiview_runtime_revision` from `setup.json`, or an explicit
compatible `--exe` and `--runtime-revision`. This local installation uses the
[experimental native sampler](https://github.com/raven38/pixal3d.cpp/tree/d1b4926452f9e09702b891db5f05acc845e153ed)
built for Windows CUDA. The pinned single-image setup can be rerun and will
preserve the two multiview configuration fields.

## Capture preview evidence

The browser smoke imports through the regular file picker, checks that geometry
and color textures loaded, and captures two orbit views per renderer. With the
local WebEngine demo server running and Playwright and `pngjs` available to Node,
run `node scripts/trellis-preview-smoke.cjs MODEL.glb EVIDENCE_DIR`. Set
`DEMO_URL` if the localhost demo uses a port other than 8080, and
`BROWSER_EXECUTABLE` when using a system Chromium or Edge executable.

On Windows the existing native smoke can verify the same GLB. Run
`build/windows/Release/webengine_windows_smoke.exe --smoke-dir EVIDENCE_DIR --model MODEL.glb`
from WebEngine. These checks exercise import and rendering. Review the images
to judge whether a model fits the game.

## Local acceptance on 2026-11-16

- The pinned CUDA 12 worker ran the Q4 512 profile on an RTX 5060 Ti at seed
  42 and 12 steps. It exported Microsoft's [mechanical sample](https://github.com/microsoft/TRELLIS.2/blob/main/assets/example_image/T.png)
  in 185.5 seconds including worker startup and validation. The staged GLB
  contains 140,342 triangles, 129,275 vertices, and two 1024×1024 PNG textures.
  Promotion to the acceptance directory preserved its SHA-256
  `40e2ef37c9aa5fbf5df130e69ddf26f974c1674509fbbfebe5d56a247db49368`.
- Browser Chromium imported the GLB through the file picker and rendered it in
  two orbit views each on WebGPU and WebGL2. Native Windows loaded and rendered
  the same GLB on the RTX 5060 Ti through Dawn D3D12. The checks used the existing
  WebEngine preview builds.
- Five CLI workflow checks passed, including cancellation, timeout recovery,
  invalid export rejection, and promotion. The job manifest and render evidence
  are in the local cache under `H:/TrellisLocal/jobs` and `H:/TrellisLocal/preview`.
  The acceptance run covers the 512 profile on this GPU. Cascade generation
  and physical mobile preview were outside this run.
