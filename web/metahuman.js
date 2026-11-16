/* Transport/UI only. C++ owns package validation, facial composition and scene state. */
var Module=window.Module={};
const el=id=>document.getElementById(id),sleep=ms=>new Promise(resolve=>setTimeout(resolve,ms));
let ready=false,headReady=false,recordingReady=false,paused=false,requestId=0,modelRequest=0,controller=null,waiting=false,lastError='';
let defaultWav=null,loadingDefault=true;
const dialogueRoot='assets/metahuman-dialogue/';
const dialogueLines=[];
let activeDialogue=-1,recordingRequest=0,recordingFetch=null,loadingRecording=false;
let timelineDuration=0;
window.metahumanTimelineReset=duration=>{
  timelineDuration=duration;
  el('emotion-tags').replaceChildren();
  el('tag-time').max=String(duration);
  buttons();
};
window.metahumanTimelineKey=(time,preset,intensity)=>{
  el('emotion-tags').add(new Option(`${time.toFixed(3)} s · ${preset} · ${Math.round(intensity*100)}%`,String(time)));
  buttons();
};
window.metahumanTimelineDownload=(filename,json)=>{
  const link=document.createElement('a');
  const url=URL.createObjectURL(new Blob([json],{type:'application/json'}));
  link.href=url;link.download=filename;link.click();
  setTimeout(()=>URL.revokeObjectURL(url),1000);
};
window.metahumanEmotionPreset=(index,name)=>el('emotion').add(new Option(name,String(index)));
window.metahumanDialogueLine=(stem,id,locale,take,text)=>{
  dialogueLines.push({stem,id,locale,take,text});
  const label=id.replaceAll('-',' ');
  el('dialogue').add(new Option(`${label} · ${locale} · take ${take}`,String(dialogueLines.length-1)));
};
window.metahumanSnapshot={ready:false,loaded:false,controls:{}};
window.engineStatus=(message,error)=>{if(error)window.metahumanError(message);};window.engineStats=()=>{};
window.enginePerformance=value=>{window.metahumanPerformance=value;};window.EngineQuality={report(value){window.metahumanRenderState=value;}};
window.metahumanError=message=>{lastError=message;el('error').textContent=message;window.metahumanSnapshot.error=message;};
let supportsBody=false,bodyReady=false,loadingBody=false;
window.metahumanName=(name,supported)=>{
  el('character-name').textContent=name;
  supportsBody=supported;
  el('character-view').value='0';
};
window.metahumanReport=value=>{value.error=lastError;window.metahumanSnapshot=value;const states=['Ready','Waiting for audio','Speaking','Paused','Buffering','Finished'];el('status').textContent=waiting?'Waiting for Audio2Face…':value.loaded?`${states[value.state]||'Ready'} · ${value.vertices.toLocaleString()} vertices · ${value.strandCount?value.strandCount.toLocaleString()+' strands':value.hairParts+' hair parts'} · ${value.evaluationMs.toFixed(2)} ms evaluation`:'Import a prepared MetaHuman head to begin';};
function check(value){if(!value)throw Error(el('error').textContent||'Engine rejected the operation');return value;}
function withBytes(bytes,fn){const pointer=Module._malloc(bytes.byteLength+1);if(!pointer)throw Error('Insufficient memory for asset');try{Module.HEAPU8.set(bytes,pointer);Module.HEAPU8[pointer+bytes.byteLength]=0;return fn(pointer);}finally{Module._free(pointer);}}
function command(action,value=0){return check(Module._metahuman_command(action,value));}
function buttons(){
  el('character-view').disabled=!supportsBody||loadingBody;
  el('body-motion').disabled=loadingBody||el('character-view').value==='0';
  el('model').disabled=!ready;el('load').disabled=!ready||loadingDefault;el('dialogue').disabled=loadingDefault||!dialogueLines.length;el('play').disabled=loadingRecording||!(headReady&&recordingReady);for(const id of ['pause','stop','replay','emotion','emotion-intensity'])el(id).disabled=!headReady;el('infer').disabled=!headReady||!(defaultWav||el('speech').files[0]);
  const canEdit=ready&&activeDialogue>=0&&!loadingRecording&&timelineDuration>0;
  for(const id of ['timeline-enabled','tag-time','tag-playhead','tag-emotion','timeline-upload','timeline-download'])el(id).disabled=!canEdit;
  for(const id of ['emotion-tags','remove-emotion-tag'])el(id).disabled=!canEdit||!el('emotion-tags').length;
}
function cancel(){++requestId;controller?.abort();controller=null;waiting=false;if(ready)command(1);}
function loadHead(bytes){if(!bytes.byteLength||bytes.byteLength>512*1024*1024)throw Error('Head package must be 1..512 MiB');withBytes(new Uint8Array(bytes),p=>check(Module._metahuman_model(p,bytes.byteLength)));headReady=true;for(const id of ['smile','blink','gaze-x','gaze-y','view-angle','emotion'])el(id).value=0;el('emotion-intensity').value=1;el('emotion-amount').textContent='100%';el('gaze').checked=false;el('auto-blink').checked=false;el('hair-visible').checked=true;el('hair-physics').checked=true;el('hair-wind').value=.2;buttons();}
function changeEmotion(){
  if(!headReady)return;
  const intensity=Number(el('emotion-intensity').value);
  try{
    check(Module._metahuman_emotion(Number(el('emotion').value),intensity));
    el('emotion-amount').textContent=Math.round(intensity*100)+'%';
  }catch(e){window.metahumanError(e.message);}
}
el('emotion').onchange=changeEmotion;
el('emotion-intensity').oninput=changeEmotion;
function timelineAction(action){
  window.metahumanError('');
  try{action();}catch(e){window.metahumanError(e.message);}
}
el('timeline-enabled').onchange=()=>timelineAction(()=>check(Module._metahuman_timeline_enable(el('timeline-enabled').checked?1:0)));
el('tag-playhead').onclick=()=>{
  const time=window.metahumanSnapshot.time||0;
  el('tag-time').value=String(Math.floor(Math.min(time,timelineDuration)*1000)/1000);
};
el('tag-emotion').onclick=()=>timelineAction(()=>{
  const time=el('tag-time').valueAsNumber;
  if(!Number.isFinite(time))throw Error('Enter an emotion tag time in seconds');
  check(Module._metahuman_timeline_edit(time,0));
  el('emotion-tags').value=String(time);
});
el('emotion-tags').onchange=()=>{el('tag-time').value=el('emotion-tags').value;};
el('remove-emotion-tag').onclick=()=>timelineAction(()=>check(Module._metahuman_timeline_edit(Number(el('emotion-tags').value),1)));
el('timeline-download').onclick=()=>timelineAction(()=>check(Module._metahuman_timeline_export()));
el('timeline-upload').onchange=async()=>{
  const file=el('timeline-upload').files[0],request=recordingRequest;
  el('timeline-upload').value='';
  if(!file)return;
  try{
    if(file.size>64*1024)throw Error('Emotion timeline exceeds 64 KiB');
    const bytes=new Uint8Array(await file.arrayBuffer());
    if(request!==recordingRequest)return;
    timelineAction(()=>withBytes(bytes,p=>check(Module._metahuman_timeline_import(p,bytes.byteLength))));
  }catch(e){if(request===recordingRequest)window.metahumanError(e.message);}
};
async function loadRecording(json,bytes,id){
  const context=new AudioContext();let samples,rate;
  try{const audio=await context.decodeAudioData(bytes.slice(0));if(audio.numberOfChannels!==1)throw Error('Use a mono WAV recording');samples=audio.getChannelData(0);rate=audio.sampleRate;}finally{await context.close();}
  if(id!==recordingRequest)return;
  withBytes(new TextEncoder().encode(json),jp=>withBytes(new Uint8Array(samples.buffer,samples.byteOffset,samples.byteLength),sp=>check(Module._metahuman_speech(jp,sp,samples.length,rate))));
  cancel();recordingReady=true;activeDialogue=-1;el('dialogue').value='';
}
async function fetchAsset(url,limit,signal,readHeaders){
  const response=await fetch(url,{signal,cache:readHeaders?'no-cache':'default'});
  if(!response.ok)throw Error(`Could not load ${url} (${response.status})`);
  readHeaders?.(response.headers);
  if(Number(response.headers.get('Content-Length'))>limit)throw Error(`Asset exceeds size limit: ${url}`);
  const reader=response.body.getReader(),chunks=[];
  let length=0;
  try{
    while(true){
      const {done,value}=await reader.read();
      if(done)break;
      length+=value.byteLength;
      if(length>limit){await reader.cancel();throw Error(`Asset exceeds size limit: ${url}`);}
      chunks.push(value);
    }
  }finally{reader.releaseLock();}
  const bytes=new Uint8Array(length);
  let offset=0;
  for(const chunk of chunks){bytes.set(chunk,offset);offset+=chunk.byteLength;}
  return bytes;
}
async function selectDialogue(index){
  const line=dialogueLines[index];
  if(!line)return;
  recordingFetch?.abort();
  const abort=new AbortController();
  recordingFetch=abort;
  const id=++recordingRequest;
  loadingRecording=true;buttons();window.metahumanError('');
  try{
    const limit=32*1024*1024;
    const [wav,curves]=await Promise.all([fetchAsset(dialogueRoot+line.stem+'.face.wav',limit,abort.signal),
      fetchAsset(dialogueRoot+line.stem+'.face.json',limit,abort.signal)]);
    if(id!==recordingRequest)return;
    withBytes(wav,wp=>withBytes(curves,cp=>check(Module._metahuman_dialogue(index,wp,wav.byteLength,cp,curves.byteLength))));
    cancel();
    activeDialogue=index;recordingReady=true;
    el('dialogue').value=String(index);
    el('tag-time').value='';
    el('recording-name').textContent=line.text;
  }catch(e){
    if(id===recordingRequest){
      el('dialogue').value=activeDialogue<0?'':String(activeDialogue);
      if(!recordingReady)el('recording-name').textContent='Dialogue unavailable';
      window.metahumanError(e.message);
    }
  }finally{
    abort.abort();
    if(id===recordingRequest){recordingFetch=null;loadingRecording=false;buttons();}
  }
}
async function changeCharacterView(value){
  const generation=modelRequest;
  const previous=String(window.metahumanSnapshot.characterView||0);
  loadingBody=true;
  buttons();
  window.metahumanError('');
  try{
    if(value!=='0'&&!bodyReady){
      const bytes=await fetchAsset('assets/metahuman/EdrinBody.fbx',16*1024*1024);
      if(generation!==modelRequest)return;
      withBytes(bytes,p=>check(Module._metahuman_body(p,bytes.byteLength)));
      bodyReady=true;
    }
    command(14,Number(value));
    el('character-view').value=value;
  }catch(e){
    if(generation===modelRequest){
      el('character-view').value=previous;
      window.metahumanError(e.message);
    }
  }finally{
    loadingBody=false;
    buttons();
  }
}
el('character-view').onchange=()=>void changeCharacterView(el('character-view').value);
el('body-motion').onchange=()=>{
  try{command(15,el('body-motion').checked?1:0);}catch(e){window.metahumanError(e.message);}
};

