"""Build the eight-action local preview from byte-identical selected media."""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
from pathlib import Path

import av

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SELECTION = ROOT / "docs/comfyui-desktop-life/realistic-interactions/selected-clips.json"
OUTPUT = ROOT / "output/character-resources/desktop_life_realistic_v1/preview"
CATALOG = ROOT / "apps/character-host/src/character/DesktopLifeCatalog.h"
DESCRIPTIONS = {
    "reading": "安静地看一会儿书，让时间慢下来。",
    "greet": "抬眼看向你，轻轻挥手，再回到书前。",
    "blink": "缓缓闭眼，再睁开眼睛继续看书。",
    "tea": "拿起杯子喝一口茶，再放回桌面。",
    "page_turn": "翻过一页，继续读下去。",
    "smile": "看向你，露出一个温柔的微笑。",
    "rest": "闭上眼睛，安静地休息片刻。",
    "listen": "从书页间抬起目光，认真听你说。",
}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def local_source(base, relative):
    path = (base / relative).resolve()
    if not path.is_relative_to(ROOT.resolve()) or not path.is_file():
        raise ValueError(f"Expected an existing local project media file: {relative}")
    return path


def copy_verified(source, target, expected):
    actual = sha(source)
    if actual != expected:
        raise ValueError(f"Selected media hash changed: {source}")
    if target.exists() and sha(target) != actual:
        raise ValueError(f"Preview already contains different media: {target}")
    if not target.exists():
        shutil.copyfile(source, target)
    if sha(target) != actual:
        raise ValueError(f"Preview copy hash mismatch: {target}")
    return actual


