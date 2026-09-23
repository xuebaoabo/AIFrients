"""Prepare the single authorized framing refinement of the close sofa candidate."""
from __future__ import annotations

import importlib.util
import shutil
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("desktop_life", ROOT / "scripts/generate-desktop-life.py")
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)
NAME = "sofaclose_poster_v2"
DOCS = Path(__file__).resolve().parent
PROMPT = (
    "Refine this exact photograph by changing ONLY the woman's overall placement, overall scale and smile. "
    "Preserve the EXACT SAME adult woman's identity, face, facial proportions, nose, eyes, hairstyle, skin, "
    "striped black-and-white top, black trousers and seated body pose. Preserve the exact same fixed camera, "
    "black leather sofa, charcoal wall, lighting, textures and realistic photographic style. "
    "MOVE THE ENTIRE SEATED WOMAN 120 PIXELS TO THE RIGHT in this 1024 by 576 image. Her face and body "
    "center should now be near x=645 pixels, about 63 percent of image width, instead of centered in the image. "
    "Scale her WHOLE BODY uniformly to about 93 percent of its original size, including head, hair, torso, "
    "arms and hands together, keeping all body proportions identical. Lower the top of her hair to y=25 "
    "pixels so there is a small visible strip of dark wall above her head. Do not enlarge her face or head. "
    "Keep this a close seated half-body view; do not zoom out the camera or show her feet or the floor. "
    "Her relaxed hands stay together naturally on her lap near the bottom edge, within the image. "
    "Her expression is a soft friendly CLOSED-MOUTH smile, lips gently together, NO teeth visible, with "
    "the same warm direct eye contact. The expression should be a calm neutral starting pose for video. "
    "The LEFT 40 PERCENT, from x=0 to x=410, must contain ONLY uninterrupted dark wall and empty black "
    "leather sofa. No part of the woman, no hair, arm, hand or clothing extends into that area. "
    "Fill the space vacated by her original position with matching natural sofa and wall. Do not move "
    "or redesign the sofa or wall. The sofa still fills the whole lower image edge to edge. "
    "Keep one identical adult woman in one photograph. No duplicate, no ghost of the previous pose, "
    "no extra limbs, no text, subtitles, logos, icons, Windows taskbar, watermark, buttons or graphics. "
    "The result remains exactly 1024 by 576 with no borders."
)


def main():
    workflow = DOCS / f"{NAME}.api.json"
    if workflow.exists() or (G.OUTPUT / "realistic" / NAME).exists():
        raise ValueError("This single refinement already exists; never overwrite it or submit a duplicate.")
    source = G.OUTPUT / "realistic/sofaclose_poster_v1/poster.png"
    image_name = f"reference_v2/{NAME}_edit_target.png"
    destination = G.RUNTIME / "input" / image_name
    destination.parent.mkdir(parents=True, exist_ok=True)
    if destination.exists() and G.sha(destination) != G.sha(source):
        raise ValueError("The refinement input already exists with different bytes.")
    if not destination.exists():
        shutil.copyfile(source, destination)
    graph = G.read(ROOT / "docs/comfyui-cream-knit/qwen_expression_edit.api.json")
    graph["1"]["inputs"]["image"] = image_name
    graph["2"] = {"class_type": "ImageScale", "inputs": {
        "image": ["1", 0], "width": 1024, "height": 576, "upscale_method": "lanczos", "crop": "disabled"}}
    graph["9"]["inputs"]["prompt"] = PROMPT
    graph["14"]["inputs"].update(seed=202609181624, steps=4, cfg=1.0)
    G.write(workflow, graph)
    G.write(DOCS / f"{NAME}.prompt.json", {
        "use_case": "identity-preserve", "candidate": NAME, "backend": "local ComfyUI Qwen Edit 2511",
        "width": 1024, "height": 576, "steps": 4, "seed": 202609181624,
        "input_roles": [{"role": "only edit target and identity", "path": source.relative_to(ROOT).as_posix(), "sha256": G.sha(source)}],
        "positive": PROMPT, "scope": "one authorized framing refinement; no video or runtime installation",
        "visual_review": "pending",
    })
    G.prepare(SimpleNamespace(workflow=workflow, style="realistic", name=NAME, kind="image", output_node="16"))


if __name__ == "__main__":
    main()
