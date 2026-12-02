// Real browser/Wasm rendering and shared studio controls; fixture is synthetic.
const {chromium}=require('playwright');
const {PNG}=require('pngjs');
const fs=require('node:fs/promises'),assert=require('node:assert/strict');
const base=process.env.DEMO_URL||'http://127.0.0.1:8137';
const backend=process.env.BACKEND||'webgpu';
const evidence=process.env.EVIDENCE_DIR||`build/evidence/metahuman/${backend}`;
const headPackage=process.env.HEAD_PACKAGE;
function difference(a,b){a=PNG.sync.read(a);b=PNG.sync.read(b);assert.equal(a.width,b.width);assert.equal(a.height,b.height);let count=0;for(let y=0;y<a.height*.85;y++)for(let x=0;x<a.width;x++){const i=(y*a.width+x)*4;if(Math.abs(a.data[i]-b.data[i])+Math.abs(a.data[i+1]-b.data[i+1])+Math.abs(a.data[i+2]-b.data[i+2])>24)count++;}return count;}
(async()=>{
 await fs.mkdir(evidence,{recursive:true});
 const browser=await chromium.launch({headless:true,executablePath:process.env.BROWSER_EXECUTABLE,args:['--autoplay-policy=document-user-activation-required']});
 const result={backend,fixture:headPackage||'Synthetic validation rig, not production MetaHuman acceptance',checks:[],errors:[]};
 try{
  const page=await browser.newPage({viewport:{width:1280,height:900}});
  page.on('pageerror',error=>result.errors.push(error.message));
  await page.goto(`${base}/?renderer=${backend}`);await page.waitForFunction(()=>window.metahumanSnapshot?.ready,null,{timeout:90000});
  assert.equal((await page.evaluate(()=>window.metahumanSnapshot)).loaded,false);result.checks.push('Default studio awaits user head import');
  if(headPackage)await page.locator('#model').setInputFiles(headPackage);
  else await page.goto(`${base}/?renderer=${backend}&fixture=1`);
  await page.waitForFunction(()=>window.metahumanSnapshot?.ready&&window.metahumanSnapshot.loaded,null,{timeout:90000});
  assert.equal(await page.locator('#fixture-label').isVisible(),!headPackage);
  const snapshot=()=>page.evaluate(()=>window.metahumanSnapshot);
  const slider=async(id,value)=>{await page.locator('#'+id).evaluate((element,value)=>{element.value=value;element.dispatchEvent(new Event('input'));},String(value));};
  const canvas=page.locator('#viewport');let state=await snapshot();assert(state.vertices>0);assert(state.hairParts>0);
  assert.equal(await page.evaluate(()=>window.metahumanRenderState.backend),backend,'Requested renderer must be active');
  const neutral=await canvas.screenshot({path:`${evidence}/neutral.png`});
  await slider('smile',.9);await page.waitForFunction(()=>window.metahumanSnapshot.controls.MouthSmileLeft>.89);
  await page.waitForTimeout(100);const smile=await canvas.screenshot({path:`${evidence}/smile.png`});
  const smilePixels=difference(neutral,smile);result.smilePixels=smilePixels;assert(smilePixels>5,'Smile must change rendered geometry');
  await slider('smile',0);await slider('blink',1);await page.waitForFunction(()=>window.metahumanSnapshot.controls.EyeBlinkLeft===1);
  const blink=await canvas.screenshot({path:`${evidence}/blink.png`});result.blinkPixels=difference(neutral,blink);assert(result.blinkPixels>5,'Blink must change rendered geometry');
  await slider('blink',0);await page.locator('#gaze').check();await slider('gaze-x',.7);await slider('gaze-y',.3);
  await page.waitForFunction(()=>window.metahumanSnapshot.controls.EyeLookOutRight>.5&&window.metahumanSnapshot.controls.EyeLookUpLeft>.1);
  const gaze=await canvas.screenshot({path:`${evidence}/gaze.png`});result.gazePixels=difference(neutral,gaze);assert(result.gazePixels>5,'Gaze must change rendered eyes');result.checks.push('Imported geometry/hair rendered; expression, blink and gaze controls');
  await page.locator('#gaze').uncheck();await page.locator('#auto-blink').check();
  await page.waitForFunction(()=>window.metahumanSnapshot.controls.EyeBlinkLeft>.2,null,{timeout:6000});
  await page.locator('#auto-blink').uncheck();result.checks.push('Procedural blink continues without speech');
  const previous=await snapshot();await page.locator('#model').setInputFiles({name:'broken.wemh',mimeType:'application/octet-stream',buffer:Buffer.from('invalid package')});
  await page.waitForFunction(()=>document.getElementById('error').textContent.length>0);
  const preserved=await snapshot();assert.equal(preserved.vertices,previous.vertices);assert.equal(preserved.hairParts,previous.hairParts);assert(preserved.loaded);
  result.checks.push('Malformed import preserves current head and hair');
  await page.evaluate(()=>window.metahumanError(''));
  if(process.env.BRIDGE_URL){
   await page.locator('#bridge').fill(process.env.BRIDGE_URL);await page.locator('#replay').click();
   await page.waitForFunction(()=>window.metahumanSnapshot.state===2&&window.metahumanSnapshot.time>.3,null,{timeout:30000});
   await page.locator('#pause').click();await page.waitForTimeout(100);const frozen=await snapshot();await page.waitForTimeout(200);
   assert(Math.abs((await snapshot()).time-frozen.time)<.001);await page.locator('#pause').click();
   await page.waitForFunction(time=>window.metahumanSnapshot.time>time+.1,frozen.time);
   await page.locator('#stop').click();await page.waitForTimeout(100);assert.equal((await snapshot()).state,0);
   result.checks.push('HTTP replay PCM/facial curves, audio pause/resume and cancellation');
   if(process.env.INFER_WAV){
    await page.locator('#speech').setInputFiles(process.env.INFER_WAV);await page.locator('#infer').click();
    await page.waitForFunction(()=>window.metahumanSnapshot.state===2&&window.metahumanSnapshot.time>.2,null,{timeout:90000});
    result.inferenceSnapshot=await snapshot();await canvas.screenshot({path:`${evidence}/nvidia-speaking.png`});
    await page.locator('#stop').click();await page.waitForFunction(()=>window.metahumanSnapshot.state===0);result.checks.push('Live local NVIDIA inference streamed to rendered head');
   }
  }
  assert.equal(await page.locator('#error').textContent(),'');assert.deepEqual(result.errors,[]);
  if(headPackage){
   await page.goto(`${base}/?renderer=${backend}&head=..%2FGavin.wemh`);
   await page.waitForFunction(()=>document.getElementById('error').textContent.includes('head query'));
   assert.equal((await snapshot()).loaded,false);
   const basename=require('node:path').basename(headPackage);
   await page.goto(`${base}/?renderer=${backend}&head=${encodeURIComponent(basename)}`);
   await page.waitForFunction(()=>window.metahumanSnapshot?.ready&&window.metahumanSnapshot.loaded,null,{timeout:90000});
   await page.waitForTimeout(200);assert.equal((await snapshot()).error,'');
   result.checks.push('Safe basename query autoload; traversal query rejected');
  }
  result.snapshot=await snapshot();result.renderState=await page.evaluate(()=>window.metahumanRenderState);
  await page.locator('aside').evaluate(element=>element.scrollTop=0);
  await page.screenshot({path:`${evidence}/studio.png`});result.passed=true;console.log(JSON.stringify(result,null,2));
 }catch(error){result.failure=error.stack;throw error;}finally{await fs.writeFile(`${evidence}/report.json`,JSON.stringify(result,null,2));await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;});
