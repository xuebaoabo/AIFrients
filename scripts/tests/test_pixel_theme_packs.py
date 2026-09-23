from __future__ import annotations

import importlib.util
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location("pixel_theme_packs", Path(__file__).parents[1] / "pixel-theme-packs.py")
PACKS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACKS)


class PixelRollbackTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def package(self, name: str, changed=True):
        target, backup = self.root / "assets" / name, self.root / "before" / name
        target.mkdir(parents=True)
        backup.mkdir(parents=True)
        (backup / "idle.png").write_bytes(b"original pixels")
        data = {"assets": [{"file": "idle.png", "sha256": PACKS.digest(backup / "idle.png")}]}
        serialized = json.dumps(data)
        (backup / "manifest.json").write_text(serialized, encoding="utf-8")
        (target / "idle.png").write_bytes(b"new pixels" if changed else b"original pixels")
        (target / "manifest.json").write_text(serialized, encoding="utf-8")
        return ({"id": name}, target, backup)

    def test_failed_restore_does_not_prevent_other_packages(self):
        earlier, latest = self.package("earlier"), self.package("latest")
        original_replace = Path.replace

        def replace(path, target):
            if Path(target) == latest[1] / "idle.png":
                raise PermissionError("simulated locked file")
            return original_replace(path, target)

        with patch.object(Path, "replace", replace):
            errors = PACKS.rollback_changes([earlier, latest], self.root / "run")
        self.assertEqual(1, len(errors))
        self.assertIn("latest/idle.png", errors[0])
        self.assertEqual(b"original pixels", (earlier[1] / "idle.png").read_bytes())
        self.assertEqual(b"original pixels", (latest[2] / "idle.png").read_bytes())

    def test_unchanged_locked_files_are_not_rewritten(self):
        item = self.package("unchanged", changed=False)
        with patch.object(Path, "replace", side_effect=PermissionError("must not attempt replacement")) as replace:
            self.assertEqual([], PACKS.rollback_changes([item], self.root / "run"))
            replace.assert_not_called()

    def test_new_pack_rollback_preserves_unrelated_user_file(self):
        target = self.root / "assets/new_theme"
        target.mkdir(parents=True)
        owned = target / "idle.png"
        owned.write_bytes(b"installed pixels")
        user_file = target / "my-note.txt"
        user_file.write_text("keep", encoding="utf-8")
        pack = {"id": "new_theme", "assets": [{"file": "idle.png", "sha256": PACKS.digest(owned)}]}
        self.assertEqual([], PACKS.rollback_changes([(pack, target, None)], self.root / "run"))
        self.assertFalse(owned.exists())
        self.assertEqual("keep", user_file.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
