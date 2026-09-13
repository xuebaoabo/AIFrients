"""Copy real rendered PNGs and make an offline, frame-accurate visual review."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import shutil
from PIL import Image


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    source, output = args.input.resolve(), args.output.resolve()
    manifest = json.loads((source / 'render_manifest.json').read_text(encoding='utf-8'))
    output.mkdir(parents=True, exist_ok=True)
    images = output / 'images'
    images.mkdir(exist_ok=True)
    checks = []
    for record in manifest['image_frames']:
        path = source / record['filename']
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        if digest != record['png_sha256']:
            raise ValueError(f'Render checksum differs: {path}')
        with Image.open(path) as image:
            image.load()
            if image.mode != 'RGBA' or list(image.size) != manifest['canvas']:
                raise ValueError(f'Unexpected PNG format: {path}')
            alpha = image.getchannel('A')
            box = alpha.getbbox()
            if not box or alpha.getextrema() != (0, 255):
                raise ValueError(f'Empty image or missing transparency: {path}')
            if box[0] <= 1 or box[1] <= 1 or box[2] >= image.width - 1 or box[3] >= image.height - 1:
                raise ValueError(f'Character touches canvas edge: {path}')
            checks.append({'filename': path.name, 'sha256': digest, 'alpha_bbox': box})
        shutil.copyfile(path, images / path.name)
    for direction in ('front', 'right'):
        records = [x for x in manifest['image_frames'] if x['animation'] == 'Walk_Loop' and x['direction'] == direction]
        if len(records) != manifest['frames_per_direction']:
            raise ValueError(f'Missing walk frames for {direction}')
        if len({x['png_sha256'] for x in records}) != len(records):
            raise ValueError(f'Duplicate walk images in {direction}')
    shutil.copyfile(source / 'render_manifest.json', output / 'render_manifest.json')
    shutil.copyfile(source / 'cream_knit_static.tscn', output / 'cream_knit_static.tscn')
    root = Path(__file__).resolve().parents[2]
    shutil.copyfile(root / 'assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png', images / 'reference.png')
    shutil.copyfile(root / 'output/character-resources/walk_3d_trial_v1/source/License.txt', output / 'Quaternius_License.txt')
    (output / 'validation.json').write_text(json.dumps({'checked_images': len(checks),
        'source_pixels_modified': False, 'checks': checks,
        'scope': 'Checksums, RGBA, unclipped bounds and unique frames. Visual quality requires human review.'}, ensure_ascii=False, indent=2), encoding='utf-8')
    data = {'count': manifest['frames_per_direction'], 'duration': manifest['cycle_seconds']}
    (output / 'index.html').write_text(HTML.replace('__DATA__', json.dumps(data)), encoding='utf-8')
    # Inspection sheet only; runtime PNGs remain byte-for-byte copies.
    sheet = Image.new('RGB', (1536, 768), '#f4eee5')
    for offset, name in enumerate(('idle_front.png', 'idle_front_right.png', 'idle_right.png')):
        with Image.open(source / name) as image:
            preview = image.copy()
            preview.thumbnail((512, 768), Image.Resampling.LANCZOS)
            sheet.paste(preview, (offset * 512 + (512 - preview.width) // 2, 0), preview)
    sheet.save(output / 'appearance_review.png')
    contact = Image.new('RGB', (1536, 768), '#f4eee5')
    for row, direction in enumerate(('front', 'right')):
        for column in range(6):
            index = column * manifest['frames_per_direction'] // 6 + 1
            with Image.open(source / f'walk_{direction}_{index:02d}.png') as image:
                small = image.resize((256, 384), Image.Resampling.LANCZOS)
                contact.paste(small, (column * 256, row * 384), small)
    contact.save(output / 'walk_contact_sheet.png')
    animated = []
    for index in range(manifest['frames_per_direction']):
        frame = Image.new('RGB', (512, 384), '#f4eee5')
        for column, direction in enumerate(('front', 'right')):
            with Image.open(source / f'walk_{direction}_{index + 1:02d}.png') as image:
                small = image.resize((256, 384), Image.Resampling.LANCZOS)
                frame.paste(small, (column * 256, 0), small)
        animated.append(frame)
    palette_sheet = Image.new('RGB', (512, 384 * 6), '#f4eee5')
    for position in range(6):
        palette_sheet.paste(animated[position * len(animated) // 6], (0, position * 384))
    palette = palette_sheet.quantize(colors=256, method=Image.Quantize.MEDIANCUT)
    quantized = [frame.quantize(palette=palette, dither=Image.Dither.NONE) for frame in animated]
    endpoints = [round(i * manifest['cycle_seconds'] * 100 / len(animated)) * 10 for i in range(len(animated) + 1)]
    durations = [endpoints[i + 1] - endpoints[i] for i in range(len(animated))]
    quantized[0].save(output / 'walk_review.gif', save_all=True, append_images=quantized[1:],
                      duration=durations, loop=0, disposal=2, optimize=False)
    print(f'PREVIEW_READY {output / "index.html"}; {len(checks)} RGBA PNGs verified')


HTML = r'''<!doctype html>
<html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>奶油针织 · 三维外观试版</title>
<style>
:root{color-scheme:light;--ink:#493b36;--muted:#88766b;--edge:#e5d9ca;--accent:#98745d}
*{box-sizing:border-box}body{margin:0;background:#f7f3ed;color:var(--ink);font:15px/1.6 'Segoe UI','Microsoft YaHei',sans-serif}
main{max-width:1160px;margin:auto;padding:32px 28px 80px}header{display:flex;justify-content:space-between;gap:20px;align-items:center}
h1{font-size:28px;letter-spacing:.03em;margin:5px 0}p{margin:4px 0;color:var(--muted)}small,.eyebrow{color:var(--muted);font-size:12px;letter-spacing:.09em}
.tag{border:1px solid var(--edge);border-radius:30px;padding:7px 14px;white-space:nowrap;background:#fffaf3}
.toolbar{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin:22px 0 18px}button{font:inherit;padding:9px 17px;border:1px solid var(--edge);border-radius:9px;color:var(--ink);background:white;cursor:pointer}
button:hover{border-color:var(--accent)}button.selected,button.primary{background:var(--accent);border-color:var(--accent);color:white}.spacer{flex:1}
.walkgrid{display:grid;grid-template-columns:1fr 1fr;gap:20px}.card{border:1px solid var(--edge);border-radius:16px;overflow:hidden;background:#fffcf8}
.cardtop{display:flex;justify-content:space-between;padding:13px 18px;border-bottom:1px solid var(--edge);font-weight:600}.cardtop small{font-weight:400}
.stage{background:#f0e8dc;position:relative;overflow:hidden;display:flex;align-items:flex-end;justify-content:center;height:clamp(280px,calc(100vh - 360px),680px)}.stage:after{content:'';position:absolute;bottom:4%;left:10%;right:10%;border-top:1px dashed #c7b9a8;pointer-events:none}
.stage img{display:block;width:auto;height:100%;max-width:100%;object-fit:contain;position:relative;z-index:1}.dark .stage{background:#30343e}.checker .stage{background-color:#eee8df;background-image:linear-gradient(45deg,#ddd5ca 25%,transparent 25%),linear-gradient(-45deg,#ddd5ca 25%,transparent 25%),linear-gradient(45deg,transparent 75%,#ddd5ca 75%),linear-gradient(-45deg,transparent 75%,#ddd5ca 75%);background-size:32px 32px;background-position:0 0,0 16px,16px -16px,-16px 0}
.controls{margin:20px 0;background:#fffcf8;border:1px solid var(--edge);border-radius:12px;padding:16px;display:flex;align-items:center;gap:14px}.controls input{flex:1;min-width:70px;accent-color:var(--accent)}output{font-variant-numeric:tabular-nums;min-width:86px;text-align:right}
.staticgrid{display:grid;grid-template-columns:repeat(3,1fr);gap:15px}.refrow{display:grid;grid-template-columns:260px 1fr;gap:24px;margin-top:26px;align-items:center}.refrow img{width:100%;border-radius:12px;background:#ece3d8}.notes{padding:25px;background:#fffaf3;border:1px solid var(--edge);border-radius:14px}.notes h2{font-size:18px;margin:0 0 10px}.notes p{margin:8px 0}.notes a{color:var(--accent)}[hidden]{display:none!important}
@media(max-width:700px){main{padding:18px 14px 40px}h1{font-size:23px}header{align-items:flex-start}.tag{display:none}.walkgrid,.staticgrid{gap:8px}.cardtop{padding:9px;font-size:13px}.refrow{grid-template-columns:110px 1fr;gap:12px}.notes{padding:15px}.controls{gap:7px;padding:10px}.controls button{padding:8px 10px}output{min-width:62px;font-size:12px}}
</style>
<main><header><div><div class="eyebrow">AIFRIENDS / CHARACTER STUDY 01</div><h1>奶油针织 · 三维外观试版</h1><p>正面与侧面步态，可暂停逐帧查看。</p></div><span class="tag">外观预览 · 尚未替换桌宠</span></header>
<div class="toolbar"><button class="selected" id="walkTab">走路</button><button id="stillTab">静态三视图</button><span class="spacer"></span><small>背景</small><button id="lightBg" class="selected">浅色</button><button id="darkBg">深色</button><button id="checkBg">透明格</button></div>
<section id="walkPanel"><div class="walkgrid"><article class="card"><div class="cardtop">正面<small>FRONT</small></div><div class="stage"><img id="front" src="images/walk_front_01.png" alt="正面走路"></div></article><article class="card"><div class="cardtop">侧面<small>SIDE</small></div><div class="stage"><img id="side" src="images/walk_right_01.png" alt="侧面走路"></div></article></div>
<div class="controls"><button id="play" class="primary">暂停</button><button id="previous" title="上一帧">←</button><input id="frame" type="range" min="0" value="0" aria-label="动画帧"><button id="next" title="下一帧">→</button><output id="counter"></output></div></section>
<section id="stillPanel" hidden><div class="staticgrid"><article class="card"><div class="cardtop">正面</div><div class="stage"><img src="images/idle_front.png" alt="正面静态"></div></article><article class="card"><div class="cardtop">四分之三视角</div><div class="stage"><img src="images/idle_front_right.png" alt="斜侧静态"></div></article><article class="card"><div class="cardtop">侧面</div><div class="stage"><img src="images/idle_right.png" alt="侧面静态"></div></article></div></section>
<div class="refrow"><img src="images/reference.png" alt="原奶油针织角色参考"><div class="notes"><h2>这轮主要看什么</h2><p>脸型、头身比例、棕色长发和针织裙是否适合角色；站姿与摆臂是否比演示人偶自然。</p><p>这是重新构建的简化三维外观，仍与原画有差距。现阶段使用有限的头发和裙摆运动，尚未完成精细表情与布料碰撞。</p><p>满意后再制作其余方向。原来的桌宠资源与回滚版本均保留。</p><small>右侧虚线为统一地面位置；所有帧使用同一相机，没有逐帧缩放或居中。</small></div></div>
</main><script>
const config=__DATA__, $=id=>document.getElementById(id);let index=0,playing=true,last=performance.now(),accum=0;
$('frame').max=config.count-1;const names=['front','right'];const cache=names.map(direction=>Array.from({length:config.count},(_,i)=>{const image=new Image();image.src=`images/walk_${direction}_${String(i+1).padStart(2,'0')}.png`;return image}));
function draw(){ $('front').src=cache[0][index].src;$('side').src=cache[1][index].src;$('frame').value=index;$('counter').textContent=`${index+1} / ${config.count}`;}
function play(value){playing=value;$('play').textContent=value?'暂停':'播放';last=performance.now();accum=0;}
function step(amount){play(false);index=(index+amount+config.count)%config.count;draw()}
$('play').onclick=()=>play(!playing);$('previous').onclick=()=>step(-1);$('next').onclick=()=>step(1);$('frame').oninput=e=>{play(false);index=Number(e.target.value);draw()};
function tab(walk){$('walkPanel').hidden=!walk;$('stillPanel').hidden=walk;$('walkTab').classList.toggle('selected',walk);$('stillTab').classList.toggle('selected',!walk);play(walk)}
$('walkTab').onclick=()=>tab(true);$('stillTab').onclick=()=>tab(false);
for(const [id,style] of [['lightBg',''],['darkBg','dark'],['checkBg','checker']])$(id).onclick=()=>{document.body.className=style;for(const other of ['lightBg','darkBg','checkBg'])$(other).classList.toggle('selected',other===id)};
function tick(now){if(playing&&!document.hidden){accum+=Math.min(now-last,200);const length=config.duration*1000/config.count;while(accum>=length){index=(index+1)%config.count;accum-=length}draw()}last=now;requestAnimationFrame(tick)}
document.addEventListener('visibilitychange',()=>{last=performance.now();accum=0});document.addEventListener('keydown',event=>{if(event.target.tagName==='INPUT')return;if(event.code==='Space'){event.preventDefault();play(!playing)}if(event.code==='ArrowLeft')step(-1);if(event.code==='ArrowRight')step(1)});draw();requestAnimationFrame(tick);
</script></html>'''

if __name__ == '__main__':
    main()
