"""Build an offline sofa scene preview from only installed, reviewed segments."""
from pathlib import Path
import json
import shutil

ROOT = Path(__file__).resolve().parents[1]
SCENE = ROOT / "assets/scenes/realistic_sofa_v1"
OUT = ROOT / "output/character-resources/desktop_life_sofa_v1/preview"

PAGE = r'''<!doctype html>
<html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>小棉的沙发生活 · 真人互动小样</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#eee8dd;color:#433e37;font:15px/1.6 system-ui,"Microsoft YaHei",sans-serif}main{max-width:1380px;margin:auto;padding:32px}header{display:flex;align-items:end;justify-content:space-between;gap:24px;margin-bottom:22px}h1{font-size:28px;font-weight:550;margin:0}header p{margin:6px 0 0;color:#70695e}.tag{font-size:13px;background:#ddd3c2;padding:7px 14px;border-radius:20px}.layout{display:grid;grid-template-columns:minmax(0,1fr) 240px;gap:24px}.screen{position:relative;aspect-ratio:8/5;background:#c6baa7;border-radius:18px;overflow:hidden;box-shadow:0 16px 45px #6151381c}.screen img,.screen video{position:absolute;inset:0;width:100%;height:100%;object-fit:cover}.screen video{display:none}.panel{padding:22px;border:1px solid #d9cdbd;border-radius:18px;background:#f9f5ed}h2{font-size:17px;font-weight:550;margin:0 0 10px}.state{margin:0 0 18px;color:#857153}button{display:block;width:100%;border:1px solid #cdbba4;border-radius:10px;padding:11px 8px;margin:9px 0;background:#fffaf2;color:#4c4132;font:inherit;cursor:pointer}button:hover:enabled{background:#e7dccb}button:disabled{opacity:.35;cursor:not-allowed}.caption{margin-top:14px;font-size:14px;color:#72685b}.note{margin-top:28px;max-width:950px;color:#7a7063;font-size:14px}.details{margin-top:14px;padding-top:12px;border-top:1px solid #ded4c8;font-size:12px;color:#877969}@media(max-width:850px){main{padding:18px}.layout{grid-template-columns:1fr}.panel{display:grid;grid-template-columns:repeat(3,1fr);gap:6px}.panel h2,.panel p,.details{grid-column:1/-1}button{margin:0}.tag{display:none}}
</style><main><header><div><h1>小棉的沙发生活</h1><p>面对面坐一会儿，也可以请她站起来。</p></div><span class="tag">真人互动小样</span></header>
<div class="layout"><div><div class="screen"><img src="media/poster.png" alt="小棉面对镜头坐在沙发上"><video id="a" playsinline preload="auto"></video><video id="b" playsinline preload="auto"></video></div><div class="caption" id="caption">小棉坐在沙发上，等你选一个动作。</div></div>
<aside class="panel"><h2>和小棉互动</h2><p class="state" id="state">坐在沙发上</p><button data-action="stand">站起来</button><button data-action="sit">沙发坐坐</button><button data-action="leave">出去一下</button><button data-action="return">回来陪我</button><button data-action="change">换一套衣服</button><button id="reset">回到初始场景</button><div class="details" id="details"></div></aside></div>
<p class="note">这是本地生成资源的小样。仅开放已经生成并检查的动作，未完成的动作显示为灰色。画面结束时停留在真实末帧；连续动作从上一段末帧开始，不叠加两个人物画面。</p></main>
<script>
const manifest=__MANIFEST__;
const clips=manifest.segments;
const labels={seated_cream:'坐在沙发上 · 奶油毛衣',standing_cream:'站在沙发前 · 奶油毛衣',away_cream:'暂时离开了房间',seated_blue:'坐在沙发上 · 蓝色上衣',standing_blue:'站在沙发前 · 蓝色上衣',away_blue:'暂时离开了房间'};
let pose='seated_cream',busy=false,active=null,sequence=0;
const videos=[document.querySelector('#a'),document.querySelector('#b')];
const state=document.querySelector('#state'), caption=document.querySelector('#caption');
function goal(action){const blue=pose.endsWith('_blue');if(action==='stand')return blue?'standing_blue':'standing_cream';if(action==='sit')return blue?'seated_blue':'seated_cream';if(action==='leave')return blue?'away_blue':'away_cream';if(action==='return')return blue?'standing_blue':'standing_cream';if(action==='change')return blue?'seated_cream':'seated_blue';}
function route(target,allowOutfitChange=false){let queue=[[pose,[]]],seen=new Set;while(queue.length){let[p,path]=queue.shift();if(p===target)return path;if(seen.has(p))continue;seen.add(p);for(const clip of clips)if(clip.from===p&&(allowOutfitChange||clip.from.split('_').at(-1)===clip.to.split('_').at(-1)))queue.push([clip.to,[...path,clip]]);}return null;}
function actionRoute(action){if(action==='return'&&!pose.startsWith('away_'))return null;return route(goal(action),action==='change');}
function update(){state.textContent=labels[pose]||pose;for(const button of document.querySelectorAll('[data-action]')){const path=actionRoute(button.dataset.action);button.disabled=busy||!path||!path.length;}document.querySelector('#details').textContent=`已开放 ${clips.length} 段动作 · ${manifest.width} × ${manifest.height} · 24 帧/秒`;}
async function play(clip,epoch){const next=videos.find(v=>v!==active);next.pause();next.style.display='none';next.src='media/'+clip.file;next.load();await new Promise((resolve,reject)=>{next.onloadeddata=resolve;next.onerror=()=>reject(Error('视频加载失败'));});if(epoch!==sequence)return;next.currentTime=0;await next.play();if(epoch!==sequence){next.pause();return;}next.style.display='block';if(active){active.style.display='none';active.pause();}active=next;await new Promise((resolve,reject)=>{next.onended=resolve;next.onerror=()=>reject(Error('视频播放失败'));});if(epoch===sequence){pose=clip.to;update();}}
for(const button of document.querySelectorAll('[data-action]'))button.onclick=async()=>{const path=actionRoute(button.dataset.action);if(!path?.length||busy)return;busy=true;update();const epoch=++sequence;try{for(const clip of path){if(epoch!==sequence)break;caption.textContent=clip.label+'…';await play(clip,epoch);}if(epoch===sequence)caption.textContent='动作完成，小棉正在等你。';}catch(error){caption.textContent=error.message;}finally{if(epoch===sequence){busy=false;update();}}};
document.querySelector('#reset').onclick=()=>{++sequence;for(const video of videos){video.pause();video.style.display='none';video.removeAttribute('src');video.load();}active=null;pose='seated_cream';busy=false;caption.textContent='已回到初始场景。';update();};update();
</script></html>'''

def main():
    manifest=json.loads((SCENE / "manifest.json").read_text(encoding="utf-8"))
    (OUT / "media").mkdir(parents=True, exist_ok=True)
    shutil.copyfile(SCENE / "poster.png", OUT / "media/poster.png")
    for segment in manifest["segments"]:
        shutil.copyfile(SCENE / "clips" / segment["file"], OUT / "media" / segment["file"])
    (OUT / "index.html").write_text(PAGE.replace("__MANIFEST__",json.dumps(manifest,ensure_ascii=False).replace("</", "<\\/")),encoding="utf-8")
    print(OUT / "index.html")

if __name__ == "__main__":
    main()
