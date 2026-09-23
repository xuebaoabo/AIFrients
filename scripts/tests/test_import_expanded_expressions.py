"""Importer boundary tests use temporary synthetic fixtures, never runtime art."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

from PIL import Image, ImageDraw


SPEC = importlib.util.spec_from_file_location(
    "expression_importer", Path(__file__).resolve().parents[1] / "import-expanded-expressions.py")
IMPORTER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(IMPORTER)


def write_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False), encoding="utf-8")


class ImportTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.old_root = IMPORTER.ROOT
        self.addCleanup(setattr, IMPORTER, "ROOT", self.old_root)
        IMPORTER.ROOT = self.root = Path(self.temporary.name)
        self.batch = self.root / "output/character-resources/cream_knit_expressions_v2/batches/fixture"
        for name in ("sprites", "references", "audit", "jobs"):
            (self.batch / name).mkdir(parents=True)
        source_path = self.root / "assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png"
        source_path.parent.mkdir(parents=True)
        original = Image.new("RGBA", (1024, 1536), (20, 30, 40, 255))
        original.save(source_path)
        original.save(self.batch / "references/source.png")
        source_hash = IMPORTER.digest(source_path.read_bytes())
        profile = {"appearance_id": "cream_knit_v1", "source": source_path.relative_to(self.root).as_posix(),
                   "source_sha256": source_hash, "eye_polygons": [[[10, 10], [20, 10], [20, 20], [10, 20]]],
                   "mouth_ellipse": [10, 30, 20, 40], "feather_px": 0}
        write_json(self.root / "docs/comfyui-expressions-v2/profiles.json", {"cream_knit": profile})
        mask = Image.new("L", original.size, 0)
        draw = ImageDraw.Draw(mask)
        draw.polygon([tuple(point) for point in profile["eye_polygons"][0]], fill=255)
        draw.ellipse(profile["mouth_ellipse"], fill=255)
        mask.save(self.batch / "references/feature-mask.png")
        mask_hash = IMPORTER.digest((self.batch / "references/feature-mask.png").read_bytes())
        self.assets, self.jobs = [], []
        edited = original.copy()
        edited.putpixel((15, 15), (21, 30, 40, 255))
        for name in IMPORTER.NAMES:
            sprite = self.batch / f"sprites/{name}.png"
            edited.save(sprite)
            workflow = self.batch / f"jobs/{name}.api.json"
            workflow.write_text("{}", encoding="utf-8")
            raw = self.batch / f"references/{name}_generated.png"
            Image.new("RGB", (16, 16)).save(raw)
            asset = {"name": name, "file": f"sprites/{name}.png", "sha256": IMPORTER.digest(sprite.read_bytes()),
                     "source": profile["source"], "source_sha256": source_hash,
                     "prompt_id": name, "seed": 1, "workflow": workflow.relative_to(self.batch).as_posix(),
                     "workflow_sha256": IMPORTER.digest(workflow.read_bytes()),
                     "generated_face": raw.relative_to(self.batch).as_posix(),
                     "generated_face_sha256": IMPORTER.digest(raw.read_bytes()),
                     "size": [1024, 1536], "alpha_exact": True, "outside_feature_mask_exact": True,
                     "changed_pixels": 1, "mask": "references/feature-mask.png", "mask_sha256": mask_hash}
            self.assets.append(asset)
            self.jobs.append({"name": name, "status": "collected", "output_sha256": asset["sha256"],
                              **{key: asset[key] for key in ("prompt_id", "seed", "workflow", "workflow_sha256")}})
        self.manifest = {"schema_version": 1, "style": "cream_knit", "appearance_id": "cream_knit_v1",
                         "batch": "fixture", "status": "candidate_visual_review_required",
                         "source_sha256": source_hash, "expected_names": list(IMPORTER.NAMES),
                         "complete": True, "assets": self.assets}
        self.job_manifest = {"schema_version": 1, "style": "cream_knit", "batch": "fixture",
                             "source_sha256": source_hash, "profile": profile,
                             "mask_sha256": mask_hash, "jobs": self.jobs}
        self.target = self.root / "assets/characters/xiaomian/cream_knit_expressions_v2"
        self.save_records()

    def save_records(self):
        for asset in self.assets:
            write_json(self.batch / "audit" / f"{asset['name']}.json", asset)
        write_json(self.batch / "jobs.json", self.job_manifest)
        write_json(self.batch / "manifest.json", self.manifest)
        write_json(self.batch / "visual-review.json", {
            "schema_version": 1, "style": "cream_knit", "batch": "fixture",
            "status": "assistant_reviewed", "user_acceptance": "待用户验收",
            "manifest_sha256": IMPORTER.digest((self.batch / "manifest.json").read_bytes()),
            "assets": [{"name": item["name"], "sha256": item["sha256"], "verdict": "pass"}
                       for item in self.assets]})

    def assert_rejected(self):
        with self.assertRaises((ValueError, OSError)):
            IMPORTER.prepare_plan([self.batch])
        self.assertFalse(self.target.exists())

    def test_check_install_and_idempotent_runtime_sync(self):
        runtime = self.root / "build/test/Release"
        plan, styles = IMPORTER.prepare_plan([self.batch], runtime)
        self.assertEqual(styles, ["cream_knit"])
        self.assertEqual(len(plan), 36)
        self.assertFalse(self.target.exists())
        self.assertFalse(runtime.exists())
        self.assertEqual(IMPORTER.install_plan(plan), 36)
        plan, _ = IMPORTER.prepare_plan([self.batch], runtime)
        self.assertEqual(IMPORTER.install_plan(plan), 0)
        self.assertEqual(sorted(path.stem for path in self.target.glob("*.png")), sorted(IMPORTER.NAMES))
        manifest = json.loads((self.target / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["appearance_id"], "cream_knit_v1")
        self.assertEqual(manifest["status"], "assistant_reviewed")
        self.assertEqual(manifest["user_acceptance"], "待用户验收")
        self.assertEqual(manifest["source_manifest_sha256"], IMPORTER.digest((self.batch / "manifest.json").read_bytes()))
        self.assertEqual(manifest["visual_review_sha256"], IMPORTER.digest((self.batch / "visual-review.json").read_bytes()))
        self.assertEqual((self.root / manifest["source_manifest"]).resolve(), self.batch / "manifest.json")
        self.assertEqual((self.root / manifest["visual_review"]).resolve(), self.batch / "visual-review.json")
        self.assertEqual(len(manifest["assets"]), 17)
        for asset in manifest["assets"]:
            self.assertEqual(asset["file"], asset["name"] + ".png")
            self.assertEqual(asset["sha256"], IMPORTER.digest((self.target / asset["file"]).read_bytes()))
            for field in ("source", "candidate", "workflow", "generated_face", "mask"):
                self.assertFalse(Path(asset[field]).is_absolute())
                self.assertTrue((self.root / asset[field]).is_file())
        self.assertEqual((self.target / "manifest.json").read_bytes(),
                         (runtime / "assets/characters/xiaomian/cream_knit_expressions_v2/manifest.json").read_bytes())

    def test_missing_review_is_rejected(self):
        (self.batch / "visual-review.json").unlink()
        self.assert_rejected()

    def test_modified_sprite_after_review_is_rejected(self):
        (self.batch / "sprites/laughing.png").write_bytes(b"modified")
        self.assert_rejected()

    def test_modified_manifest_after_review_is_rejected(self):
        self.manifest["note"] = "changed after review"
        write_json(self.batch / "manifest.json", self.manifest)
        self.assert_rejected()

    def test_incomplete_batch_is_rejected(self):
        self.assets.pop()
        self.save_records()
        self.assert_rejected()

    def test_matching_hashes_cannot_allow_protected_or_alpha_changes(self):
        sprite = self.batch / "sprites/laughing.png"
        original = sprite.read_bytes()
        for coordinate, color in (((100, 100), (99, 30, 40, 255)), ((15, 15), (21, 30, 40, 254))):
            sprite.write_bytes(original)
            with Image.open(sprite) as image:
                edited = image.copy()
            edited.putpixel(coordinate, color)
            edited.save(sprite)
            self.assets[0]["sha256"] = self.jobs[0]["output_sha256"] = IMPORTER.digest(sprite.read_bytes())
            self.assets[0]["changed_pixels"] = 2 if coordinate == (100, 100) else 1
            self.save_records()
            self.assert_rejected()

    def test_runtime_conflict_prevents_all_copying(self):
        runtime = self.root / "build/test/Release"
        conflict = runtime / "assets/characters/xiaomian/cream_knit_expressions_v2/speechless.png"
        conflict.parent.mkdir(parents=True)
        conflict.write_bytes(b"existing different file")
        with self.assertRaises(ValueError):
            IMPORTER.prepare_plan([self.batch], runtime)
        self.assertFalse(self.target.exists())
        self.assertEqual(conflict.read_bytes(), b"existing different file")

    def test_external_runtime_root_is_rejected(self):
        with self.assertRaises(ValueError):
            IMPORTER.prepare_plan([self.batch], self.root / "other")
        self.assertFalse(self.target.exists())

    def test_manifest_conflict_prevents_all_copying(self):
        runtime = self.root / "build/test/Release"
        conflict = runtime / "assets/characters/xiaomian/cream_knit_expressions_v2/manifest.json"
        conflict.parent.mkdir(parents=True)
        conflict.write_bytes(b"existing different manifest")
        with self.assertRaises(ValueError):
            IMPORTER.prepare_plan([self.batch], runtime)
        self.assertFalse(self.target.exists())
        self.assertEqual(conflict.read_bytes(), b"existing different manifest")


if __name__ == "__main__":
    unittest.main()
