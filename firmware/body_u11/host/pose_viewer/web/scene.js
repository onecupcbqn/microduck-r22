const stage = document.querySelector('#stage');
const flat = document.querySelector('#fallback');
const ctx = flat.getContext('2d');
const faces = ['top', 'bottom'].map(name => { const img = new Image(); img.src = '/' + name + '.webp'; return img; });
const views = {iso:[38,-70,57], top:[0,-.001,95], front:[0,-95,9]};
const colors = ['#efa477','#94e4b5','#91b6ff'];
let view = 'iso', current = [1,0,0,0], gpu = null, dirty = true, plottable = true;
const unit = v => {const n = Math.hypot(...v); return v.map(x => x / n);};
const dot = (a,b) => a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
const cross = (a,b) => [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]];
function rotate(v) {
  const [w,x,y,z]=current, q=[x,y,z], a=cross(q,v).map(t=>t*2), b=cross(q,a);
  return v.map((k,i)=>k+w*a[i]+b[i]);
}
function projection(w,h) {
  const eye=unit(views[view]), right=unit(cross([0,0,1],eye)), up=cross(eye,right);
  const span=Math.max(62,86*h/w), scale=h/span;
  return {eye,span,point:v=>[w/2+scale*dot(v,right),h*.5-scale*dot(v,up)],right,up};
}
function line(a,b,color,width=1) {
  ctx.beginPath();ctx.moveTo(...a);ctx.lineTo(...b);ctx.strokeStyle=color;ctx.lineWidth=width;ctx.stroke();
}
function axes(p,h){
  const origin=[31,h-25], basis=[[1,0,0],[0,1,0],[0,0,1]];
  ctx.font='bold 9px Consolas,monospace';ctx.textAlign='center';
  basis.forEach((axis,i)=>{
    const a=rotate(axis), dx=dot(a,p.right),dy=-dot(a,p.up);
    line(origin,[origin[0]+16*dx,origin[1]+16*dy],colors[i],1.6);
    ctx.fillStyle=colors[i];ctx.fillText('XYZ'[i],origin[0]+23*dx,origin[1]+23*dy+3);
  });
}
function drawFallback(p){
  for(let n=-65;n<=65;n+=5){
    const color=n===0?'#48685a88':'#3d594d6b';
    line(p.point([n,-65,-18]),p.point([n,65,-18]),color);
    line(p.point([-65,n,-18]),p.point([65,n,-18]),color);
  }
  const normal=rotate([0,0,1]),top=dot(normal,p.eye)>=0, img=faces[top?0:1], side=top?1:-1;
  const corner=(x,y,z)=>p.point(rotate([x,y,z]));
  const a=corner(-29.77*side,19.27,side*.8), b=corner(29.77*side,19.27,side*.8), c=corner(-29.77*side,-19.27,side*.8);
  if(img.complete&&img.naturalWidth){
    ctx.save();ctx.transform((b[0]-a[0])/img.width,(b[1]-a[1])/img.width,(c[0]-a[0])/img.height,(c[1]-a[1])/img.height,a[0],a[1]);
    ctx.drawImage(img,0,0);ctx.restore();
  }
}
function draw(){
  requestAnimationFrame(draw);
  if(!dirty || !plottable || document.hidden)return;
  const w=stage.clientWidth,h=stage.clientHeight;if(!w||!h)return;
  const dpr=Math.min(devicePixelRatio||1,2),p=projection(w,h);
  if(flat.width!==Math.round(w*dpr)||flat.height!==Math.round(h*dpr)){flat.width=Math.round(w*dpr);flat.height=Math.round(h*dpr);}
  ctx.setTransform(dpr,0,0,dpr,0,0);ctx.clearRect(0,0,w,h);
  if(gpu)gpu.draw(w,h,p);else drawFallback(p);
  axes(p,h);dirty=false;
}
// The sensor fusion already supplies an orientation. Draw the newest one on
// the next display frame, even when several arrive within that frame.
export function setPose(q){current=q;dirty=true;}
export function setView(v){if(views[v]){view=v;dirty=true;}}
new ResizeObserver(()=>{dirty=true;}).observe(stage);
if(window.IntersectionObserver)new IntersectionObserver(([entry])=>{plottable=entry.isIntersecting;dirty=true;}).observe(stage);
document.addEventListener('visibilitychange',()=>{dirty=true;});
faces.forEach(img=>{img.onload=()=>{dirty=true;};});
requestAnimationFrame(draw);

