'use strict';
const ids=['front','front_left','left','back_left','back','back_right','right','front_right'];
const labels=['向前','左前','向左','左后','向后','右后','向右','右前'];
const vectors=[[0,1],[-Math.SQRT1_2,Math.SQRT1_2],[-1,0],[-Math.SQRT1_2,-Math.SQRT1_2],[0,-1],[Math.SQRT1_2,-Math.SQRT1_2],[1,0],[Math.SQRT1_2,Math.SQRT1_2]];
const strides=[80/3,100/3,80,100/3,80/3,100/3,80,100/3];
const canvas=document.getElementById('canvas'),ctx=canvas.getContext('2d');
const images={},scale=.84;
let direction=6,mode='loop',elapsed=0,lastTime=0,paused=false,loaded=false;
let sceneRemaining=0,phase='rest',phaseTime=0,phaseDuration=6000,cycles=1,turns=[],turnIndex=0;
let position={x:380,y:466},origin={...position};
function loadImage(src){return new Promise((resolve,reject)=>{const im=new Image();im.onload=()=>resolve(im);im.onerror=()=>reject(new Error('未能载入 '+src));im.src=src;});}
function sync(){
 document.getElementById('direction').textContent=labels[direction];
 document.getElementById('source').href=`../../../../art/characters/xiaomian/walk-image2-v2/${ids[direction]}.aseprite`;
 document.querySelectorAll('[data-dir]').forEach(b=>b.setAttribute('aria-pressed',String(ids[direction]===b.dataset.dir)));
 document.querySelectorAll('[data-mode]').forEach(b=>b.setAttribute('aria-pressed',String(mode===b.dataset.mode)));
}
function sampleAtlas(im,frame,x,y){ctx.drawImage(im,(frame%8)*320,Math.floor(frame/8)*400,320,400,x-160*scale,y-389*scale,320*scale,400*scale);}
function drawPose(kind,frame=0){const im=images[ids[direction]];if(kind==='stance')ctx.drawImage(im.stance,position.x-160*scale,position.y-389*scale,320*scale,400*scale);else sampleAtlas(im[kind],frame,position.x,position.y);}
function startRoute(){
 const candidates=[];
 for(let d=0;d<8;d++)for(let count=1;count<=3;count++){
  const v=vectors[d],x=position.x+v[0]*strides[d]*scale*count,y=position.y+v[1]*strides[d]*scale*count;
  if(x>145&&x<615&&y>380&&y<480)candidates.push({d,count});
 }
 if(!candidates.length){phaseDuration=5000;phaseTime=0;return;}
 const route=candidates[Math.floor(Math.random()*candidates.length)];cycles=route.count;
 let delta=(route.d-direction+8)%8;if(delta>4)delta-=8;
 turns=[];for(let step=1;step<=Math.abs(delta);step++)turns.push((direction+Math.sign(delta)*step+8)%8);
 turnIndex=0;phaseTime=0;origin={...position};
 phase=turns.length?'turn':'enter';phaseDuration=turns.length?turns.length*100:480;
}
function advanceScene(dt){
 sceneRemaining=Math.max(0,sceneRemaining-dt);phaseTime+=dt;
 if(sceneRemaining===0&&phase==='rest'){mode='stance';sync();return;}
 if(phase==='walk'){
  const t=Math.min(phaseTime,phaseDuration)/1280,v=vectors[direction];
  position={x:origin.x+v[0]*strides[direction]*scale*t,y:origin.y+v[1]*strides[direction]*scale*t};
 }
 if(phase==='turn'){
  const index=Math.min(turns.length-1,Math.floor(phaseTime/100));
  if(index>=turnIndex){direction=turns[index];turnIndex=index+1;sync();}
 }
 if(phaseTime<phaseDuration)return;
 phaseTime=0;
 if(phase==='rest'){
  if(sceneRemaining===0){mode='stance';sync();return;}
  startRoute();
 }else if(phase==='turn'){phase='enter';phaseDuration=480;}
 else if(phase==='enter'){phase='walk';phaseDuration=cycles*1280;origin={...position};}
 else if(phase==='walk'){phase='exit';phaseDuration=480;}
 else {phase='rest';phaseDuration=8000+Math.random()*14000;}
}
function render(now){
 const dt=lastTime?Math.min(50,now-lastTime):0;lastTime=now;
 if(loaded){
  if(!paused){elapsed+=dt;if(mode==='scene')advanceScene(dt);}
  ctx.clearRect(0,0,canvas.width,canvas.height);ctx.imageSmoothingEnabled=false;
  let status='行走循环';
  if(mode==='loop')drawPose('walk',Math.floor(elapsed/40)%32);
  else if(mode==='stance'){drawPose('stance');status='安静站立';}
  else if(mode==='episode'){
   const t=elapsed%6000;
   if(t<800||t>=4320){drawPose('stance');status='站立';}
   else if(t<1280){drawPose('transitions',Math.min(11,Math.floor((t-800)/40)));status='起步';}
   else if(t<3840){drawPose('walk',Math.floor((t-1280)/40)%32);status='行走';}
   else {drawPose('transitions',12+Math.min(11,Math.floor((t-3840)/40)));status='收步';}
  }else{
   status={rest:'在这里陪你一会儿',turn:'转个方向',enter:'慢慢出发',walk:'随便走走',exit:'停下来歇一会儿'}[phase];
   if(phase==='rest'||phase==='turn')drawPose('stance');
   else if(phase==='walk')drawPose('walk',Math.floor(phaseTime/40)%32);
   else drawPose('transitions',(phase==='exit'?12:0)+Math.min(11,Math.floor(phaseTime/40)));
  }
  document.getElementById('status').textContent=paused?'已暂停':status;
  document.getElementById('clock').textContent=mode==='scene'?`还会陪伴 ${Math.floor(sceneRemaining/60000)}:${String(Math.floor(sceneRemaining/1000)%60).padStart(2,'0')}`:'32 帧 · 25 FPS';
 }
 requestAnimationFrame(render);
}
function reset(next){mode=next;elapsed=0;position={x:380,y:466};paused=false;document.getElementById('pause').textContent='暂停';sync();}
document.querySelectorAll('[data-dir]').forEach(b=>b.onclick=()=>{direction=ids.indexOf(b.dataset.dir);reset(mode==='scene'?'loop':mode);});
document.querySelectorAll('[data-mode]').forEach(b=>b.onclick=()=>reset(b.dataset.mode));
document.querySelectorAll('[data-minutes]').forEach(b=>b.onclick=()=>{reset('scene');sceneRemaining=Number(b.dataset.minutes)*60000;phase='rest';phaseTime=0;phaseDuration=4000;});
document.querySelectorAll('[data-bg]').forEach(b=>b.onclick=()=>{document.getElementById('stage').className='stage '+b.dataset.bg;document.querySelectorAll('[data-bg]').forEach(x=>x.setAttribute('aria-pressed',String(x===b)));});
document.getElementById('pause').onclick=()=>{paused=!paused;document.getElementById('pause').textContent=paused?'继续':'暂停';};
Promise.all(ids.map(async id=>{const [walk,transitions,stance]=await Promise.all([loadImage(`../atlases/walk_${id}.png`),loadImage(`../atlases/transitions_${id}.png`),loadImage(`../rig/${id}-neutral.png`)]);images[id]={walk,transitions,stance};})).then(()=>{loaded=true;}).catch(error=>{document.getElementById('error').textContent=error.message;});
sync();requestAnimationFrame(render);

