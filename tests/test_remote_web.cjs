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
const storage=new Map(),requests=[],responses=[];
const ctx=vm.createContext({console,Blob,AbortController,setTimeout,clearTimeout,setInterval:()=>1,clearInterval:()=>{},location:{host:'192.168.43.123:8080'},sessionStorage:{getItem:k=>storage.get(k),setItem:(k,v)=>storage.set(k,v),removeItem:k=>storage.delete(k)},document:{createElement:()=>new Element(),getElementById:get,querySelectorAll:()=>buttons,hidden:false,activeElement:null,addEventListener:()=>{}},fetch:async(path,options)=>{requests.push({path,options});const r=responses.shift();if(r instanceof Error)throw r;if(typeof r==='function')return r();assert(r,'unexpected request '+path);return {ok:r.status<400,status:r.status,json:async()=>r.data,arrayBuffer:async()=>r.data}}});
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
 // Preview reads RGB565 with authentication and stops displaying on errors.
 response(200,new Uint8Array(320*240*2).fill(255).buffer);
 await evaluate('previewOn=true;previewFrame()');
 assert.equal(requests.at(-1).path,'/api/camera/frame');
 assert.equal(get('preview').hidden,false);assert.equal(get('preview').frame.data[0],255);
 response(409,{});await evaluate('previewFrame()');assert.equal(get('preview').hidden,true);
 evaluate('stopPreview()');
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
 get('planKey').value='unsent-secret';get('disconnect').events.click();assert.equal(get('planKey').value,'');
 assert.equal(responses.length,0);
 console.log('PASS web behavior: pairing, authenticated commands, actual status, errors, disconnect/recovery, stale responses, RGB565 preview, chunked upload and cleanup');
})().catch(e=>{console.error(e);process.exitCode=1});
