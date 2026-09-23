"""Prepare, queue or collect the eight local realistic desktop-life actions."""
import argparse
import contextlib
import copy
import importlib.util
import io
import json
import re
import time
from pathlib import Path
from types import SimpleNamespace

SPEC = importlib.util.spec_from_file_location("desktop_life", Path(__file__).with_name("generate-desktop-life.py"))
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)
TEMPLATES = G.ROOT / "docs/comfyui-desktop-life/realistic-interactions"

COMMON = (
    "A natural realistic continuous lifestyle shot of the SAME fictional adult woman from the input image. "
    "Keep exactly the same face, long brown hair with bangs, ivory cable-knit sweater, body proportions, chair, "
    "wooden desk, open book, existing ivory ceramic mug on the LEFT side of the image, window, room and lighting. "
    "The camera is completely locked on a tripod: no pan, zoom, dolly, shake or reframing. "
    "She begins in the exact input seated reading pose, eyes directed down at the book. "
)
ENDING = (
    " The action is gentle but clearly visible, anatomically natural and unhurried. "
    "In the final part she returns her gaze downward to the open book, both hands resting in their original "
    "positions beside the book, mouth relaxed and closed, shoulders and head back in the starting seated pose. "
    "End calmly at the same reading composition. Consistent skin texture and character identity throughout."
)
NEGATIVE = (
    "camera motion, camera zoom, pan, dolly, camera shake, reframing, scene cut, changing face, identity change, "
    "changing clothes, hairstyle change, morphing, flickering, warped room, shifting furniture, duplicate person, "
    "extra limbs, extra fingers, fused fingers, missing fingers, deformed hands, warped mug, disappearing mug, "
    "duplicated mug, floating objects, talking, lip sync, open-mouth laugh, sudden jerky motion, standing up, "
    "walking, dancing, subtitles, captions, text overlay, watermark, logo, blur, low quality"
)
ACTIONS = {
    "reading": (97, "安静阅读", "She quietly reads the same open pages throughout the shot, with gentle visible breathing, "
                "one slow natural blink and tiny downward eye movements following the lines. No looking at camera, "
                "no smiling, no nodding, no page turn. Both hands and the mug remain still. Her eyes are open again at the end."),
    "greet": (97, "抬眼挥手", "During the first second she lifts her eyes toward the viewer. Then she lifts only her RIGHT hand "
              "(the hand on the LEFT side of the image, nearer the window) from the book to just below shoulder height. "
              "She gives one small clearly visible friendly open-palm wave, with a relaxed natural hand and five fingers. "
              "Her other hand stays resting on the book. She lowers the waving hand back to its original position and looks down again. "
              "The book and mug remain stationary."),
    "acknowledge": (97, "点头回应", "She briefly lifts her gaze toward the viewer, makes exactly one clearly visible small agreeing "
                     "nod by lowering then raising her chin, and gives a subtle reassuring closed-mouth smile. "
                     "Then she looks down at the book again and relaxes her lips. The nod is gentle and compact, not a bow. "
                     "Both hands stay resting in place. No waving, no cup movement, no page turn."),
    "tea": (121, "喝一口茶", "She gently reaches with her RIGHT hand (on the LEFT side of the image) toward the EXISTING ivory mug "
            "to the left of the book. She wraps that hand naturally around the mug body, lifts that same mug to her lips, "
            "takes one small sip, then lowers it and places it upright back on the exact original tabletop spot. "
            "She releases the mug and brings her right hand back beside the open book. Her left hand stays on the book throughout. "
            "One single solid ceramic mug with one unchanged handle, realistic grip, no spilling, no new objects. "
            "The lift, sip and return all occur within this one continuous shot."),
    "page_turn": (97, "翻一页书", "She keeps her gaze on the book. Using the hand on the RIGHT side of the image, she gently "
                  "lifts just ONE page at the right edge of the open book, turns that single flexible page over toward the left, "
                  "and lays it flat. Her other hand holds the book steady. She returns the moving hand to its original resting "
                  "position and continues reading. The book stays exactly in place on the desk and the mug remains untouched. "
                  "A clearly visible natural paper page turn, no repeated turns, no tearing, no multiplying pages."),
    "smile": (73, "温柔微笑", "She briefly directs her eyes toward the viewer and forms a clearly visible warm gentle CLOSED-MOUTH "
              "smile: her lip corners rise naturally and her cheeks lift slightly, with friendly softly brightened eyes. "
              "Hold this smile briefly, then relax the mouth and return the eyes downward to the book. "
              "No nod and no head turn, no laughing, no showing teeth. Both hands, the mug and book stay still."),
    "rest": (97, "闭眼小憩", "She takes a short restful pause from reading. She slowly closes both eyes fully, keeps them "
             "comfortably closed for about one second while her shoulders soften with a gentle exhale, then slowly opens both eyes "
             "and resumes looking down at the book. Her mouth stays neutral and closed. Her seated posture changes only minimally. "
             "No smile, no nod, no waving, no cup movement, no page turn. Both hands stay in place."),
    "listen": (97, "抬眼倾听", "She lifts her eyes and chin slightly to look attentively toward the viewer, holds a calm listening "
               "gaze for about one second with a relaxed neutral closed mouth, and makes one tiny attentive head tilt. "
               "Then she returns her head and gaze down to the book. Clearly attentive eyes, no big smile, no nodding, no speaking, "
               "no waving, no cup movement and no page turn. Both hands stay resting beside the book."),
}


