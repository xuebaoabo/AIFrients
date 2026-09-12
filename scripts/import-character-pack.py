#!/usr/bin/env python3
"""Import only reviewed, original PNGs from CharacterPack V0.3; never execute ZIP contents.

    python scripts/import-character-pack.py path/to/AIFrients_CharacterPack.zip
    python scripts/import-character-pack.py --verify

Uses only the Python standard library. PNG files are copied byte for byte, with no
resize, recoloring, alpha adjustment, compositing, generation, or animation synthesis.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import struct
import sys
import zipfile
import zlib


CHARACTER_ROOT = "assets/characters/xiaomian/character_pack_v03"
UI_ROOT = "assets/ui/character_pack_v03"
MANIFEST_PATH = f"{CHARACTER_ROOT}/manifest.json"
MAX_PNG_BYTES = 16 * 1024 * 1024


def source(category: str, name: str) -> str:
    return f"{category}/AIFrients_{category}_{name}.png"


# Explicit production whitelist. Unlisted references, collages, intermediate
# generations, duplicate variants, and download-error screenshots stay outside the app.
CREAM_EXPRESSIONS = {
    "idle": source("States", "Cream_Knit_Dress_Girl_Idle_Portrait"),
    "smile": source("Expressions", "Gentle_Smile_Knit_Dress_Girl"),
    "happy": source("Eye_Expressions", "Closed_Eyes_Smile_Brown_Hair_Girl"),
    "shy": source("Expressions", "Shy_Girl_Cream_Knit_Dress"),
    "thinking": source("States", "Thinking_Long_Hair_Girl"),
    "surprised": source("Expressions", "Shy_Surprised_Knit_Dress_Girl"),
}
CREAM_POSES = {
    "welcome": source("Actions", "Cream_Knit_Dress_Girl_Wave_Welcome"),
    "listening": source("States", "Gentle_Listening_Knit_Dress_Girl"),
    "speaking": source("Dialogue_Mouth", "Brown_Hair_Girl_Open_Mouth_Talking_Portrait"),
    "waiting": source("States", "Cream_Knit_Dress_Girl_Loading"),
    "sleep": source("States", "Peaceful_Sleep_Girl"),
    "sleepy": source("States", "Sleepy_Knit_Dress_Girl"),
    "wake": source("Actions", "Morning_Stretch_Girl"),
    "present": source("Actions", "Cream_Knit_Dress_Girl_Gentle_Presenting_Pose"),
    "point": source("Actions", "Pointing_Right_Girl"),
    "remind": source("Actions", "Finger_Up_Reminder_Girl"),
    "heart": source("Actions", "Heart_Hand_Gesture_Knit_Dress_Girl"),
    "ok": source("Actions", "Cream_Knit_Dress_Girl_Playful_Ok_Gesture"),
    "cheer": source("Actions", "Brown_Hair_Girl_Cheer_Full_Body"),
    "success": source("Actions", "Girl_Thumbs_Up_Success_Sparkle"),
    "read": source("Actions", "Holding_Book_Reading_Girl"),
    "drink": source("Actions", "Holding_Hot_Drink_Knit_Dress_Girl"),
    "teddy": source("Actions", "Holding_Teddy_Bear_Long_Hair_Girl"),
    "hug": source("Actions", "Open_Arms_Brown_Hair_Girl"),
    "reach": source("Actions", "Reaching_Out_Girl"),
    "note": source("States", "Cream_Knit_Dress_Girl_Note_Taking"),
    "question": source("States", "Cream_Knit_Dress_Girl_Question_Bubble"),
    "privacy": source("States", "Privacy_Guard_Girl_Blue_Shield"),
    "offline": source("States", "Offline_Girl_Wireless_Network_Icon"),
    "update": source("States", "Anime_Girl_Update_Prompt_Pose"),
    "search": source("Preserved_Unclassified", "Searching_With_Magnifier_Girl"),
    "gift": source("Expressions", "Girl_Offering_Pink_Gift_Box"),
    "eyes_half": source("Eye_Expressions", "Half_Lidded_Sleepy_Eyes_Brown_Hair_Girl"),
    "wink": source("Eye_Expressions", "Wink_Girl"),
    "starry": source("Eye_Expressions", "Starry_Eyes_Girl_Cream_Knit_Dress"),
    "sad": source("Expressions", "Transparent_Background_Sad_Girl"),
}
SKINS = {
    "winter_v1": source("Costumes", "Winter_Warm_Brown_Girl_Full_Body"),
    "pajamas_v1": source("Costumes", "Holding_Bunny_Soft_Cute_Pajama_Girl"),
    "academy_v1": source("Costumes", "Sweet_Academy_Style_Long_Hair_Girl"),
    "christmas_v1": source("Costumes", "Red_White_Gold_Christmas_Dress_Girl"),
    "future_v1": source("Costumes", "Future_Ai_Idol_Girl_Full_Body"),
}
EFFECTS = {
    "blush": source("Effects", "Pink_Anime_Blush_Overlay"),
    "sweat": source("Effects", "Blue_Sweat_Drop_Sticker"),
    "hearts": source("Preserved_Unclassified", "Dreamy_Pink_Heart_Sparkle_Sticker"),
    "anger": source("Effects", "Cute_Anime_Anger_Symbol_Sticker"),
    "sleep": source("Effects", "Dreamy_Sleep_Zzz_Overlay"),
    "sparkle": source("Effects", "Golden_Magic_Sparkle_Overlay_Overlay"),
    "thought": source("Effects", "Cute_Cream_Thought_Bubble"),
    "tears": source("Effects", "Anime_Double_Tear_Transparent_Sticker"),
}
UI = {
    "avatar": source("UI", "Gentle_Knit_Sweater_Girl_Avatar"),
    "portrait": source("UI", "Sweet_Girl_Wave_Avatar"),
    "banner": source("UI", "Girl_Banner"),
    "loading": source("UI", "Girl_Loading_Screen"),
    "welcome": source("Actions", "Cream_Knit_Dress_Girl_Wave_Welcome"),
    "privacy": source("States", "Privacy_Guard_Girl_Blue_Shield"),
}

# SHA-256 values from the reviewed attachment, populated once during the audit.
# They pin the reviewed content, rather than trusting descriptive ZIP filenames.
EXPECTED_SOURCE_SHA256 = {
    "Preserved_Unclassified/AIFrients_Preserved_Unclassified_Dreamy_Pink_Heart_Sparkle_Sticker.png": "ebbf988e5c366d7d0ab26b3e6994188a2b5ba257f91f5198ed8b698987df79fc",
    "Preserved_Unclassified/AIFrients_Preserved_Unclassified_Searching_With_Magnifier_Girl.png": "bfcc393d84b608f80802050d6d18a0d817947d71d6e6c2603d4e324546f6c547",
    "States/AIFrients_States_Anime_Girl_Update_Prompt_Pose.png": "cb8e10c5aff493319b1dac11491009b0289d11b729e7b4229bfa2915181c680f",
    "States/AIFrients_States_Cream_Knit_Dress_Girl_Idle_Portrait.png": "854cd53e1e2d9980bf445ad8a409853b8df2ee6d3c177d8bd2406bf473d8667e",
    "States/AIFrients_States_Cream_Knit_Dress_Girl_Loading.png": "0a638396bb4be503a2bc9dc00a0a0edcb14d064bf2d71a9f7dd147d75046c61d",
    "States/AIFrients_States_Cream_Knit_Dress_Girl_Note_Taking.png": "5d3130ba6244dae2676b9da307423e3d292440c5af1970b7e53a862df3499939",
    "States/AIFrients_States_Cream_Knit_Dress_Girl_Question_Bubble.png": "8c8fff528433f614fe1127ffb7d16bce95929fb03c7d06d570c282dcf0ee828b",
    "States/AIFrients_States_Gentle_Listening_Knit_Dress_Girl.png": "8550052a6f9e41be954ef0d06e0a8dbb3edefaa4067bba945addd18c31eec3ce",
    "States/AIFrients_States_Offline_Girl_Wireless_Network_Icon.png": "e931dde0d977cd3f76a4bbf65e308a7c7ea5d2afb794a3a30dd3189b592cf173",
    "States/AIFrients_States_Peaceful_Sleep_Girl.png": "2874e20c88f7b9af70f93d11927489de7b85748241a42dfc94150c30e567919b",
    "States/AIFrients_States_Privacy_Guard_Girl_Blue_Shield.png": "f6c6aaeff0472f581f11941cc66b8a3254132e41667fa9c0b78b4c14edbff24b",
    "States/AIFrients_States_Sleepy_Knit_Dress_Girl.png": "450dfee4126e831dda6bd157a10f0d409a589e0198a10319fa94b9700a853468",
    "States/AIFrients_States_Thinking_Long_Hair_Girl.png": "b3fc02a8ac6c2ae7446caf271b7e51f2efd6f172a0b367b9010e83c9ecc563d0",
    "UI/AIFrients_UI_Gentle_Knit_Sweater_Girl_Avatar.png": "3d9662fed8c331f04f31acce705a0f4d7cc3f7986398f709ac862899a5564cae",
    "UI/AIFrients_UI_Girl_Banner.png": "5931d7a88835bfafe9fc6ce717ffaa112ea8bf9c1f6403ee4d6ac55c0c0104e2",
    "UI/AIFrients_UI_Girl_Loading_Screen.png": "9b3af98ef7b8f74337a5bdf806efe1b5cd5d62bcfbb29d004a1fac367240c07d",
    "UI/AIFrients_UI_Sweet_Girl_Wave_Avatar.png": "8af40b07f10165378113e9960bf95c5eb45f0bd2da9081ccc7af241c96b29139",
    "Actions/AIFrients_Actions_Brown_Hair_Girl_Cheer_Full_Body.png": "0225d103c3b555469560504e7e80b2c3c2833016de44fe2e6c44cc572f150501",
    "Actions/AIFrients_Actions_Cream_Knit_Dress_Girl_Gentle_Presenting_Pose.png": "edcc69cad8bbc3f22b8599c970a9c30639a09716b2dc94189d4dcd30f2736fce",
    "Actions/AIFrients_Actions_Cream_Knit_Dress_Girl_Playful_Ok_Gesture.png": "7f8a45aa2890ef58bfb1c8eef8608dfab6a91f35b342f62a275c657a562a7ccc",
    "Actions/AIFrients_Actions_Cream_Knit_Dress_Girl_Wave_Welcome.png": "d9bc7912bdb17ff50d36ca8b2de9aaf6b88d6ca1f6aa5cad7c585d6342e00299",
    "Actions/AIFrients_Actions_Finger_Up_Reminder_Girl.png": "2599ee3024891f52d880a595d1fb2d518cbbe77c9ea6846c113e556d1999720e",
    "Actions/AIFrients_Actions_Girl_Thumbs_Up_Success_Sparkle.png": "351b39f29b675b5d3a35edb74ef2befaf66ee11a14843f177ef8fbc35a6501c1",
    "Actions/AIFrients_Actions_Heart_Hand_Gesture_Knit_Dress_Girl.png": "6f4a94038ffb71e0d3c2f8f81b367a228406b22cdac42bc14185a37c893fb436",
    "Actions/AIFrients_Actions_Holding_Book_Reading_Girl.png": "d9677af8df769675475ef16bd8d404d35067532ce7d3aeaff6185f24386394e7",
    "Actions/AIFrients_Actions_Holding_Hot_Drink_Knit_Dress_Girl.png": "0347e7a8516439760cfe2b3e57e0452e6d1274391f158e1a6b5cae184ea1d04a",
    "Actions/AIFrients_Actions_Holding_Teddy_Bear_Long_Hair_Girl.png": "1d7e1127a7c1acde8be543a88be9531d36957d3f7e755f24489d4f2d7da947e9",
    "Actions/AIFrients_Actions_Morning_Stretch_Girl.png": "0c99016c6220f2967d6a8786dec981e5ee9264c55c7addf86c5cdffdd6c8c661",
    "Actions/AIFrients_Actions_Open_Arms_Brown_Hair_Girl.png": "67fa58253b1974c0c90fba72e9c72dd8b33a4f70d482b9d4a296f8b701600a3c",
    "Actions/AIFrients_Actions_Pointing_Right_Girl.png": "725698c2563f9c56841ec11df23db61fc471b5751ad9a4693605b8e6f443f2a8",
    "Actions/AIFrients_Actions_Reaching_Out_Girl.png": "5f0340899649585f5a2a66b1d695609df65bb38bc6ed339a83f1e4f74ef2cb77",
    "Costumes/AIFrients_Costumes_Future_Ai_Idol_Girl_Full_Body.png": "8167e2d37bcff3579210b93297a267c14c5f7bb31a041e38c9aa07ae64b6bf8a",
    "Costumes/AIFrients_Costumes_Holding_Bunny_Soft_Cute_Pajama_Girl.png": "285de33bf0bfca01b6c2e79c0fac63be19606f8466b86397b4ed323d51a181f3",
    "Costumes/AIFrients_Costumes_Red_White_Gold_Christmas_Dress_Girl.png": "6b567a59a930788bc6a566878ad28ec38a823a962f03ac27502a266486d14a42",
    "Costumes/AIFrients_Costumes_Sweet_Academy_Style_Long_Hair_Girl.png": "dbb2f8d7b149e18ee3a5aa7af7c9452f81c9f330d1b9bb75fae49cd2c7e7d26f",
    "Costumes/AIFrients_Costumes_Winter_Warm_Brown_Girl_Full_Body.png": "86e4a5bbd3fc2279f5c41c047728a091a4d753893dc5bd2d44c87757b809f13c",
    "Dialogue_Mouth/AIFrients_Dialogue_Mouth_Brown_Hair_Girl_Open_Mouth_Talking_Portrait.png": "f26bb770868c3362bc571cfa85dec319047adb6efcca5317bc2f3291bb2bddb6",
    "Effects/AIFrients_Effects_Anime_Double_Tear_Transparent_Sticker.png": "500a552fdbfcc5234ff9f53238353d8abf4acce2c43532b53a4b828264189d18",
    "Effects/AIFrients_Effects_Blue_Sweat_Drop_Sticker.png": "53e4e37569bcfb9f78a1bd6780d799d214ba5b107f04cc8b40e995d6b7ff6518",
    "Effects/AIFrients_Effects_Cute_Anime_Anger_Symbol_Sticker.png": "63d3c49252b737f70c2dc72c7166bf8f478eeb9518b65fe930d36203dcbc9f2d",
    "Effects/AIFrients_Effects_Cute_Cream_Thought_Bubble.png": "7287f2ced1a26e75c0f63f78fac1d048d214f12e836a7636b9bc6405e3ec076a",
    "Effects/AIFrients_Effects_Dreamy_Sleep_Zzz_Overlay.png": "f8263ae1e37e690c079f172320f9b523008aa00d541ab0ea971819e3f637b715",
    "Effects/AIFrients_Effects_Golden_Magic_Sparkle_Overlay_Overlay.png": "81846ee0dca61024cb94cbb5b7f91880eafe38d73aa535a3e3979538561659ea",
    "Effects/AIFrients_Effects_Pink_Anime_Blush_Overlay.png": "611ec8dc1703327a9ab0c1e3778e4a1dfbc9359e3a536eea685003a615f45e8d",
    "Expressions/AIFrients_Expressions_Gentle_Smile_Knit_Dress_Girl.png": "7f11fa8ecbc6f1de8cbf2f0942bd49af745f5874a12f80d4d9b6c966178cf49b",
    "Expressions/AIFrients_Expressions_Girl_Offering_Pink_Gift_Box.png": "f37ced7da212f4a1a0e66f9a534325773d8371a934a86db6d38fcfccc5341436",
    "Expressions/AIFrients_Expressions_Shy_Girl_Cream_Knit_Dress.png": "827cde2209043d4838b3a8e530d419cfc187cf3a3be18ab4eea7c5c7d23564e8",
    "Expressions/AIFrients_Expressions_Shy_Surprised_Knit_Dress_Girl.png": "4ea6538729888c853fd052cf5797387bd69c67751419bad60f3a609421ba6685",
    "Expressions/AIFrients_Expressions_Transparent_Background_Sad_Girl.png": "1b52a77a2eeab38e2890fd9654f2a5dc779850cc8e248eb4f1480bc4646a56a9",
    "Eye_Expressions/AIFrients_Eye_Expressions_Closed_Eyes_Smile_Brown_Hair_Girl.png": "13d72b0e9b845cd732c40dfd4036d94df4e16b86af9d68dc2d8ce0c6110815bf",
    "Eye_Expressions/AIFrients_Eye_Expressions_Half_Lidded_Sleepy_Eyes_Brown_Hair_Girl.png": "7d2628f7984babf434801a597057c481c2851a6e0ee7dc66c83588730ef8c5c9",
    "Eye_Expressions/AIFrients_Eye_Expressions_Starry_Eyes_Girl_Cream_Knit_Dress.png": "470612b0b3ef402f88bef77748c0b1f7851c270ca8fe6380c6db60c76a17513c",
    "Eye_Expressions/AIFrients_Eye_Expressions_Wink_Girl.png": "416c74ff81cc718e0165f37f8d20151aa0f606d5c16772ead00f2dd236225215"
}


def selections() -> dict[str, tuple[str, str]]:
    result = {}
    for name, member in CREAM_EXPRESSIONS.items():
        result[f"{CHARACTER_ROOT}/cream_knit_v1/{name}.png"] = (member, "expression")
    for name, member in CREAM_POSES.items():
        result[f"{CHARACTER_ROOT}/cream_knit_v1/{name}.png"] = (member, "pose")
    for skin, member in SKINS.items():
        result[f"{CHARACTER_ROOT}/{skin}/idle.png"] = (member, "skin_idle")
    for name, member in EFFECTS.items():
        result[f"{CHARACTER_ROOT}/effects/{name}.png"] = (member, "effect")
    for name, member in UI.items():
        result[f"{UI_ROOT}/{name}.png"] = (member, "ui")
    return result


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def read_png_metadata(data: bytes) -> dict:
    if not 32 <= len(data) <= MAX_PNG_BYTES or data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("Invalid PNG signature or size")
    offset, metadata, has_pixels, complete = 8, None, False, False
    while offset + 12 <= len(data):
        length = struct.unpack_from(">I", data, offset)[0]
        chunk_type = data[offset + 4:offset + 8]
        end = offset + 12 + length
        if end > len(data):
            raise ValueError("Truncated PNG chunk")
        payload = data[offset + 8:offset + 8 + length]
        crc = struct.unpack_from(">I", data, offset + 8 + length)[0]
        if zlib.crc32(chunk_type + payload) & 0xFFFFFFFF != crc:
            raise ValueError("PNG CRC mismatch")
        if offset == 8:
            if chunk_type != b"IHDR" or length != 13:
                raise ValueError("PNG must start with IHDR")
            width, height, depth, color_type, compression, filtering, interlace = struct.unpack(
                ">IIBBBBB", payload)
            if not (0 < width <= 4096 and 0 < height <= 4096):
                raise ValueError("Unexpected PNG canvas size")
            if depth != 8 or color_type not in (2, 6) or compression or filtering or interlace:
                raise ValueError("Unsupported PNG encoding in reviewed production set")
            metadata = {"width": width, "height": height, "bit_depth": depth,
                        "color_type": color_type, "has_alpha_channel": color_type == 6,
                        "frames": 1}
        if chunk_type == b"acTL":
            raise ValueError("Animated PNG is not permitted in this static resource import")
        if chunk_type == b"IDAT":
            has_pixels = True
        if chunk_type == b"IEND":
            if length != 0 or end != len(data):
                raise ValueError("Invalid PNG end or trailing data")
            complete = True
            break
        offset = end
    if not metadata or not complete or not has_pixels:
        raise ValueError("Incomplete PNG")
    return metadata


def output_path(repo_root: Path, relative: str) -> Path:
    path = (repo_root / relative).resolve()
    if not path.is_relative_to(repo_root):
        raise ValueError(f"Output escapes project root: {relative}")
    return path


def appearance_metadata() -> list[dict]:
    expressions = list(CREAM_EXPRESSIONS)
    common = {"canvas": [1024, 1536], "viewport_dip": [344, 416],
              "animation_clips": [], "effects": list(EFFECTS)}
    appearances = [{**common, "id": "cream_knit_v1", "anchor_px": [512, 1510],
                    "head_region_normalized": [0.28, 0.02, 0.71, 0.28],
                    "expressions": {x: f"cream_knit_v1/{x}.png" for x in expressions},
                    "poses": {**{x: f"cream_knit_v1/{x}.png" for x in CREAM_POSES},
                              "eyes_closed": "cream_knit_v1/happy.png"},
                    "missing_capabilities": ["lip_sync", "blink_cycle", "walk_cycle",
                                             "turn_cycle", "layered_eyes_mouth_clothes"]}]
    for skin in SKINS:
        anchor = {"winter_v1": [512, 1518], "future_v1": [500, 1520]}.get(skin, [512, 1510])
        appearances.append({**common, "id": skin, "anchor_px": anchor,
                            "head_region_normalized": [0.28, 0.02, 0.71, 0.28],
                            "expressions": {x: f"{skin}/idle.png" for x in expressions},
                            "poses": {}, "expression_fallback": "same_skin_idle_only",
                            "missing_capabilities": ["expression_variants", "pose_variants",
                                                     "lip_sync", "blink_cycle", "walk_cycle",
                                                     "turn_cycle", "layered_eyes_mouth_clothes"]})
    return appearances


def verify(repo_root: Path) -> None:
    manifest = json.loads(output_path(repo_root, MANIFEST_PATH).read_text(encoding="utf-8"))
    expected = selections()
    records = manifest["assets"]
    if len(records) != len(expected) or {x["path"] for x in records} != set(expected):
        raise ValueError("Manifest does not match the production whitelist")
    if manifest["appearances"] != appearance_metadata():
        raise ValueError("Appearance capabilities do not match the importer")
    for record in records:
        path = record["path"]
        source_member, role = expected[path]
        data = output_path(repo_root, path).read_bytes()
        digest = sha256(data)
        if (record["source_member"] != source_member or record["role"] != role
                or digest != EXPECTED_SOURCE_SHA256[source_member]
                or record["sha256"] != digest or record["bytes"] != len(data)
                or record["png"] != read_png_metadata(data)):
            raise ValueError(f"Asset provenance or PNG metadata mismatch: {path}")
        if role != "ui" and role != "effect" and (
                record["png"]["width"], record["png"]["height"]) != (1024, 1536):
            raise ValueError(f"Character canvas must be 1024x1536: {path}")
        if role != "ui" and not record["png"]["has_alpha_channel"]:
            raise ValueError(f"Character/effect PNG must have an alpha channel: {path}")
    actual = {p.relative_to(repo_root).as_posix()
              for folder in (CHARACTER_ROOT, UI_ROOT)
              for p in output_path(repo_root, folder).rglob("*.png")}
    allowed = set(expected)
    extension_manifest = output_path(repo_root, f"{CHARACTER_ROOT}/cream_knit_v1/full51_manifest.json")
    if extension_manifest.exists():
        spec = importlib.util.spec_from_file_location("cream_full51", Path(__file__).with_name("import-cream-full51.py"))
        if spec is None or spec.loader is None:
            raise ValueError("Cannot load the full51 extension verifier")
        extension = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(extension)
        extension.verify(repo_root)
        allowed.update(extension.selections().values())
    if actual != allowed:
        raise ValueError("Unexpected or missing production PNG files")
    print(f"Verified {len(records)} byte-identical PNGs, 6 appearances, 31 static poses, 8 effects, 6 UI assets.")


def import_pack(archive_path: Path, repo_root: Path) -> None:
    expected = selections()
    reviewed_sources = {member for member, _ in expected.values()}
    if set(EXPECTED_SOURCE_SHA256) != reviewed_sources:
        raise ValueError("Reviewed hash whitelist is incomplete")
    assets, pending = [], []
    with zipfile.ZipFile(archive_path) as archive:
        names = archive.namelist()
        for relative, (member, role) in expected.items():
            if names.count(member) != 1:
                raise ValueError(f"Missing or ambiguous reviewed ZIP member: {member}")
            info = archive.getinfo(member)
            if info.file_size > MAX_PNG_BYTES or info.is_dir():
                raise ValueError(f"Unexpected ZIP entry: {member}")
            if PurePosixPath(member).is_absolute() or ".." in PurePosixPath(member).parts:
                raise ValueError("Unsafe ZIP member name")
            data = archive.read(info)
            digest = sha256(data)
            if digest != EXPECTED_SOURCE_SHA256[member]:
                raise ValueError(f"ZIP member differs from the reviewed attachment: {member}")
            metadata = read_png_metadata(data)
            destination = output_path(repo_root, relative)
            pending.append((destination, data))
            assets.append({"path": relative, "source_member": member, "role": role,
                           "bytes": len(data), "sha256": digest, "png": metadata})
    # Validate every selected member before writing any asset. No extractall call.
    for destination, data in pending:
        destination.parent.mkdir(parents=True, exist_ok=True)
        if not destination.exists() or destination.read_bytes() != data:
            destination.write_bytes(data)
    manifest = {"schema_version": 1, "pack": "AIFrients CharacterPack V0.3",
                "source_archive_name": archive_path.name,
                "source_archive_sha256": sha256(archive_path.read_bytes()),
                "import_policy": "reviewed_whitelist_original_bytes_only",
                "existing_appearance_preserved": "chibi_v1",
                "appearances": appearance_metadata(), "assets": assets,
                "notes": ["Static speaking and eye poses are not animation frames.",
                          "Symbols baked into poses remain part of the original PNG.",
                          "UI loading artwork is decorative; real progress belongs to UI controls.",
                          "Reference sheets, collages, duplicate variants and error screenshots are excluded."]}
    output_path(repo_root, MANIFEST_PATH).write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    verify(repo_root)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path)
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--verify", action="store_true", help="Verify imported files without the ZIP")
    args = parser.parse_args()
    try:
        root = args.repo_root.resolve(strict=True)
        if args.verify:
            verify(root)
        elif args.archive:
            import_pack(args.archive.resolve(strict=True), root)
        else:
            parser.error("Specify a ZIP archive or --verify")
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as error:
        print(f"Character pack: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
