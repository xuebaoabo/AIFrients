"""Install explicitly reviewed sofa state transitions without replacing existing different clips."""
from __future__ import annotations
import argparse
import hashlib
import json
import shutil
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / "assets/scenes/realistic_sofa_v1"
EDGES = {
    "stand_cream": ("seated_cream", "standing_cream", "从沙发站起来"),
    "sit_cream": ("standing_cream", "seated_cream", "坐回沙发"),
    "leave_cream": ("standing_cream", "away_cream", "起身离开房间"),
    "return_cream": ("away_cream", "standing_cream", "走回沙发前"),
    "change_blue": ("away_cream", "standing_blue", "换好蓝色上衣走回来"),
    "sit_blue": ("standing_blue", "seated_blue", "坐回沙发"),
    "stand_blue": ("seated_blue", "standing_blue", "从沙发站起来"),
    "leave_blue": ("standing_blue", "away_blue", "离开房间"),
    "return_blue": ("away_blue", "standing_blue", "走回沙发前"),
    "change_cream": ("away_blue", "standing_cream", "换好奶油毛衣走回来"),
}

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def read(path):
    return json.loads(path.read_text(encoding="utf-8"))

def safe_copy(source, target, replace_reviewed=False):
    if target.exists():
        if sha(source) != sha(target):
            if not replace_reviewed:
                raise ValueError(f"Different installed file already exists: {target}")
            backup=ROOT / "output/character-resources/desktop_life_sofa_v1/installed-revisions" / (target.stem+"-"+sha(target)+target.suffix)
            safe_copy(target,backup)
            temporary=target.with_suffix(target.suffix+".tmp")
            shutil.copyfile(source,temporary)
            temporary.replace(target)
    else:
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--segment", action="append", required=True, help="stand_cream=path/to/candidate/sample.mp4")
    parser.add_argument("--poster", type=Path, required=True, help="Actual decoded first frame of the seated->standing clip")
    parser.add_argument("--install", action="store_true")
    parser.add_argument("--replace-reviewed", action="append", choices=tuple(EDGES), default=[], help="Explicitly replace this re-reviewed edge, preserving previous installed bytes in output/installed-revisions")
    args=parser.parse_args()
    records=[]
    for entry in args.segment:
        action, value=entry.split("=",1)
        if action not in EDGES:
            raise ValueError("Unknown sofa edge")
        source=Path(value).resolve()
        if not source.is_relative_to(ROOT / "output"):
            raise ValueError("Candidate must be a project output file")
        review=read(source.parent / "qa/visual-review.json")
        metrics=read(source.parent / "qa/measurements.json")
        digest=sha(source)
        if review["video_sha256"] != digest or metrics["sha256"] != digest:
            raise ValueError("Review or measurements do not match candidate bytes")
        if review["decision"] != "usable_sofa_transition_candidate" or review["action"] != action:
            raise ValueError("Candidate was not accepted for the requested sofa transition")
        if (metrics["width"],metrics["height"],metrics["fps"],metrics["codec"],metrics["audio_streams"]) != (1024,640,24.0,"h264",0):
            raise ValueError("Unexpected sofa clip media format")
        start,end,label=EDGES[action]
        records.append({"file":action+".mp4","from":start,"to":end,"label":label,"source":source.relative_to(ROOT).as_posix(),"sha256":digest,"frames":metrics["frames"],"duration_seconds":metrics["duration_seconds"],"review":(source.parent / "qa/visual-review.json").relative_to(ROOT).as_posix(),"derivation":read(source.parent / "derivation.json") if (source.parent / "derivation.json").exists() else None})
    poster=args.poster.resolve()
    if Image.open(poster).size != (1024,640):
        raise ValueError("Unexpected poster dimensions")
    manifest=read(DEST / "manifest.json") if (DEST / "manifest.json").exists() else {"schema_version":1,"scene_id":"realistic_sofa_v1","title":"小棉的沙发生活","width":1024,"height":640,"initial_state":"seated_cream","generator":"local ComfyUI / Qwen Image Edit 2511 / Wan2.2 TI2V 5B","user_acceptance":"待用户验收","segments":[],"limits":["这里只安装经过实际帧检查的动作；缺失的状态边不可用。","不同生成片段的解码边界可能仍有细微纹理差异，不宣称像素级无缝。"]}
    existing={r["file"]:r for r in manifest["segments"]}
    for record in records:
        if record["file"] in existing and existing[record["file"]]["sha256"]!=record["sha256"] and Path(record["file"]).stem not in args.replace_reviewed:
            raise ValueError("Cannot replace an installed different transition; use a versioned scene")
        existing[record["file"]]=record
    manifest["segments"]=list(existing.values())
    manifest["poster_source"]=poster.relative_to(ROOT).as_posix()
    manifest["poster_sha256"]=sha(poster)
    if args.install:
        safe_copy(poster,DEST / "poster.png")
        if not (DEST / "avatar.png").exists():
            avatar=Image.open(poster).crop((622,170,740,288)).resize((256,256),Image.Resampling.LANCZOS)
            avatar.save(DEST / "avatar.png")
        for record in records:
            safe_copy(ROOT / record["source"],DEST / "clips" / record["file"],Path(record["file"]).stem in args.replace_reviewed)
        (DEST / "manifest.json").write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
    print(json.dumps({"installed":args.install,"scene":str(DEST),"segments":[r["file"] for r in manifest["segments"]]},ensure_ascii=False))

if __name__ == "__main__":
    main()
