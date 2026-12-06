import {setPose,setView} from './scene.js';
const $=s=>document.querySelector(s);
const readouts=['roll','pitch','yaw'];
const colors=['#ba6031','#168666','#496fbf'];
let feed=null,paused=false,last=null,lastReceipt=0,everReceived=false,refKey=null,offset=0,lastSeq=null,history=[],lastChart=0,clearNotice;
const deg=180/Math.PI;
function yaw(q){const [w,x,y,z]=q;return Math.atan2(2*(w*z+x*y),1-2*(y*y+z*z));}
function displayPose(sample){
  const q=sample.q, c=Math.cos(-offset/2),s=Math.sin(-offset/2);
  const r=[c*q[0]-s*q[3],c*q[1]-s*q[2],c*q[2]+s*q[1],c*q[3]+s*q[0]];
  const [w,x,y,z]=r;
  const v=[Math.atan2(2*(w*x+y*z),1-2*(x*x+y*y))*deg,
    Math.asin(Math.max(-1,Math.min(1,2*(w*y-z*x))))*deg,yaw(r)*deg];
  v.forEach((val,i)=>{
    const n=Math.abs(val)<.05?0:val;
    $('#'+readouts[i]).value=n.toFixed(1);
    $('#'+readouts[i]+'-meter').style.left=(50+50*n/(i===1?90:180))+'%';
  });
  const up=1-2*(x*x+y*y);
  $('#pose-label').innerHTML='<i></i>'+ (up>.90?'板面朝上':up<-.90?'板面朝下':Math.abs(up)<.24?'板面侧立':'板面倾斜');
  setPose(r);
}
function connection(kind,label,note){
  $('#connection').className='connection '+kind;$('#connection-text').textContent=label;
  $('#stage-note').hidden=!note;$('#stage-note').textContent=note||'';
}
function clearNumbers(){
  readouts.forEach(id=>{$('#'+id).value='—';$('#'+id+'-meter').style.left='50%';});
  $('#hz').textContent='—';$('#sample-age').textContent='—';$('#zero').disabled=true;
}
function receive(data){
  const sample=data.sample;lastReceipt=performance.now();
  if(data.firmware)$('#firmware').textContent='ST-LINK / SWD · '+data.firmware;
  if(data.status!=='live'||!sample){
    const holding=data.status==='waiting'&&everReceived;
    connection('wait',holding?'等待新样本':data.status==='disconnected'?'设备离线':'等候数据',data.message);
    if(holding){$('#hz').textContent='—';$('#sample-age').textContent='—';$('#zero').disabled=true;}else{clearNumbers();}
    $('#pose-label').innerHTML='<i></i>'+(everReceived?'保持上一帧':'等待读数');
    return;
  }
  connection('live','实板在线','');$('#zero').disabled=false;
  const key=sample.session+'·'+sample.reference;
  if(refKey!==key){refKey=key;offset=yaw(sample.q);history=[];lastSeq=null;}
  everReceived=true;last=sample;displayPose(sample);
  $('#seq').textContent=sample.seq.toLocaleString('en-US');
  $('#hz').textContent=sample.hz==null?'—':sample.hz.toFixed(1);
  $('#sample-age').textContent=sample.age_at_host_ms??'—';
  if(sample.seq!==lastSeq){
    history.push({at:performance.now()/1000,acc:sample.acc,gyro:sample.gyro});lastSeq=sample.seq;
    const min=performance.now()/1000-8.3;while(history.length&&history[0].at<min)history.shift();
  }
}
function connect(){
  feed=new EventSource('/events');
  feed.onmessage=e=>{try{receive(JSON.parse(e.data));}catch{connection('wait','数据异常','等待下一帧实板数据');}};
  feed.onerror=()=>{if(!paused){connection('wait','正在重连','正在连接本机采样服务…');clearNumbers();}};
}
$('#pause').addEventListener('click',()=>{
  paused=!paused;$('#pause').classList.toggle('paused',paused);$('#pause-label').textContent=paused?'继续读取':'暂停读取';
  if(paused){feed.close();feed=null;$('#zero').disabled=true;connection('','读取已暂停','读取已暂停 · 三维模型保持上一姿态');}
  else{lastReceipt=performance.now();refKey=null;connection('wait','重新连接','等待有效实板数据…');connect();}
});
$('#zero').addEventListener('click',()=>{
  if(!last||paused)return;offset=yaw(last.q);displayPose(last);$('#notice').textContent='当前方向已设为 0°';$('#notice').className='notice show';
  clearTimeout(clearNotice);clearNotice=setTimeout(()=>$('#notice').className='notice',1500);
});
document.querySelectorAll('[data-view]').forEach(btn=>btn.addEventListener('click',()=>{
  document.querySelectorAll('[data-view]').forEach(b=>b.setAttribute('aria-pressed',String(b===btn)));setView(btn.dataset.view);
}));
function drawChart(canvas,key,end){
  const b=canvas.getBoundingClientRect(),w=b.width,h=b.height;if(w<=0||h<=0)return;
  const dpr=Math.min(devicePixelRatio||1,2);
  if(canvas.width!==Math.round(w*dpr)||canvas.height!==Math.round(h*dpr)){canvas.width=Math.round(w*dpr);canvas.height=Math.round(h*dpr);}
  const ctx=canvas.getContext('2d');ctx.setTransform(dpr,0,0,dpr,0,0);ctx.clearRect(0,0,w,h);
  const left=33,right=w-2,top=6,bottom=h-7,center=(top+bottom)/2;
  let peak=0;for(const sample of history)if(end-sample.at<=8)for(const v of sample[key])peak=Math.max(peak,Math.abs(v));
  const levels=key==='acc'?[1.25,2,3]:[5,15,45,90,180,360,500],lim=levels.find(v=>v>=peak)||levels[levels.length-1];
  ctx.font='10px Consolas,monospace';ctx.textAlign='right';ctx.fillStyle='#607569';
  [[top,lim],[center,0],[bottom,-lim]].forEach(([y,n])=>{ctx.strokeStyle=n===0?'#cbd6cd':'#e4eae4';ctx.lineWidth=1;ctx.beginPath();ctx.moveTo(left,y+.5);ctx.lineTo(right,y+.5);ctx.stroke();ctx.fillText(String(n),left-6,y+3);});
  ctx.strokeStyle='#e6ece6';ctx.setLineDash([2,4]);for(let i=0;i<=4;i++){let x=left+(right-left)*i/4;ctx.beginPath();ctx.moveTo(x,top);ctx.lineTo(x,bottom);ctx.stroke();}ctx.setLineDash([]);
  ctx.save();ctx.beginPath();ctx.rect(left,0,right-left,h);ctx.clip();
  for(let i=0;i<3;i++){
    ctx.strokeStyle=colors[i];ctx.lineWidth=1.65;ctx.beginPath();let prev=null;
    for(const v of history){
      if(v.at<end-8.1||v.at>end+.01)continue;
      let x=right+(v.at-end)*(right-left)/8,y=center-(bottom-top)*v[key][i]/(2*lim);
      if(prev===null||v.at-prev>.29)ctx.moveTo(x,y);else ctx.lineTo(x,y);prev=v.at;
    }
    ctx.stroke();
  }ctx.restore();
}
function charts(t){
  requestAnimationFrame(charts);if(t-lastChart<88||document.hidden)return;lastChart=t;
  const end=paused&&history.length?history[history.length-1].at:t/1000;
  drawChart($('#acc-chart'),'acc',end);drawChart($('#gyro-chart'),'gyro',end);
  if(lastReceipt&&t-lastReceipt>1700&&!paused){connection('wait','连接中断','等待本机采样服务恢复…');clearNumbers();}
}
connect();requestAnimationFrame(charts);
