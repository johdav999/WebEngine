/* Browser host for the shared C++ facial/audio demo. Transport has no scene access. */
var Module=window.Module={};
let facialSnapshot={},facialPerformance={},ready=false,paused=false,requestId=0,controller=null;
const el=id=>document.getElementById(id),sleep=ms=>new Promise(r=>setTimeout(r,ms));
window.engineStatus=(text,error)=>{if(error)window.facialError(text);};window.engineStats=()=>{};
window.enginePerformance=value=>{facialPerformance=value;};window.EngineQuality={report(value){window.facialRenderState=value;}};
window.facialError=text=>{el('error').textContent=text;};
window.facialChannels=()=>{el('target-list').replaceChildren();el('source-list').replaceChildren();};
window.facialChannel=(kind,name)=>{const option=document.createElement('option');option.value=name;el(kind+'-list').append(option);};
window.facialReport=value=>{facialSnapshot=value;window.facialSnapshot=value;const states=['Ready','Waiting for audio','Speaking','Paused','Buffering','Finished'];el('status').textContent=`${states[value.state]} · ${value.time.toFixed(2)} s · ${value.vertices.toLocaleString()} vertices`;};
const check=value=>{if(!value)throw Error(el('error').textContent||'Engine rejected the operation');return value;};
function withBytes(bytes,fn){const p=Module._malloc(bytes.byteLength+1);try{Module.HEAPU8.set(bytes,p);Module.HEAPU8[p+bytes.byteLength]=0;return fn(p);}finally{Module._free(p);}}
const command=(action,value=0)=>check(Module._facial_command(action,value));
function cancel(){++requestId;controller?.abort();controller=null;if(ready)command(1);}
let fixtureClip,fixturePcm,fixtureWav;
async function loadRecording(json,bytes,isWav=false){
  let samples,rate=24000;
  if(isWav){const ctx=new AudioContext();try{const buffer=await ctx.decodeAudioData(bytes.slice(0));if(buffer.numberOfChannels!==1)throw Error('Use a mono WAV for this preview');samples=buffer.getChannelData(0);rate=buffer.sampleRate;}finally{await ctx.close();}}
  else {const view=new DataView(bytes);samples=new Float32Array(bytes.byteLength/2);for(let i=0;i<samples.length;i++)samples[i]=view.getInt16(i*2,true)/32768;}
  withBytes(new TextEncoder().encode(json),jp=>withBytes(new Uint8Array(samples.buffer,samples.byteOffset,samples.byteLength),sp=>check(Module._facial_load(jp,sp,samples.length,rate))));
  el('preview').max=JSON.parse(json).duration;el('play').disabled=false;
}
window.facialReady=async()=>{ready=true;try{[fixtureClip,fixturePcm,fixtureWav]=await Promise.all([fetch('assets/facial-demo/welcome.face.json').then(r=>r.text()),fetch('assets/facial-demo/welcome.pcm').then(r=>r.arrayBuffer()),fetch('assets/facial-demo/welcome.wav').then(r=>r.arrayBuffer())]);await loadRecording(fixtureClip,fixturePcm);window.facialLoaded=true;}catch(e){window.facialError(e.message);}};
for(const [id,action] of [['gain',4],['smile',5],['blink',6],['preview',7],['rate',3]])el(id).oninput=()=>{try{command(action,Number(el(id).value));if(id==='rate')el('rateValue').textContent=Number(el(id).value).toFixed(2)+'×';}catch(e){window.facialError(e.message);}};
el('play').onclick=()=>{try{cancel();paused=false;el('pause').textContent='Pause';command(0,1);}catch(e){window.facialError(e.message);}};
el('map-apply').onclick=()=>{try{withBytes(new TextEncoder().encode(el('map-target').value),target=>withBytes(new TextEncoder().encode(el('map-source').value),source=>check(Module._facial_map(target,source,1))));}catch(e){window.facialError(e.message);}};
el('pause').onclick=()=>{paused=!paused;command(2,paused);el('pause').textContent=paused?'Resume':'Pause';};el('stop').onclick=cancel;
el('model').onchange=async()=>{try{cancel();const file=el('model').files[0];if(file.size>32*1024*1024)throw Error('Model exceeds 32 MiB');const bytes=new Uint8Array(await file.arrayBuffer());withBytes(bytes,p=>check(Module._facial_model(p,bytes.length)));}catch(e){window.facialError(e.message);}};
el('load').onclick=async()=>{try{const clip=el('clip').files[0],speech=el('speech').files[0];if(!clip||!speech)throw Error('Select both a facial clip and its WAV recording');if(clip.size>16*1024*1024||speech.size>32*1024*1024)throw Error('Recording exceeds preview limits');cancel();await loadRecording(await clip.text(),await speech.arrayBuffer(),true);el('provenance').textContent='User-supplied speech and facial curves.';}catch(e){window.facialError(e.message);}};
async function live(infer){
  cancel();const id=requestId;command(8);command(9,id);controller=new AbortController();const abort=controller;
  try{
    const root=new URL(el('bridge').value);if(!['http:','https:'].includes(root.protocol))throw Error('Bridge URL must use HTTP or HTTPS');
    const wav=el('speech').files[0];if(wav&&wav.size>32*1024*1024)throw Error('WAV exceeds 32 MiB');
    const response=await fetch(new URL(`${infer?'infer':'replay'}?utterance=${id}`,root.href.endsWith('/')?root.href:root.href+'/'),{method:infer?'POST':'GET',body:infer?(wav?await wav.arrayBuffer():fixtureWav):undefined,signal:abort.signal,headers:infer?{'Content-Type':'audio/wav'}:{}});
    if(!response.ok)throw Error(`Bridge returned ${response.status}`);const reader=response.body.getReader(),decoder=new TextDecoder();let buffer='';
    while(true){const {value,done}=await reader.read();if(id!==requestId)break;if(done){buffer+=decoder.decode();if(buffer.trim())throw Error('Truncated bridge message');break;}buffer+=decoder.decode(value,{stream:true});if(buffer.length>2*1024*1024)throw Error('Bridge message exceeds limit');
      let split;while((split=buffer.indexOf('\n'))>=0){const line=buffer.slice(0,split);buffer=buffer.slice(split+1);if(!line.trim())continue;let accepted;
        do{if(id!==requestId)return;accepted=withBytes(new TextEncoder().encode(line),p=>check(Module._facial_stream(p)));if(accepted===2)await sleep(20);}while(accepted===2);
      }
    }
    if(id===requestId&&!Module._facial_stream_end())throw Error('Bridge closed before end');
  }catch(e){if(e.name!=='AbortError'&&id===requestId){window.facialError(e.message);command(1);}}
}
el('replay').onclick=()=>live(false);el('infer').onclick=()=>live(true);
document.addEventListener('visibilitychange',()=>{if(ready)command(2,document.hidden||paused);});
window.addEventListener('pagehide',cancel);