let bridgeEdited=false;
el('bridge').oninput=()=>{bridgeEdited=true;};
function useManagedBridge(headers){
  if(bridgeEdited||location.hostname!=='127.0.0.1'||headers.get('X-WebEngine-Facial-Studio')!=='managed')return;
  const bridge=headers.get('X-WebEngine-Audio2Face-Bridge');
  if(/^http:\/\/127\.0\.0\.1:\d{1,5}$/.test(bridge||''))el('bridge').value=bridge;
}
function updateSpeechSource(){
  const wav=el('speech').files[0];
  el('inference-input').textContent='Inference input: '+(wav?.name||'bundled welcome.wav');
  buttons();
}

window.metahumanReady=async()=>{
  ready=true;buttons();const query=new URLSearchParams(location.search),head=query.get('head'),id=++modelRequest;
  try{
    const inferenceAudio=fetchAsset('assets/facial-demo/welcome.wav',32*1024*1024,undefined,useManagedBridge)
      .then(wav=>{defaultWav=wav;buttons();},e=>{window.metahumanError(e.message);});
    const catalog=await fetchAsset(dialogueRoot+'catalog.json',512*1024);
    withBytes(catalog,p=>check(Module._metahuman_dialogue_catalog(p,catalog.byteLength)));
    const welcome=dialogueLines.findIndex(line=>line.id==='welcome'&&line.locale==='en-us'&&line.take===1);
    await selectDialogue(welcome<0?0:welcome);
    await inferenceAudio;
  }catch(e){el('recording-name').textContent='Dialogue unavailable';window.metahumanError(e.message);}
  finally{loadingDefault=false;buttons();}
  const fixture=!head&&query.get('fixture')==='1';if(query.get('empty')==='1'||id!==modelRequest)return;
  try{
    if(head&&(!/^[A-Za-z0-9][A-Za-z0-9._-]{0,127}\.wemh$/i.test(head)||head.includes('..')))throw Error('The head query must name a .wemh file in assets/metahuman');
    const name=head||(fixture?'synthetic.wemh':'GavinStrands.wemh');el('fixture-label').hidden=!(fixture||name==='synthetic.wemh');
    const response=await fetch('assets/metahuman/'+encodeURIComponent(name));if(!response.ok)throw Error(`Head package unavailable (${response.status})`);
    if(Number(response.headers.get('Content-Length'))>512*1024*1024)throw Error('Head package exceeds 512 MiB');
    const bytes=await response.arrayBuffer();if(id!==modelRequest)return;loadHead(bytes);
    if(supportsBody&&query.get('body')==='1')await changeCharacterView('1');
  }catch(e){if(id===modelRequest)window.metahumanError(e.message);}
};
for(const [id,action] of [['smile',3],['blink',4],['gaze-x',5],['gaze-y',6],['view-angle',11],['hair-wind',13]])el(id).oninput=()=>{if(ready)try{command(action,Number(el(id).value));}catch(e){window.metahumanError(e.message);}};
for(const [id,action] of [['gaze',7],['auto-blink',8],['hair-visible',10],['hair-physics',12]])el(id).onchange=()=>{if(ready)try{command(action,el(id).checked?1:0);}catch(e){window.metahumanError(e.message);}};
el('model').onchange=async()=>{const file=el('model').files[0];if(!file)return;const id=++modelRequest;try{if(file.size>512*1024*1024)throw Error('Head package exceeds 512 MiB');const bytes=await file.arrayBuffer();if(id!==modelRequest)return;window.metahumanError('');loadHead(bytes);cancel();el('fixture-label').hidden=true;}catch(e){if(id===modelRequest)window.metahumanError(e.message);}};
el('speech').onchange=updateSpeechSource;
el('dialogue').onchange=()=>{if(el('dialogue').value!=='')void selectDialogue(Number(el('dialogue').value));};
el('load').onclick=async()=>{
  const clip=el('clip').files[0],wav=el('speech').files[0];
  if(!clip||!wav){window.metahumanError('Choose a facial clip and its matching WAV');return;}
  if(clip.size>32*1024*1024||wav.size>32*1024*1024){window.metahumanError('Recording exceeds 32 MiB limit');return;}
  recordingFetch?.abort();recordingFetch=null;
  const id=++recordingRequest;
  loadingRecording=true;buttons();window.metahumanError('');
  try{
    await loadRecording(await clip.text(),await wav.arrayBuffer(),id);
    if(id===recordingRequest)el('recording-name').textContent='Loaded recording: '+wav.name;
  }catch(e){if(id===recordingRequest)window.metahumanError(e.message);}
  finally{if(id===recordingRequest){loadingRecording=false;buttons();}}
};
el('play').onclick=()=>{try{window.metahumanError('');cancel();paused=false;command(2,0);el('pause').textContent='Pause';command(0);}catch(e){window.metahumanError(e.message);}};
el('stop').onclick=()=>{try{cancel();}catch(e){window.metahumanError(e.message);}};
el('pause').onclick=()=>{try{paused=!paused;command(2,paused?1:0);el('pause').textContent=paused?'Resume':'Pause';}catch(e){window.metahumanError(e.message);}};
async function live(infer){
  if(!headReady)return;cancel();const id=requestId;const abort=new AbortController();controller=abort;window.metahumanError('');
  try{
    const root=new URL(el('bridge').value);if(!['http:','https:'].includes(root.protocol))throw Error('Bridge URL must use HTTP or HTTPS');
    const wav=el('speech').files[0];if(infer&&!wav&&!defaultWav)throw Error('Select a WAV for inference');if(wav&&wav.size>32*1024*1024)throw Error('WAV exceeds 32 MiB');
    paused=false;command(2,0);el('pause').textContent='Pause';command(9,id);waiting=infer;
    const body=infer?(wav?await wav.arrayBuffer():defaultWav):undefined;if(id!==requestId)return;
    let response;
    try{response=await fetch(new URL(`${infer?'infer':'replay'}?utterance=${id}`,root.href.endsWith('/')?root.href:root.href+'/'),{method:infer?'POST':'GET',body,signal:abort.signal,headers:infer?{'Content-Type':'audio/wav'}:{}});}
    catch(e){if(e.name==='AbortError')throw e;throw Error(`Cannot reach the Audio2Face bridge at ${root.origin}. Check that the local studio helper is running and permits ${location.origin}.`);}
    if(id!==requestId)return;waiting=false;if(!response.ok)throw Error(`Bridge returned ${response.status}: ${response.statusText}`);
    const reader=response.body.getReader(),decoder=new TextDecoder();let buffer='';
    while(true){const {value,done}=await reader.read();if(id!==requestId)return;if(done){buffer+=decoder.decode();if(buffer.trim())throw Error('Truncated bridge message');break;}buffer+=decoder.decode(value,{stream:true});if(buffer.length>2*1024*1024)throw Error('Bridge message exceeds 2 MiB');
      let split;while((split=buffer.indexOf('\n'))>=0){const line=buffer.slice(0,split);buffer=buffer.slice(split+1);if(!line.trim())continue;let accepted;do{if(id!==requestId)return;accepted=withBytes(new TextEncoder().encode(line),p=>check(Module._metahuman_stream(p)));if(accepted===2)await sleep(20);}while(accepted===2);}
    }
    if(id===requestId&&!Module._metahuman_stream_end())throw Error('Bridge closed before end');
  }catch(e){if(e.name!=='AbortError'&&id===requestId){waiting=false;window.metahumanError(e.message);command(1);}}
}
el('infer').onclick=()=>live(true);el('replay').onclick=()=>live(false);
document.addEventListener('visibilitychange',()=>{if(ready)command(2,document.hidden||paused?1:0);});
window.addEventListener('pagehide',()=>{++recordingRequest;recordingFetch?.abort();cancel();});
