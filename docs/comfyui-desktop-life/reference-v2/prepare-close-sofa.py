"""Prepare exactly one local Qwen Edit close-up sofa candidate; never install assets."""
from __future__ import annotations

import importlib.util
import shutil
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("desktop_life", ROOT / "scripts/generate-desktop-life.py")
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)

NAME = "sofaclose_poster_v1"
DOCS = Path(__file__).resolve().parent
PROMPT = (
    "Create one photorealistic close-up seated portrait for a desktop companion. "
    "Reference image 1 defines the woman's IDENTITY ONLY: preserve that SAME fictional adult East Asian "
    "woman, about 27 years old, her recognizable facial features, brown eyes, natural nose and lips, "
    "natural adult facial proportions and long dark brown hair. Reference image 2 defines ONLY the camera "
    "distance, composition, dark wall and black leather sofa. Do NOT copy the other woman's face from image 2. "
    "Replace the bright reading room in image 1 completely with the close sofa scene in image 2. "
    "The same adult woman from image 1 sits upright on a BLACK LEATHER SOFA, directly facing the camera "
    "with warm eye contact and a subtle pleasant closed-mouth smile. She wears a casual BLACK AND WHITE "
    "HORIZONTALLY STRIPED three-quarter sleeve top with a modest round neckline and plain black trousers. "
    "Her hands rest naturally together on her lap near the lower edge, relaxed fingers, no gesture. "
    "CRITICAL FRAMING: a NEAR HALF-BODY portrait, not a full-body or distant room view. Her body is centered "
    "at about 68 percent of image width. Her head is LARGE, with the top of her hair close to the TOP EDGE "
    "at about 2 percent of image height. Her face, shoulders and torso fill most of the RIGHT 60 percent. "
    "The bottom of the frame crops through her lap and hips; knees, legs, feet and floor are OUTSIDE the frame. "
    "There is almost no empty wall above her head. Eye-level fixed frontal camera, natural realistic "
    "perspective, intimate conversational distance. A plain matte charcoal-black wall fills the upper "
    "background; the broad black leather sofa with subtle natural leather folds fills the entire lower "
    "background from the LEFT EDGE to the RIGHT EDGE. Leave the LEFT THIRD visually quiet and empty of "
    "people or objects, just the same plain dark wall and empty sofa for real interface controls rendered "
    "later by the app. Soft neutral frontal light gives her face clear natural skin texture and gentle "
    "catchlights; the room stays dark and calm. Exactly ONE person. "
    "This output is ONLY the clean photographic background and woman, never a screenshot or interface. "
    "REMOVE ALL desktop icons, taskbar, text, subtitles, speech captions, audio waveforms, buttons, playback "
    "controls, app logos, corner logos and watermarks shown in reference image 2. No words, no letters, "
    "no graphics, no Windows interface anywhere. No book, desk, mug, plant, window, pale wall, distant "
    "wide room, visible floor, extra people or duplicated body parts. Preserve the adult identity from "
    "image 1, not anime, not cartoon, not a doll. One clean edge-to-edge 16:9 photograph, no borders."
)


def main():
    workflow = DOCS / f"{NAME}.api.json"
    if workflow.exists() or (G.OUTPUT / "realistic" / NAME).exists():
        raise ValueError("This single candidate already exists; do not overwrite or submit another image.")
    sources = [
        (ROOT / "assets/scenes/realistic_reading_v1/poster.png", "identity"),
        (ROOT / "build/desktop-reference-qa/frame-0092.png", "composition_only"),
    ]
    fingerprints = []
    for source, role in sources:
        destination = G.RUNTIME / "input/reference_v2" / f"{NAME}_{role}.png"
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.exists() and G.sha(destination) != G.sha(source):
            raise ValueError("An input with different bytes already exists.")
        if not destination.exists():
            shutil.copyfile(source, destination)
        fingerprints.append({"role": role, "path": source.relative_to(ROOT).as_posix(), "sha256": G.sha(source)})
    graph = G.read(ROOT / "docs/comfyui-cream-knit/qwen_expression_edit.api.json")
    graph["1"]["inputs"]["image"] = f"reference_v2/{NAME}_identity.png"
    graph["17"] = {"class_type": "LoadImage", "inputs": {"image": f"reference_v2/{NAME}_composition_only.png"}}
    graph["18"] = {"class_type": "FluxKontextImageScale", "inputs": {"image": ["17", 0]}}
    for node in ("9", "10"):
        graph[node]["inputs"]["image2"] = ["18", 0]
    graph["9"]["inputs"]["prompt"] = PROMPT
    graph["13"] = {"class_type": "EmptySD3LatentImage", "inputs": {"width": 1024, "height": 576, "batch_size": 1}}
    graph["14"]["inputs"].update(seed=202609181623, steps=4, cfg=1.0)
    G.write(workflow, graph)
    G.write(DOCS / f"{NAME}.prompt.json", {
        "use_case": "identity-preserve", "candidate": NAME, "backend": "local ComfyUI Qwen Edit 2511",
        "width": 1024, "height": 576, "steps": 4, "seed": 202609181623,
        "input_roles": fingerprints, "positive": PROMPT,
        "scope": "one preview mother image only; no video generation; no runtime installation",
        "visual_review": "pending",
    })
    G.prepare(SimpleNamespace(workflow=workflow, style="realistic", name=NAME, kind="image", output_node="16"))


if __name__ == "__main__":
    main()
