// Real rendered spectral-ocean acceptance. Run each backend on fresh build assets.
const assert=require('node:assert/strict');
const fs=require('node:fs/promises'),path=require('node:path');
const {promisify}=require('node:util');
const execFile=promisify(require('node:child_process').execFile);
const dir=path.resolve(process.env.EVIDENCE_DIR||'build/evidence/ocean');
function changed(a,b,threshold=12){
  assert.equal(a.width,b.width);assert.equal(a.height,b.height);
  const sa=a.data.length/(a.width*a.height),sb=b.data.length/(b.width*b.height);let n=0;
  for(let y=Math.floor(a.height*.25);y<a.height*.93;y++)for(let x=Math.floor(a.width*.08);x<a.width*.9;x++){
    const ia=(y*a.width+x)*sa,ib=(y*b.width+x)*sb;
    let d=0;for(let c=0;c<3;c++)d+=Math.abs(a.data[ia+c]-b.data[ib+c]);if(d>threshold)n++;
  }return n;
}
function ppm(data){const h=/^P6\r?\n(\d+) (\d+)\r?\n255\r?\n/.exec(data.subarray(0,64).toString('ascii'));assert(h);return {width:+h[1],height:+h[2],data:data.subarray(h[0].length)};}
async function browserTests(){
  const {chromium}=require('playwright'),{PNG}=require('pngjs');
  const browser=await chromium.launch({headless:true,executablePath:process.env.BROWSER_EXECUTABLE});const result={};
  try{for(const backend of ['webgpu','webgl2']){
    const page=await browser.newPage({viewport:{width:1280,height:900},deviceScaleFactor:1});const errors=[];
    page.on('pageerror',e=>errors.push(String(e)));page.on('console',m=>{if(m.type()==='error'&&!/device was lost|context lost/i.test(m.text()))errors.push(m.text());});
    await page.route('https://fonts.googleapis.com/**',r=>r.fulfill({status:200,contentType:'text/css',body:''}));
    await page.goto(`${process.env.DEMO_URL||'http://localhost:8197'}/?scene=water&renderer=${backend}&waterTest=1&resilienceTest=1`);
    await page.waitForFunction(()=>document.body.dataset.defaultModel==='ready'&&document.body.dataset.engine==='ready',null,{timeout:120000});
    await page.addStyleTag({content:'.scene-title,.camera-touch-controls,.view-footer{display:none!important}'});
    const frames=async()=>{const f=await page.evaluate(()=>Number(document.body.dataset.frames));await page.waitForFunction(f=>Number(document.body.dataset.frames)>f+4,f);};
    const shot=async name=>{await frames();return PNG.sync.read(await page.locator('#viewport').screenshot({path:path.join(dir,`${backend}-${name}.png`)}));};
    const preset=async n=>{assert.equal(await page.evaluate(n=>Module._engine_water_preset(n),n),1);await frames();};
    const time=async t=>{assert.equal(await page.evaluate(t=>Module._engine_water_time_set(t),t),1);await frames();};
    const advance=async(from,to)=>{await page.evaluate(([from,to])=>{for(let t=from+1/30;t<to+1e-6;t+=1/30)if(Module._engine_water_time_set(t)!==1)throw Error('Ocean step failed');},[from,to]);await frames();};
    await page.evaluate(()=>{Module._engine_pause(1);Module._engine_water_interactions(0);});
    await time(0);await page.locator('#water-preset').selectOption('30');await frames();const first=await shot('spectral-t0');
    await advance(0,1);const later=await shot('spectral-t1');const animation=changed(first,later);assert(animation>1000,`${backend}: missing spectral motion (${animation})`);
    const revision=await page.evaluate(()=>Module._engine_ocean_revision());const paused=await shot('paused');
    assert.equal(await page.evaluate(()=>Module._engine_ocean_revision()),revision,'Paused ocean republished resources');assert(changed(later,paused,3)<20,'Paused ocean moved');
    const foam=await page.evaluate(()=>Module._engine_ocean_max_foam());assert(foam>0,'Compression did not generate retained foam');
    await preset(32);const noFoam=await shot('foam-off');const foamPixels=changed(later,noFoam,5);assert(foamPixels>50,`${backend}: foam control has no visible effect (${foamPixels})`);
    await preset(31);const single=await shot('one-cascade');assert(changed(noFoam,single)>300,'Cascade change has no visible effect');
    await time(0);await preset(33);await page.evaluate(()=>Module._engine_water_interactions(0));const flat=await shot('wake-flat');
    // Hidden static fixture source: changed pixels must come from the water, not a moving boat.
    await page.evaluate(()=>Module._engine_water_interactions(5));await advance(0,1);const wake=await shot('wakes-only');assert(changed(flat,wake,5)>100,'Propagated wake missing');
    await page.evaluate(()=>Module._engine_water_interactions(0));await advance(1,1.2);const retained=await shot('wakes-after');assert(changed(flat,retained,5)>50,'Wake disappeared when emitter was removed');
    await preset(30);await time(1);const stable=await shot('before-recovery');
    const generation=await page.evaluate(()=>EngineQuality.snapshot().generation);await page.evaluate(()=>Module._engine_lose_gpu());
    await page.waitForFunction(g=>EngineQuality.snapshot().generation>g&&EngineQuality.snapshot().state==='ready',generation,{timeout:120000});
    const restored=await shot('after-recovery');assert(changed(stable,restored,3)<20,'Recovery changed paused spectral water');
    assert.equal(await page.evaluate(()=>Module._engine_msaa(4)),1);await shot('msaa-four');
    assert.equal(await page.evaluate(()=>Module._engine_view_mode(2)),1);await shot('ordered-views');await page.evaluate(()=>Module._engine_view_mode(0));
    assert.equal(await page.evaluate(()=>Module._engine_water_view(1)),1);await shot('underwater');await page.evaluate(()=>Module._engine_water_view(0));
    await page.setViewportSize({width:1030,height:760});await shot('resized');
    const quality=await page.evaluate(()=>EngineQuality.snapshot());assert.equal(quality.backend,backend);assert.equal(quality.effectiveMsaaSamples,quality.msaa4x?4:1);
    await page.locator('#water-preset').selectOption('30');await frames();await page.locator('#ocean-reset').click();await frames();
    assert.equal(await page.evaluate(()=>Module._engine_ocean_max_foam()),0,'Reset control retained old foam');
    await preset(0);await time(0);const ordinary=await shot('ordinary-restored');
    await preset(30);await page.locator('#water-return').click();await frames();await page.locator('#water-open').click();
    await page.evaluate(()=>Module._engine_water_interactions(0));await time(0);const restarted=await shot('ordinary-restarted');
    assert.equal(await page.evaluate(()=>Module._engine_ocean_revision()),0,'Restart retained ocean runtime');
    assert(changed(ordinary,restarted,3)<20,'Restart retained displaced spectral mesh in ordinary water');
    assert.equal(await page.evaluate(()=>Module._engine_water_time_set(NaN)),0);assert.deepEqual(errors,[]);
    result[backend]={animationPixels:animation,foamPixels,maxFoam:foam,pausedRevision:revision,quality};await page.close();
  }}finally{await browser.close();}return result;
}
async function windowsTests(executable){const result={};for(const backend of ['dawn','d3d12']){
  const folder=path.join(dir,backend);await fs.mkdir(folder,{recursive:true});
  const {stdout}=await execFile(path.resolve(executable),['--backend',backend,'--ocean-smoke',folder],{timeout:600000,windowsHide:true});
  const read=async n=>ppm(await fs.readFile(path.join(folder,`${n}.ppm`)));
  const first=await read('spectral-t0'),later=await read('spectral-t1'),paused=await read('paused');
  const animation=changed(first,later);assert(animation>300,`${backend}: missing spectral animation (${animation})`);assert(changed(later,paused,3)<20,'Paused native ocean moved');
  const foamPixels=changed(later,await read('foam-off'),5);assert(foamPixels>30,`${backend}: foam missing (${foamPixels})`);
  const shorelinePixels=changed(await read('shoreline-mask'),await read('shoreline-mask-off'),5);
  assert(shorelinePixels>300,`${backend}: explicit shoreline coverage missing (${shorelinePixels})`);
  assert(changed(later,await read('one-cascade'))>100,'Native cascades missing');
  const flat=await read('wake-flat');assert(changed(flat,await read('wakes-only'),5)>50,'Native wake missing');assert(changed(flat,await read('wakes-after'),5)>30,'Native retained wake missing');
  for(const name of ['underwater','msaa-four','resized'])await read(name);
  const diagnostics=JSON.parse(await fs.readFile(path.join(folder,'diagnostics.json'),'utf8'));
  const states=Object.fromEntries(diagnostics.cases.map(c=>[c.name,c]));
  assert.equal(JSON.parse(states['spectral-t1'].renderState).backend,backend==='dawn'?'webgpu':'d3d12');
  assert.equal(states['spectral-t1'].revision,states.paused.revision,'Native pause rebuilt ocean resources');
  const floats=['spectral-t1','buoyancy-t3','buoyancy-t6','buoyancy-drift'].map(n=>states[n]);
  assert(floats.every(s=>s&&s.wetSteps>20),'Native boat has no buoyancy impulses');
  assert(Math.max(...floats.map(s=>s.boatY))-Math.min(...floats.map(s=>s.boatY))>.2,'Native boat did not heave');
  assert(floats.some(s=>Math.abs(s.pitch)>.03)&&floats.some(s=>Math.abs(s.roll)>.03),'Native boat did not pitch/roll');
  assert.equal(states.paused.boatY,states['spectral-t1'].boatY,'Paused native boat moved');
  assert(states['buoyancy-live'].wetSteps>states['buoyancy-drift'].wetSteps,'Native Application did not step buoyancy');
  assert(states['spectral-t1'].maxFoam>0);assert.equal(states['one-cascade'].cascades,1);
  assert.equal(states['msaa-four'].effectiveMsaaSamples,4);assert.equal(states.resized.width,800);assert.equal(states.resized.heightPixels,520);
  result[backend]={animationPixels:animation,foamPixels,shorelinePixels,maxFoam:states['spectral-t1'].maxFoam,effectiveMsaaSamples:states['msaa-four'].effectiveMsaaSamples,output:stdout};
}return result;}
(async()=>{await fs.mkdir(dir,{recursive:true});const [target,exe]=process.argv.slice(2);assert(target==='browser'||(target==='windows'&&exe),'Usage: ocean-smoke.cjs browser | windows <water.exe>');const result=target==='browser'?await browserTests():await windowsTests(exe);await fs.writeFile(path.join(dir,`${target}-results.json`),JSON.stringify(result,null,2));console.log(JSON.stringify(result,null,2));})().catch(e=>{console.error(e);process.exitCode=1;});