def build(selection_path):
    selection = json.loads(selection_path.read_text(encoding="utf-8"))
    source_root = ROOT if "selected" in selection else selection_path.parent
    selected = selection.get("selected") or {entry["action"]: entry for entry in selection["clips"]}
    catalog = re.findall(r'DesktopLifeAction\{"([^"]+)", L"([^"]+)", L"([^"]+)"\}',
                         CATALOG.read_text(encoding="utf-8"))
    if len(catalog) != 8 or {Path(entry[2]).stem for entry in catalog} != set(DESCRIPTIONS):
        raise ValueError("Expected the current eight-action desktop life catalog")
    if set(selected) != set(DESCRIPTIONS):
        raise ValueError("The preview requires exactly the eight reviewed realistic actions")
    media = OUTPUT / "media"
    media.mkdir(parents=True, exist_ok=True)
    poster = local_source(source_root, selection["poster"])
    poster_hash = copy_verified(poster, media / "poster.png", selection["poster_sha256"])
    clips = []
    for action_id, label, filename in catalog:
        name = Path(filename).stem
        entry = selected[name]
        source = local_source(source_root, entry["file"])
        if source.suffix.lower() != ".mp4":
            raise ValueError("Selected clips must be MP4 files")
        digest = copy_verified(source, media / filename, entry["sha256"])
        with av.open(str(source)) as container:
            if len(container.streams.video) != 1 or container.streams.audio:
                raise ValueError("Expected one silent video stream per selected action")
            stream = container.streams.video[0]
            fps = float(stream.average_rate)
            duration = float(stream.duration * stream.time_base)
            width, height = stream.codec_context.width, stream.codec_context.height
            if (width, height) != (1024, 576) or abs(fps - 24) > 0.001:
                raise ValueError("Selected video dimensions or frame rate changed")
            if abs(duration - entry["duration_seconds"]) > 0.01:
                raise ValueError("Selected video duration differs from its review record")
        clips.append({
            "id": action_id, "name": name, "label": label, "description": DESCRIPTIONS[name],
            "video_url": "media/" + filename, "source": source.relative_to(ROOT).as_posix(),
            "sha256": digest, "bytes": source.stat().st_size, "duration_seconds": duration,
            "frames": entry["frames"], "width": width, "height": height, "fps": fps,
        })
    if len({clip["sha256"] for clip in clips}) != 8:
        raise ValueError("The eight actions must contain eight different original videos")
    data = {"poster_url": "media/poster.png", "clips": clips}
    report = {"scene_id": selection["scene_id"], "selection": selection_path.relative_to(ROOT).as_posix(),
              "poster_sha256": poster_hash, "copied_video_count": len(clips),
              "copies_byte_identical": True, "clips": clips}
    (OUTPUT / "media-manifest.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    embedded = json.dumps(data, ensure_ascii=False).replace("<", "\\u003c")
    (OUTPUT / "index.html").write_text(HTML.replace("__MEDIA_DATA__", embedded), encoding="utf-8")
    print(json.dumps({"preview": str(OUTPUT / "index.html"), "videos": len(clips),
                      "poster_and_video_hashes_verified": True,
                      "total_seconds": sum(clip["duration_seconds"] for clip in clips)}, ensure_ascii=False))


HTML = """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>桌面生活 · 真人互动预览</title><style>
:root{color-scheme:light;font-family:Segoe UI,"Microsoft YaHei",sans-serif;color:#332f29;background:#f3efe8}
*{box-sizing:border-box}body{margin:0}main{max-width:1120px;margin:auto;padding:32px 24px 44px}
header{display:flex;justify-content:space-between;align-items:center;gap:20px;margin-bottom:24px}
h1{font-size:28px;line-height:1.4;margin:0 0 8px;font-weight:650}p{margin:0;color:#756c60;line-height:1.7}
.badge{font-size:13px;white-space:nowrap;border-radius:99px;background:#e8decd;color:#6f5941;padding:9px 14px}
.actions{display:grid;grid-template-columns:repeat(4,1fr);gap:10px;margin-bottom:20px}
button{font:inherit;cursor:pointer;color:inherit;border:1px solid #d9d0c1;background:#fff;border-radius:10px;padding:12px 16px}
button:hover{border-color:#ad9576}button[aria-pressed="true"]{color:#fff;background:#6f5941;border-color:#6f5941}
button:focus-visible,input:focus-visible,a:focus-visible{outline:3px solid #b48751;outline-offset:3px}
.player{background:#181714;border-radius:16px;overflow:hidden;box-shadow:0 12px 36px #4f3c2515}
video{display:block;width:100%;aspect-ratio:16/9;object-fit:contain;background:#181714}
.controls{display:flex;align-items:center;gap:15px;padding:14px 16px;background:#fff}.controls button{min-width:88px;background:#f4eee4}
#seek{flex:1;min-width:80px;accent-color:#8c704f}#clock{font-variant-numeric:tabular-nums;font-size:13px;color:#756c60;white-space:nowrap}
.info{display:flex;justify-content:space-between;align-items:flex-start;gap:20px;margin:22px 0 18px}
h2{margin:0 0 6px;font-size:22px}#specs{margin-top:6px;font-size:13px;color:#8a7b68}
.links{display:flex;gap:18px;white-space:nowrap;margin-top:7px}a{color:#7b5932;text-underline-offset:3px;font-size:14px}
.note{font-size:13px;padding:15px 18px;background:#ebe3d6;border-radius:10px}#error{color:#9d4334;margin-top:12px}
footer{margin-top:18px;font-size:13px;color:#82796d}@media(max-width:680px){main{padding:22px 14px}.actions{grid-template-columns:repeat(2,1fr)}header,.info{display:block}.badge{display:inline-block;margin-top:12px}.links{margin-top:14px}.controls{gap:9px;padding:12px}h1{font-size:24px}#clock{font-size:12px}}
</style></head><body><main>
<header><div><h1>她在桌面的一段日常</h1><p>同一个窗边书桌，八种安静而自然的互动。</p></div><span class="badge">真人生活 · 8 段原片</span></header>
<nav id="actions" class="actions" aria-label="选择一个互动"></nav>
<div class="player"><video id="video" preload="metadata" playsinline muted aria-label="真人桌面生活原始互动素材"></video>
<div class="controls"><button id="play" type="button">播放</button><input id="seek" type="range" min="0" max="1000" value="0" step="1" disabled aria-label="播放进度"><span id="clock">0.0 / 0.0 秒</span></div></div>
<p id="error" role="alert" hidden></p><section class="info"><div><h2 id="name"></h2><p id="description"></p><p id="specs"></p></div><div class="links"><a id="original" target="_blank" rel="noopener">查看原始 MP4</a><a id="poster" target="_blank" rel="noopener">查看场景母图</a></div></section>
<p class="note">原始互动素材预览，桌面程序另有过渡。这里每段只播放一次，结尾保留最后一帧。</p>
<footer>页面打开时保持暂停。点击互动按钮播放对应原片，也可以暂停或拖动进度仔细查看。</footer>
</main><script id="media-data" type="application/json">__MEDIA_DATA__</script><script>
const data=JSON.parse(document.getElementById('media-data').textContent);
const video=document.getElementById('video'),play=document.getElementById('play'),seek=document.getElementById('seek');
const error=document.getElementById('error'),clock=document.getElementById('clock');let current=0,selection=0;
video.muted=true;video.loop=false;video.autoplay=false;video.poster=data.poster_url;document.getElementById('poster').href=data.poster_url;
const buttons=data.clips.map((clip,index)=>{const button=document.createElement('button');button.type='button';button.textContent=clip.label;button.setAttribute('aria-pressed','false');button.dataset.action=clip.id;button.addEventListener('click',()=>selectClip(index,true));document.getElementById('actions').append(button);return button});
function showError(){error.textContent='视频暂时无法播放，请重新选择互动。';error.hidden=false}
function update(){const duration=Number.isFinite(video.duration)?video.duration:data.clips[current].duration_seconds;const position=Number.isFinite(video.currentTime)?video.currentTime:0;clock.textContent=position.toFixed(1)+' / '+duration.toFixed(1)+' 秒';seek.value=duration>0?Math.round(position/duration*1000):0;play.textContent=video.paused?(video.ended?'重播':'播放'):'暂停'}
async function selectClip(index,start){const token=++selection;video.pause();current=index;const clip=data.clips[index];error.hidden=true;seek.disabled=true;seek.value=0;buttons.forEach((button,i)=>button.setAttribute('aria-pressed',String(i===index)));document.getElementById('name').textContent=clip.label;document.getElementById('description').textContent=clip.description;document.getElementById('specs').textContent=clip.duration_seconds.toFixed(2)+' 秒 · '+clip.width+' × '+clip.height+' · '+clip.fps+' fps';document.getElementById('original').href=clip.video_url;video.src=clip.video_url;video.load();update();if(start){try{await video.play()}catch(e){if(token===selection&&e.name!=='AbortError')showError()}}}
play.addEventListener('click',async()=>{if(!video.paused){video.pause();return}const token=selection;if(video.ended)video.currentTime=0;try{await video.play()}catch(e){if(token===selection&&e.name!=='AbortError')showError()}});
seek.addEventListener('input',()=>{if(Number.isFinite(video.duration)&&video.duration>0){video.currentTime=Number(seek.value)/1000*video.duration;update()}});
video.addEventListener('loadedmetadata',()=>{seek.disabled=false;update()});['timeupdate','play','pause','ended','durationchange'].forEach(name=>video.addEventListener(name,update));video.addEventListener('error',showError);
selectClip(0,false);
</script></body></html>
"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--selection", type=Path, default=DEFAULT_SELECTION)
    args = parser.parse_args()
    build(args.selection.resolve())
