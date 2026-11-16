// Real browser rendering plus authoritative fixed-step Jolt boat diagnostics.
const assert=require('node:assert/strict'),fs=require('node:fs/promises'),path=require('node:path');
const {chromium}=require('playwright');
const dir=path.resolve(process.env.EVIDENCE_DIR||'build/evidence/buoyancy');
(async()=>{
 await fs.mkdir(dir,{recursive:true});const result={};
 const browser=await chromium.launch({headless:true,executablePath:process.env.BROWSER_EXECUTABLE});
 try {for(const backend of ['webgpu','webgl2']){
  const page=await browser.newPage({viewport:{width:1280,height:820}}),errors=[];
  page.on('pageerror',e=>errors.push(String(e)));
  await page.goto(`${process.env.DEMO_URL||'http://localhost:8200'}/?scene=water&renderer=${backend}&waterTest=1`);
  await page.waitForFunction(()=>document.body.dataset.engine==='ready'&&document.body.dataset.defaultModel==='ready',null,{timeout:120000});
  await page.evaluate(()=>Module._engine_pause(1));
  await page.locator('#water-preset').selectOption('30');
  const state=()=>page.evaluate(()=>Array.from({length:9},(_,i)=>Module._engine_ocean_boat_state(i)));
  const samples=[await state()];
  for(let t=.5;t<=6;t+=.5){assert.equal(await page.evaluate(t=>Module._engine_water_time_set(t),t),1);samples.push(await state());}
  const ys=samples.map(s=>s[1]),pitch=samples.map(s=>Math.abs(s[3])),roll=samples.map(s=>Math.abs(s[4]));
  assert(Math.max(...ys)-Math.min(...ys)>.2,'Missing heave');assert(Math.max(...pitch)>.03,'Missing pitch');assert(Math.max(...roll)>.03,'Missing roll');
  assert(samples.at(-1)[6]>250,'Buoyancy impulses not applied');assert(samples.every(s=>Math.abs(s[1]-s[7])<2),'Lost flotation');
  await page.locator('#viewport').screenshot({path:path.join(dir,`${backend}-floating.png`)});
  const paused=await state();await page.waitForTimeout(250);assert.deepEqual(await state(),paused,'Paused boat changed');
  await page.locator('#ocean-propulsion').uncheck();assert.equal(await page.evaluate(()=>Module._engine_water_time_set(9)),1);
  await page.locator('#viewport').screenshot({path:path.join(dir,`${backend}-drifting.png`)});
  // Actual Application scheduler, not only the deterministic inspection path.
  await page.evaluate(()=>Module._engine_pause(0));await page.waitForFunction(()=>Module._engine_ocean_boat_state(5)>9.2);
  await page.evaluate(()=>Module._engine_pause(1));const live=await state();assert(live[6]>paused[6]);
  await page.locator('#ocean-reset').click();assert.equal((await state())[5],0,'Reset did not reset physics clock');
  await page.locator('#water-return').click();assert.equal((await state())[6],0,'Return leaked boat');
  await page.locator('#water-open').click();await page.locator('#water-preset').selectOption('30');
  assert.equal(await page.evaluate(()=>Module._engine_water_time_set(1)),1);assert((await state())[6]>30,'Restart did not recreate buoyancy');
  assert.deepEqual(errors,[]);result[backend]={samples,live};await page.close();
 }}finally{await browser.close();}
 await fs.writeFile(path.join(dir,'browser-buoyancy.json'),JSON.stringify(result,null,2));console.log('Browser WebGPU/WebGL2 buoyancy, drift, pause, reset and restart passed.');
})().catch(e=>{console.error(e);process.exitCode=1;});
