'use strict';
const canvas = document.querySelector('#viewport');
// Keep the measured-layout showcase reachable at narrow widths. The host's
// floating zoom buttons otherwise cover its scrollable canvas controls.
function initCutsceneGame() {
  const controls=document.querySelector('#cutscene-game-controls');
  const caption=document.querySelector('#cutscene-game-caption');
  const status=document.querySelector('#cutscene-game-status');
  const canvas=document.querySelector('#viewport');
  const input=window.EngineInput?.instance;
  const restoreGameplay=input?.pushContext('Gameplay');
  let restoreCutscene;
  const command=action=>Module._engine_cutscene_game(action);
  const keydown=event=>{
    if(event.key==='Escape'&&restoreCutscene&&!event.repeat) {
      event.preventDefault();
      command(4);
    }
  };
  window.engineCutsceneReport=(phase,opened,ortho,overlay,audioBlocked,time,x,line,error)=>{
    const playing=phase===1;
    if(playing&&!restoreCutscene) restoreCutscene=input?.pushContext('Cutscene');
    if(!playing&&restoreCutscene) {
      restoreCutscene();
      restoreCutscene=undefined;
    }
    const message=error|| (audioBlocked?'Activate audio to resume the cutscene.'
      : playing?'Cutscene playing. Escape skips.'
      : opened?'Gate open. Move through with A/D or the buttons.'
      : 'Gate closed. Move with A/D or the buttons.');
    if(status.textContent!==message) status.textContent=message;
    if(caption.textContent!==line) caption.textContent=line;
    caption.hidden=!line;
    controls.dataset.phase=String(phase);
    controls.dataset.gate=opened?'open':'closed';
    controls.dataset.projection=ortho?'orthographic':'perspective';
    controls.dataset.overlay=String(overlay);
    controls.dataset.time=String(time);
    controls.dataset.playerX=String(x);
    for(const button of controls.querySelectorAll('[data-cutscene-command]')) {
      const action=Number(button.dataset.cutsceneCommand);
      button.disabled=[4,8,9].includes(action)?!playing:playing;
      if(action===9) button.hidden=!audioBlocked;
    }
  };
  window.engineCutsceneDisposed=()=>{
    restoreCutscene?.();
    restoreGameplay?.();
    document.removeEventListener('keydown',keydown);
    document.body.classList.remove('cutscene-game');
    controls.hidden=true;
    caption.hidden=true;
    delete window.engineCutsceneReport;
    delete window.engineCutsceneDisposed;
  };
  if(!command(0)) {
    window.engineCutsceneDisposed();
    document.body.dataset.defaultModel='error';
    return;
  }
  document.body.classList.add('cutscene-game');
  controls.hidden=false;
  document.querySelector('.scene-title h1').textContent='The Gate';
  document.querySelector('#scene-description').textContent='Three cutscenes. One gate to open.';
  canvas.setAttribute('aria-label','The Gate. Move with A and D.');
  for(const button of controls.querySelectorAll('[data-cutscene-command]'))
    button.onclick=()=>{command(Number(button.dataset.cutsceneCommand));canvas.focus();};
  document.addEventListener('keydown',keydown);
  document.body.dataset.defaultModel='ready';
}

if(new URLSearchParams(location.search).get('guiLayout')==='1') {
  document.querySelector('.camera-touch-controls').style.display='none';
}
const statusText = document.querySelector('#status');
const statusDot = document.querySelector('#status-dot');
let fatal = false;
let runtimeReady = false;
let paused = false;
let frames = 0;
let totalFrames = 0;
let statsTime = performance.now();
const clipToggle = document.querySelector('#clip-toggle');
const clipDownload = document.querySelector('#clip-download');
const clipStatus = document.querySelector('#clip-status');
const clipRecorder = new EngineClipRecorder.Recorder(canvas, {
  createAudioMix: () => EngineAudioDevices.captureMix(),
  onChange: snapshot => updateClipControls(snapshot),
});
let clipAvailable = false, clipUrl = '', linkedClip = null;

function updateClipControls({phase, message} = clipRecorder.snapshot()) {
  clipToggle.disabled = phase !== 'recording' && (!clipAvailable || phase === 'finishing');
  clipToggle.textContent = phase === 'recording' ? 'Stop Recording' : 'Record Clip';
  clipStatus.dataset.phase = phase;
  clipStatus.textContent = message;
  clipStatus.hidden = !message;
  const clip = clipRecorder.clip;
  if (clip === linkedClip) return;
  if (clipUrl) URL.revokeObjectURL(clipUrl);
  linkedClip = clip;
  clipUrl = clip ? URL.createObjectURL(clip.blob) : '';
  clipDownload.hidden = !clip;
  if (clip) {
    clipDownload.href = clipUrl;
    clipDownload.download = clip.filename;
  } else {
    clipDownload.removeAttribute('href');
  }
}

