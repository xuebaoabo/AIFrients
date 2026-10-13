"""Read-only preflight for the supplied 20 original Xiaomian PNGs.

No arguments checks the disabled specification and existing enum names only.
--check-files reads only the fixed extraction directory; --check-pixels also
measures immutable PNG snapshots with Windows WIC. Nothing is installed,
enabled, transformed, downloaded or saved. Exit 2 means blocked by missing
originals, exit 1 means a refusal/failure, exit 0 means the requested checks
passed. Even exit 0 never means Windows integration or user acceptance.
"""
from __future__ import annotations

import argparse
import base64
import ctypes
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
SPEC = ROOT / "art/manifests/xiaomian-emotion-originals-v2.json"
SOURCE = "ArtSource/VisualRefresh20261004"
FACES = {"laugh": "Laughing", "pout": "Pouting", "angry": "Angry",
         "crying": "Crying", "playful": "Mischievous", "skeptical": "Skeptical",
         "focused": "Serious", "relieved": "Relieved"}
SYMBOLS = {"heart": "Hearts", "blush": "Blush", "anger": "Anger", "tears": "Tears",
           "sweat": "Sweat", "thinking": "Thought", "sparkle": "Sparkle", "sleep": "Sleep",
           "question": None, "exclamation": None, "music": None, "rainbow": None}
PENDING = {"question": "Question", "exclamation": "Exclamation",
           "music": "Music", "rainbow": "Rainbow"}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise ValueError(message)


def relative_path(value: str) -> PurePosixPath:
    require(isinstance(value, str) and bool(value), "Empty resource path")
    require(not any(c in value for c in '\\:*?"<>|') and not any(ord(c) < 32 for c in value),
            "Resource path must be a plain relative POSIX path")
    parts = value.split("/")
    require(all(p and p not in (".", "..") and p[-1] not in (".", " ") for p in parts),
            "Resource path contains traversal or an ambiguous component")
    path = PurePosixPath(value)
    require(not path.is_absolute(), "Absolute resource path refused")
    return path


def enum_names(root: Path, file: str, enum: str) -> set[str]:
    text = (root / file).read_text(encoding="utf-8-sig")
    match = re.search(r"enum class " + enum + r"\s*\{([^}]+)\}", text)
    require(match is not None, f"Cannot read {enum}")
    return set(re.findall(r"\b[A-Za-z][A-Za-z0-9]*\b", match.group(1)))


def validate_spec(document: dict, root: Path = ROOT) -> None:
    require(document.get("schema_version") == 1, "Unsupported import specification")
    require(document.get("target_project") == "AIFriendsNext", "Wrong target project")
    require(document.get("source_directory") == SOURCE, "Extraction directory cannot be redirected")
    require(document.get("runtime_enabled") is False
            and document.get("windows_integration_tested") is False
            and document.get("user_pass") is False, "Preparation must remain disabled and unaccepted")
    require(document.get("asset_count") == 20 and document.get("expression_count") == 8
            and document.get("symbol_count") == 12, "Expected exactly 8 faces and 12 symbols")
    reference = document.get("reference", {})
    require([reference.get("width"), reference.get("height")] == [1122, 1402]
            and reference.get("foot_anchor_reference") == [561, 1366]
            and reference.get("actual_new_image_registration_verified") is False,
            "Reference anchor cannot be promoted to actual new-image alignment")
    expressions = enum_names(root, "apps/character-host/src/character/CharacterExpression.h", "CharacterExpression")
    effects = enum_names(root, "apps/character-host/src/character/CharacterVisualState.h", "CharacterEffect")
    assets = document.get("assets", [])
    require(isinstance(assets, list) and len(assets) == 20, "Expected exactly 20 asset records")
    seen: set[str] = set()
    seen_files: set[str] = set()
    seen_hashes: set[str] = set()
    for asset in assets:
        kind, key = asset.get("kind"), asset.get("key")
        identity = f"{kind}:{key}"
        require(identity not in seen, "Duplicate asset key")
        seen.add(identity)
        path = relative_path(asset.get("file"))
        require(str(path).casefold() not in seen_files, "Duplicate source path")
        seen_files.add(str(path).casefold())
        require(asset.get("enabled") is False and asset.get("destination_rect") is None,
                f"{key}: runtime enablement/placement must await actual integration")
        require(re.fullmatch(r"[0-9a-f]{64}", asset.get("sha256", "")) is not None, f"{key}: invalid SHA-256")
        require(asset["sha256"] not in seen_hashes, "Different original assets cannot share identical bytes")
        seen_hashes.add(asset["sha256"])
        require(type(asset.get("bytes")) is int and 0 < asset["bytes"] <= 2 * 1024 * 1024,
                f"{key}: invalid original byte count")
        require(asset.get("mode") == "RGBA" and asset.get("alpha_range") == [0, 255], f"{key}: invalid RGBA claim")
        require(asset.get("library_file_id", "").startswith("libfile_")
                and asset.get("library_version") == 0, f"{key}: missing source identity")
        width, height = asset.get("width"), asset.get("height")
        require(type(width) is int and type(height) is int, f"{key}: invalid dimensions")
        bounds = asset.get("visible_bounds_alpha_128")
        require(isinstance(bounds, list) and len(bounds) == 4
                and all(type(v) is int for v in bounds)
                and 0 < bounds[0] < bounds[2] < width
                and 0 < bounds[1] < bounds[3] < height, f"{key}: invalid visible bounds")
        transparent, partial = asset.get("fully_transparent_pixels"), asset.get("partially_transparent_pixels")
        require(type(transparent) is int and type(partial) is int and transparent > 0 and partial >= 0
                and transparent + partial < width * height, f"{key}: invalid alpha-count claim")
        if kind == "full_body_expression":
            require(key in FACES and str(path) == f"emotions/xiaomian-{key}-v2.png"
                    and [width, height] == [1122, 1402], f"{key}: unexpected face record")
            require(asset.get("runtime_expression") == FACES[key]
                    and FACES[key] in expressions, f"{key}: unavailable expression mapping")
        else:
            require(kind == "independent_emotion_symbol" and key in SYMBOLS
                    and str(path) == f"symbols/xiaomian-symbol-{key}-v2.png"
                    and [width, height] == [1254, 1254], f"{key}: unexpected symbol record")
            require(asset.get("runtime_effect") == SYMBOLS[key], f"{key}: incorrect effect mapping")
            if SYMBOLS[key] is None:
                require(asset.get("pending_runtime_effect") == PENDING[key], f"{key}: pending effect missing")
            else:
                require(SYMBOLS[key] in effects, f"{key}: mapped effect no longer exists")
    require(seen == {f"full_body_expression:{k}" for k in FACES}
            | {f"independent_emotion_symbol:{k}" for k in SYMBOLS}, "Incomplete asset identities")


