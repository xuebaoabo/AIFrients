"""Blend only new padding near seams with native nodes; no diffusion or face editing."""
from __future__ import annotations
import importlib.util
import shutil
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("desktop_life", ROOT / "scripts/generate-desktop-life.py")
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)
NAME = "sofaclose_poster_v3_seams"


def main():
    workflow = Path(__file__).with_name(NAME + ".api.json")
    if workflow.exists() or (G.OUTPUT / "realistic" / NAME).exists():
        raise ValueError("This deterministic seam pass already exists.")
    source = G.OUTPUT / "realistic/sofaclose_poster_v3/poster.png"
    image_name = "reference_v2/" + NAME + "_input.png"
    destination = G.RUNTIME / "input" / image_name
    if destination.exists() and G.sha(destination) != G.sha(source): raise ValueError("Source changed.")
    if not destination.exists(): shutil.copyfile(source, destination)
    graph = {"1": {"class_type": "LoadImage", "inputs": {"image": image_name}}}
    next_id = 2
    def node(kind, **inputs):
        nonlocal next_id
        key = str(next_id)
        next_id += 1
        graph[key] = {"class_type": kind, "inputs": inputs}
        return [key, 0]
    image = ["1", 0]
    # The ramps extend outward into NEW padding only. The entire original
    # 824x522 rectangle remains untouched, including every original face/hand pixel.
    bands = [
        {"x": 0, "y": 0, "w": 200, "h": 576, "edge_x": 200, "edge_y": 0, "edge_w": 1, "edge_h": 576, "side": "right", "ramp": 12},
        {"x": 0, "y": 0, "w": 1024, "h": 24, "edge_x": 0, "edge_y": 24, "edge_w": 1024, "edge_h": 1, "side": "bottom", "ramp": 4},
        {"x": 0, "y": 546, "w": 1024, "h": 30, "edge_x": 0, "edge_y": 545, "edge_w": 1024, "edge_h": 1, "side": "top", "ramp": 8},
    ]
    for band in bands:
        edge = node("ImageCrop", image=image, width=band["edge_w"], height=band["edge_h"], x=band["edge_x"], y=band["edge_y"])
        continuation = node("ImageScale", image=edge, width=band["w"], height=band["h"], upscale_method="nearest-exact", crop="disabled")
        generated = node("ImageCrop", image=image, width=band["w"], height=band["h"], x=band["x"], y=band["y"])
        mask = node("SolidMask", value=1.0, width=band["w"], height=band["h"])
        feather = {"left": 0, "top": 0, "right": 0, "bottom": 0, band["side"]: band["ramp"]}
        mask = node("FeatherMask", mask=mask, **feather)
        strip = node("ImageCompositeMasked", destination=continuation, source=generated, x=0, y=0, resize_source=False, mask=mask)
        image = node("ImageCompositeMasked", destination=image, source=strip, x=band["x"], y=band["y"], resize_source=False)
    output = node("SaveImage", images=image, filename_prefix=NAME)
    G.write(workflow, graph)
    G.write(workflow.with_suffix(".notes.json"), {
        "method": "native deterministic image/mask nodes only; no Qwen, sampler or generative model",
        "source": source.relative_to(ROOT).as_posix(), "source_sha256": G.sha(source),
        "immutable_rectangle": [200, 24, 1024, 546], "bands": bands,
        "note": "Only narrow transitions in the newly generated padding are blended to the neighboring old pixel; all old pixels remain exact.",
    })
    G.prepare(SimpleNamespace(workflow=workflow, style="realistic", name=NAME, kind="image", output_node=output[0]))


if __name__ == "__main__": main()
