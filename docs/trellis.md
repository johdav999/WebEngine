# Local 3D asset generation with TRELLIS.2

The Codex skill `$trellis-local` runs the [TRELLIS CLI](../tools/trellis/trellis.py)
as an offline authoring tool. A native CUDA subprocess turns one local image
into a textured GLB. WebEngine loads the GLB through its existing importer on
Windows and in the browser. Model weights, job storage and inference process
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
python tools/trellis/setup_windows.py --root H:/TrellisLocal
$env:TRELLIS_CONFIG = 'H:/TrellisLocal/setup.json'
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs doctor
```

Set `TRELLIS_CONFIG` in the shell that runs the tool, or pass `--config PATH`
to `doctor` and `generate`. To use a different build or weights, pass `--exe`,
`--models`, `--runtime-revision`, and `--model-revision` where applicable.
`doctor` checks the CLI and installed weights. The
first actual generation establishes whether the machine has enough free GPU
memory, including during export.

## Generate, inspect, and promote

Use a PNG or JPEG of one fully visible object. A clean silhouette on a plain
background or a transparent cutout helps. The default profile uses resolution
512, seed 42, a 1024-pixel atlas and 12 sampling steps. The pinned worker
targets 150,000 triangles at 512 and 300,000 in cascade mode. The CLI allows up
to 165,000 and 330,000 respectively. `--faces` sets a hard cap on the finished
GLB and also passes the target to workers that expose that option. On a worker
with triangle target support the default is 25,000. Check the actual count
before adopting an asset. Use `--help` for the GPU index, background removal,
and timeout settings.

```powershell
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs generate --image C:/Art/lantern.png --name lantern
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs status
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs status JOB_ID
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs cancel JOB_ID
python tools/trellis/trellis.py --jobs-root H:/TrellisLocal/jobs promote JOB_ID --output C:/MyGame/assets/models/lantern.glb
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

Open the staged GLB with **Import FBX / GLB** in WebEngine's running browser
demo or the GLB import action in the native Windows editor. The worker embeds
PNG textures in the GLB. Inspect the silhouette and materials from several
sides and check scale and pivot at the intended placement. Single-image
reconstruction can invent occluded surfaces. Assign collision, LODs and rigging
as separate content work. Promote the asset once it fits the scene. The CLI
verifies the staged model digest and refuses to overwrite a destination.

Use `$trellis-local` with an existing image, the target game and the intended
asset scale. For a prompt without an image, choose how to make a reference
first. The TRELLIS step stays local regardless of how the reference was made.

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