async function enable3d(){
  const T=await import('/vendor-three.js');
  const renderer=new T.WebGLRenderer({antialias:true,alpha:true,powerPreference:'low-power'});
  renderer.setClearColor(0x102421,0);renderer.setPixelRatio(Math.min(devicePixelRatio||1,1.7));
  renderer.outputColorSpace=T.SRGBColorSpace;
  const scene=new T.Scene(), camera=new T.OrthographicCamera(-50,50,30,-30,.1,400);
  camera.up.set(0,0,1);
  const pivot=new T.Group();scene.add(pivot);
  scene.add(new T.HemisphereLight(0xfff9da,0x9bbcaf,1.65));
  const key=new T.DirectionalLight(0xfff4d8,1.8);key.position.set(-38,-28,68);scene.add(key);
  const fill=new T.DirectionalLight(0xc8e6ff,1.15);fill.position.set(50,42,20);scene.add(fill);
  const under=new T.DirectionalLight(0xe7f2ec,.75);under.position.set(10,-20,-44);scene.add(under);
  const lines=[];
  for(let i=-95;i<=95;i+=5){lines.push(i,-95,-18,i,95,-18,-95,i,-18,95,i,-18);}
  function segments(verts,color,opacity){
    const geo=new T.BufferGeometry();geo.setAttribute('position',new T.Float32BufferAttribute(verts,3));
    scene.add(new T.LineSegments(geo,new T.LineBasicMaterial({color,transparent:true,opacity,depthWrite:false})));
  }
  segments(lines,0x648775,.22);
  const ring=[];for(let k=0;k<120;k++){
    const a=k*Math.PI/60,b=(k+1)*Math.PI/60;if(k%3!==2)ring.push(36*Math.cos(a),36*Math.sin(a),-17.9,36*Math.cos(b),36*Math.sin(b),-17.9);
    if(k%5===0)ring.push(36*Math.cos(a),36*Math.sin(a),-17.9,(k%15===0?39:37)*Math.cos(a),(k%15===0?39:37)*Math.sin(a),-17.9);
  }
  segments(ring,0x94bba0,.48);
  const model=await new T.GLTFLoader().loadAsync('/r22g.glb');
  model.scene.scale.setScalar(1000);model.scene.rotation.x=Math.PI/2;
  model.scene.position.set(-40,30.5,-.76);pivot.add(model.scene);
  // Keep the live two-face view available while the driver prepares 3D materials.
  camera.position.set(...views[view]);camera.lookAt(0,0,0);camera.updateProjectionMatrix();
  await renderer.compileAsync(scene,camera);
  const canvas=renderer.domElement;canvas.setAttribute('aria-hidden','true');
  stage.insertBefore(canvas,flat);
  let prevWidth=0,prevHeight=0,prevView='';
  gpu={draw(w,h,p){
    if(w!==prevWidth||h!==prevHeight||view!==prevView){
      renderer.setSize(w,h,false);camera.left=-p.span*w/h/2;camera.right=-camera.left;camera.top=p.span/2;camera.bottom=-camera.top;
      camera.position.set(...views[view]);camera.lookAt(0,0,0);camera.updateProjectionMatrix();
      prevWidth=w;prevHeight=h;prevView=view;
    }
    pivot.quaternion.set(current[1],current[2],current[3],current[0]);
    renderer.render(scene,camera);
  }};
  document.documentElement.dataset.renderer='webgl';dirty=true;
  canvas.addEventListener('webglcontextlost',e=>{e.preventDefault();gpu=null;canvas.style.visibility='hidden';document.documentElement.dataset.renderer='canvas';dirty=true;});
}
document.documentElement.dataset.renderer='canvas';
enable3d().catch(()=>{dirty=true;}); // The orthographic, two-face CAD view works without WebGL.
