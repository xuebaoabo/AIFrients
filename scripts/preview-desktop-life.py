"""Measure two existing desktop-life MP4 candidates and build an offline preview.

Uses PyAV/Pillow from the local ComfyUI Python. Does not generate, transcode or
install videos. Measurements are evidence for visual review, not a quality pass.
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
from pathlib import Path
import statistics
from urllib.parse import quote

import av
from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageStat

ROOT = Path(__file__).resolve().parents[1]
STYLES = (("virtual", "可爱虚拟小棉"), ("realistic", "写实成年女性"))


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def relative_url(path, output):
    # Relative file URLs work offline and keep local drive letters out of HTML.
    return quote(Path(os.path.relpath(path, output)).as_posix(), safe="/._-~")


def rounded(value):
    return None if value is None else round(float(value), 6)


def pixel_difference(first, second):
    if first.size != second.size:
        return None
    return sum(ImageStat.Stat(ImageChops.difference(first, second)).mean) / 3.0


def inspect_poster(path):
    with Image.open(path) as image:
        image.load()
        require(getattr(image, "n_frames", 1) == 1, f"Poster must be a single image: {path}")
        width, height = image.size
        image_format = image.format
    return {"width": width, "height": height, "format": image_format,
            "sha256": sha(path), "bytes": path.stat().st_size}


def inspect_video(path):
    require(path.suffix.lower() == ".mp4", f"Expected an existing MP4: {path}")
    with av.open(str(path)) as container:
        videos = list(container.streams.video)
        require(len(videos) == 1, f"Expected exactly one video stream: {path}")
        stream = videos[0]
        rate = stream.average_rate or stream.guessed_rate
        declared_fps = float(rate) if rate else None
        audio = []
        for track in container.streams.audio:
            context = track.codec_context
            audio.append({"codec": context.name, "sample_rate": context.sample_rate,
                          "layout": context.layout.name if context.layout else None})
        result = {
            "sha256": sha(path), "bytes": path.stat().st_size,
            "codec": stream.codec_context.name, "pixel_format": stream.codec_context.format.name
            if stream.codec_context.format else None,
            "declared_fps": rounded(declared_fps), "declared_frame_count": stream.frames or None,
            "container_duration_seconds": rounded(container.duration / av.time_base)
            if container.duration is not None else None,
            "stream_duration_seconds": rounded(stream.duration * stream.time_base)
            if stream.duration is not None and stream.time_base is not None else None,
            "audio_track_count": len(audio), "audio_tracks": audio,
        }
        first = previous = last = None
        first_hash = last_hash = None
        seen, dimensions = set(), set()
        timestamps, intervals = [], []
        count = duplicate_pairs = 0
        current_run = longest_run = 1
        differences = []
        last_frame_duration = None
        for frame in container.decode(stream):
            image = frame.to_image().convert("RGB")
            dimensions.add(image.size)
            frame_hash = hashlib.sha256(image.tobytes()).hexdigest()
            timestamp = float(frame.pts * frame.time_base) if frame.pts is not None and frame.time_base else None
            if timestamp is not None and timestamps and timestamps[-1] is not None:
                intervals.append(timestamp - timestamps[-1])
            timestamps.append(timestamp)
            frame_duration = getattr(frame, "duration", None)
            last_frame_duration = float(frame_duration * frame.time_base) if frame_duration and frame.time_base else None
            if first is None:
                first, first_hash = image.copy(), frame_hash
            if previous is not None:
                if frame_hash == last_hash:
                    duplicate_pairs += 1
                    current_run += 1
                    longest_run = max(longest_run, current_run)
                else:
                    current_run = 1
                difference = pixel_difference(previous, image)
                if difference is not None:
                    differences.append(difference)
            seen.add(frame_hash)
            count += 1
            previous, last, last_hash = image, image, frame_hash
        require(count > 0, f"The video contains no decodable frames: {path}")
        require(len(dimensions) == 1, f"Frame dimensions change within the clip: {path}")
        width, height = next(iter(dimensions))
        valid_intervals = [interval for interval in intervals if interval > 0]
        final_interval = last_frame_duration or (statistics.median(valid_intervals) if valid_intervals else
                                               (1.0 / declared_fps if declared_fps else None))
        first_timestamp, last_timestamp = timestamps[0], timestamps[-1]
        decoded_fps = None
        if count > 1 and first_timestamp is not None and last_timestamp is not None and last_timestamp > first_timestamp:
            decoded_fps = (count - 1) / (last_timestamp - first_timestamp)
        duration = None
        if first_timestamp is not None and last_timestamp is not None and final_interval is not None:
            duration = last_timestamp - first_timestamp + final_interval
        if duration is None:
            duration = result["stream_duration_seconds"] or result["container_duration_seconds"]
        if duration is None and declared_fps:
            duration = count / declared_fps
        result.update({
            "width": width, "height": height, "decoded_frame_count": count,
            "duration_seconds": rounded(duration), "decoded_fps_from_timestamps": rounded(decoded_fps),
            "first_timestamp_seconds": rounded(first_timestamp), "last_timestamp_seconds": rounded(last_timestamp),
            "frames_without_timestamp": sum(value is None for value in timestamps),
            "non_increasing_timestamp_intervals": sum(value <= 0 for value in intervals),
            "adjacent_exact_duplicate_pairs": duplicate_pairs,
            "adjacent_exact_duplicate_fraction": rounded(duplicate_pairs / (count - 1)) if count > 1 else 0,
            "unique_decoded_rgb_frames": len(seen), "repeated_decoded_rgb_frames": count - len(seen),
            "longest_identical_frame_run": longest_run,
            "first_last_exact_match": first_hash == last_hash,
            "first_last_mean_absolute_rgb_difference_0_255": rounded(pixel_difference(first, last)),
            "mean_adjacent_absolute_rgb_difference_0_255": rounded(statistics.mean(differences)) if differences else None,
            "maximum_adjacent_absolute_rgb_difference_0_255": rounded(max(differences)) if differences else None,
        })
    # A second partial decode gets the exact middle frame without retaining a
    # full clip's images in memory. Only the three contact-sheet frames survive.
    middle_index = count // 2
    middle = first
    with av.open(str(path)) as container:
        for index, frame in enumerate(container.decode(video=0)):
            if index == middle_index:
                middle = frame.to_image().convert("RGB")
                break
    contact_frames = [("首帧", 0, timestamps[0], first),
                      ("中帧", middle_index, timestamps[middle_index], middle),
                      ("尾帧", count - 1, timestamps[-1], last)]
    return result, contact_frames


def make_contact_sheet(label, frames, destination):
    tile_width = 384
    image_height = round(tile_width * frames[0][3].height / frames[0][3].width)
    board = Image.new("RGB", (tile_width * 3 + 64, image_height + 132), "#eee9e1")
    draw = ImageDraw.Draw(board)
    font_file = Path("C:/Windows/Fonts/msyh.ttc")
    font = ImageFont.truetype(str(font_file), 22) if font_file.exists() else ImageFont.load_default()
    small = ImageFont.truetype(str(font_file), 16) if font_file.exists() else ImageFont.load_default()
    draw.text((16, 13), f"{label} · 首 / 中 / 尾帧（待视觉检查）", font=font, fill="#403a31")
    for position, (name, frame_index, timestamp, image) in enumerate(frames):
        left = 16 + position * (tile_width + 16)
        image = image.resize((tile_width, image_height), Image.Resampling.LANCZOS)
        board.paste(image, (left, 54))
        when = f"{timestamp:.3f}s" if timestamp is not None else "时间戳缺失"
        draw.text((left, image_height + 68), f"{name} · frame {frame_index} · {when}", font=small, fill="#403a31")
    board.save(destination)


HTML = r'''<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>桌面生活 · 双风格视频小样</title>
<style>
:root{color-scheme:light;font-family:Segoe UI,"Microsoft YaHei",sans-serif;color:#332f29;background:#f3efe8}
*{box-sizing:border-box}body{margin:0}main{max-width:1240px;margin:auto;padding:32px 24px 50px}
header{display:flex;gap:16px;justify-content:space-between;align-items:center;margin-bottom:24px}
h1{font-size:28px;margin:0 0 8px;font-weight:650;letter-spacing:.02em}p{margin:0;color:#756c60;line-height:1.7}
.badge{font-size:13px;color:#6f5941;background:#e8decd;border-radius:99px;padding:9px 14px;white-space:nowrap}
.tabs{display:flex;gap:8px;margin-bottom:18px}button{font:inherit;cursor:pointer;border:1px solid #d9d0c1;border-radius:10px;padding:10px 16px;background:#fff;color:inherit}
button[aria-pressed="true"]{background:#6f5941;border-color:#6f5941;color:#fff}button:focus-visible,input:focus-visible,a:focus-visible{outline:3px solid #b48751;outline-offset:3px}
.player{background:#181714;border-radius:18px;overflow:hidden;box-shadow:0 12px 36px #4f3c2515}video{display:block;width:100%;max-height:640px;aspect-ratio:16/9;object-fit:contain;background:#181714}
.controls{display:flex;align-items:center;gap:14px;flex-wrap:wrap;padding:15px;background:#fff}.controls button{min-width:78px;background:#f4eee4}.controls label{font-size:14px;white-space:nowrap}.controls input[type="checkbox"]{accent-color:#6f5941}
#seek{flex:1;min-width:160px;accent-color:#8c704f}#clock{font-size:13px;font-variant-numeric:tabular-nums;color:#756c60;min-width:100px}
.info{display:flex;justify-content:space-between;gap:20px;align-items:center;margin:21px 0}h2{font-size:20px;margin:0 0 7px}.links{display:flex;gap:14px;white-space:nowrap}a{color:#7b5932;text-underline-offset:3px}
.metrics{display:grid;grid-template-columns:repeat(4,1fr);gap:12px}.metric{background:#fff;padding:16px;border-radius:12px}.metric span{display:block;color:#837968;font-size:12px;margin-bottom:7px}.metric strong{font-weight:600;font-size:19px}
.note{margin-top:15px;font-size:13px}figure{margin:24px 0 0}figure img{display:block;width:100%;height:auto;border-radius:12px}figcaption{margin-top:8px;color:#817567;font-size:13px}
#error{margin-top:12px;color:#993f30}footer{margin-top:24px;font-size:13px;color:#82796d}@media(max-width:700px){main{padding:22px 14px}header,.info{display:block}.badge{display:inline-block;margin-top:12px}.metrics{grid-template-columns:repeat(2,1fr)}.links{margin-top:12px}.controls{gap:10px}h1{font-size:24px}}
</style></head><body><main>
<header><div><h1>她在桌面的一小段生活</h1><p>两种人物风格，同一个安静陪伴的方向。</p></div><span class="badge">素材小样 · 尚未接入桌宠</span></header>
<nav class="tabs" aria-label="人物风格"><button data-style="0" aria-pressed="true">可爱虚拟小棉</button><button data-style="1" aria-pressed="false">写实成年女性</button></nav>
<div class="player"><video id="video" preload="metadata" playsinline aria-label="当前人物生活视频"></video>
<div class="controls"><button id="play" type="button">播放</button><span id="clock">0:00 / 0:00</span><input id="seek" type="range" min="0" max="1000" value="0" step="1" aria-label="播放进度"><label><input id="loop" type="checkbox"> 循环播放</label><label><input id="sound" type="checkbox"> 播放声音</label></div></div>
<p id="error" role="alert" hidden></p><section class="info"><div><h2 id="name"></h2><p id="specs"></p></div><div class="links"><a id="source" download>原始 MP4</a><a id="poster" target="_blank">场景母图</a><a href="report.json" target="_blank">检测记录</a></div></section>
<section class="metrics" aria-label="解码测量"><div class="metric"><span>实际解码帧数</span><strong id="frames"></strong></div><div class="metric"><span>相邻完全重复帧</span><strong id="duplicates"></strong></div><div class="metric"><span>首尾平均像素差 / 255</span><strong id="edge"></strong></div><div class="metric"><span>音轨</span><strong id="audio"></strong></div></section>
<p class="note">以上数值只记录解码与画面差异，不代表质量验收。请观察人物是否一致、手部与道具是否自然，以及首尾能否衔接；循环默认关闭。</p>
<figure><img id="contact" alt="当前视频的首帧、中帧和尾帧联系表"><figcaption>首 / 中 / 尾帧来自实际视频，保留原始宽高比。</figcaption></figure>
<footer>本页仅用于本地视频小样预览；桌面播放和互动选项尚未接入。</footer>
</main><script id="data" type="application/json">__DATA__</script><script>
const data=JSON.parse(document.getElementById('data').textContent),video=document.getElementById('video'),seek=document.getElementById('seek'),play=document.getElementById('play'),loop=document.getElementById('loop'),sound=document.getElementById('sound'),error=document.getElementById('error');
const byId=id=>document.getElementById(id);let dragging=false;
const time=s=>{if(!Number.isFinite(s)||s<0)return '0:00';return `${Math.floor(s/60)}:${String(Math.floor(s%60)).padStart(2,'0')}`};
function update(){const duration=Number.isFinite(video.duration)?video.duration:0;if(!dragging)seek.value=duration?Math.round(video.currentTime/duration*1000):0;byId('clock').textContent=`${time(video.currentTime)} / ${time(duration)}`;play.textContent=video.paused?'播放':'暂停';}
function select(index){const sample=data.samples[index],m=sample.video;video.pause();video.src=sample.video_url;video.poster=sample.poster_url;video.loop=loop.checked;video.muted=!sound.checked;video.load();error.hidden=true;seek.value=0;byId('name').textContent=sample.label;const fps=m.decoded_fps_from_timestamps??m.declared_fps;byId('specs').textContent=`${m.width} × ${m.height} · ${m.duration_seconds==null?'时长未知':m.duration_seconds.toFixed(2)+' 秒'} · ${fps==null?'帧率未知':fps.toFixed(2)+' fps'} · ${m.codec}`;byId('frames').textContent=m.decoded_frame_count;byId('duplicates').textContent=`${m.adjacent_exact_duplicate_pairs} / ${Math.max(m.decoded_frame_count-1,0)}`;byId('edge').textContent=m.first_last_mean_absolute_rgb_difference_0_255?.toFixed(2)??'不可比较';byId('audio').textContent=m.audio_track_count?`${m.audio_track_count} 条`:'无音轨';sound.disabled=!m.audio_track_count;byId('source').href=sample.video_url;byId('poster').href=sample.poster_url;byId('contact').src=sample.contact_sheet_url;document.querySelectorAll('[data-style]').forEach(b=>b.setAttribute('aria-pressed',Number(b.dataset.style)===index?'true':'false'));update();}
play.addEventListener('click',async()=>{if(video.paused){try{await video.play();}catch{error.textContent='浏览器无法播放此文件，请用本地播放器打开原始 MP4。';error.hidden=false;}}else video.pause();});
loop.addEventListener('change',()=>video.loop=loop.checked);sound.addEventListener('change',()=>video.muted=!sound.checked);
seek.addEventListener('input',()=>{dragging=true;if(Number.isFinite(video.duration))video.currentTime=Number(seek.value)/1000*video.duration;update();});seek.addEventListener('change',()=>{dragging=false;update();});
['timeupdate','loadedmetadata','play','pause','ended','durationchange'].forEach(name=>video.addEventListener(name,update));video.addEventListener('error',()=>{error.textContent='浏览器未能加载视频，可检查路径或用本地播放器打开原始 MP4。';error.hidden=false;});
document.querySelectorAll('[data-style]').forEach(button=>button.addEventListener('click',()=>select(Number(button.dataset.style))));select(0);
</script></body></html>'''


def build_preview(args):
    output = args.output.resolve()
    require(any(output.is_relative_to((ROOT / parent).resolve()) for parent in ("output", "build")),
            "Preview output must be inside this project's output/ or build/ directory")
    inputs = [(style, label, getattr(args, style + "_video").resolve(), getattr(args, style + "_poster").resolve())
              for style, label in STYLES]
    destinations = [output / name for name in ("index.html", "report.json", "virtual-contact.png", "realistic-contact.png")]
    require(not any(source in destinations for _, _, video, poster in inputs for source in (video, poster)),
            "Preview output would overwrite an input file")
    samples, sheets = [], []
    for style, label, video, poster in inputs:
        require(video.is_file() and poster.is_file(), f"Missing video or poster for {style}")
        measurements, frames = inspect_video(video)
        poster_info = inspect_poster(poster)
        sample = {"style": style, "label": label, "video_url": relative_url(video, output),
                  "poster_url": relative_url(poster, output), "contact_sheet_url": f"{style}-contact.png",
                  "video": measurements, "poster": poster_info,
                  "contact_frames": [{"label": name, "frame_index": index, "timestamp_seconds": rounded(timestamp)}
                                     for name, index, timestamp, _ in frames]}
        samples.append(sample)
        sheets.append((label, frames, output / sample["contact_sheet_url"]))
    report = {"schema_version": 1, "created_at": dt.datetime.now(dt.timezone.utc).isoformat(),
              "status": "measurements_only_visual_review_required", "desktop_player_integrated": False,
              "loop_default": False, "metric_notes": {
                  "duplicates": "Exact SHA-256 equality of full decoded RGB pixels; not a perceptual similarity test.",
                  "pixel_difference": "Mean absolute full-frame RGB channel difference on the 0-255 scale.",
                  "duration": "Decoded first-to-last timestamps plus final frame interval, with stream/container fallback.",
                  "quality": "No automatic judgment of character identity, anatomy, motion quality or seamless looping."},
              "samples": samples}
    output.mkdir(parents=True, exist_ok=True)
    for label, frames, destination in sheets:
        make_contact_sheet(label, frames, destination)
    encoded = json.dumps(report, ensure_ascii=False, indent=2)
    (output / "report.json").write_text(encoded + "\n", encoding="utf-8")
    safe_data = encoded.replace("<", "\\u003c").replace("\u2028", "\\u2028").replace("\u2029", "\\u2029")
    (output / "index.html").write_text(HTML.replace("__DATA__", safe_data), encoding="utf-8")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for style, _ in STYLES:
        parser.add_argument(f"--{style}-video", type=Path, required=True)
        parser.add_argument(f"--{style}-poster", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        report = build_preview(args)
    except (OSError, ValueError, av.FFmpegError) as error:
        parser.exit(1, f"Video preview failed: {error}\n")
    print(json.dumps({"preview": str(args.output.resolve() / "index.html"),
                      "report": str(args.output.resolve() / "report.json"),
                      "samples": [{"style": sample["style"], "frames": sample["video"]["decoded_frame_count"],
                                   "duration_seconds": sample["video"]["duration_seconds"]}
                                  for sample in report["samples"]],
                      "visual_review_required": True}, ensure_ascii=False))


if __name__ == "__main__":
    main()