def job_path(action, version):
    return G.OUTPUT / "realistic" / f"{action}_{version}" / "job.json"


def prepare(actions, version):
    tiled = G.request("/object_info/VAEDecodeTiled")["VAEDecodeTiled"]["input"]["required"]
    required = {"samples", "vae", "tile_size", "overlap", "temporal_size", "temporal_overlap"}
    if not required.issubset(tiled):
        raise ValueError("Installed VAEDecodeTiled inputs differ from the inspected API")
    template = G.read(G.ROOT / "docs/comfyui-desktop-life/realistic_video.api.json")
    poster = G.OUTPUT / "realistic/poster_v1/poster.png"
    actual_input = G.RUNTIME / "input" / template["1"]["inputs"]["image"]
    if G.sha(poster) != G.sha(actual_input):
        raise ValueError("Video input is not the approved realistic mother image")
    TEMPLATES.mkdir(parents=True, exist_ok=True)
    for action in actions:
        frames, label, prompt = ACTIONS[action]
        if action == "acknowledge" and version == "v2":
            prompt = ("She raises her head and looks directly toward the viewer. The main unmistakable action is ONE "
                      "deliberate agreeing HEAD NOD: her chin visibly rotates DOWN toward her upper chest, then her chin "
                      "rotates back UP to the original neutral viewing angle. Show both the downward phase and the return "
                      "upward phase clearly. This is a natural compact downward-and-up nod, not just a blink or eye movement. "
                      "Keep both eyes mostly open and her mouth relaxed during the nod, with only a tiny friendly smile "
                      "after the upward return. Then she lowers her gaze back to reading. Both hands remain still beside "
                      "the book. No waving, no head tilt sideways, no prolonged eye closing, no large grin.")
        if action == "rest" and version == "v2":
            prompt = ("She takes one BRIEF restful eye pause, then visibly wakes her eyes again. First she slowly closes "
                      "both eyes fully and relaxes for only half a second. Around the MIDDLE of the video she clearly "
                      "REOPENS BOTH EYES, raising the upper eyelids until both brown eyes are fully visible. "
                      "The visible reopening of the eyelids is an essential part of this action. During the entire LAST "
                      "TWO SECONDS both eyes remain OPEN and directed down at the book as she resumes reading. "
                      "She ends AWAKE with OPEN EYES, not asleep. Her mouth remains neutral and closed throughout, "
                      "with no smile and only gentle breathing. Both hands, mug and book remain in their original positions.")
        if action == "acknowledge" and version == "v3":
            frames = 73
            prompt = ("She looks up at the viewer and clearly NODS YES TWICE in agreement. "
                      "Two visible vertical DOWN-AND-UP nodding movements: her chin dips downward then rises back up, "
                      "and repeats this down-and-up motion once more. Keep her head upright without sideways tilt. "
                      "Her neck hinges gently forward and back, not side to side. Both eyes stay OPEN during the nods. "
                      "Her mouth stays neutral and closed; no smile, no grin, no eyes-closed expression. "
                      "The nodding head movement is the only action; both hands, book and mug stay completely still. "
                      "After both complete nods she calmly resumes looking down at the book.")
        candidate = f"{action}_{version}"
        workflow_path = TEMPLATES / f"{candidate}.api.json"
        if workflow_path.exists() or job_path(action, version).parent.exists():
            raise ValueError(f"Candidate already exists: {candidate}; choose a new version")
        graph = copy.deepcopy(template)
        graph["6"]["inputs"]["text"] = COMMON + prompt + ENDING
        graph["7"]["inputs"]["text"] = NEGATIVE
        if action == "rest" and version == "v2":
            graph["7"]["inputs"]["text"] += ", eyes remaining closed at the end, sleeping through the whole shot"
        if action == "acknowledge" and version == "v3":
            graph["7"]["inputs"]["text"] += ", sideways head tilt, head tilt, smiling, grin, eyes closed, wink, frozen head"
        graph["8"]["inputs"]["length"] = frames
        seed = 202609180100 + list(ACTIONS).index(action) + 100 * (int(version[1:]) - 1)
        graph["9"]["inputs"].update(seed=seed, steps=20, cfg=5.0)
        graph["10"] = {"class_type": "VAEDecodeTiled", "inputs": {
            "samples": ["9", 0], "vae": ["4", 0], "tile_size": 512, "overlap": 64,
            # All current clips have at most 121 frames. A single temporal
            # window avoids the brightness pulses observed every 24 frames
            # with temporal_size=32/overlap=8; spatial tiling remains enabled.
            "temporal_size": 128, "temporal_overlap": 8}}
        graph["13"]["inputs"]["filename_prefix"] = f"desktop_life_pilot_v1/realistic/{candidate}/result"
        G.write(workflow_path, graph)
        G.write(TEMPLATES / f"{candidate}.prompt.json", {
            "action": action, "label": label, "candidate": candidate, "seed": seed,
            "frames": frames, "fps": 24, "width": 1024, "height": 576,
            "source": poster.relative_to(G.ROOT).as_posix(), "source_sha256": G.sha(poster),
            "positive": graph["6"]["inputs"]["text"], "negative": graph["7"]["inputs"]["text"],
            "video_decode": graph["10"], "review_status": "candidate_requires_motion_and_anatomy_review"})
        G.prepare(SimpleNamespace(workflow=workflow_path, style="realistic", name=candidate, kind="video", output_node="13"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("prepare", "submit", "collect"))
    parser.add_argument("--actions", nargs="+", choices=tuple(ACTIONS), default=list(ACTIONS))
    parser.add_argument("--version", default="v1")
    parser.add_argument("--watch", action="store_true")
    args = parser.parse_args()
    if not re.fullmatch(r"v[1-9][0-9]*", args.version):
        parser.error("Use a version such as v1 or v2")
    if args.command == "prepare":
        prepare(args.actions, args.version)
    elif args.command == "submit":
        for action in args.actions:
            G.submit(SimpleNamespace(job=job_path(action, args.version)))
    else:
        while True:
            pending = []
            for action in args.actions:
                path = job_path(action, args.version)
                status = G.read(path)["status"]
                if status in ("complete", "failed"):
                    continue
                try:
                    captured = io.StringIO()
                    with contextlib.redirect_stdout(captured):
                        G.collect(SimpleNamespace(job=path, watch=False))
                    if G.read(path)["status"] == "complete":
                        print(captured.getvalue().strip(), flush=True)
                except (RuntimeError, ValueError) as error:
                    print(f"Collect {action}: {error}", flush=True)
                if G.read(path)["status"] not in ("complete", "failed"):
                    pending.append(action)
            if not args.watch or not pending:
                break
            time.sleep(20)
        print(json.dumps({action: G.read(job_path(action, args.version))["status"] for action in args.actions}), flush=True)


if __name__ == "__main__":
    main()
