// Real Web Audio adapter test; requires Playwright via NODE_PATH, no application server.
const {chromium}=require('playwright');
const fs=require('node:fs/promises'),path=require('node:path'),assert=require('node:assert/strict');
(async()=>{
  const dir=process.env.EVIDENCE_DIR||'build/evidence/audio-playback';await fs.mkdir(dir,{recursive:true});
  const browser=await chromium.launch({headless:true,executablePath:process.env.BROWSER_EXECUTABLE,args:['--autoplay-policy=document-user-activation-required']});
  const report={browser:await browser.version(),checks:[],errors:[]};
  try {
    const page=await browser.newPage();page.on('pageerror',e=>report.errors.push(String(e)));
    await page.route('http://localhost/audio-playback-fixture',route=>route.fulfill({
      contentType:'text/html',body:'<button id="activate">Enable audio</button>'}));
    await page.goto('http://localhost/audio-playback-fixture');
    await page.addScriptTag({path:path.resolve('web/audio-system.js')});
    await page.evaluate(()=>{
      window.device=EngineAudioDevices.get(EngineAudioDevices.create());
      window.options={loop:false,offset:0,spatial:false,position:[0,0,0],referenceDistance:1,maxDistance:100,rolloff:1,playbackRate:1,occlusion:false,reverbSend:0};
      document.querySelector('button').onclick=()=>device.activate();
      window.samples=Float32Array.from({length:48000*3},(_,i)=>.15*Math.sin(i*2*Math.PI*440/48000));
      if(!device.start(1,1,48000,1,samples,{...options},1))throw Error(device.error);
    });
    const snap=id=>page.evaluate(id=>device.playbackSnapshot(id),id);
    await page.waitForTimeout(60);assert.equal((await snap(1)).state,1);assert.equal((await snap(1)).sourceSeconds,0);
    await page.click('#activate');await page.waitForFunction(()=>device.active);await page.waitForFunction(()=>device.playbackSnapshot(1).sourceSeconds>.03);
    assert.equal((await snap(1)).state,2);assert((await snap(1)).sourceSeconds>0);
    const rate=await page.evaluate(()=>{const before=device.playbackSnapshot(1);if(!device.playbackRate(1,2))throw Error('Rate failed');return {before,after:device.playbackSnapshot(1)};});
    assert(Math.abs(rate.before.sourceSeconds-rate.after.sourceSeconds)<.002);await page.waitForTimeout(80);
    assert((await snap(1)).sourceSeconds>rate.after.sourceSeconds+.08);report.checks.push('PCM pending activation, source position and continuous rate changes');
    await page.evaluate(()=>device.suspend(true));await page.waitForFunction(()=>device.context.state==='suspended');const frozen=await snap(1);
    await page.waitForTimeout(70);assert.equal((await snap(1)).state,3);assert.equal((await snap(1)).sourceSeconds,frozen.sourceSeconds);
    await page.evaluate(()=>device.suspend(false));await page.click('#activate');await page.waitForFunction(()=>device.active);await page.waitForTimeout(40);
    assert((await snap(1)).sourceSeconds>frozen.sourceSeconds);report.checks.push('Suspension freezes source clock and explicit resume continues');
    const scheduled=await page.evaluate(async()=>{
      device.stop(1);
      // Observe graph output with the processor's absolute render frame, before device buffering.
      const code=`class ScheduleProbe extends AudioWorkletProcessor {
        process([channels]) {
          const samples=channels[0];
          if(samples)for(let i=0;i<samples.length;++i)if(Math.abs(samples[i])>.005)
            this.port.postMessage([currentFrame+i,samples[i]]);
          return true;
        }
      }
      registerProcessor('schedule-probe',ScheduleProbe);`;
      const url=URL.createObjectURL(new Blob([code],{type:'application/javascript'}));
      try { await device.context.audioWorklet.addModule(url); } finally { URL.revokeObjectURL(url); }
      const probe=new AudioWorkletNode(device.context,'schedule-probe');
      device.output.connect(probe);probe.connect(device.context.destination);
      window.scheduleProbe=probe;window.scheduledSamples=[];
      probe.port.onmessage=e=>scheduledSamples.push(e.data);
      const {frame,sampleRate,minimumLeadFrames}=device.deviceClock();
      const startFrame=frame+Math.max(minimumLeadFrames*3,Math.floor(sampleRate/4))+17;
      const impulse=new Float32Array(64);impulse[0]=.8;
      const start=(id,gain,target)=>device.start(id,10,sampleRate,1,impulse,options,gain,target);
      if(start(10,1,frame)||!start(11,.5,startFrame)||!start(12,1,startFrame+11)||!start(13,.125,startFrame+29))
        throw Error('Web Audio scheduled start/deadline failed: '+device.error);
      device.gain(11,.25);device.stop(12);
      if(device.playbackSnapshot(11).state!==1||device.playbackSnapshot(11).sourceSeconds!==0)
        throw Error('A scheduled browser source advanced early');
      device.suspend(true);
      return {startFrame,sampleRate};
    });
    await page.waitForFunction(()=>device.context.state==='suspended');
    const delayed=await snap(11);assert.equal(delayed.state,3);assert.equal(delayed.sourceSeconds,0);
    assert.equal(await page.evaluate(()=>device.deviceClock()),undefined);
    await page.evaluate(()=>device.suspend(false));await page.click('#activate');await page.waitForFunction(()=>device.active);
    await page.waitForFunction(target=>device.deviceClock()?.frame>target+2048,scheduled.startFrame);
    const actual=await page.evaluate(()=>{
      scheduleProbe.port.onmessage=null;device.output.disconnect(scheduleProbe);scheduleProbe.disconnect();
      return scheduledSamples;
    });
    assert.deepEqual(actual.map(([frame])=>frame),[scheduled.startFrame,scheduled.startFrame+29]);
    assert(Math.abs(actual[0][1]-.2)<1e-5&&Math.abs(actual[1][1]-.1)<1e-5);
    assert.equal((await snap(12)).state,0);
    report.schedule={...scheduled,actual};
    report.checks.push('Exact Web Audio render frames for two PCM starts, pending gain, cancellation, stale rejection and suspended device clock');
    await page.evaluate(()=>{
      device.stop(1);
      const analyser=device.context.createAnalyser();analyser.fftSize=1024;device.output.connect(analyser);window.analyser=analyser;
      if(!device.startPcmQueue(2,{sampleRate:16000,channels:1,maxBufferedFrames:3200},{...options},1))throw Error(device.error);
      window.chunk=Float32Array.from({length:1600},(_,i)=>.2*Math.sin(i*2*Math.PI*440/16000));
      if(!device.appendPcm(2,0,chunk))throw Error('Append failed');
      if(device.appendPcm(2,0,chunk)||device.appendPcm(2,1600,new Float32Array([NaN])))throw Error('Invalid data accepted');
    });
    await page.waitForFunction(()=>{const v=new Float32Array(1024);analyser.getFloatTimeDomainData(v);return v.some(x=>Math.abs(x)>.01);});
    await page.waitForFunction(()=>device.playbackSnapshot(2).state===4);const gap=await snap(2);assert(Math.abs(gap.sourceSeconds-.1)<.000001);
    await page.waitForTimeout(80);assert.equal((await snap(2)).sourceSeconds,gap.sourceSeconds);
    await page.evaluate(()=>{if(!device.playbackRate(2,2)||!device.appendPcm(2,1600,chunk)||!device.finishPcm(2))throw Error('Refill/finish failed');});
    await page.waitForFunction(()=>device.playbackSnapshot(2).state===5);assert(Math.abs((await snap(2)).sourceSeconds-.2)<.000001);
    report.checks.push('Real nonzero PCM output, ordered validation, underrun clock freeze, refill, rate and drain completion');
    await page.evaluate(()=>{
      device.stop(2);device.suspend(true);
      if(!device.startPcmQueue(3,{sampleRate:8000,channels:2,maxBufferedFrames:8},{...options},1))throw Error('Stereo queue failed');
      const values=new Float32Array(16);
      if(!device.appendPcm(3,0,values)||device.appendPcm(3,8,new Float32Array(2)))throw Error('Budget not enforced');
      device.stop(3);if(device.appendPcm(3,8,values))throw Error('Stale voice accepted');
    });
    assert.equal((await snap(2)).state,0);assert.equal((await snap(3)).state,0);report.checks.push('Bounded stereo queue and explicit cancellation invalidate late chunks');
    await page.evaluate(()=>{
      device.suspend(false);
      const frames=16000,bytes=new ArrayBuffer(44+frames*2),v=new DataView(bytes);
      const text=(at,value)=>{for(let i=0;i<value.length;++i)v.setUint8(at+i,value.charCodeAt(i));};
      text(0,'RIFF');v.setUint32(4,bytes.byteLength-8,true);text(8,'WAVEfmt ');v.setUint32(16,16,true);v.setUint16(20,1,true);v.setUint16(22,1,true);v.setUint32(24,16000,true);v.setUint32(28,32000,true);v.setUint16(32,2,true);v.setUint16(34,16,true);text(36,'data');v.setUint32(40,frames*2,true);
      window.audioBlob=URL.createObjectURL(new Blob([bytes],{type:'audio/wav'}));
      if(!device.startStream(4,audioBlob,{...options},1))throw Error(device.error);
    });
    await page.click('#activate');await page.waitForFunction(()=>device.playbackSnapshot(4).sourceSeconds>.02);
    assert.equal((await snap(4)).state,2);
    await page.evaluate(()=>{if(!device.seekStream(4,.5))throw Error('Media seek failed');});
    await page.waitForFunction(()=>device.playbackSnapshot(4).sourceSeconds>=.5);
    await page.waitForFunction(()=>device.playbackSnapshot(4).state===5);
    assert((await snap(4)).sourceSeconds>.9);await page.evaluate(()=>{device.stop(4);URL.revokeObjectURL(audioBlob);});
    report.checks.push('Real URI media position, seek and retained natural completion');
    assert.deepEqual(report.errors,[]);report.passed=true;
  }catch(error){report.passed=false;report.failure=String(error);throw error;}
  finally{await fs.writeFile(path.join(dir,'report.json'),JSON.stringify(report,null,2));await browser.close();}
  console.log(JSON.stringify(report,null,2));
})().catch(e=>{console.error(e);process.exitCode=1;});
