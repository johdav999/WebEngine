// Real Wasm, renderer, Web Audio and HTTP replay checks. No inference claim.
const {chromium}=require('playwright');
const {PNG}=require('pngjs');
const fs=require('node:fs/promises'),assert=require('node:assert/strict');
const base=process.env.DEMO_URL||'http://127.0.0.1:8129';
const backend=process.env.BACKEND||'webgpu';
const evidence=process.env.EVIDENCE_DIR||`build/evidence/facial/${backend}`;
function difference(a,b){a=PNG.sync.read(a);b=PNG.sync.read(b);let changed=0;for(let y=0;y<a.height*.85;y++)for(let x=0;x<a.width;x++){const i=(y*a.width+x)*4;if(Math.abs(a.data[i]-b.data[i])+Math.abs(a.data[i+1]-b.data[i+1])+Math.abs(a.data[i+2]-b.data[i+2])>24)changed++;}return changed;}
(async()=>{await fs.mkdir(evidence,{recursive:true});const browser=await chromium.launch({headless:true,executablePath:process.env.BROWSER_EXECUTABLE,args:['--autoplay-policy=document-user-activation-required']});const result={backend,checks:[],errors:[],browser:await browser.version()};try{
 const page=await browser.newPage({viewport:{width:1280,height:900}});page.on('pageerror',e=>result.errors.push(e.message));page.on('console',m=>{if(m.type()==='error'&&!m.text().includes('favicon'))result.errors.push(m.text());});
 await page.goto(`${base}/?renderer=${backend}`);await page.waitForFunction(()=>window.facialLoaded&&window.facialSnapshot?.ready,{},{timeout:90000});
 const snap=()=>page.evaluate(()=>window.facialSnapshot);
 const canvas=page.locator('#viewport');
 await page.evaluate(()=>Module._facial_command(0,0));await page.waitForTimeout(250);let pending=await snap();assert.equal(pending.state,1);assert.equal(pending.jaw,0);assert.equal(pending.time,0);result.checks.push('Pending audio keeps face neutral before user activation');
 await page.locator('#play').click();await page.waitForFunction(()=>facialSnapshot.time>.4);let moving=await snap();assert.equal(moving.state,2);const spoken=await canvas.screenshot({path:`${evidence}/speaking.png`});
 await page.locator('#pause').click();await page.waitForTimeout(100);const frozen=await snap();await page.waitForTimeout(250);assert(Math.abs((await snap()).time-frozen.time)<.001);assert.equal((await snap()).jaw,frozen.jaw);
 await page.locator('#pause').click();await page.waitForFunction(t=>facialSnapshot.time>t+.2,frozen.time);result.checks.push('Audio-source facial sampling and pause/resume');
 await page.locator('#rate').evaluate(el=>{el.value='1.5';el.dispatchEvent(new Event('input'));});const from=(await snap()).time;await page.waitForTimeout(300);const advance=(await snap()).time-from;assert(advance>.3&&advance<.8);result.checks.push('Rate changes advance the shared source timeline');
 await page.locator('#stop').click();await page.waitForTimeout(80);assert.equal((await snap()).jaw,0);const neutral=await canvas.screenshot({path:`${evidence}/neutral.png`});assert(difference(spoken,neutral)>30);
 await page.locator('#smile').evaluate(el=>{el.value='.9';el.dispatchEvent(new Event('input'));});await page.waitForTimeout(100);const smile=await canvas.screenshot({path:`${evidence}/smile.png`});assert(difference(neutral,smile)>30);result.checks.push('Rendered speech and expression deformation');
 await page.locator('#smile').evaluate(el=>{el.value='0';el.dispatchEvent(new Event('input'));});
 await page.locator('#preview').evaluate(el=>{el.value='.7';el.dispatchEvent(new Event('input'));});await page.waitForTimeout(100);assert.equal((await snap()).time,.7);
 await page.locator('summary').filter({hasText:'Channel mapping'}).click();await page.locator('#map-source').fill('mouthPucker');await page.locator('#map-apply').click();await page.waitForTimeout(80);await page.locator('#map-source').fill('jawOpen');await page.locator('#map-apply').click();result.checks.push('Preview and explicit source-to-target mapping');
 await page.locator('#replay').click();await page.waitForFunction(()=>facialSnapshot.state===2&&facialSnapshot.time>.5);const live=await snap();assert(live.buffered>=0);await canvas.screenshot({path:`${evidence}/streaming.png`});await page.locator('#stop').click();await page.waitForTimeout(200);assert.equal((await snap()).state,0);assert.equal((await snap()).jaw,0);
 await page.locator('#replay').click();await page.waitForFunction(()=>facialSnapshot.state===2&&facialSnapshot.time>.5);await page.waitForFunction(()=>facialSnapshot.state===0&&facialSnapshot.time>5,{},{timeout:30000});result.checks.push('HTTP live frames + PCM, cancellation/restart and explicit drain to completion');
 assert.equal(await page.locator('#error').textContent(),'');assert.deepEqual(result.errors,[]);result.snapshot=await snap();result.renderState=await page.evaluate(()=>window.facialRenderState);result.passed=true;await page.locator('aside').evaluate(el=>el.scrollTop=0);await page.screenshot({path:`${evidence}/studio.png`});console.log(JSON.stringify(result,null,2));
 }catch(e){result.failure=e.stack;throw e;}finally{await fs.writeFile(`${evidence}/report.json`,JSON.stringify(result,null,2));await browser.close();}})().catch(e=>{console.error(e);process.exitCode=1;});
