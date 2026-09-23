"""Use explicit native geometry and masked outpaint for one close sofa candidate."""
from __future__ import annotations

import importlib.util
import shutil
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("desktop_life", ROOT / "scripts/generate-desktop-life.py")
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)
NAME = "sofaclose_poster_v3"
DOCS = Path(__file__).resolve().parent
PROMPT = (
    "Outpaint ONLY the empty gray border areas in this photograph. The central existing photograph has "
    "already been positioned correctly. Keep its position, size, camera and content EXACTLY unchanged. "
    "Fill the empty LEFT border with a natural seamless continuation of the same plain matte charcoal "
    "wall in the upper half and the same broad black leather sofa in the lower half. Match the dark "
    "colors, subtle wall texture, lighting, leather gloss and existing sofa folds precisely at the border. "
    "The empty TOP strip becomes the same uninterrupted dark wall, leaving a little dark wall above her "
    "head. The empty BOTTOM strip continues the existing black sofa and black trousers naturally. "
    "Do not add another armrest, another sofa, cushion, object or person. There is only ONE continuous "
    "black leather sofa across the whole lower photograph and one plain dark wall behind it. "
    "The left side remains empty wall and sofa, with no person, hair, arms or hands in that area. "
    "Never move, resize, redraw or change the adult woman. Keep the exact same face, smile, hairstyle, "
    "striped top, hands, black trousers and body proportions from the existing photograph. "
    "Only extend the photographic scene into the missing border areas so all gray padding disappears. "
    "No visible rectangular patch, hard seam, halo, blur stripe or mismatched brightness at the boundary. "
    "No duplicate limbs, no extra fingers, no new furniture, no text, icons, graphics, captions, logo, "
    "watermark, taskbar or interface. One clean photorealistic desktop background photograph."
)


def main():
    workflow = DOCS / f"{NAME}.api.json"
    if workflow.exists() or (G.OUTPUT / "realistic" / NAME).exists():
        raise ValueError("This single geometric outpaint already exists; do not overwrite or repeat.")
    source = G.OUTPUT / "realistic/sofaclose_poster_v1/poster.png"
    image_name = f"reference_v2/{NAME}_source.png"
    destination = G.RUNTIME / "input" / image_name
    destination.parent.mkdir(parents=True, exist_ok=True)
    if destination.exists() and G.sha(destination) != G.sha(source):
        raise ValueError("A different geometry source already exists.")
    if not destination.exists(): shutil.copyfile(source, destination)
    graph = G.read(ROOT / "docs/comfyui-cream-knit/qwen_expression_edit.api.json")
    graph["1"]["inputs"]["image"] = image_name
    graph["2"] = {"class_type": "ImageScale", "inputs": {
        "image": ["1", 0], "width": 928, "height": 522, "upscale_method": "lanczos", "crop": "disabled"}}
    graph["17"] = {"class_type": "ImageCrop", "inputs": {"image": ["2", 0], "width": 824, "height": 522, "x": 0, "y": 0}}
    graph["18"] = {"class_type": "ImagePadForOutpaint", "inputs": {
        "image": ["17", 0], "left": 200, "top": 24, "right": 0, "bottom": 30, "feathering": 0}}
    for node in ("9", "10"):
        graph[node]["inputs"]["image1"] = ["18", 0]
    graph["9"]["inputs"]["prompt"] = PROMPT
    graph["13"]["inputs"]["pixels"] = ["18", 0]
    graph["19"] = {"class_type": "SetLatentNoiseMask", "inputs": {"samples": ["13", 0], "mask": ["18", 1]}}
    graph["14"]["inputs"].update(seed=202609181625, steps=4, cfg=1.0, latent_image=["19", 0])
    graph["20"] = {"class_type": "ImageCompositeMasked", "inputs": {
        "destination": ["18", 0], "source": ["15", 0], "x": 0, "y": 0, "resize_source": False, "mask": ["18", 1]}}
    graph["16"]["inputs"]["images"] = ["20", 0]
    graph["21"] = {"class_type": "SaveImage", "inputs": {"images": ["15", 0], "filename_prefix": NAME + "/generated-outpaint"}}
    graph["22"] = {"class_type": "SaveImage", "inputs": {"images": ["18", 0], "filename_prefix": NAME + "/geometry-input"}}
    graph["23"] = {"class_type": "MaskToImage", "inputs": {"mask": ["18", 1]}}
    graph["24"] = {"class_type": "SaveImage", "inputs": {"images": ["23", 0], "filename_prefix": NAME + "/geometry-mask"}}
    G.write(workflow, graph)
    G.write(DOCS / f"{NAME}.prompt.json", {
        "use_case": "identity-preserve", "candidate": NAME, "backend": "local ComfyUI Qwen Edit 2511",
        "width": 1024, "height": 576, "steps": 4, "seed": 202609181625,
        "input_roles": [{"role": "unaltered identity source before deterministic equal-axis resize",
            "path": source.relative_to(ROOT).as_posix(), "sha256": G.sha(source)}],
        "geometry": {"uniform_scale": 0.90625, "scaled_size": [928, 522], "source_right_crop": 104,
            "paste_offset": [200, 24], "outpaint_padding": {"left": 200, "top": 24, "right": 0, "bottom": 30},
            "immutable_rectangle": [200, 24, 1024, 546], "mask_feathering": 0},
        "positive": PROMPT, "scope": "one native-geometry masked outpaint; preserve all unmasked pixels; no runtime installation",
        "intermediate_nodes": {"generated-outpaint.png": "21", "geometry-input.png": "22", "geometry-mask.png": "24"},
        "visual_review": "pending",
    })
    G.prepare(SimpleNamespace(workflow=workflow, style="realistic", name=NAME, kind="image", output_node="16"))


if __name__ == "__main__": main()
