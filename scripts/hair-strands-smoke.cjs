// Actual imported groom acceptance; no synthetic or card fallback is accepted.
// NODE_PATH must provide playwright/pngjs. HEAD_PACKAGE is required.
const {chromium}=require('playwright');
const {PNG}=require('pngjs');
const fs=require('node:fs/promises'),path=require('node:path'),assert=require('node:assert/strict');
const {createReadStream}=require('node:fs'),{createHash}=require('node:crypto');
const base=process.env.DEMO_URL||'http://127.0.0.1:8137';
const backend=process.env.BACKEND||'webgpu';
const evidence=process.env.EVIDENCE_DIR||`build/evidence/hair-v2/${backend}`;
const headPackage=process.env.HEAD_PACKAGE;
function difference(a,b){
  a=PNG.sync.read(a);b=PNG.sync.read(b);assert.equal(a.width,b.width);assert.equal(a.height,b.height);
  let count=0;
  // Exclude the changing diagnostic text at the bottom of the canvas.
  for(let y=0;y<a.height*.85;y++)for(let x=0;x<a.width;x++){
    const i=(y*a.width+x)*4;
    if(Math.abs(a.data[i]-b.data[i])+Math.abs(a.data[i+1]-b.data[i+1])+Math.abs(a.data[i+2]-b.data[i+2])>24)count++;
  }
  return count;
}
function requireStrands(s){
  assert(s.loaded,'A real head must be loaded');
  assert(s.strandParts>0,'Expected strand parts; cards are not an acceptable substitute');
  assert.equal(s.strandCount,33322,'Expected the denser default Gavin groom');
  assert(s.strandVertices>s.strandCount,'Expected generated strand surface geometry');
  assert.equal(s.cardParts,0,'Acceptance package must use strands without card substitution');
  assert(Number.isFinite(s.strandChecksum),'Missing/nonfinite strand-only pose checksum');
}
(async()=>{
  assert(headPackage,'Set HEAD_PACKAGE to a prepared real MetaHuman strand package');
  assert(['webgpu','webgl2'].includes(backend),'BACKEND must be webgpu or webgl2');
  await fs.mkdir(evidence,{recursive:true});
  const hash=createHash('sha256');for await(const chunk of createReadStream(headPackage))hash.update(chunk);
  const result={backend,headPackage,headPackageSha256:hash.digest('hex'),headPackageBytes:(await fs.stat(headPackage)).size,checks:[],errors:[],passed:false};
  const servedUrl=new URL('assets/metahuman/GavinStrands.wemh',base.endsWith('/')?base:base+'/').href;
  const served=await fetch(servedUrl);assert.equal(served.status,200,'Default strand package must be served');
  const servedHash=createHash('sha256');let servedBytes=0;
  for await(const chunk of served.body){servedHash.update(chunk);servedBytes+=chunk.byteLength;}
  result.servedPackage={url:servedUrl,sha256:servedHash.digest('hex'),bytes:servedBytes};
  assert.equal(result.servedPackage.sha256,result.headPackageSha256,'Served default must match the prepared package');
  assert.equal(servedBytes,result.headPackageBytes);
  const browser=await chromium.launch({headless:true,executablePath:process.env.BROWSER_EXECUTABLE,args:['--autoplay-policy=document-user-activation-required']});
  let page;
  try{
    page=await browser.newPage({viewport:{width:1280,height:900}});page.setDefaultTimeout(30000);
    page.on('pageerror',error=>result.errors.push(error.message));
    page.on('response',response=>{if(response.url()===servedUrl)result.defaultPackageStatus=response.status();});
    await page.goto(`${base}/?renderer=${backend}`);
    await page.waitForFunction(()=>window.metahumanSnapshot?.ready,null,{timeout:120000});
    await page.waitForFunction(()=>window.metahumanSnapshot?.loaded||document.getElementById('error').textContent.length>0,null,{timeout:120000});
    assert.equal(await page.locator('#error').textContent(),'');
    assert.equal(await page.locator('#model').evaluate(e=>e.files.length),0,'Default head must not require a file picker');
    assert.equal(result.defaultPackageStatus,200,'Studio must autoload the served default package');
    const snapshot=()=>page.evaluate(()=>window.metahumanSnapshot);
    const slider=async(id,value)=>page.locator('#'+id).evaluate((e,v)=>{e.value=v;e.dispatchEvent(new Event('input'));},String(value));
    result.defaultSnapshot=await snapshot();requireStrands(result.defaultSnapshot);
    assert.equal(result.defaultSnapshot.hairPhysics,true,'Default Gavin must enable scalp physics');
    const physics=page.locator('#hair-physics');
    await physics.uncheck();
    await page.waitForFunction(()=>window.metahumanSnapshot.hairPhysics===false);
    let state=await snapshot();requireStrands(state);result.neutralSnapshot=state;
    result.renderState=await page.evaluate(()=>window.metahumanRenderState);
    assert.equal(result.renderState.backend,backend,'The requested hardware renderer must be active');
    const canvas=page.locator('#viewport');
    const neutral=await canvas.screenshot({path:path.join(evidence,'neutral.png')});
    result.checks.push('No-head URL autoloads the exact prepared Gavin strand package, with zero cards and physics enabled');

    // Presentation-only visibility and camera orbit prove the submitted strands
    // contribute pixels from several directions without changing binding state.
    const visibility=page.locator('#hair-visible');
    assert.equal(await visibility.count(),1,'The studio must expose strand visibility');
    result.hairPixels={};
    for(const [view,angle] of [['front',0],['side',90],['back',180]]){
      await slider('view-angle',angle);await page.waitForTimeout(150);
      const before=await snapshot();requireStrands(before);
      assert.equal(before.strandChecksum,result.neutralSnapshot.strandChecksum,'Camera movement must not change strand state');
      const visible=await canvas.screenshot({path:path.join(evidence,`hair-${view}.png`)});
      await visibility.uncheck();await page.waitForTimeout(150);
      const hidden=await canvas.screenshot({path:path.join(evidence,`hair-${view}-hidden.png`)});
      const hiddenState=await snapshot();requireStrands(hiddenState);
      assert.equal(hiddenState.strandChecksum,before.strandChecksum,'Hiding hair must not mutate strand state');
      assert.equal(hiddenState.hairVisible,false);
      result.hairPixels[view]=difference(visible,hidden);assert(result.hairPixels[view]>50,`${view}: strands must contribute visible pixels`);
      await visibility.check();await page.waitForTimeout(150);
    }
    await slider('view-angle',0);await page.waitForTimeout(150);
    result.checks.push('Front/side/back visible strand pixels; camera/visibility do not mutate strand state');

    await slider('smile',.9);
    await page.waitForFunction(()=>window.metahumanSnapshot.controls.MouthSmileLeft>.89);
    await page.waitForTimeout(100);
    state=await snapshot();requireStrands(state);
    result.smileStrandDelta=Math.abs(state.strandChecksum-result.neutralSnapshot.strandChecksum);
    assert(result.smileStrandDelta>1e-8,'Facial expression must deform attached strand roots');
    const smile=await canvas.screenshot({path:path.join(evidence,'smile.png')});
    result.smilePixels=difference(neutral,smile);assert(result.smilePixels>5);
    result.checks.push('Facial expression moves attached strand geometry and changes the rendered face');
    await slider('smile',0);await slider('blink',1);
    await page.waitForFunction(()=>window.metahumanSnapshot.controls.EyeBlinkLeft===1);
    const blink=await canvas.screenshot({path:path.join(evidence,'blink.png')});
    result.blinkPixels=difference(neutral,blink);assert(result.blinkPixels>5);
    await slider('blink',0);await page.locator('#gaze').check();
    await slider('gaze-x',.7);await slider('gaze-y',.3);
    await page.waitForFunction(()=>window.metahumanSnapshot.controls.EyeLookOutRight>.5&&window.metahumanSnapshot.controls.EyeLookUpLeft>.1);
    const gaze=await canvas.screenshot({path:path.join(evidence,'gaze.png')});
    result.gazePixels=difference(neutral,gaze);assert(result.gazePixels>5);requireStrands(await snapshot());
    await page.locator('#gaze').uncheck();result.checks.push('Blink and gaze remain functional with the imported groom');

    await slider('hair-wind',3);await physics.check();
    await page.waitForFunction(()=>window.metahumanSnapshot.hairPhysics&&window.metahumanSnapshot.hairSimulationSteps>0&&window.metahumanSnapshot.hairDisplacement>1e-6,null,{timeout:30000});
    result.windSnapshot=await snapshot();requireStrands(result.windSnapshot);
    assert(result.windSnapshot.hairDisplacement<=.0121,'Gavin simulation must respect its authored displacement limit');
    await canvas.screenshot({path:path.join(evidence,'wind.png')});
    await page.locator('#pause').click();await page.waitForTimeout(150);
    const physicsFrozen=await snapshot();await page.waitForTimeout(250);
    const stillFrozen=await snapshot();
    assert.equal(stillFrozen.hairSimulationSteps,physicsFrozen.hairSimulationSteps,'Paused presentation must stop simulation steps');
    assert.equal(stillFrozen.strandChecksum,physicsFrozen.strandChecksum,'Paused presentation must preserve hair geometry');
    result.pausedPhysics={steps:physicsFrozen.hairSimulationSteps,checksum:physicsFrozen.strandChecksum};
    await page.locator('#pause').click();
    await page.waitForFunction(steps=>window.metahumanSnapshot.hairSimulationSteps>steps,physicsFrozen.hairSimulationSteps);
    await visibility.uncheck();const hiddenPhysics=await snapshot();
    await page.waitForFunction(steps=>window.metahumanSnapshot.hairSimulationSteps>steps,hiddenPhysics.hairSimulationSteps);
    result.hiddenPhysicsSnapshot=await snapshot();
    assert.equal(result.hiddenPhysicsSnapshot.hairVisible,false);
    await slider('view-angle',70);const orbited=await snapshot();
    await page.waitForFunction(steps=>window.metahumanSnapshot.hairSimulationSteps>steps,orbited.hairSimulationSteps);
    await visibility.check();await slider('view-angle',0);await slider('hair-wind',.2);
    result.checks.push('Wind moves bounded scalp physics; pause freezes it; hiding hair and orbiting do not stop simulation');

    await page.waitForFunction(()=>!document.getElementById('play').disabled);
    assert.equal(await page.locator('#speech').evaluate(e=>e.files.length),0);
    await page.locator('#play').click();
    await page.waitForFunction(()=>window.metahumanSnapshot.state===2&&window.metahumanSnapshot.time>.4);
    result.speakingSnapshot=await snapshot();requireStrands(result.speakingSnapshot);
    await canvas.screenshot({path:path.join(evidence,'speech.png')});
    await page.locator('#pause').click();await page.waitForTimeout(100);
    const frozen=await snapshot();await page.waitForTimeout(200);
    assert(Math.abs((await snapshot()).time-frozen.time)<.001,'Paused audio must not advance');
    await page.locator('#pause').click();
    await page.waitForFunction(t=>window.metahumanSnapshot.time>t+.1,frozen.time);
    await page.locator('#stop').click();await page.waitForFunction(()=>window.metahumanSnapshot.state===0);
    result.checks.push('Bundled speech playback, pause/resume and cancellation preserve strands');

    const previous=await snapshot();
    await page.locator('#model').setInputFiles({name:'broken.wemh',mimeType:'application/octet-stream',buffer:Buffer.from('invalid groom package')});
    await page.waitForFunction(()=>document.getElementById('error').textContent.length>0);
    const preserved=await snapshot();requireStrands(preserved);
    for(const field of ['strandParts','strandCount','strandVertices','cardParts'])assert.equal(preserved[field],previous[field]);
    result.checks.push('Failed replacement preserves the active head and groom');
    await page.evaluate(()=>window.metahumanError(''));
    assert.deepEqual(result.errors,[]);result.snapshot=await snapshot();
    await page.locator('aside').evaluate(e=>e.scrollTop=0);
    await page.screenshot({path:path.join(evidence,'studio.png')});result.passed=true;
    console.log(JSON.stringify(result,null,2));
  }catch(error){
    result.failure=error.stack;
    if(page)try{result.failureSnapshot=await page.evaluate(()=>window.metahumanSnapshot);await page.screenshot({path:path.join(evidence,'failure.png')});}catch{}
    throw error;
  }finally{await fs.writeFile(path.join(evidence,'report.json'),JSON.stringify(result,null,2));await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;});