clipToggle.addEventListener('click', () => {
  if (clipRecorder.stop()) return;
  if (clipAvailable && clipRecorder.start()) canvas.focus({preventScroll: true});
});
const finishHiddenClip = () => clipRecorder.stop('Recording ended when the page was hidden.');
document.addEventListener('visibilitychange', () => { if (document.hidden) finishHiddenClip(); });
document.addEventListener('freeze', finishHiddenClip);
window.addEventListener('pagehide', finishHiddenClip);
canvas.addEventListener('webglcontextlost', () => clipRecorder.stop('Recording ended when graphics were interrupted.'));
window.EngineRecordClip = {snapshot: () => clipRecorder.snapshot()};

window.EngineQuality.installLifecycle(() => {
  statsTime = performance.now(); frames = 0;
});
window.engineLifecycle = snapshot => {
  window.__applicationSnapshot = snapshot;
  document.body.dataset.applicationState = ['created','running','paused','stopped'][snapshot.state];
  paused = snapshot.state === 2;
  const button = document.querySelector('#pause');
  button.textContent = paused ? 'Resume motion' : 'Pause motion';
  button.setAttribute('aria-pressed', String(paused));
  if (snapshot.state === 3) {
    runtimeReady = false;
    clipAvailable = false;
    clipRecorder.stop('Recording ended when the engine shut down.');
    updateClipControls();
    document.body.dataset.engine = 'stopped';
    for (const control of document.querySelectorAll('button,input,select')) {
      if (!control.matches('[data-preview-control], [data-clip-control]')) control.disabled = true;
    }
    statusText.textContent = 'Engine shut down';
  }
};
let assetActive = false;
let importBusy = false;
let importName = '';
let defaultModelStarted = false;
const importMessage = document.querySelector('#import-status');
window.engineStatus = (text, error = false) => {
  if (document.body.dataset.applicationState === 'stopped') return;
  fatal = error;
  const gpuReady = window.EngineQuality?.snapshot()?.state === 'ready';
  clipAvailable = !error && runtimeReady && gpuReady && clipRecorder.supported;
  clipToggle.title = clipRecorder.supported ? '' : 'This browser has no supported clip encoder.';
  if (error || !gpuReady) clipRecorder.stop('Recording ended when graphics were interrupted.');
  updateClipControls();
  statusText.textContent = text;
  statusDot.className = `dot ${error ? 'error' : 'ready'}`;
  document.body.dataset.engine = error ? 'error' : gpuReady ? 'ready' : 'recovering';
  for (const control of document.querySelectorAll('button:not([data-audio-control]):not(#retry-gpu), input:not([data-audio-control]), select')) {
    if (!control.matches('[data-preview-control], [data-clip-control]')) control.disabled = error || !runtimeReady || !gpuReady;
  }
  const capabilities = window.EngineQuality?.snapshot();
  if (capabilities?.shadows === false) {
    for (const id of ['shadows','shadow-lod','shadow-casting','shadow-receiving','shadow-culling','shadow-resolution','shadow-filter','quality-maps','quality-compressed']) document.querySelector(`#${id}`).disabled = true;
  }
  window.engineAnimationControls(!error && runtimeReady && gpuReady && !importBusy);
  window.engineMorphControls?.(!error && runtimeReady && gpuReady && !importBusy);
  window.engineMaterialControls?.(!error && runtimeReady && gpuReady && !importBusy);
  window.engineShipStressControls?.(!error && runtimeReady && gpuReady && !importBusy);
  if(window.__physicsSnapshot) window.enginePhysicsFinish?.(window.__physicsSnapshot);
  document.querySelector('#restore-demo').disabled = error || !runtimeReady || !gpuReady || !assetActive;
  document.querySelector('#apply-texture').disabled = error || !runtimeReady || !gpuReady || !assetActive;
  for (const id of ['reset-performance', 'export-performance']) document.querySelector(`#${id}`).disabled = error || !runtimeReady || !gpuReady || !window.EnginePerformance.snapshot().latest;
  if (!error && gpuReady && !defaultModelStarted) void loadDefaultModel();
};
window.engineStats = (meshes, lights, layers) => {
  frames++;
  const now = performance.now();
  clipRecorder.frame(now);
  document.body.dataset.frames = String(++totalFrames);
  document.body.dataset.layers = String(layers);
  if (now - statsTime >= 1000) {
    document.querySelector('#mesh-count').textContent = meshes;
    document.querySelector('#light-count').textContent = lights;
    document.querySelector('#fps').textContent = Math.round(frames * 1000 / (now - statsTime));
    frames = 0;
    statsTime = now;
  }
};
function resize() {
  if (runtimeReady && Module._engine_resize_quality) { Module._engine_resize_quality(); return; }
  // Bootstrap dimensions until the backend supplies its capability-constrained budget.
  const ratio = Math.min(window.EngineMobilePreview.pixelRatio(), 2);
  canvas.width = Math.max(1, Math.min(4096, Math.round(canvas.clientWidth * ratio)));
  canvas.height = Math.max(1, Math.min(4096, Math.round(canvas.clientHeight * ratio)));
}
new ResizeObserver(resize).observe(canvas);
window.addEventListener('resize', resize);
resize();
window.EngineInput.instance = new EngineInput.BrowserInput(canvas, {
  ready: () => runtimeReady && !fatal && EngineQuality.snapshot()?.state === 'ready',
  gui: () => window.EngineGui,
});
for (const [id,value] of [['camera-zoom-in',-1],['camera-zoom-out',1]]) {
  EngineInput.instance.attachControl(document.querySelector(`#${id}`), {
    action: EngineInput.Actions.Zoom, value:[value,0], context:'Camera',
  });
}
document.querySelector('#pause').addEventListener('click', event => {
  paused = !paused;
  Module._engine_pause(Number(paused));
  event.currentTarget.textContent = paused ? 'Resume motion' : 'Pause motion';
  event.currentTarget.setAttribute('aria-pressed', String(paused));
});
document.querySelector('#reset').addEventListener('click', () => EngineInput.instance.pulse(EngineInput.Actions.ResetCamera));
document.querySelector('#sun').addEventListener('change', event => Module._engine_light(0, Number(event.target.checked)));
document.querySelector('#shadows').addEventListener('change', event => Module._engine_shadows(Number(event.target.checked)));
document.querySelector('#shadows').checked=new URLSearchParams(location.search).get('shadows')!=='off';
document.querySelector('#point').addEventListener('change', event => Module._engine_light(1, Number(event.target.checked)));
window.engineImportStatus = (message, success, triangles, vertices, materials = 0, textures = 0) => {
  document.body.dataset.import = success ? 'success' : 'error';
  importMessage.classList.toggle('error', !success);
  importMessage.textContent = success ? `${importName} · ${triangles.toLocaleString()} triangles` : message;
  if (success) {
    assetActive = true;
    document.body.dataset.importedTriangles = String(triangles);
    document.body.dataset.importedVertices = String(vertices);
    document.body.dataset.importedTextures = String(textures);
    delete document.body.dataset.textureOverride;
    document.querySelector('#texture-info').textContent = `${materials} materials · ${textures} base-color textures${message ? ` · ${message}` : ''}`;
    document.querySelector('#assembly-node').hidden = true;
    document.querySelector('#imported-node').hidden = false;
    document.querySelector('#imported-name').textContent = importName;
    document.querySelector('#scene-description').textContent = `${importName} · imported model`;
  }
  document.querySelector('#restore-demo').disabled = !assetActive || fatal || importBusy;
  document.querySelector('#apply-texture').disabled = !assetActive || fatal || importBusy;
};
window.engineImportReset = () => {
  assetActive = false;
  document.body.dataset.import = 'restored';
  delete document.body.dataset.importedTriangles;
  delete document.body.dataset.importedVertices;
  delete document.body.dataset.importedTextures;
  delete document.body.dataset.textureOverride;
  importMessage.classList.remove('error');
  importMessage.textContent = 'Select an FBX, GLB, or WebEngine bundle · 32 MB each';
  document.querySelector('#texture-info').textContent = 'Embedded base-color textures load automatically.';
  document.querySelector('#assembly-node').hidden = false;
  document.querySelector('#imported-node').hidden = true;
  document.querySelector('#scene-description').textContent = 'Actors, components, and light in motion.';
  document.querySelector('#restore-demo').disabled = true;
  document.querySelector('#apply-texture').disabled = true;
};
document.querySelector('#import-fbx').addEventListener('click', () => document.querySelector('#fbx-file').click());
document.querySelector('#restore-demo').addEventListener('click', () => Module._engine_restore_demo());
async function loadFbxBytes(name, readBytes, companions = []) {
  if (importBusy || !runtimeReady || fatal) return false;
  importBusy = true; importName = name;
  window.engineAnimationControls(false);
  window.engineMorphControls?.(false);
  window.engineMaterialControls?.(false);
  window.engineShipStressControls?.(false);
  document.body.dataset.import = 'loading';
  document.querySelector('#import-fbx').disabled = true;
  document.querySelector('#restore-demo').disabled = true;
  document.querySelector('#apply-texture').disabled = true;
  importMessage.classList.remove('error');
  importMessage.textContent = `Loading ${name}…`;
  let pointer = 0;
  const measurement = window.EnginePerformance.beginAsset(name, /\.(glb|webengine\.zip)$/i.test(name) ? 'glb' : 'fbx');
  let loaded = false;
  const readStart = performance.now();
  let readFinished = false;
  try {
    window.engineTextureFiles = new Map();
    let companionBytes = 0;
    for (const file of companions) {
      companionBytes += file.size;
      if (file.size > 32 * 1024 * 1024 || companionBytes > 128 * 1024 * 1024) throw new Error('Companion images exceed the size limit (32 MB each, 128 MB total).');
      const key = file.name.toLowerCase();
      if (window.engineTextureFiles.has(key)) throw new Error(`Duplicate companion filename: ${file.name}`);
      window.engineTextureFiles.set(key, new Uint8Array(await file.arrayBuffer()));
    }
    const bytes = new Uint8Array(await readBytes());
    measurement.readMs = performance.now() - readStart;
    readFinished = true;
    measurement.fileBytes = bytes.byteLength;
    if (fatal) return false;
    if (!bytes.byteLength) throw new Error('Model file is empty.');
    if (bytes.byteLength > 32 * 1024 * 1024) throw new Error('Model file exceeds the 32 MB limit.');
    const copyStart = performance.now();
    pointer = Module._malloc(bytes.byteLength);
    if (!pointer) throw new Error('Not enough memory to import this model.');
    // Read the heap after malloc: allocation may have grown WebAssembly memory.
    Module.HEAPU8.set(bytes, pointer);
    measurement.copyMs = performance.now() - copyStart;
    loaded = (/\.(glb|webengine\.zip)$/i.test(name) ? Module._engine_import_glb : Module._engine_import_fbx)(pointer, bytes.byteLength) === 1;
    return loaded;
  } catch (error) {
    window.engineImportStatus(error.message || String(error), false);
    return false;
  } finally {
    if (!readFinished) measurement.readMs = performance.now() - readStart;
    if (pointer) Module._free(pointer);
    window.engineTextureFiles = null;
    importBusy = false;
    document.querySelector('#import-fbx').disabled = fatal;
    document.querySelector('#restore-demo').disabled = !assetActive || fatal;
    document.querySelector('#apply-texture').disabled = !assetActive || fatal;
    window.EnginePerformance.completeAsset(measurement, loaded);
    window.engineAnimationControls(runtimeReady && !fatal);
    window.engineMorphControls?.(runtimeReady && !fatal);
    window.engineMaterialControls?.(runtimeReady && !fatal);
    window.engineShipStressControls?.(runtimeReady && !fatal);
  }
}
const lakeDescription='Lake water · reflections, refraction, foam, underwater fog and caustics';
function selectWaterPreset(preset) {
  const control=document.querySelector('#water-preset');
  if(!Module._engine_water_preset(preset)) return false;
  const waterfall=preset>=34;
  const view=document.querySelector('#water-view');
  if(waterfall || control.dataset.waterfall==='true') view.value='0';
  view.querySelector('[value="8"]').hidden=!waterfall;
  control.value=String(preset);
  control.dataset.waterfall=String(waterfall);
  document.querySelector('#water-interactions').closest('label').style.display=waterfall ? 'none' : '';
  document.querySelector('#scene-description').textContent=waterfall ? 'Waterfall · drag to orbit the plunge pool'
    : preset>=30 ? 'Spectral ocean · wavelength cascades, persistent foam and vessel wakes' : lakeDescription;
  return true;
}
document.querySelector('#water-open').addEventListener('click',()=>{
  if(runtimeReady && Module._engine_water_demo(1)) {
    document.querySelector('#water-view').value='0';document.querySelector('#water-interactions').value='1';selectWaterPreset(0);
  }
});
document.querySelector('#water-return').addEventListener('click',()=>{
  if(runtimeReady && Module._engine_water_demo(0)) document.querySelector('#scene-description').textContent='Playground restored · drag to orbit';
});
document.querySelector('#water-view').addEventListener('change',event=>{if(runtimeReady) Module._engine_water_view(Number(event.target.value));});
document.querySelector('#water-interactions').addEventListener('change',event=>{if(runtimeReady) Module._engine_water_interactions(Number(event.target.value));});
document.querySelector('#water-preset').addEventListener('change',event=>{
  if(runtimeReady) selectWaterPreset(Number(event.target.value));
});
document.querySelector('#ocean-reset').addEventListener('click',()=>{
  if(!runtimeReady)return;
  const preset=Number(document.querySelector('#water-preset').value);
  if(preset>=30&&preset<=33) {Module._engine_water_preset(0);Module._engine_water_preset(preset);}
});
document.querySelector('#ocean-propulsion').addEventListener('change',event=>{if(runtimeReady)Module._engine_ocean_propulsion(event.target.checked?1:0);});
window.engineAiState = state => {
  window.__aiSnapshot=state;
  const names=['Patrol','Follow','Investigate','Return','Blocked','Move to destination'];
  const navigation=['idle','planning','moving','waiting to replan','arrived','goal unreachable','search budget exhausted','goal timed out','cancelled','waiting for rebuilt navigation'];
  document.querySelector('#ai-status').textContent=state.active
    ? `${names[state.state]} · ${navigation[state.navigationStatus]} · ${state.visible ? 'target visible' : 'target unseen'} · ${state.replans} replans`
    : 'AI demo stopped.';
};
window.engineNavmeshState = state => {
  window.__navmeshSnapshot=state;document.querySelector('#ai-navmesh').checked=state.enabled;
  document.querySelector('#ai-navmesh-status').textContent=state.enabled
    ? (state.ready ? `Revision ${state.revision} · ${state.polygons} walkable polygons · click ground to move · yellow shows the planned path` : `Revision ${state.revision} needs rebuilding · active routes stop before their next movement step`)
    : 'Enable navmesh navigation, then click walkable ground to choose a destination.';
};
document.querySelector('#ai-navmesh').addEventListener('change',event=>{
  if(runtimeReady) {if(!window.__aiSnapshot?.active) Module._engine_ai_demo(1);Module._engine_ai_navmesh(+event.target.checked);Module._engine_ai_snapshot();}
});
document.querySelector('#ai-navmesh-debug').addEventListener('change',event=>{if(runtimeReady)Module._engine_ai_navmesh_debug(+event.target.checked);});
for(const [id,action] of [['ai-door-close',10],['ai-door-open',11],['ai-floor-remove',12],['ai-floor-restore',13],['ai-navmesh-rebuild',14]]) {
  document.querySelector(`#${id}`).addEventListener('click',()=>{if(runtimeReady){Module._engine_ai_action(action);Module._engine_ai_snapshot();}});
}
document.querySelector('#ai-open').addEventListener('click',()=>{
  if(runtimeReady&&Module._engine_ai_demo(1)) document.querySelector('#scene-description').textContent='Game AI · patrol, perception and investigation';
});
document.querySelector('#ai-return').addEventListener('click',()=>{
  if(runtimeReady&&Module._engine_ai_demo(0)) document.querySelector('#scene-description').textContent='Playground restored · drag to orbit';
});
for(const [id,action] of [['ai-show',0],['ai-hide',1],['ai-remove',2],['ai-block',3],['ai-reset',4],['ai-away',5],['ai-move-blocker',6],['ai-seal',7],['ai-clear',8],['ai-retry',9]])
  document.querySelector(`#${id}`).addEventListener('click',()=>{if(runtimeReady) {Module._engine_ai_action(action);Module._engine_ai_snapshot();}});
