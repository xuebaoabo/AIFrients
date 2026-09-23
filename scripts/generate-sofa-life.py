"""Prepare local ComfyUI sofa scene candidates with auditable chained source frames."""
from __future__ import annotations
import argparse
import copy
import importlib.util
import shutil
from pathlib import Path
from types import SimpleNamespace

SPEC = importlib.util.spec_from_file_location("desktop_life", Path(__file__).with_name("generate-desktop-life.py"))
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)
DOCS = G.ROOT / "docs/comfyui-desktop-life/sofa-life"

POSTER = (
    "Create a new photorealistic full-body lifestyle portrait of the SAME fictional adult East Asian woman "
    "from the reference photograph. Preserve her recognizable facial features, natural brown eyes, nose and "
    "lips, long dark brown hair and ivory cable-knit sweater. She is a beautiful friendly adult about 27 years old. "
    "Replace the desk scene with a cozy elegant living room. She is sitting upright on the middle cushion of a "
    "small oatmeal fabric sofa on the RIGHT HALF of the picture, facing the camera directly, with a relaxed "
    "subtle closed-mouth smile. Both hands rest separately on her thighs. She wears the same ivory sweater, "
    "simple straight dark taupe trousers and soft cream indoor slippers. Both legs, both feet and her whole head "
    "are clearly visible. VERY WIDE DISTANT CAMERA: the seated woman is SMALL in the room; her seated head "
    "is at 42 percent of the image height and her feet at 90 percent of the image height. The UPPER TWO FIFTHS "
    "of the image is empty wall above the woman. There is enough room above her head for her whole standing "
    "body to fit comfortably with a visible margin. The small sofa occupies only 40 percent of image width. "
    "Eye-level fixed distant wide camera, natural perspective, full-body composition, no close-up. Sofa is against a warm "
    "plain pale wall. Soft daylight enters from a tall sheer-curtained window on the far LEFT. A small green plant "
    "stands in the back right corner. Light oak floor and a simple pale rug, no table in front of her, no obstacles "
    "between her feet and the camera. Leave ample floor space to walk to the RIGHT edge of the image. "
    "The left third of the composition is quiet empty wall and window for desktop icons. Natural realistic skin, "
    "soft daylight, calm inviting everyday home, same identity and adult age. Exactly one woman. "
    "No book, no desk, no mug, no text, no logos, no watermark, no extra people, no exposed lingerie."
)
COMMON = (
    "A single natural photorealistic continuous full-body shot of the SAME fictional adult woman from the "
    "input frame in the SAME cozy living room. Keep exactly the same recognizable face, hairstyle, clothing, "
    "body proportions, sofa, window, plant, walls, floor, room layout and soft daylight. The camera is firmly "
    "locked to a tripod: no camera movement, pan, zoom, reframing or cut. "
)
MOTIONS = {
    "idle": "She remains seated on the sofa facing the viewer, with both hands resting on her thighs. Gentle natural breathing, one natural blink and a small warm closed-mouth smile. Keep her whole body position nearly still. End with eyes open and both hands resting.",
    "stand": "Starting from the exact seated pose, she calmly leans her torso forward slightly, plants both feet firmly on the floor, presses both palms lightly on her thighs, and STANDS UP completely from the sofa. Her hips lift off the cushion and both knees straighten. She finishes fully upright in front of the same sofa, facing the camera, both arms relaxed at her sides, both feet still on the floor. This is one clear sit-to-stand action, not a tiny upper body motion. Hold the fully standing posture during the last second. Her full head and feet remain inside the frame.",
    "exit": "Starting from the exact standing pose, she turns her body naturally toward the RIGHT side of the image, then walks with several normal steps toward the RIGHT edge and exits the frame completely. Both her head and body leave the visible image. In the final second the living room and sofa are EMPTY with NO PERSON visible. She does not come back in this clip. Natural forward walking, not sliding sideways. The empty sofa and room remain perfectly still.",
    "sit": "Starting from the exact standing pose in front of the sofa, she faces the camera, moves back close to the cushion, bends both knees and gently lowers her hips until she is fully SITTING on the sofa. Her hands come to rest on her thighs, both feet remain naturally on the floor. She ends seated upright, facing the viewer with a soft relaxed smile. This is one complete stand-to-sit action, without changing camera or room.",
    "greet": "She remains seated on the sofa facing the viewer. She raises her right hand to shoulder height and makes one friendly small wave toward the camera, then lowers her hand to rest on her thigh again. Her left hand rests on her other thigh throughout. A warm closed-mouth smile, natural relaxed fingers. She ends facing the viewer, both hands resting on her thighs.",
    "return": "The first frame shows an empty living room. The same fictional adult woman with long dark brown hair, ivory cable-knit sweater, dark taupe trousers and cream indoor slippers ENTERS naturally from OUTSIDE the RIGHT edge of the image. She walks LEFTWARD with several normal forward steps toward the middle of the sofa, then turns to face the camera and stops standing upright in front of the sofa. Both arms rest at her sides. The final pose is the exact supplied standing reference frame. One person enters from the edge, never materializes in the middle of the room. She walks naturally forward, not backward.",
    "change_blue": "The first frame shows an empty living room after she left to change clothes OFF SCREEN. The same fictional adult woman with long dark brown hair now wearing a modest soft sky-blue knitted crew-neck sweater, the same dark taupe trousers and cream indoor slippers ENTERS naturally from OUTSIDE the RIGHT edge. She walks LEFTWARD with several normal forward steps to the middle of the sofa, then turns to face the camera and stops standing upright in front of the sofa, arms relaxed at her sides. Her blue top remains the same for the entire clip. The final pose and exact face are the supplied standing reference. One person enters from the edge, never materializes in the room. No visible changing of clothes, no morphing outfit, no backward walking.",
}
NEGATIVE = "camera motion, zoom, pan, dolly, reframing, cuts, crossfade, dissolving person, morphing, ghosting, flickering, changing room, moving furniture, extra people, duplicate person, extra arms, extra legs, deformed hands, extra fingers, missing limbs, identity change, different face, changing clothes, talking, subtitles, captions, text, watermark, logo, low quality, blurry face"

