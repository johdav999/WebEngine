// Real local NVIDIA inference with the studio's bundled WAV; never substitutes replay.
const {chromium}=require('playwright');
const fs=require('node:fs/promises'),assert=require('node:assert/strict');
const backend=process.env.BACKEND||'webgpu';
const base=process.env.DEMO_URL||'http://127.0.0.1:8137';
const fullBody=process.env.FULL_BODY==='1';
const checkWelcomeSilence=process.env.CHECK_WELCOME_SILENCE==='1';
const evidence=process.env.EVIDENCE_DIR||`build/evidence/metahuman/inference-recovery-${backend}`;
(async()=>{
  await fs.mkdir(evidence,{recursive:true});
  const result={backend,fullBody,checks:[],errors:[],passed:false};
  const browser=await chromium.launch({headless:true,executablePath:process.env.BROWSER_EXECUTABLE,
    args:['--autoplay-policy=document-user-activation-required']});
  try{
    const page=await browser.newPage({viewport:{width:1280,height:900}});
    page.on('pageerror',error=>result.errors.push(error.message));
    let inferenceResponse,inferenceUploads=0;
    page.on('request',request=>{if(new URL(request.url()).pathname==='/infer')++inferenceUploads;});
    page.on('response',response=>{if(new URL(response.url()).pathname==='/infer'){result.inferenceStatus=response.status();inferenceResponse=response;}});
    const checkSilence=async()=>{
      const samples=[];
      for(const [from,to] of [[1.58,1.92],[9.01,9.35]]){
        const handle=await page.waitForFunction(([start,end])=>{
          const frame=window.metahumanSnapshot;
          if(frame?.state!==2||frame.time<start||frame.time>end)return false;
          return {time:frame.time,jaw:frame.controls.JawOpen,tongue:frame.controls.TongueDown};
        },[from,to],{timeout:45000});
        const sample=await handle.jsonValue();
        await handle.dispose();
        assert.equal(sample.jaw,0,'Jaw must rest in the silent part of the welcome WAV');
        assert.equal(sample.tongue,0,'Tongue must rest in the silent part of the welcome WAV');
        samples.push(sample);
      }
      return samples;
    };
    await page.goto(`${base}/?renderer=${backend}${fullBody?'&body=1':''}${process.env.HEAD_NAME?'&head='+encodeURIComponent(process.env.HEAD_NAME):''}`);
    await page.waitForFunction(()=>window.metahumanSnapshot?.loaded&&!document.getElementById('infer').disabled,null,{timeout:120000});
    assert.equal(await page.evaluate(()=>window.metahumanRenderState.backend),backend);
    result.character=await page.locator('#character-name').textContent();
    if(process.env.EXPECTED_CHARACTER)assert(result.character.startsWith(process.env.EXPECTED_CHARACTER));
    if(!process.env.HEAD_NAME){const initial=await page.evaluate(()=>window.metahumanSnapshot);assert(initial.strandCount>0);assert.equal(initial.cardParts,0);result.defaultStrandCount=initial.strandCount;}
    assert.equal(await page.locator('#speech').evaluate(e=>e.files.length),0);
    if(fullBody){
      await page.waitForFunction(()=>window.metahumanSnapshot.characterView===1);
      assert.equal(await page.locator('#dialogue').inputValue(),'0');
      assert.match(await page.locator('#recording-name').textContent(),/Welcome to Web Engine/);
      await page.locator('#character-view').selectOption('2');
      await page.waitForFunction(()=>window.metahumanSnapshot.characterView===2);
      await page.locator('#play').click();
      await page.waitForFunction(()=>window.metahumanSnapshot.state===2&&window.metahumanSnapshot.time>.5);
      const baked=await page.evaluate(()=>window.metahumanSnapshot);
      assert(baked.bodyRevision>0&&baked.controls.JawOpen>=0);
      assert.equal(inferenceUploads,0,'Baked welcome plays from the staged pair');
      result.bakedSample=baked.time;
      if(checkWelcomeSilence){
        result.bakedSilence=await checkSilence();
        await page.waitForFunction(()=>window.metahumanSnapshot.state===0&&window.metahumanSnapshot.time>=9.69);
      }
      await page.locator('#stop').click();
    }
    const bridge=await page.locator('#bridge').inputValue();
    if(process.env.EXPECTED_BRIDGE)assert.equal(bridge,process.env.EXPECTED_BRIDGE);
    result.bridge=bridge;
    const wav=await page.request.get(base+'/assets/facial-demo/welcome.wav');
    assert(wav.ok());
    const expectedWav=await wav.body();
    const upload=page.waitForRequest(request=>new URL(request.url()).pathname==='/infer');
    const priorBodyRevision=(await page.evaluate(()=>window.metahumanSnapshot)).bodyRevision;
    await page.locator('#infer').click();
    const request=await upload;
    assert.equal(new URL(request.url()).origin,new URL(bridge).origin);
    assert.deepEqual(request.postDataBuffer(),expectedWav,'Inference uploads the original bundled welcome WAV');
    await page.waitForFunction(()=>window.metahumanSnapshot.state===2&&window.metahumanSnapshot.time>.4&&window.metahumanSnapshot.controls.JawOpen>.05||document.getElementById('error').textContent.length>0,null,{timeout:240000});
    assert.equal(await page.locator('#error').textContent(),'');
    result.speaking=await page.evaluate(()=>window.metahumanSnapshot);
    assert.equal(result.inferenceStatus,200);
    assert(result.speaking.controls.JawOpen>0,'NVIDIA facial controls must reach the head');
    if(fullBody)assert(result.speaking.characterView===2&&result.speaking.bodyRevision>priorBodyRevision,
      'Live inference drives the head while the FBX body animates');
    await page.locator('#viewport').screenshot({path:`${evidence}/nvidia-speaking.png`});
    if(checkWelcomeSilence)result.inferenceSilence=await checkSilence();
    await inferenceResponse.finished();
    const events=(await inferenceResponse.text()).trim().split('\n').map(line=>JSON.parse(line));
    assert.equal(events.at(-1).type,'end');
    result.lastAudioTime=Math.max(...events.filter(event=>event.type==='audio').map(event=>event.time));
    assert(result.lastAudioTime>1);
    // Studio retires a Finished voice on its next update, then reports Ready.
    await page.waitForFunction(()=>window.metahumanSnapshot.state===0||document.getElementById('error').textContent.length>0,null,{timeout:60000});
    assert.equal(await page.locator('#error').textContent(),'');
    result.finished=await page.evaluate(()=>window.metahumanSnapshot);
    if(checkWelcomeSilence)assert(Math.abs(result.finished.time-9.7)<.01);
    await page.locator('#stop').click();
    await page.waitForFunction(()=>window.metahumanSnapshot.state===0);
    assert.deepEqual(result.errors,[]);
    result.checks.push('Bundled WAV sent to /infer with no file selection',
      'HTTP 200 NVIDIA audio and facial controls animate the selected head',
      'Stream ends and playback returns Ready without errors');
    result.passed=true;
  }catch(error){result.failure=error.stack;throw error;}
  finally{await fs.writeFile(`${evidence}/report.json`,JSON.stringify(result,null,2));await browser.close();}
  console.log(JSON.stringify(result,null,2));
})().catch(error=>{console.error(error);process.exitCode=1;});
