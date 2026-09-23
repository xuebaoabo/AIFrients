from __future__ import annotations

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from PIL import Image, ImageDraw

SPEC = importlib.util.spec_from_file_location("cafe_package", Path(__file__).parents[1] / "package-cafe-pixel-assets.py")
PACKAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACKAGE)


class CafePixelPackageTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def sprite(self, name="sprite.png", opaque=False):
        path = self.root / name
        image = Image.new("RGBA", (1024, 1536), (0, 0, 0, 255 if opaque else 0))
        ImageDraw.Draw(image).rectangle((350, 120, 650, 1480), fill=(170, 100, 60, 254))
        image.save(path)
        return path

    def test_generated_alpha_254_is_valid_transparency(self):
        result = PACKAGE.image_info(self.sprite(), atlas=False)
        self.assertEqual([0, 254], result["alpha_extrema"])
        self.assertEqual([350, 120, 651, 1481], result["visible_bounds"])

    def test_opaque_background_is_not_accepted_as_sprite(self):
        with self.assertRaisesRegex(ValueError, "transparent background"):
            PACKAGE.image_info(self.sprite(opaque=True), atlas=False)

    def test_atlas_missing_one_character_is_rejected(self):
        path = self.root / "atlas.png"
        image = Image.new("RGBA", (1448, 1086))
        draw = ImageDraw.Draw(image)
        for frame in range(7):
            x, y = (frame % 4) * 362, (frame // 4) * 543
            draw.rectangle((x + 100, y + 35, x + 260, y + 530), fill=(170, 100, 60, 255))
        image.save(path)
        with self.assertRaisesRegex(ValueError, "Missing character.*8"):
            PACKAGE.image_info(path, atlas=True)

    def test_explicit_regions_preserve_all_eight_complete_characters(self):
        path = self.root / "explicit-atlas.png"
        image = Image.new("RGBA", (1448, 1086))
        draw = ImageDraw.Draw(image)
        for frame in range(8):
            x, y = (frame % 4) * 362, (frame // 4) * 543
            draw.rectangle((x + 100, y + 35, x + 260, y + 530), fill=(170, 100, 60, 255))
        image.save(path)
        regions = [[(i % 4) * 362, (i // 4) * 543, 362, 543] for i in range(8)]
        regions[0] = [0, 0, 400, 543]
        regions[1] = [400, 0, 324, 543]
        result = PACKAGE.image_info(path, atlas=True, regions=regions)
        self.assertEqual(regions, [frame["source_rect"] for frame in result["frames"]])
        regions[0] = [0, 0, 724, 543]
        with self.assertRaisesRegex(ValueError, "multiple atlas frames"):
            PACKAGE.image_info(path, atlas=True, regions=regions)

    def test_explicit_regions_allow_non_divisible_canvas(self):
        path = self.root / "odd-atlas.png"
        image = Image.new("RGBA", (1449, 1087))
        draw = ImageDraw.Draw(image)
        regions = []
        for index in range(8):
            x, y = (index % 4) * 362, (index // 4) * 543
            draw.rectangle((x + 100, y + 30, x + 260, y + 520), fill=(160, 100, 70, 254))
            regions.append([x, y, 362, 543])
        image.save(path)
        with self.assertRaisesRegex(ValueError, "divide"):
            PACKAGE.image_info(path, atlas=True)
        self.assertEqual(8, len(PACKAGE.image_info(path, atlas=True, regions=regions)["frames"]))

    def test_existing_runtime_edit_blocks_all_copies(self):
        pack = PACKAGE.PACKS[0]
        first = self.sprite("first.png")
        second = self.sprite("second.png")
        target = self.root / "assets/characters/xiaomian" / pack
        target.mkdir(parents=True)
        edited = target / "smile.png"
        edited.write_bytes(b"user-edited-content")
        copies = [(first, "idle.png"), (second, "smile.png")]
        manifest = {"assets": [{"file": name, "sha256": PACKAGE.digest(source)} for source, name in copies]}
        with patch.object(PACKAGE, "ROOT", self.root), patch.object(PACKAGE, "validate_selection", return_value=(manifest, copies)):
            with patch.object(sys, "argv", ["package", "--pack", pack, "--install"]):
                with self.assertRaisesRegex(ValueError, "Refusing to replace"):
                    PACKAGE.main()
        self.assertFalse((target / "idle.png").exists())
        self.assertEqual(b"user-edited-content", edited.read_bytes())

    def test_existing_manifest_edit_is_preserved(self):
        pack = PACKAGE.PACKS[0]
        source = self.sprite()
        target = self.root / "assets/characters/xiaomian" / pack
        target.mkdir(parents=True)
        manifest_path = target / "manifest.json"
        manifest_path.write_text('{"user_note":"keep"}', encoding="utf-8")
        manifest = {"assets": [{"file": "idle.png", "sha256": PACKAGE.digest(source)}]}
        with patch.object(PACKAGE, "ROOT", self.root), patch.object(PACKAGE, "validate_selection", return_value=(manifest, [(source, "idle.png")])):
            with patch.object(sys, "argv", ["package", "--pack", pack, "--install"]):
                with self.assertRaisesRegex(ValueError, "different runtime manifest"):
                    PACKAGE.main()
        self.assertFalse((target / "idle.png").exists())
        self.assertEqual('{"user_note":"keep"}', manifest_path.read_text(encoding="utf-8"))

    def test_source_change_after_validation_is_rejected(self):
        pack = PACKAGE.PACKS[0]
        source = self.sprite()
        manifest = {"assets": [{"file": "idle.png", "sha256": PACKAGE.digest(source)}]}
        source.write_bytes(b"changed after validation")
        with patch.object(PACKAGE, "ROOT", self.root), patch.object(PACKAGE, "validate_selection", return_value=(manifest, [(source, "idle.png")])):
            with patch.object(sys, "argv", ["package", "--pack", pack, "--install"]):
                with self.assertRaisesRegex(ValueError, "changed after validation"):
                    PACKAGE.main()
        self.assertFalse((self.root / "assets/characters/xiaomian" / pack).exists())


if __name__ == "__main__":
    unittest.main()