setInterval(()=>{if(runtimeReady&&!fatal&&Module._engine_ai_snapshot&&document.body.dataset.engine==='ready') Module._engine_ai_snapshot();},250);
async function loadDefaultModel() {
  defaultModelStarted = true;
  if (new URLSearchParams(location.search).get('materialDeliveryTest')==='1') {
    const ok=Module._engine_material_delivery_fixture(1,0);
    document.body.dataset.defaultModel=ok?'ready':'error';
    document.querySelector('#scene-description').textContent='Material delivery acceptance';return;
  }
  if (['ai','navmesh'].includes(new URLSearchParams(location.search).get('scene'))) {
    const ok=Module._engine_ai_demo(1);document.body.dataset.defaultModel=ok ? 'ready' : 'error';
    if(ok&&new URLSearchParams(location.search).get('scene')==='navmesh') if(!Module._engine_ai_navmesh(1)) document.body.dataset.defaultModel='error';
    document.querySelector('#scene-description').textContent='Game AI · patrol, perception and investigation';return;
  }
  if (new URLSearchParams(location.search).get('scene') === 'terrain') {
    const ok=Module._engine_terrain_demo(1);document.body.dataset.defaultModel=ok ? 'ready' : 'error';
    document.querySelector('#scene-description').textContent='Terrain hills · solid ground, height queries and scene saves';return;
  }
  if (new URLSearchParams(location.search).get('fxTest') === '1') { document.body.dataset.defaultModel = 'ready'; return; }
  const waterParams=new URLSearchParams(location.search);
  const waterScene=waterParams.get('scene');
  if (waterScene==='water' || waterScene==='waterfall') {
    const drop=waterParams.get('drop');
    const waterfallPreset=waterParams.get('profile')==='clear' ? 37 : drop==='short' ? 35 : drop==='tall' ? 36 : 34;
    let ok=Module._engine_water_demo(1) && selectWaterPreset(waterScene==='waterfall' ? waterfallPreset : 0);
    if(ok && waterScene==='waterfall' && waterParams.get('view')==='side') {
      ok=Module._engine_water_view(8);
      if(ok) document.querySelector('#water-view').value='8';
    }
    document.body.dataset.defaultModel=ok ? 'ready' : 'error';
    return;
  }
  if (new URLSearchParams(location.search).get('scene') === 'materials') { Module._engine_material_scene(1); document.body.dataset.defaultModel = 'ready'; document.querySelector('#scene-description').textContent='Material showcase · drag to inspect surfaces'; return; }
  if (new URLSearchParams(location.search).get('scene') === 'physics') { Module._engine_physics_action(0,0); document.body.dataset.defaultModel = 'ready'; return; }
  const sceneName=new URLSearchParams(location.search).get('scene');
  if(sceneName==='cutscene-game') {
    initCutsceneGame();
    return;
  }
  if(sceneName==='render-surface'||sceneName==='gui-surface'||new URLSearchParams(location.search).get('renderSurfaceTest')==='1'){
    const gui=sceneName==='gui-surface';
    const ok=Module._engine_render_surface_fixture(gui ? 5 : 0);
    document.body.dataset.defaultModel=ok?'ready':'error';
    document.querySelector('#scene-description').textContent=gui ? 'Control boards · live GUI textures' : 'Dashboard monitor · live rear camera texture';
    return;
  }
  if(sceneName==='stone-arch'){
    const controls=document.getElementById('stone-arch');
    controls.hidden=false;
    const mode=document.getElementById('stone-arch-mode'),shot=document.getElementById('stone-arch-shot');
    const gpu=document.getElementById('stone-arch-gpu'),occluder=document.getElementById('stone-arch-occluder');
    const hierarchy=document.getElementById('stone-arch-hierarchy');
    if(new URLSearchParams(location.search).get('gpuHierarchy')==='1') {
      hierarchy.checked=true;gpu.checked=true;
    }
    const status=document.getElementById('stone-arch-stream-status');
    window.engineStoneArchStatus=stats=>{
      window.stoneArchStreamStats=stats;
      if(mode.value!=='3')return;
      const label=stats.error||`Coarse root resident · ${stats.pages}/${stats.total} fine pages · ${Math.round(stats.bytes/1024)} KiB · ${stats.pending} pending · ${stats.failed} failed`;
      if(status.textContent!==label)status.textContent=label;
    };
    document.getElementById('stone-arch-clear').onclick=()=>Module._engine_stone_arch_clear_pages();
    const applyGpu=()=>Module._engine_stone_arch_gpu(+gpu.checked,+occluder.checked);
    const apply=()=>{
      const ok=Module._engine_stone_arch(Number(mode.value),Number(shot.value));
      document.body.dataset.defaultModel=ok&&applyGpu()&&Module._engine_stone_arch_hierarchy(+hierarchy.checked)?'ready':'error';
    };
    mode.onchange=shot.onchange=apply;
    gpu.onchange=occluder.onchange=applyGpu;
    hierarchy.onchange=()=>{
      if(hierarchy.checked)gpu.checked=true;
      applyGpu();
      Module._engine_stone_arch_hierarchy(+hierarchy.checked);
    };
    document.querySelector('#scene-description').textContent='Stone arch · compare geometry detail from three fixed viewpoints';
    apply();return;
  }
  if(sceneName==='content-iteration'){document.body.dataset.defaultModel='ready';document.querySelector('#scene-description').textContent='Content iteration · source dependencies, safe hot reload and nested prefabs';return;}
  if(sceneName==='replay'){const ok=Module._engine_vehicle_course();if(ok){const drive=document.getElementById('vehicle-drive');if(drive){drive.checked=true;drive.dispatchEvent(new Event('change'));}}document.body.dataset.defaultModel=ok?'ready':'error';document.querySelector('#scene-description').textContent='Driving replay lab · record, inspect and race a non-colliding ghost';return;}
  if(sceneName==='cinematic'){document.body.dataset.defaultModel=Module._engine_cinematic_example()?'ready':'error';document.querySelector('#scene-description').textContent='Cinematic sequencer · camera cuts, performer motion, animation, sound and fountain';return;}
  if(sceneName==='audio'){document.body.dataset.defaultModel='ready';document.querySelector('#scene-description').textContent='Audio lab · wall occlusion, room reverb and streamed music';return;}
  if(sceneName==='volumetric-clouds'){document.body.dataset.defaultModel=Module._engine_cloud_demo()?'ready':'error';document.querySelector('#scene-description').textContent='Volumetric clouds · sunlit billows, self-shadowing and wind · orbit and pan to explore';return;}
  if(sceneName==='lighting'||sceneName==='lighting-zone'||sceneName==='lighting-detail'||sceneName==='dynamic-gi'||sceneName==='spotlight'||sceneName==='fog-doorway'||sceneName==='fog-water-test'||sceneName==='fog-shadow-test'||sceneName==='fog-milestone-test'||sceneName==='fog-profile'){document.body.dataset.defaultModel='ready';return;}
  if(sceneName==='crowd'){document.body.dataset.defaultModel=Module._engine_crowd_demo(1)?'ready':'error';document.querySelector('#scene-description').textContent='Crowd navigation · passing characters and a changing gate';window.EngineCrowd?.open();return;}
  if(sceneName==='prefabs'){document.body.dataset.defaultModel=Module._engine_prefab_demo()?'ready':'error';document.querySelector('#scene-description').textContent='Prefab assets · linked lanterns · variants and preserved instance overrides';return;}
  if(sceneName==='retarget'){document.body.dataset.defaultModel=Module._engine_retarget_demo()?'ready':'error';document.querySelector('#scene-description').textContent='Animation retargeting · blue source, gold destination · different limb lengths and bind orientations';return;}
  if(sceneName==='ik'){document.body.dataset.defaultModel=Module._engine_ik_demo()?'ready':'error';document.querySelector('#scene-description').textContent='Inverse kinematics · planted feet, hand reach and head aim · edit targets in the animation editor';return;}
  if(sceneName==='formula') {
    let pointer=0;
    try {
      window.EngineFormula?.loading('Loading your Formula 1 car…');
      const response=await fetch('assets/formula1-red-driving.glb');
      if(!response.ok)throw new Error(`Car model HTTP ${response.status}`);
      const bytes=new Uint8Array(await response.arrayBuffer());
      if(bytes.length>32*1024*1024)throw new Error('Circuit car exceeds its 32 MB budget.');
      pointer=Module._malloc(bytes.length);if(!pointer)throw new Error('Car allocation failed');
      Module.HEAPU8.set(bytes,pointer);
      window.EngineFormula?.loading('Preparing the circuit…');
      if(!Module._engine_formula_demo(pointer,bytes.length))throw new Error('Could not prepare the circuit. See console for details.');
      document.body.dataset.defaultModel='ready';
      document.querySelector('#scene-description').textContent='Formula circuit · closed-loop time trial';
      window.EngineFormula?.ready();
    }catch(error){document.body.dataset.defaultModel='error';window.EngineFormula?.loading(error.message,true);}
    finally{if(pointer)Module._free(pointer);}
    return;
  }
  const name=sceneName==='morph' ? 'morph_column_ascii.fbx' : sceneName==='skeleton' ? 'skeletal_column_ascii.fbx' : 'Knarr.fbx';
  document.querySelector('#scene-description').textContent=`Loading ${name}…`;
  const loaded = await loadFbxBytes(name, async () => {
    const response = await fetch(`assets/${name}`);
    if (!response.ok) throw new Error(`Could not load ${name} (HTTP ${response.status}). Rebuild the browser assets.`);
    return response.arrayBuffer();
  });
  document.body.dataset.defaultModel = loaded ? 'ready' : 'error';
  if (loaded && name === 'Knarr.fbx') Module._engine_ship_stress_cache_imported();
}
document.querySelector('#morph-demo').addEventListener('click',()=>loadFbxBytes('morph_column_ascii.fbx',async()=>{
  const response=await fetch('assets/morph_column_ascii.fbx');
  if(!response.ok) throw new Error('Could not load morph demo. Rebuild browser assets.');
  return response.arrayBuffer();
}));
document.querySelector('#skeletal-demo').addEventListener('click',()=>loadFbxBytes('skeletal_column_ascii.fbx',async()=>{
  const response=await fetch('assets/skeletal_column_ascii.fbx');
  if(!response.ok) throw new Error(`Could not load skeletal demo (HTTP ${response.status})`);
  return response.arrayBuffer();
}));
document.querySelector('#fbx-file').addEventListener('change', async event => {
  const files = [...event.target.files];
  const models = files.filter(file => /\.(fbx|glb|webengine\.zip)$/i.test(file.name));
  const file = models[0];
  event.target.value = ''; // Allow retrying the same file.
  if (!files.length || importBusy || !runtimeReady || fatal) return;
  if (models.length !== 1) { window.engineImportStatus('Choose one .fbx, .glb, or .webengine.zip file and any companion images.', false); return; }
  await loadFbxBytes(file.name, () => {
    if (file.size > 32 * 1024 * 1024) throw new Error('Model file exceeds the 32 MB limit.');
    return file.arrayBuffer();
  }, files.filter(image => image !== file));
});
window.engineTextureStatus = (message, success) => {
  document.body.dataset.texture = success ? 'success' : 'error';
  if (success) document.body.dataset.textureOverride = 'true';
  document.querySelector('#texture-info').textContent = message;
};
document.querySelector('#apply-texture').addEventListener('click', () => document.querySelector('#texture-file').click());
document.querySelector('#texture-file').addEventListener('change', async event => {
  const file = event.target.files[0]; event.target.value = '';
  if (!file || importBusy || !assetActive || fatal) return;
  importBusy = true;
  window.engineAnimationControls(false);
  window.engineMaterialControls?.(false);
  window.engineShipStressControls?.(false);
  for (const id of ['import-fbx', 'restore-demo', 'apply-texture']) document.querySelector(`#${id}`).disabled = true;
  let pointer = 0;
  const measurement = window.EnginePerformance.beginAsset(file.name, 'texture');
  let loaded = false;
  try {
    if (!file.size || file.size > 32 * 1024 * 1024) throw new Error('Texture is empty or exceeds the 32 MB limit.');
    const readStart = performance.now();
    const bytes = new Uint8Array(await file.arrayBuffer());
    measurement.readMs = performance.now() - readStart; measurement.fileBytes = bytes.byteLength;
    const copyStart = performance.now();
    pointer = Module._malloc(bytes.length);
    if (!pointer) throw new Error('Not enough memory to load this texture.');
    Module.HEAPU8.set(bytes, pointer);
    measurement.copyMs = performance.now() - copyStart;
    const decodeStart = performance.now();
    loaded = Module._engine_import_texture(pointer, bytes.length) === 1;
    measurement.native = {parseMs:0,decodeMs:performance.now()-decodeStart,convertMs:0,fitMs:0};
  } catch (error) { window.engineTextureStatus(error.message || String(error), false); }
  finally {
    if (pointer) Module._free(pointer);
    importBusy = false;
    for (const id of ['import-fbx', 'restore-demo', 'apply-texture']) document.querySelector(`#${id}`).disabled = fatal || (id !== 'import-fbx' && !assetActive);
    window.engineAnimationControls(runtimeReady && !fatal);
    window.engineMaterialControls?.(runtimeReady && !fatal);
    window.EnginePerformance.completeAsset(measurement, loaded);
    window.engineShipStressControls?.(runtimeReady && !fatal);
  }
});
// JavaScript hosts the page and input. C++ owns the scene, camera, lights, GPU resources, and draw calls.
window.Module = {
  canvas,
  onRuntimeInitialized() { runtimeReady = true; window.EngineTimeline?.ready(); EngineQuality.syncLifecycle(); },
  onAbort(reason) { window.engineStatus(`Engine stopped: ${reason}`, true); },
  printErr(message) { console.error(message); },
};
// The C++ facade selects WebGPU or WebGL 2; absence of WebGPU is recoverable.
const script = document.createElement('script');
script.src = 'webengine.js';
script.onerror = () => window.engineStatus('Engine build missing. Run scripts/build.ps1, then reload.', true);
document.head.append(script);

window.engineDetailSettings=()=>({
  lod:document.querySelector('#mesh-lod').checked,
  shadowLod:document.querySelector('#shadow-lod').checked,
  casting:document.querySelector('#shadow-casting').checked,
  receiving:document.querySelector('#shadow-receiving').checked,
  culling:document.querySelector('#shadow-culling').checked,
  resolution:Number(document.querySelector('#shadow-resolution').value),
  taps:Number(document.querySelector('#shadow-filter').value),
  shadows:document.querySelector('#shadows').checked,
});
for(const control of document.querySelectorAll('#detail-controls input,#detail-controls select')) control.addEventListener('change',()=>{
  const s=window.engineDetailSettings();
  EngineQuality.markCustom();
  Module._engine_detail_settings(+s.lod,+s.shadowLod,+s.casting,+s.receiving,s.resolution,s.taps,+s.culling);
});
