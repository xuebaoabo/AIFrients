"""Prepare, validate and install the approved pixel-theme family without editing PNGs."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import re
import shutil
import statistics
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "scripts/pixel-theme-packs.json"
HEADER = ROOT / "apps/character-host/src/character/PixelThemeAtlasLayout.h"
OUTPUT = ROOT / "output/character-resources/pixel_theme_preview"
APPROVAL = ROOT / "output/character-resources/pixel_user_approved_20260923/approval.json"
SPEC = importlib.util.spec_from_file_location("cafe_asset_validation", ROOT / "scripts/package-cafe-pixel-assets.py")
COMMON = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(COMMON)
EXPRESSIONS, DIRECTIONS = COMMON.EXPRESSIONS, COMMON.DIRECTIONS


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8-sig"))


def write_json(path: Path, value: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def catalog() -> list[dict]:
    entries = read_json(CATALOG)
    if len(entries) != 16 or len({e["id"] for e in entries}) != len(entries):
        raise ValueError("Expected sixteen distinct approved pixel packs")
    for entry in entries:
        if entry["style"] not in ("detailed", "simple") or not all(re.fullmatch(r"[a-z][a-z0-9_]+", entry[key]) for key in ("id", "source_dir", "theme")):
            raise ValueError("Invalid pixel catalog entry")
    return entries


def source_root(entry: dict) -> Path:
    return ROOT / "output/character-resources" / entry["source_dir"]


def selected_path(directory: Path, value: str) -> Path:
    path = (directory / value).resolve()
    if not path.is_relative_to(directory.resolve()) or not path.is_file():
        raise ValueError(f"Missing or unsafe source: {value}")
    return path


def measure(entry: dict, strict: bool) -> dict | None:
    directory = source_root(entry)
    selection_path = directory / "selection.json"
    if not selection_path.exists():
        if strict:
            raise ValueError(f"Missing selection: {entry['id']}")
        return None
    selection = read_json(selection_path)
    if not selection.get("expressions", {}).get("idle"):
        if strict:
            raise ValueError(f"Missing idle: {entry['id']}")
        return None
    if selection.get("appearance_id") != entry["id"]:
        raise ValueError(f"Wrong appearance ID in {selection_path}")
    expected_head = [340, 160, 680, 455] if entry["style"] == "detailed" else [295, 240, 735, 620]
    if selection.get("anchor") != [512, 1480] or selection.get("head_region") != expected_head:
        raise ValueError(f"Geometry mismatch: {entry['id']}")
    approved = read_json(APPROVAL)["files"][entry["style"]]
    master = selection.get("approved_master", {})
    if master.get("source") != approved["saved"] or master.get("sha256") != approved["sha256"] or digest(ROOT / approved["saved"]) != approved["sha256"]:
        if not strict and not master:
            return None
        raise ValueError(f"Pack is not bound to the exact user-supplied master: {entry['id']}")
    complete = (set(selection.get("expressions", {})) == set(EXPRESSIONS)
                and set(selection.get("walks", {})) == set(DIRECTIONS)
                and selection.get("ready_for_packaging") is True)
    if strict and not complete:
        raise ValueError(f"Unfinished art selection: {entry['id']}")
    result = dict(entry, canvas=[1024, 1536], anchor=[512, 1480], head_region=expected_head,
                  approved_master=master, ready=complete, expressions={}, walks={}, assets=[],
                  selection_sha256=digest(selection_path))
    records = []
    for name in EXPRESSIONS:
        selected = selection.get("expressions", {}).get(name)
        if not selected:
            continue
        path = selected_path(directory, selected["source"])
        prompt = selected_path(directory, selected["prompt"])
        info = COMMON.image_info(path, atlas=False)
        record = dict(info, id=name, kind="expressions", file=f"{name}.png",
                      source=path.relative_to(ROOT).as_posix(), prompt=prompt.relative_to(ROOT).as_posix(), prompt_sha256=digest(prompt))
        result["expressions"][name] = {"path": record["source"], "sha256": info["sha256"]}
        records.append(record)
    idle = next(r for r in records if r["id"] == "idle")
    idle_height = idle["visible_bounds"][3] - idle["visible_bounds"][1]
    result["calibration_idle_sha256"] = idle["sha256"]
    for name in DIRECTIONS:
        selected = selection.get("walks", {}).get(name)
        if not selected:
            continue
        path = selected_path(directory, selected["source"])
        prompt = selected_path(directory, selected["prompt"])
        info = COMMON.image_info(path, atlas=True, regions=selected.get("frame_regions"))
        frames = info["frames"]
        scale = idle_height / statistics.median(f["visible_bounds_in_cell"][3] - f["visible_bounds_in_cell"][1] for f in frames)
        for frame in frames:
            _, _, width, height = frame["source_rect"]
            frame["destination_rect"] = [512 - width * scale / 2, 1480 - frame["visible_bounds_in_cell"][3] * scale,
                                          width * scale, height * scale]
        record = dict(info, id=name, kind="walks", file=f"walk/walk_{name}.png",
                      source=path.relative_to(ROOT).as_posix(), prompt=prompt.relative_to(ROOT).as_posix(), prompt_sha256=digest(prompt))
        result["walks"][name] = {"path": record["source"], "sha256": info["sha256"], "frames": frames}
        records.append(record)
    if len({r["sha256"] for r in records}) != len(records):
        raise ValueError(f"Duplicate art substituted for distinct states: {entry['id']}")
    result["assets"] = records
    return result


def render_header(layouts: list[dict]) -> str:
    lines = ["#pragma once", "", "// Generated by scripts/pixel-theme-packs.py prepare --write-header.",
             '#include "character/CafePixelAtlasLayout.h"', "",
             "[[nodiscard]] inline std::array<CafePixelAtlasFrameLayout, 8> GetPixelThemeAtlasLayout(",
             "    std::wstring_view appearanceId, CharacterWalkDirection direction)", "{"]
    for pack in layouts:
        for direction in DIRECTIONS:
            walk = pack["walks"].get(direction)
            if not walk:
                continue
            enum_name = "".join(part.title() for part in direction.split("_"))
            lines.extend([f'    if (appearanceId == L"{pack["id"]}" && direction == CharacterWalkDirection::{enum_name})',
                          "    {", "        return {{"])
            for frame in walk["frames"]:
                source = ", ".join(str(v) for v in frame["source_rect"])
                destination = ", ".join(f"{v:.5f}f" for v in frame["destination_rect"])
                lines.append(f"            {{{{{source}}}, {{{destination}}}}},")
            lines.extend(["        }};", "    }"])
    lines.extend(["    return GetCafePixelAtlasLayout(appearanceId, direction);", "}", ""])
    return "\n".join(lines)


def prepare(strict: bool, write_header: bool) -> list[dict]:
    layouts, errors = [], []
    for entry in catalog():
        try:
            result = measure(entry, strict)
            if result:
                layouts.append(result)
                write_json(source_root(entry) / "render-layout.json", result)
        except (ValueError, OSError, KeyError) as error:
            if strict:
                raise
            errors.append({"pack": entry["id"], "error": str(error)})
    preview = {"packs": layouts, "errors": errors,
               "note": "全部主题素材已完成，可逐帧预览。" if len(layouts) == 16 and all(p["ready"] for p in layouts) else "制作中的素材预览；尚未完成的动作不会显示。"}
    write_json(OUTPUT / "preview-data.json", preview)
    html_path = OUTPUT / "index.html"
    if html_path.exists():
        serialized = json.dumps(preview, ensure_ascii=False).replace("<", "\\u003c")
        html = re.sub(r'(<script id="pack-data" type="application/json">).*?(</script>)',
                      lambda m: m[1] + serialized + m[2], html_path.read_text(encoding="utf-8"), flags=re.S)
        html_path.write_text(html, encoding="utf-8")
    if write_header:
        HEADER.write_text(render_header(layouts), encoding="utf-8")
    print(json.dumps({"packs_found": len(layouts), "ready": sum(p["ready"] for p in layouts),
                      "expressions": sum(len(p["expressions"]) for p in layouts),
                      "directions": sum(len(p["walks"]) for p in layouts), "errors": errors}, ensure_ascii=False))
    return layouts


def manifest(pack: dict) -> dict:
    return {"schema_version": 2, "appearance_id": pack["id"], "theme": pack["theme"], "style": pack["style"],
            "status": "installed_for_user_evaluation", "generation": "built-in image_gen",
            "approved_master": pack["approved_master"], "canvas": pack["canvas"], "anchor": pack["anchor"],
            "head_region": pack["head_region"], "calibration_idle_sha256": pack["calibration_idle_sha256"],
            "selection_sha256": pack["selection_sha256"], "layout_header_sha256": digest(HEADER),
            "cycle_ms": 1420, "authored_expressions": list(EXPRESSIONS), "directions": list(DIRECTIONS),
            "assets": pack["assets"], "pixel_processing": "Original PNG bytes; runtime source/destination rectangles only"}


def rollback_changes(changed: list, run: Path) -> list[str]:
    errors = []
    for pack, target, backup in reversed(changed):
        if backup:
            try:
                original = read_json(backup / "manifest.json")
                records = original["assets"] + [{"file": "manifest.json", "sha256": digest(backup / "manifest.json")}]
            except Exception as error:
                errors.append(f"Cannot read backup for {pack['id']}: {error}")
                continue
            for asset in records:
                try:
                    destination = target / asset["file"]
                    # An unchanged, possibly locked file needs no restoration.
                    if destination.is_file() and digest(destination) == asset["sha256"]:
                        continue
                    source = selected_path(backup, asset["file"])
                    restore = run / "restore" / pack["id"] / asset["file"]
                    restore.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(source, restore)
                    if digest(restore) != asset["sha256"]:
                        raise ValueError("Restoration copy hash mismatch")
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    restore.replace(destination)
                except Exception as error:
                    errors.append(f"Cannot restore {pack['id']}/{asset['file']}: {error}")
        else:
            for asset in pack["assets"]:
                try:
                    path = target / asset["file"]
                    if path.is_file():
                        if digest(path) != asset["sha256"]:
                            raise ValueError("File changed after this installation; preserved")
                        path.unlink()
                except Exception as error:
                    errors.append(f"Cannot undo {pack['id']}/{asset['file']}: {error}")
            try:
                path = target / "manifest.json"
                if path.is_file():
                    if read_json(path) != manifest(pack):
                        raise ValueError("Manifest changed after this installation; preserved")
                    path.unlink()
            except Exception as error:
                errors.append(f"Cannot undo {pack['id']}/manifest.json: {error}")
            for directory in (target / "walk", target):
                try:
                    if directory.is_dir() and not any(directory.iterdir()):
                        directory.rmdir()
                except Exception as error:
                    errors.append(f"Cannot remove empty directory {directory}: {error}")
    return errors


def install() -> None:
    layouts = prepare(True, False)
    if HEADER.read_text(encoding="utf-8") != render_header(layouts):
        raise ValueError("Compiled layout is stale; prepare --strict --write-header before installation and rebuild afterwards")
    run = ROOT / "build/pixel-theme-expansion" / ("install-" + uuid.uuid4().hex)
    run.mkdir(parents=True)
    planned = []
    # Validate all sources and existing files before changing any production asset.
    for pack in layouts:
        target = ROOT / "assets/characters/xiaomian" / pack["id"]
        if target.resolve().parent != (ROOT / "assets/characters/xiaomian").resolve():
            raise ValueError("Unsafe runtime destination")
        data = manifest(pack)
        text = json.dumps(data, ensure_ascii=False, indent=2) + "\n"
        prior = None
        if target.exists() and any(target.iterdir()):
            old_manifest = target / "manifest.json"
            if not old_manifest.is_file():
                raise ValueError(f"Unrecorded destination exists: {target}")
            prior = read_json(old_manifest)
            for asset in prior["assets"]:
                existing = selected_path(target, asset["file"])
                if digest(existing) != asset["sha256"]:
                    raise ValueError(f"Runtime image was modified outside this workflow: {existing}")
            if prior != data and pack["theme"] != "cafe":
                raise ValueError(f"Refusing to replace a different already-installed theme: {target}")
            if prior != data and pack["theme"] == "cafe":
                original, _ = COMMON.validate_selection(pack["id"])
                if prior != original:
                    raise ValueError(f"Existing cafe manifest was modified; preserving it: {target}")
                if {a["file"] for a in prior["assets"]} != {a["file"] for a in data["assets"]}:
                    raise ValueError("This cafe revision must preserve the existing runtime file inventory")
        stage = run / "stage" / pack["id"]
        for asset in pack["assets"]:
            source = ROOT / asset["source"]
            if digest(source) != asset["sha256"]:
                raise ValueError(f"Source changed after validation: {source}")
            destination = stage / asset["file"]
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, destination)
            if digest(destination) != asset["sha256"]:
                raise ValueError(f"Staged copy verification failed: {destination}")
        (stage / "manifest.json").write_text(text, encoding="utf-8")
        backup = run / "before" / pack["id"] if prior else None
        if backup:
            shutil.copytree(target, backup)
            for asset in prior["assets"]:
                if digest(backup / asset["file"]) != asset["sha256"]:
                    raise ValueError("Backup verification failed")
        planned.append((pack, stage, target, backup))
    changed = []
    try:
        for pack, stage, target, backup in planned:
            changed.append((pack, target, backup))
            for asset in pack["assets"]:
                destination = target / asset["file"]
                destination.parent.mkdir(parents=True, exist_ok=True)
                # Stage and destination are on the same workspace filesystem.
                # Atomic replacement cannot leave a half-written runtime PNG.
                (stage / asset["file"]).replace(destination)
                if digest(destination) != asset["sha256"]:
                    raise ValueError(f"Runtime copy verification failed: {destination}")
            (stage / "manifest.json").replace(target / "manifest.json")
    except BaseException as install_error:
        errors = rollback_changes(changed, run)
        if errors:
            write_json(run / "rollback-errors.json", {"installation_error": str(install_error), "errors": errors})
            raise RuntimeError(f"Installation failed; all rollbacks were attempted. Recovery details: {run / 'rollback-errors.json'}") from install_error
        raise
    write_json(run / "installed.json", {"packs": [p[0]["id"] for p in planned], "header_sha256": digest(HEADER),
                                       "backup_root": str(run / "before")})
    print(json.dumps({"installed": len(planned), "receipt": str(run / "installed.json")}, ensure_ascii=False))


def verify(deployed_root: Path | None) -> None:
    layouts = prepare(True, False)
    if HEADER.read_text(encoding="utf-8") != render_header(layouts):
        raise ValueError("Header and selected art no longer agree")
    checked = 0
    for pack in layouts:
        expected = manifest(pack)
        for base in (ROOT, deployed_root):
            if base is None:
                continue
            target = base / "assets/characters/xiaomian" / pack["id"]
            if read_json(target / "manifest.json") != expected:
                raise ValueError(f"Runtime manifest mismatch: {target}")
            for asset in expected["assets"]:
                if digest(target / asset["file"]) != asset["sha256"]:
                    raise ValueError(f"Runtime asset mismatch: {target / asset['file']}")
                checked += 1
    print(json.dumps({"verified_packs": len(layouts), "verified_png_copies": checked, "header_sha256": digest(HEADER)}))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("prepare", "install", "verify"))
    parser.add_argument("--strict", action="store_true")
    parser.add_argument("--write-header", action="store_true")
    parser.add_argument("--deployed-root", type=Path)
    args = parser.parse_args()
    if args.command == "prepare":
        prepare(args.strict, args.write_header)
    elif args.command == "install":
        install()
    else:
        verify(args.deployed_root)


if __name__ == "__main__":
    main()