def checked_path(root: Path, relative: str) -> Path:
    parts = relative_path(relative).parts
    root = root.resolve()
    current = root
    for part in parts:
        current /= part
        try:
            info = current.lstat()
        except FileNotFoundError:
            continue
        require(not stat.S_ISLNK(info.st_mode)
                and not getattr(info, "st_file_attributes", 0) & 0x400,
                "Resource reparse points are refused")
    require(current.resolve().is_relative_to(root), "Resource leaves the project")
    return current


def read_snapshot(path: Path, maximum: int) -> bytes:
    before = path.stat(follow_symlinks=False)
    require(stat.S_ISREG(before.st_mode) and before.st_nlink == 1, "Expected a regular single-link file")
    require(before.st_size <= maximum, "Source exceeds the expected original byte limit")
    with path.open("rb") as stream:
        opened = os.fstat(stream.fileno())
        require((before.st_dev, before.st_ino) == (opened.st_dev, opened.st_ino), "Source changed before opening")
        if os.name == "nt":
            import msvcrt
            from ctypes import wintypes
            function = ctypes.WinDLL("kernel32", use_last_error=True).GetFinalPathNameByHandleW
            function.argtypes = [wintypes.HANDLE, wintypes.LPWSTR, wintypes.DWORD, wintypes.DWORD]
            function.restype = wintypes.DWORD
            buffer = ctypes.create_unicode_buffer(32768)
            count = function(msvcrt.get_osfhandle(stream.fileno()), buffer, len(buffer), 0)
            require(0 < count < len(buffer), "Cannot establish opened file location")
            actual = buffer.value.removeprefix("\\\\?\\")
            require(os.path.normcase(actual) == os.path.normcase(str(path.absolute())),
                    "Opened source differs from the checked project path")
        content = stream.read(maximum + 1)
        after = os.fstat(stream.fileno())
    latest = path.stat(follow_symlinks=False)
    identity = lambda s: (s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns, s.st_nlink)
    require(identity(before) == identity(opened) == identity(after) == identity(latest)
            and len(content) == before.st_size, "Source changed during reading")
    return content


def verify_original(content: bytes, asset: dict) -> dict:
    require(len(content) == asset["bytes"], "Original byte count mismatch")
    digest = hashlib.sha256(content).hexdigest()
    require(digest == asset["sha256"], "Original SHA-256 mismatch")
    require(len(content) >= 33 and content[:8] == b"\x89PNG\r\n\x1a\n"
            and content[8:16] == b"\x00\x00\x00\rIHDR", "Expected an original PNG IHDR")
    require(zlib.crc32(content[12:29]) & 0xffffffff == struct.unpack(">I", content[29:33])[0], "PNG IHDR CRC mismatch")
    width, height, depth, color, compression, filtering, interlace = struct.unpack(">IIBBBBB", content[16:29])
    require([width, height] == [asset["width"], asset["height"]], "Original canvas mismatch")
    require(color == 6 and depth in (8, 16) and compression == filtering == 0
            and interlace in (0, 1), "Expected RGBA PNG encoding")
    return {"bytes": len(content), "sha256": digest, "width": width, "height": height,
            "png_bit_depth": depth, "png_color_type": color}


