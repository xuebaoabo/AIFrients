#!/usr/bin/env python3
"""Import the user's B01-B06 original cream-knit animation PNGs without editing.

    python scripts/import-cream-full51.py C:\\path\\to\\image.zip
    python scripts/import-cream-full51.py --verify

Only Python standard-library modules are needed. Generation-order filenames map
to the original B01-B06 plan; playback order is defined separately in C++.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import sys
import zipfile


ROOT = "assets/characters/xiaomian/character_pack_v03/cream_knit_v1"
MANIFEST = f"{ROOT}/full51_manifest.json"
SOURCE_ARCHIVE_SHA256 = "d69f5c55d781b9eac6f228dc7f1cc83a02d0b6f35873c7d1ce36dd83795c9cde"
MAX_PNG_BYTES = 16 * 1024 * 1024
REVIEWED_SHA256 = {
    "B01/1.png": "cfeb5c6bde7ee426f854038eda761e19541ee3cbb1991a09abd9c4dfb4aaa139",
    "B01/2.png": "6a46b9af9ed63052ac6bcdda5f79f2148db306968cb6c0fc1556e71dc20f5907",
    "B01/3.png": "7cb3100b8b58f2c183cf5e30270fcabca70e553b3cbd63c85c8e1c9ef402c00a",
    "B01/4.png": "2b37267c740af75e2c036acd865730be0dfb60f1ce5286171d660b1c19f7abbf",
    "B01/5.png": "c01442108270b70f2cc08323649a03738c2f5c46f149b116629d0855abc2946d",
    "B01/6.png": "789d427053609d0ee3344769a16ee8912ea76f8489852b759499db5bfbe87794",
    "B01/7.png": "2295fde42cd846ca465ea08cf9a72300e46434c4653ae5c2658dd1646edc2b67",
    "B01/8.png": "0b06f6cd027f4ad67ead14e9126df728dfa7c3d8bd4761137efa8199dcdca1da",
    "B01/9.png": "19ca690a9d33f5359f495478bb7d0945df4b777263167d0bf2b37d72cd0fa073",
    "B01/10.png": "e2c913a2a309c47a71a93ec92d4da07e8c84c5dea5b461d329853c4ea5cdfc69",
    "B02/1.png": "94d9ff5c40fa8d575514d0f06ad96b3d8ef925e547c6508833fe2a507479c4cb",
    "B02/2.png": "07c7c9b248b3d25c44ac5362e66ea8d5e571c970fa973e3155729b7777e3b1b1",
    "B02/3.png": "f6be1d54d773d37524cbd6b476041c6d763032361c14a1780b554ee47402cbdd",
    "B02/4.png": "41ce2efcbb4f5f2940b263031c8cabfa12d93d90ff619222d2c77d86650c9e8a",
    "B02/5.png": "e6643af7a836559af5b5ec71a9757869ca90b81573d4c003bb4a0dc9d196445f",
    "B02/6.png": "1d7a75fba1f5c4072d6e532cec06fc99fc63514d6c8d988d1eaba045a5504585",
    "B02/7.png": "0b8543fadf01c7ad9693d262f1376e283add8a2a081e5be306c953e294c0437b",
    "B02/8.png": "e2b15b513a5e6a058edc8bb190d7b93cf99aa848ec127b453d871494ce3cb149",
    "B02/9.png": "8622751964109d98ec0343660e3985c46f88fe8e06a80cf356336f5c15a9277d",
    "B02/10.png": "59638035d39e9c97db5bf10148b3e8d2b7228a5bdde21f4cc14d8a4dcf52e144",
    "B03/1.png": "09c703c3196ebf6cc7e529ea93bf0fa3be42000f85750f01f8bd1823c1409491",
    "B03/2.png": "1196165fbc36dcc95c160f6a0c7874bcf7d2ea8183683481c973cbf605eddfa2",
    "B03/3.png": "c9984a596aa1fdc07d7a9b59a3e28c6a6f8877320889e4e3f2d9e7b26018ae5d",
    "B03/4.png": "1f633d9a5db4bab01fec599d8334535fa1e462929b94ea11833000bce3206690",
    "B03/5.png": "fa83f9bbba8c3dfca0180cfed26a6def189db9c7baa6c2b439f87c1676361d41",
    "B03/6.png": "eb2b281b81aa9f0766fdcd002dea463fd02edf22bf7c1690f34ee6e3277f8cb6",
    "B03/7.png": "389203e947d3e72d74ce93d43aeac207e293aa0cde5f69bd2f26cc5df8ffc1ba",
    "B03/8.png": "0a268743fb6d610200425fb50d6bc5de59248b025af0bc863b4ca3055079aa96",
    "B03/9.png": "53f410c7eea23fadf098b7eb4a80c08c0b66f7f957613feba326c672fd022166",
    "B03/10.png": "6240f7eaff1dc387d78f5d48b204bf24051eec0bd2329e07a4c226d9365e0b78",
    "B04/1.png": "1e31ca64598e8b8da7c6b106303c958fc7903dfdd2d486cd5edecdf07c73e57e",
    "B04/2.png": "65b0106695e857e6173f7726f5f8ec7dfde16b0834c73c2015ed7ca5dd151a5b",
    "B04/3.png": "d0ac54f4f866f46ff1326e42bd9d91e6059a8d65d79c4011db9135cfdfa3d6f8",
    "B04/4.png": "d89da859624fd9a148b60383af2033b7ca0a643df61a3c4353c34ee1ccd67b06",
    "B04/5.png": "55e473039da4c1332866040b534bd727ae2e1af45090b11287f9960f27dec2ad",
    "B04/6.png": "688014679212b465bfac53ed5c0de69aeb545cdb34289fa6df81fc64884c54e8",
    "B04/7.png": "205ecdfa0a0d409746caa93eeca1ac6f61f16f46f93285b3846179bf72624466",
    "B04/8.png": "2dd18f2e73da5928d182b80c251b8893c5190ecf4213b43133a124e76f33a57d",
    "B04/9.png": "3d44c5c2e73f016644d4f364e57eac69b435a8ef9cc5a9fb688abcd0c17cf799",
    "B04/10.png": "5f6471929a54d1f151e0852023b258c7a6a0f0f788318043c77598cd3861a0ee",
    "B05/1.png": "da206ea59bfc3e94c04f4071f740d7bc3789f735e185a857d8019a96850c2fd7",
    "B05/2.png": "39f859689b5d0cca490b1b5b25e84423f744599a2f47a36c2c861b777ca8109c",
    "B05/3.png": "b71f32affd7db0a5cb1338363c61b00073f23967d4de1f79e7c3ab1273f41f9a",
    "B05/4.png": "df06be051213875cdb0614e2b1c1880326207432beb8958049cb2b77c165f4ad",
    "B05/5.png": "35bb1671aada911f127c09a659444679d9e1ace664bcd27c48f04c75824ab7e9",
    "B05/6.png": "ea9677651d961aee1a53e3a7aff8bd02783eac04ce8ec643ea2943cf9130b403",
    "B05/7.png": "6a62546b062fd11b0411f3d5938ed77962ce99b2240a6a0e821cafbec78bbbe7",
    "B05/8.png": "68cf2f6cf583dab65e4aefc6b9ba4b61cc27cb309dc133f0f2c0fbf835a19d4a",
    "B05/9.png": "6206138bb4007dec9b35d0f780039099bc965e03ad16c862b3e2178cb7f5e686",
    "B05/10.png": "279289671e2104c8c941e49d05952cc4e190dfb04736fb9e2a57d71028713368",
    "B06/1.png": "4607be2a9e2376e25801bf7c5ea69e52b44d3ffe24f8110722e29c8bb387cf9c"
}


def selections() -> dict[str, str]:
    """Source filenames are generation order, not walk or turn playback order."""
    batches = {
        "B01": ["blink/idle_blink_half", "blink/idle_blink_closed",
                "mouth/mouth_mbp", "mouth/mouth_aa", "mouth/mouth_e",
                "mouth/mouth_i", "mouth/mouth_o", "mouth/mouth_u",
                "mouth/mouth_fv", "mouth/mouth_sz"],
        "B02": ["mouth/mouth_sh", "mouth/mouth_l",
                "turn/turn_yaw_090", "turn/turn_yaw_180", "turn/turn_yaw_270",
                "turn/turn_yaw_015", "turn/turn_yaw_030", "turn/turn_yaw_045",
                "turn/turn_yaw_060", "turn/turn_yaw_075"],
        "B03": [f"turn/turn_yaw_{yaw:03}" for yaw in
                (105, 120, 135, 150, 165, 195, 210, 225, 240, 255)],
        "B04": ["turn/turn_yaw_345", "turn/turn_yaw_330", "turn/turn_yaw_315",
                "turn/turn_yaw_300", "turn/turn_yaw_285",
                "walk/walk_right_01", "walk/walk_right_05", "walk/walk_right_02",
                "walk/walk_right_03", "walk/walk_right_04"],
        "B05": ["walk/walk_right_06", "walk/walk_right_07", "walk/walk_right_08",
                "walk/walk_left_01", "walk/walk_left_05", "walk/walk_left_02",
                "walk/walk_left_03", "walk/walk_left_04", "walk/walk_left_06",
                "walk/walk_left_07"],
        "B06": ["walk/walk_left_08"],
    }
    return {f"{batch}/{index}.png": f"{ROOT}/{target}.png"
            for batch, targets in batches.items()
            for index, target in enumerate(targets, 1)}


def png_metadata(data: bytes) -> dict:
    # Share the original importer’s strict static-PNG signature/chunk/CRC checks.
    spec = importlib.util.spec_from_file_location(
        "character_pack_importer", Path(__file__).with_name("import-character-pack.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    metadata = module.read_png_metadata(data)
    if (metadata["width"], metadata["height"], metadata["color_type"]) != (1024, 1536, 6):
        raise ValueError("Expected a 1024x1536 RGBA original PNG")
    return metadata


def destination(repo_root: Path, relative: str) -> Path:
    target = (repo_root / relative).resolve()
    if not target.is_relative_to(repo_root / ROOT):
        raise ValueError(f"Output escapes cream-knit resource root: {relative}")
    return target


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def make_manifest(records: list[dict]) -> dict:
    return {
        "schema_version": 1,
        "pack": "cream_knit_v1 B01-B06 full51",
        "source_archive_name": "image.zip",
        "source_archive_sha256": SOURCE_ARCHIVE_SHA256,
        "import_policy": "user_authorized_original_bytes_before_visual_rework",
        "mapping_basis": "user_confirmed_numeric_names_follow_generation_order",
        "image_bytes_modified": False,
        "imported_for_runtime_preview": True,
        "art_quality_approved": False,
        "art_review": "docs/cream-knit-full51-review/README_zh.md",
        "canvas": [1024, 1536],
        "anchor_px": [512, 1510],
        "open_eyes_and_front_turn_asset": f"{ROOT}/idle.png",
        "mouth_bank_order": ["mbp", "aa", "e", "i", "o", "u", "fv", "sz", "sh", "l"],
        "animation_clips": {
            "Blink": {"frame_count": 5, "total_ms": 200},
            "WalkLeft": {"frame_count": 8, "frame_ms": 120},
            "WalkRight": {"frame_count": 8, "frame_ms": 120},
            "TurnClockwise": {"frame_count": 24, "frame_ms": 55},
            "TurnCounterclockwise": {"frame_count": 24, "frame_ms": 55},
            "TurnToLeft": {"frame_count": 7, "frame_ms": 55},
            "TurnToRight": {"frame_count": 7, "frame_ms": 55},
            "TurnFromLeft": {"frame_count": 7, "frame_ms": 55},
            "TurnFromRight": {"frame_count": 7, "frame_ms": 55},
            "Speaking": {"frame_count": 10, "preview_frame_ms": 200}
        },
        "assets": records,
        "notes": [
            "All 51 images were requested for integration as supplied, including review candidates.",
            "Filenames identify requested poses; they do not certify pose or phoneme accuracy.",
            "Frame registration and shape inconsistencies remain visible for user evaluation.",
            "The ten mouth images are an indexed bank; preview timing does not imply phoneme alignment.",
            "The original CharacterPack V0.3 manifest remains the provenance of the base assets."
        ]
    }


def asset_record(source: str, relative: str, data: bytes) -> dict:
    digest = sha256(data)
    if digest != REVIEWED_SHA256[source]:
        raise ValueError(f"PNG differs from the uploaded original: {source}")
    return {"path": relative, "source_member": source,
            "role": PurePosixPath(relative).parent.name,
            "sha256": digest, "bytes": len(data), "png": png_metadata(data)}


def verify(repo_root: Path) -> None:
    expected = selections()
    if len(expected) != 51 or set(expected) != set(REVIEWED_SHA256):
        raise ValueError("Incomplete source mapping")
    manifest = json.loads(destination(repo_root, MANIFEST).read_text(encoding="utf-8"))
    records = [asset_record(source, relative, destination(repo_root, relative).read_bytes())
               for source, relative in expected.items()]
    if manifest != make_manifest(records):
        raise ValueError("Extension manifest differs from canonical source mapping and metadata")
    actual = {path.relative_to(repo_root).as_posix()
              for folder in ("blink", "mouth", "turn", "walk")
              for path in destination(repo_root, f"{ROOT}/{folder}").rglob("*.png")}
    if actual != set(expected.values()):
        raise ValueError("Unexpected or missing extension PNG")
    print("Verified 51 byte-identical PNGs: 2 blink, 10 mouth, 23 turn, 16 walk.")


def import_pack(archive_path: Path, repo_root: Path) -> None:
    if sha256(archive_path.read_bytes()) != SOURCE_ARCHIVE_SHA256:
        raise ValueError("ZIP differs from the user-uploaded B01-B06 image.zip")
    expected = selections()
    records, pending = [], []
    with zipfile.ZipFile(archive_path) as archive:
        names = archive.namelist()
        png_names = {name for name in names if name.lower().endswith(".png")}
        if png_names != set(expected):
            raise ValueError("ZIP must contain exactly the 51 B01-B06 PNGs")
        for source, relative in expected.items():
            if names.count(source) != 1:
                raise ValueError(f"Missing or ambiguous ZIP entry: {source}")
            info = archive.getinfo(source)
            if info.is_dir() or info.file_size > MAX_PNG_BYTES:
                raise ValueError(f"Unexpected ZIP member: {source}")
            data = archive.read(info)
            records.append(asset_record(source, relative, data))
            pending.append((destination(repo_root, relative), data))
    # Validate all original bytes before writing any controlled destination.
    for path, data in pending:
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != data:
            path.write_bytes(data)
    destination(repo_root, MANIFEST).write_text(
        json.dumps(make_manifest(records), ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8")
    verify(repo_root)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path)
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    try:
        root = args.repo_root.resolve(strict=True)
        if args.verify:
            verify(root)
        elif args.archive:
            import_pack(args.archive.resolve(strict=True), root)
        else:
            parser.error("Specify the uploaded ZIP or --verify")
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as error:
        print(f"Cream full51: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