def prepare(args):
    DOCS.mkdir(parents=True, exist_ok=True)
    source = G.inside(args.source or G.ROOT / "assets/scenes/realistic_reading_v1/poster.png", G.ROOT)
    image_name = f"sofa_life_v1/{args.name}_input.png"
    destination = G.RUNTIME / "input" / image_name
    destination.parent.mkdir(parents=True, exist_ok=True)
    if destination.exists() and G.sha(source) != G.sha(destination):
        raise ValueError("An input with a different hash already exists; use a new candidate name")
    if not destination.exists():
        shutil.copyfile(source, destination)
    if args.motion in ("poster", "wardrobe"):
        graph = G.read(G.ROOT / "docs/comfyui-cream-knit/qwen_expression_edit.api.json")
        graph["1"]["inputs"]["image"] = image_name
        positive = POSTER if args.motion == "poster" else (
            "Edit ONLY the color and texture of the adult woman's ivory cable-knit sweater. Replace that sweater "
            "with a modest soft muted sky-blue knitted crew-neck sweater with long sleeves, exactly the same fit. "
            "Keep her EXACT face, hairstyle, expression, head position, body pose, arms, hands, trousers, slippers "
            "and body size unchanged. Keep the camera, framing, sofa, room, floor, window, plant, lighting and "
            "every other pixel of the scene as close to the original as possible. Do not move any part of her body. "
            "One image of the same woman in the identical original pose with only the top changed to blue. No text."
        )
        graph["9"]["inputs"]["prompt"] = positive
        if args.motion == "poster":
            graph["13"] = {"class_type": "EmptySD3LatentImage", "inputs": {"width": 1024, "height": 640, "batch_size": 1}}
        else:
            graph["2"] = {"class_type": "ImageScale", "inputs": {"image": ["1", 0], "width": 1024, "height": 640, "upscale_method": "lanczos", "crop": "disabled"}}
        graph["14"]["inputs"]["seed"] = args.seed
        output_node, kind = "16", "image"
    else:
        graph = G.read(G.ROOT / "docs/comfyui-desktop-life/realistic_video.api.json")
        graph["1"]["inputs"]["image"] = image_name
        positive = COMMON + MOTIONS[args.motion]
        graph["6"]["inputs"]["text"] = positive
        graph["7"]["inputs"]["text"] = NEGATIVE
        graph["8"]["inputs"].update(width=1024, height=640, length=args.frames)
        graph["9"]["inputs"].update(seed=args.seed, steps=20, cfg=5.0)
        graph["10"] = {"class_type": "VAEDecodeTiled", "inputs": {"samples": ["9", 0], "vae": ["4", 0], "tile_size": 512, "overlap": 64, "temporal_size": 128, "temporal_overlap": 8}}
        if args.end_frame:
            if args.frames < 9 or (args.frames - 1) % 4:
                raise ValueError("Endpoint constrained video requires 4n+1 frames, at least 9")
            end = G.inside(args.end_frame, G.ROOT)
            end_name = f"sofa_life_v1/{args.name}_end.png"
            end_destination = G.RUNTIME / "input" / end_name
            if end_destination.exists() and G.sha(end_destination) != G.sha(end):
                raise ValueError("An endpoint with different bytes already exists")
            if not end_destination.exists():
                shutil.copyfile(end, end_destination)
            graph["20"] = {"class_type": "LoadImage", "inputs": {"image": end_name}}
            # Encode five identical endpoint frames so the final causal VAE block
            # has its own preceding context; a lone still latent is insufficient
            # to promise an exact final reconstructed frame.
            graph["32"] = {"class_type": "RepeatImageBatch", "inputs": {"image": ["20", 0], "amount": 5}}
            graph["21"] = {"class_type": "Wan22ImageToVideoLatent", "inputs": {"vae": ["4", 0], "width": 1024, "height": 640, "length": 5, "batch_size": 1, "start_image": ["32", 0]}}
            graph["22"] = {"class_type": "ReplaceVideoLatentFrames", "inputs": {"destination": ["8", 0], "source": ["21", 0], "index": (args.frames - 1) // 4 - 1}}
            graph["23"] = {"class_type": "SolidMask", "inputs": {"value": 0.0, "width": 1, "height": 1}}
            graph["24"] = {"class_type": "SolidMask", "inputs": {"value": 1.0, "width": 1, "height": 1}}
            graph["25"] = {"class_type": "MaskToImage", "inputs": {"mask": ["23", 0]}}
            graph["26"] = {"class_type": "MaskToImage", "inputs": {"mask": ["24", 0]}}
            graph["27"] = {"class_type": "RepeatImageBatch", "inputs": {"image": ["26", 0], "amount": (args.frames - 1) // 4 - 2}}
            graph["28"] = {"class_type": "ImageBatch", "inputs": {"image1": ["25", 0], "image2": ["27", 0]}}
            graph["33"] = {"class_type": "RepeatImageBatch", "inputs": {"image": ["25", 0], "amount": 2}}
            graph["29"] = {"class_type": "ImageBatch", "inputs": {"image1": ["28", 0], "image2": ["33", 0]}}
            graph["30"] = {"class_type": "ImageToMask", "inputs": {"image": ["29", 0], "channel": "red"}}
            graph["31"] = {"class_type": "SetLatentNoiseMask", "inputs": {"samples": ["22", 0], "mask": ["30", 0]}}
            graph["9"]["inputs"]["latent_image"] = ["31", 0]
        output_node, kind = "13", "video"
    workflow = DOCS / f"{args.name}.api.json"
    if workflow.exists():
        raise ValueError("Workflow already exists; use a new candidate name")
    G.write(workflow, graph)
    G.write(DOCS / f"{args.name}.prompt.json", {"scene": "realistic_sofa_v1", "motion": args.motion, "source": source.relative_to(G.ROOT).as_posix(), "source_sha256": G.sha(source), "end_frame": str(args.end_frame) if args.end_frame else None, "endpoint_control": "experimental_masked_last_latent" if args.end_frame else None, "width": 1024, "height": 640, "seed": args.seed, "frames": args.frames if kind == "video" else None, "positive": positive, "negative": NEGATIVE if kind == "video" else "", "review": "pending"})
    G.prepare(SimpleNamespace(workflow=workflow, style="realistic", name=args.name, kind=kind, output_node=output_node))

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--name", required=True)
    parser.add_argument("--motion", choices=("poster", "wardrobe", *MOTIONS), required=True)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--end-frame", type=Path, help="Experimental Wan5B masked final latent constraint; must be visually evaluated")
    parser.add_argument("--frames", type=int, default=97)
    parser.add_argument("--seed", type=int, default=202609180701)
    prepare(parser.parse_args())