def measure_pixels(snapshots: list[tuple[dict, bytes]]) -> list[dict]:
    require(os.name == "nt", "Pixel measurements require the Windows WIC helper")
    payload = {"images": [{"id": f"{asset['kind']}:{asset['key']}",
                           "png_base64": base64.b64encode(content).decode("ascii")}
                          for asset, content in snapshots]}
    shell = shutil.which("pwsh.exe") or shutil.which("powershell.exe")
    require(shell is not None, "A local PowerShell interpreter is required for Windows WIC")
    process = subprocess.run([shell, "-NoLogo", "-NoProfile", "-NonInteractive",
                              "-File", str(ROOT / "scripts/measure-xiaomian-png-snapshots.ps1")],
                             input=json.dumps(payload).encode("utf-8"), capture_output=True,
                             timeout=60, creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        diagnostic = process.stderr.decode("utf-8")
    except UnicodeDecodeError:
        code_page = ctypes.WinDLL("kernel32").GetACP()
        diagnostic = process.stderr.decode(f"cp{code_page}", errors="replace")
    require(process.returncode == 0, "Windows pixel measurement failed: " + diagnostic.strip()[:500])
    result = json.loads(process.stdout.decode("utf-8-sig"))
    require(isinstance(result, list) and len(result) == len(snapshots), "Incomplete pixel measurement")
    return result


def verify_pixel_fact(asset: dict, fact: dict) -> None:
    require(fact.get("id") == f"{asset['kind']}:{asset['key']}", "Pixel fact identity mismatch")
    for key in ("width", "height", "alpha_range", "fully_transparent_pixels",
                "partially_transparent_pixels", "visible_bounds_alpha_128"):
        require(fact.get(key) == asset[key], "Actual pixel measurement mismatch: " + key)
    require(fact.get("decoded_frames") == 1, "Expected exactly one PNG frame")


def preflight(document: dict, root: Path = ROOT, *, check_files: bool = False,
              check_pixels: bool = False) -> tuple[dict, int]:
    validate_spec(document, root)
    rows, snapshots = [], []
    for asset in document["assets"]:
        row = {"key": asset["key"], "kind": asset["kind"], "name_zh": asset["name_zh"],
               "file": asset["file"], "runtime_enabled": False,
               "identity": "not_run", "pixels": "not_run"}
        if check_files or check_pixels:
            try:
                path = checked_path(root, SOURCE + "/" + asset["file"])
                content = read_snapshot(path, asset["bytes"])
                row["facts"] = verify_original(content, asset)
                row["identity"] = "passed"
                snapshots.append((asset, content))
            except FileNotFoundError:
                row["identity"] = "missing"
            except (ValueError, OSError) as error:
                row["identity"] = "failed"
                row["diagnostic"] = str(error)
        rows.append(row)
    if check_pixels and snapshots:
        try:
            measured = measure_pixels(snapshots)
            facts = {f["id"]: f for f in measured}
            for asset, _ in snapshots:
                row = next(r for r in rows if (r["kind"], r["key"]) == (asset["kind"], asset["key"]))
                try:
                    fact = facts[f"{asset['kind']}:{asset['key']}"]
                    verify_pixel_fact(asset, fact)
                    row["pixels"], row["pixel_facts"] = "passed", fact
                except (ValueError, KeyError) as error:
                    row["pixels"], row["diagnostic"] = "failed", str(error)
        except (ValueError, OSError, subprocess.TimeoutExpired) as error:
            for row in rows:
                if row["identity"] == "passed":
                    row["pixels"], row["diagnostic"] = "failed", str(error)
    missing = sum(r["identity"] == "missing" for r in rows)
    failed = sum(r["identity"] == "failed" or r["pixels"] == "failed" for r in rows)
    result = {"specification": "passed", "source_directory": SOURCE,
              "expected_assets": 20, "identity_passed": sum(r["identity"] == "passed" for r in rows),
              "pixels_passed": sum(r["pixels"] == "passed" for r in rows),
              "missing": missing, "failed": failed,
              "files_requested": check_files or check_pixels, "pixels_requested": check_pixels,
              "runtime_enabled": False, "windows_integration_tested": False, "user_pass": False,
              "placement_and_rendering": "not_run", "assets": rows}
    result["state"] = "failed" if failed else "blocked_missing_originals" if missing else "requested_checks_passed"
    return result, 1 if failed else 2 if missing else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-files", action="store_true", help="Check original bytes at the fixed project extraction directory")
    parser.add_argument("--check-pixels", action="store_true", help="Also compare actual WIC-decoded alpha measurements")
    args = parser.parse_args()
    try:
        document = json.loads(read_snapshot(SPEC, 65536).decode("utf-8-sig"))
        report, code = preflight(document, check_files=args.check_files, check_pixels=args.check_pixels)
    except (ValueError, OSError, KeyError, TypeError) as error:
        report, code = {"state": "failed", "diagnostic": str(error), "runtime_enabled": False,
                        "windows_integration_tested": False, "user_pass": False}, 1
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return code


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    raise SystemExit(main())
