'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
class Element {
 constructor(){this.hidden=false;this.disabled=false;this.value='';this.textContent='';this.attrs={};this.events={};this.dataset={};this.classList={toggle:()=>{}};}
 setAttribute(k,v){this.attrs[k]=v}
 replaceChildren(){this.children=[]}
 appendChild(e){(this.children??=[]).push(e)}
 addEventListener(k,v){this.events[k]=v}
 getContext(){return {createImageData:(w,h)=>({data:new Uint8ClampedArray(w*h*4)}),putImageData:frame=>{this.frame=frame}}}
}
const elements=new Map();const get=id=>{if(!elements.has(id))elements.set(id,new Element());return elements.get(id)};
const buttons=['play','pause','next','previous','capture'].map(cmd=>{const e=new Element();e.dataset.cmd=cmd;return e});
const storage=new Map(),requests=[],responses=[],documentEvents={};
const ctx=vm.createContext({addEventListener:(name,fn)=>{documentEvents[name]=fn},console,Blob,AbortController,setTimeout,clearTimeout,setInterval:()=>1,clearInterval:()=>{},location:{host:'192.168.43.123:8080'},sessionStorage:{getItem:k=>storage.get(k),setItem:(k,v)=>storage.set(k,v),removeItem:k=>storage.delete(k)},document:{createElement:()=>new Element(),getElementById:get,querySelectorAll:selector=>selector==='[data-cmd]'?buttons:[],hidden:false,activeElement:null,addEventListener:(name,fn)=>{documentEvents[name]=fn}},fetch:async(path,options)=>{requests.push({path,options});const r=responses.shift();if(r instanceof Error)throw r;if(typeof r==='function')return r();assert(r,'unexpected request '+path);return {ok:r.status<400,status:r.status,json:async()=>r.data,arrayBuffer:async()=>r.data}}});
const source=process.argv[2]?fs.readFileSync(process.argv[2],'utf8'):fs.readFileSync(require('node:path').join(__dirname,'../components/remote_control/web/remote.html'),'utf8').split('<script>')[1].split('</script>')[0];
vm.runInContext(source,ctx);
const evaluate=s=>vm.runInContext(s,ctx);
const sample={state:2,track:2,tracks:5,position_ms:63000,duration_ms:180000,volume:35,sd_ready:true,voice_enabled:false,voice_state:0,voice_error:0,last_command:0,camera_ready:false,capture_busy:false,capture_count:0,capture_seq:0,capture_error:0};
const response=(status,data)=>responses.push({status,data});
(async()=>{
 assert.equal(get('dashboard').hidden,true);assert.equal(get('controls').disabled,true);
 get('pin').value='123';await get('pairForm').events.submit({preventDefault(){}});assert.equal(requests.length,0);
 const token='0123456789abcdef0123456789abcdef';
 get('pin').value='123456';response(200,{token});response(200,sample);
 await get('pairForm').events.submit({preventDefault(){}});
 assert.equal(requests[0].path,'/api/pair');assert.equal(requests[0].options.body,'123456');
 assert.equal(get('dashboard').hidden,false);assert.equal(get('controls').disabled,false);
 assert.equal(get('elapsed').textContent,'1:03');assert.equal(get('volumeValue').textContent,'35%');
 assert.equal(get('captureButton').disabled,true);assert.equal(get('voiceSwitch').attrs['aria-checked'],'false');
 response(202,{accepted:true});response(200,{...sample,state:1,track:3});await evaluate("send('next')");
 assert.equal(requests.at(-2).options.headers.Authorization,'Bearer '+token);
 assert.equal(requests.at(-2).options.body,'next');assert.equal(get('track').textContent,'曲目 03 / 05');
 response(409,{error:'not_ready_or_busy'});response(200,sample);await evaluate("send('capture')");
 assert.match(get('notice').textContent,/暂不可用/);
 responses.push(new Error('offline'));await evaluate('poll()');assert.equal(get('controls').disabled,true);
 const before=requests.length;await evaluate("send('next')");assert.equal(requests.length,before);
 response(200,{...sample,voice_enabled:true,voice_state:2,camera_ready:true});await evaluate('poll()');
 assert.equal(get('controls').disabled,false);assert.equal(get('voiceState').textContent,'正在聆听');assert.equal(get('captureButton').disabled,false);
 response(200,{...sample,camera_ready:true,capture_seq:1,capture_count:1});await evaluate('poll()');assert.match(get('notice').textContent,/照片已保存/);
 response(200,{...sample,capture_seq:2,capture_error:1});await evaluate('poll()');assert.match(get('notice').textContent,/保存失败/);
 response(401,{error:'pair_required'});await evaluate('poll()');assert.equal(get('dashboard').hidden,true);assert.equal(storage.size,0);
 // A status request completed after local logout must not re-enable controls.
 evaluate("saveToken('"+token+"');pairedView()");let complete;
 responses.push(()=>new Promise(resolve=>{complete=resolve}));const pending=evaluate('poll()');
 get('disconnect').events.click();complete({ok:true,status:200,json:async()=>sample});await pending;
 assert.equal(get('controls').disabled,true);assert.equal(get('dashboard').hidden,true);assert.equal(evaluate('online'),false);
 // A late command failure must not revoke a newly paired session.
 evaluate("saveToken('"+token+"');pairedView();connection(true)");
 responses.push(()=>new Promise(resolve=>{complete=resolve}));const sending=evaluate("send('next')");
 get('disconnect').events.click();
 const replacement='abcdef0123456789abcdef0123456789';
 evaluate("saveToken('"+replacement+"');pairedView();connection(true)");
 complete({ok:false,status:401,json:async()=>({error:'pair_required'})});await sending;
 assert.equal(evaluate('token'),replacement);assert.equal(evaluate('online'),true);
 assert.equal(get('controls').disabled,false);
 // Subscription configuration is authenticated and never persists raw keys.
 const plan={id:'opencode_go',name:'OpenCode Go',has_key:false,key_pending:false,key_error:0,busy:false,result:1};
 response(200,{plans:[plan]});await evaluate('loadPlans()');
 assert.equal(get('planSelect').value,'opencode_go');
 assert.match(get('planStatus').textContent,/尚未配置/);
 get('planKey').value='new-test-key';
 response(202,{accepted:true});response(200,{plans:[{...plan,has_key:true,result:2}]});response(200,sample);
 await get('planForm').events.submit({preventDefault(){}});
 assert.equal(requests.at(-3).path,'/api/plans/opencode_go/key');
 assert.equal(requests.at(-3).options.body,'new-test-key');
 assert.equal(get('planKey').value,'');assert(![...storage.values()].includes('new-test-key'));
 assert.match(get('planStatus').textContent,/密钥已保存.*认证失败/);
 get('planKey').value='bad\nkey!';const count=requests.length;
 await get('planForm').events.submit({preventDefault(){}});assert.equal(requests.length,count);
 response(202,{accepted:true});response(200,{plans:[plan]});response(200,sample);
 await get('planClear').events.click();assert.equal(requests.at(-3).options.body,'clear');
 assert.match(get('planStatus').textContent,/尚未配置/);
 get('planKey').value='slow-key-123';
 response(408,{error:'body_timeout'});response(200,{plans:[plan]});response(200,sample);
 await get('planForm').events.submit({preventDefault(){}});
 assert.match(get('notice').textContent,/传输超时或中断/);assert.equal(evaluate('online'),true);
 response(200,{plans:[{...plan,key_pending:true}]});await evaluate('loadPlans()');
 assert.match(get('planStatus').textContent,/正在保存/);
 response(200,{plans:[{...plan,key_error:99}]});await evaluate('loadPlans()');
 assert.match(get('planStatus').textContent,/保存失败/);
 response(202,{accepted:true});
 // Preview reads RGB565 with authentication and stops displaying on errors.
 response(200,new Uint8Array(320*240*2).fill(255).buffer);
 await evaluate('previewOn=true;previewFrame()');
 assert.equal(requests.at(-1).path,'/api/camera/frame');
 assert.equal(get('preview').hidden,false);assert.equal(get('preview').frame.data[0],255);
 response(409,{});await evaluate('previewFrame()');assert.equal(get('preview').hidden,true);
 response(202,{accepted:true});evaluate('stopPreview()');
 assert.equal(requests.at(-1).options.body,'camera_off');
 // An expired lease is reacquired; late frames cannot revive a stopped preview.
 evaluate('previewOn=true;previewStarted=true');response(410,{});await evaluate('previewFrame()');
 assert.equal(evaluate('previewStarted'),false);
 response(202,{accepted:true});response(200,new Uint8Array(320*240*2).buffer);
 await evaluate('previewFrame()');assert.equal(requests.at(-2).options.body,'camera_on');
 assert.equal(get('preview').hidden,false);
 let finishFrame;
 responses.push(()=>new Promise(resolve=>{finishFrame=resolve}));
 const framePending=evaluate('previewFrame()');
 response(202,{accepted:true});evaluate('stopPreview()');
 finishFrame({ok:true,status:200,arrayBuffer:async()=>new Uint8Array(320*240*2).buffer});
 await framePending;assert.equal(get('preview').hidden,true);assert.equal(evaluate('previewOn'),false);
 // Backgrounding closes the remote lease instead of leaving the last frame displayed.
 evaluate('previewOn=true;document.hidden=true');response(202,{accepted:true});
 documentEvents.visibilitychange();assert.equal(evaluate('previewOn'),false);
 assert.equal(requests.at(-1).options.body,'camera_off');evaluate('document.hidden=false');
 // A multi-chunk upload sends exact offsets and awaits SD commit, never multipart.
 const file=new Blob([new Uint8Array(40000)]);file.name='song.mp3';get('uploadFile').files=[file];
 response(200,{id:'abcdef0123456789',chunk_size:32768});
 response(200,{received:32768,done:false,catalog_queued:false});
 response(200,{received:40000,done:true,catalog_queued:true});response(200,sample);
 await get('uploadButton').events.click();
 const chunks=requests.filter(r=>r.path==='/api/upload/chunk');assert.equal(chunks.length,2);
 assert.equal(chunks[0].options.body.size,32768);assert.equal(chunks[1].options.body.size,7232);
 assert.equal(chunks[1].options.headers['X-Upload-Offset'],'32768');
 assert.equal(chunks[0].options.headers.Authorization,'Bearer '+evaluate('token'));
 assert.equal(get('uploadProgress').value,100);assert.match(get('uploadStatus').textContent,/已保存/);
 // Conflicts do not transfer bytes; interrupted chunks trigger cleanup.
 response(409,{error:'file_exists'});response(200,sample);await get('uploadButton').events.click();
 assert.match(get('uploadStatus').textContent,/同名/);
 response(200,{id:'abcdef0123456789',chunk_size:32768});response(503,{error:'sd_write_failed'});
 response(200,{cancelled:true});response(200,sample);await get('uploadButton').events.click();
 assert.equal(requests.at(-2).path,'/api/upload/cancel');assert.match(get('uploadStatus').textContent,/写入失败/);
 const unsupported=new Blob(['mp4']);unsupported.name='clip.mp4';get('uploadFile').files=[unsupported];
 const beforeUpload=requests.length;await get('uploadButton').events.click();assert.equal(requests.length,beforeUpload);
 // Converted audio carries a real PCM16 RIFF header and replaces the upload name.
 const convertedInput=new Blob(['encoded audio']);convertedInput.name='voice.M4A';ctx.convertedInput=convertedInput;
 let decodeCalls=0;
 ctx.OfflineAudioContext=class {
  constructor(channels,length,rate){assert.equal(rate,22050)}
  async decodeAudioData(){decodeCalls++;return {length:3,duration:3/22050,numberOfChannels:2,sampleRate:22050,
   getChannelData:()=>new Float32Array([-1,0,1])}}
 };
 const prepared=await evaluate('prepareUpload(convertedInput)');
 assert.equal(prepared.name,'voice-box3.wav');assert.equal(prepared.size,50);
 const pcm=Buffer.from(await prepared.arrayBuffer());
 assert.equal(pcm.toString('ascii',0,4),'RIFF');assert.equal(pcm.toString('ascii',8,12),'WAVE');
 assert.equal(pcm.readUInt32LE(4),42);assert.equal(pcm.readUInt32LE(24),22050);
 assert.equal(pcm.readUInt16LE(22),1);assert.equal(pcm.readUInt16LE(34),16);
 assert.equal(pcm.readInt16LE(44),-32768);assert.equal(pcm.readInt16LE(46),0);assert.equal(pcm.readInt16LE(48),32767);
 get('uploadFile').files=[convertedInput];
 response(200,{id:'abcdef0123456789',chunk_size:32768});
 response(200,{received:50,done:true,catalog_queued:true});response(200,sample);
 await get('uploadButton').events.click();
 assert.deepEqual(JSON.parse(requests.at(-3).options.body),{name:'voice-box3.wav',size:50});
 assert.equal(requests.at(-2).options.body.size,50);
 // Reject large encoded input before allocating a decoder; unsupported codecs
 // and overlong decoded tracks never start an upload or leave controls locked.
 ctx.largeAudio={name:'long.ogg',size:16*1024*1024+1};
 const beforeDecode=decodeCalls;
 await assert.rejects(evaluate('prepareUpload(largeAudio)'),/conversion_too_large/);
 assert.equal(decodeCalls,beforeDecode);
 for(const mode of ['unsupported','long']){
  ctx.OfflineAudioContext=class {async decodeAudioData(){
   if(mode==='unsupported')throw new Error('codec');
   return {length:1,duration:301,numberOfChannels:1,sampleRate:22050};
  }};
  const beforeConversion=requests.length;
  response(200,sample);await get('uploadButton').events.click();
  assert.equal(requests.length,beforeConversion+1);assert.equal(requests.at(-1).path,'/api/status');
  assert.equal(evaluate('uploading'),false);assert.equal(get('uploadButton').disabled,false);
  assert.match(get('uploadStatus').textContent,mode==='unsupported'?/无法解码/:/5 分钟/);
 }
 delete ctx.OfflineAudioContext;
 await assert.rejects(evaluate('prepareUpload(convertedInput)'),/audio_decode_unavailable/);
 get('planKey').value='unsent-secret';get('disconnect').events.click();assert.equal(get('planKey').value,'');
 // Scanning the displayed QR opens the page and pairs without filling the form.
 const replaced=[];
 ctx.location.pathname='/';ctx.location.search='';
 ctx.history={replaceState:(_state,_title,url)=>{replaced.push(url);ctx.location.hash=''}};
 ctx.location.hash='#pair=123456';response(200,{token});response(200,sample);
 await evaluate('startPairingPage()');
 assert.equal(replaced.at(-1),'/');assert.equal(ctx.location.hash,'');
 assert.equal(requests.at(-2).path,'/api/pair');assert.equal(requests.at(-2).options.body,'123456');
 assert.equal(requests.at(-2).options.headers.Authorization,undefined);
 assert.equal(get('dashboard').hidden,false);assert.equal(get('pin').value,'');
 assert(![...storage.values()].includes('123456'));
 // Old QR codes use the same server rejection and retain manual fallback.
 ctx.location.hash='#pair=654321';response(403,{error:'wrong_pin'});
 await evaluate('startPairingPage()');
 assert.equal(get('dashboard').hidden,true);assert.equal(evaluate('token'),'');
 assert.match(get('notice').textContent,/重新扫码/);assert.equal(get('pairButton').disabled,false);
 for(const fragment of ['#pair=12345','#pair=1234567','#pair=123456&extra=1','#pair=%31%32%33%34%35%36']){
  ctx.location.hash=fragment;const count=requests.length;
  await evaluate('startPairingPage()');assert.equal(requests.length,count);
  assert.equal(ctx.location.hash,'');assert.match(get('notice').textContent,/链接无效/);
 }
 // Manual pairing still works after a failed scan.
 get('pin').value='123456';response(200,{token});response(200,sample);
 await get('pairForm').events.submit({preventDefault(){}});
 assert.equal(get('dashboard').hidden,false);
 // Device state comes from the firmware; media names and SSIDs stay text.
 const device={ready:true,busy:false,sequence:0,error:0,page:2,modules:63,active_modules:63,auto_rotate:true,accent_cyan:false,gallery_zoom:false,camera_flags:5,view_count:2,view_index:0,view_name:'<script>photo</script>',view_detail:'ready',delete_target:'/sdcard/PICTURE/photo.jpg',wifi_state:4,wifi_ssid:'Home',wifi_rssi:-42,networks:[{ssid:'<img src=x>',rssi:-50,secure:true}],usage_available:true,rolling:12,weekly:23,monthly:34};
 response(200,device);await evaluate('loadDevice()');
 assert.match(get('mediaState').textContent,/<script>photo<\/script>/);
 assert.equal(get('wifiNetworks').children[1].textContent,'<img src=x> · -50 dBm · 加密');
 assert.equal(get('module5').checked,true);assert.match(get('usageState').textContent,/12%/);
 let confirmations=0;ctx.confirm=()=>{confirmations++;return false};
 const noRestart=requests.length;await evaluate("deviceCommand('restart')");
 assert.equal(requests.length,noRestart);assert.equal(confirmations,1);
 ctx.confirm=()=>true;
 response(202,{accepted:true,sequence:1});response(200,{...device,sequence:1});
 await evaluate("deviceCommand('gallery_delete')");
 assert.deepEqual(JSON.parse(requests.at(-2).options.body),{action:'gallery_delete',value:0,confirm:true,target:device.delete_target});
 assert.match(get('deviceResult').textContent,/指令已处理/);
 get('wifiSSID').value='Home';get('wifiPassword').value='private-wifi-password';
 response(202,{accepted:true,sequence:2});response(200,{...device,sequence:2});
 await get('wifiForm').events.submit({preventDefault(){}});
 assert.equal(JSON.parse(requests.at(-2).options.body).password,'private-wifi-password');
 assert.equal(get('wifiPassword').value,'');assert(![...storage.values()].includes('private-wifi-password'));
 response(202,{accepted:true,sequence:3});response(200,{...device,sequence:3,error:259});
 await evaluate("deviceCommand('video_pause')");assert.match(get('deviceResult').textContent,/未能执行/);
 response(200,{...device,busy:true});await evaluate('loadDevice()');
 const whileBusy=requests.length;await evaluate("deviceCommand('gallery_next')");assert.equal(requests.length,whileBusy);
 // Unsaved module edits survive polling; logout removes unsent network passwords.
 get('module0').checked=false;get('module0').events.change();
 response(200,device);await evaluate('loadDevice()');assert.equal(get('module0').checked,false);
 get('wifiPassword').value='not-sent';get('disconnect').events.click();assert.equal(get('wifiPassword').value,'');
 // Privacy is opt-in, authenticated, and released on page exit/background.
 evaluate("saveToken('"+token+"');connection(true)");
 response(200,{privacy:true});await get('privacySwitch').events.click();
 assert.equal(requests.at(-1).path,'/api/privacy');assert.equal(requests.at(-1).options.body,'on');
 assert.equal(get('privacySwitch').attrs['aria-checked'],'true');
 response(200,{privacy:false});await evaluate("setPrivacy('heartbeat')");
 assert.equal(evaluate('privacyOn'),false);
 response(200,{privacy:true});await evaluate("setPrivacy('on')");
 response(200,{privacy:false});evaluate('document.hidden=true');documentEvents.visibilitychange();
 assert.equal(requests.at(-1).options.body,'off');assert.equal(requests.at(-1).options.keepalive,true);
 assert.equal(evaluate('privacyOn'),false);evaluate('document.hidden=false');
 response(200,{privacy:true});await evaluate("setPrivacy('on')");
 responses.push(new Error('offline'));await evaluate("setPrivacy('off')");
 assert.equal(evaluate('privacyOn'),false); // failed off must not renew blackout
 assert.match(get('privacyState').textContent,/未能确认/);
 let finishPrivacy;responses.push(()=>new Promise(resolve=>{finishPrivacy=resolve}));
 const privacyRequest=evaluate("setPrivacy('on')");
 response(200,{privacy:false});documentEvents.pagehide();
 finishPrivacy({ok:true,status:200,json:async()=>({privacy:true})});await privacyRequest;
 assert.equal(evaluate('privacyOn'),false); // stale response cannot revive privacy
 response(200,{privacy:true});await evaluate("setPrivacy('on')");
 response(200,{privacy:false});get('disconnect').events.click();assert.equal(evaluate('privacyOn'),false);
 assert.equal(requests.at(-1).options.body,'off');
 // AI configuration is paired, never echoes/persists keys, and displays text safely.
 evaluate("saveToken('"+token+"');connection(true)");
 const ai={busy:false,has_key:false,has_asr_key:false,phase:0,sequence:0,error:0,http_status:0,transcript:'',reply:'',endpoint:'https://opencode.ai/inference/go/openai/v1/chat/completions',model:'glm-5.3-flash',asr_endpoint:'',asr_model:'whisper-1'};
 response(200,ai);await evaluate('loadAI()');assert.equal(get('aiRecord').disabled,true);
 get('aiKey').value='private-ai-key';get('aiAsrKey').value='private-asr-key';get('aiAsrEndpoint').value='https://example.com/asr';
 response(202,{accepted:true});response(200,{...ai,has_key:true,has_asr_key:true,asr_endpoint:'https://example.com/asr'});
 await get('aiConfigForm').events.submit({preventDefault(){}});
 assert.equal(JSON.parse(requests.at(-2).options.body).key,'private-ai-key');assert.equal(get('aiKey').value,'');assert.equal(get('aiAsrKey').value,'');
 assert(![...storage.values()].includes('private-ai-key'));assert.equal(get('aiRecord').disabled,false);
 get('aiText').value='帮我放音乐';response(202,{accepted:true});response(200,{...ai,busy:true,phase:3});
 await get('aiTextForm').events.submit({preventDefault(){}});assert.equal(JSON.parse(requests.at(-2).options.body).text,'帮我放音乐');
 assert.equal(get('aiText').value,'');assert.equal(get('aiRecord').disabled,true);
 response(200,{...ai,phase:4,sequence:1,transcript:'<img src=x>',reply:'<script>no html</script>'});await evaluate('loadAI()');
 assert.match(get('aiTranscript').textContent,/<img src=x>/);assert.equal(get('aiReply').textContent,'<script>no html</script>');
 response(409,{error:'busy'});response(200,ai);await evaluate("aiAction('record')");assert.match(get('aiStatus').textContent,/设备忙/);
 response(200,{...ai,busy:true,phase:1});await evaluate('loadAI()');
 response(202,{accepted:true});get('disconnect').events.click();assert.equal(JSON.parse(requests.at(-1).options.body).action,'cancel');
 assert.equal(get('aiTranscript').textContent,'');assert.equal(get('aiReply').textContent,'');
 // Weather configuration never echoes a key; renderer uses textContent for provider strings.
 evaluate("saveToken('weather-session');pairedView()");
 const weather={configured:true,busy:false,has_data:true,stale:false,error:0,api_code:10000,http_status:200,adcode:'110101',province:'北京',city:'东城区',weather:'晴',temperature:'-2',humidity:'45',winddirection:'北',windpower:'≤3',reporttime:'2026-10-23 10:00:00',forecast_time:'2026-10-23 08:00:00',days:[{date:'2026-10-23',week:'5',dayweather:'<script>bad</script>',nightweather:'雨',daytemp:'12',nighttemp:'2',daywind:'北',nightwind:'南',daypower:'3',nightpower:'3'}]};
 response(200,weather);await evaluate('loadWeather()');assert.equal(get('weatherCity').value,'110101');assert.match(get('weatherCurrent').textContent,/-2℃/);assert.match(get('weatherDays').textContent,/<script>/);
 get('weatherCity').value='310101';get('weatherCity').events.input();response(200,weather);await evaluate('loadWeather()');assert.equal(get('weatherCity').value,'310101');
 get('weatherKey').value='0123456789abcdef0123456789abcdef';response(202,{accepted:true});response(200,{...weather,has_data:false,adcode:'310101'});
 await get('weatherForm').events.submit({preventDefault(){}});assert.equal(get('weatherKey').value,'');assert.equal(JSON.parse(requests.at(-2).options.body).adcode,'310101');assert.equal(get('weatherCurrent').textContent,'');
 response(429,{error:'weather_cooldown'});response(200,weather);await evaluate("weatherAction('refresh')");assert.match(get('weatherStatus').textContent,/60/);
 response(200,{...weather,stale:true,error:-1,api_code:10003});await evaluate('loadWeather()');assert.match(get('weatherStatus').textContent,/10003/);assert.match(get('weatherStatus').textContent,/上次数据/);
 let resolveWeather;responses.push(()=>new Promise(resolve=>{resolveWeather=resolve}));const oldWeather=evaluate('loadWeather()');evaluate("saveToken('');pairedView()");resolveWeather({ok:true,status:200,json:async()=>weather});await oldWeather;assert.equal(get('weatherCurrent').textContent,'');assert.equal(get('weatherCity').value,'');
 assert.equal(responses.length,0);
 console.log('PASS web behavior: pairing, authenticated commands, actual status, errors, disconnect/recovery, stale responses, RGB565 preview, chunked upload and cleanup');
})().catch(e=>{console.error(e);process.exitCode=1});
