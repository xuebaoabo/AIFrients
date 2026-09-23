"""Offline recomposition tests use temporary candidates, never the running collector."""
import copy
import importlib.util
import json
from pathlib import Path
import unittest
from unittest import mock
import uuid

import test_import_expanded_expressions as fixtures


SPEC = importlib.util.spec_from_file_location(
    "expression_recomposer", Path(__file__).resolve().parents[1] / "recompose-expanded-expressions.py")
R = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(R)


class RecomposeTests(unittest.TestCase):
    def setUp(self):
        fixture = self.fixture = fixtures.ImportTests()
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        self.root, self.batch = fixture.root, fixture.batch
        for field, value in (("ROOT", self.root), ("CONFIG", self.root / "docs/comfyui-expressions-v2")):
            patcher = mock.patch.object(R.G, field, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        guard = mock.patch.object(R, "no_generator_process")
        self.guard = guard.start()
        self.addCleanup(guard.stop)
        profile = fixture.job_manifest["profile"]
        profile.update(crop=[0, 0, 512, 512], label="Test", clothing_description="test dress", review_note="test mask")
        self.profiles = {style: copy.deepcopy(profile) for style in R.G.STYLES}
        for style in R.G.STYLES:
            self.profiles[style]["appearance_id"] = style + "_v1"
        fixtures.write_json(R.G.CONFIG / "profiles.json", self.profiles)
        fixtures.write_json(R.G.CONFIG / "catalog.json", {name: {} for name in fixtures.IMPORTER.NAMES})
        fixture.job_manifest.update(url="http://127.0.0.1:8190", profile=self.profiles["cream_knit"])
        for asset, job in zip(fixture.assets, fixture.jobs):
            job["prompt_id"] = asset["prompt_id"] = str(uuid.uuid4())
            job.update(output_prefix=f"expressions_v2/cream_knit/fixture/{job['name']}", label=job["name"])
            fixtures.write_json(self.batch / "jobs" / f"{job['name']}.history.json", {
                "prompt": [0, job["prompt_id"], {}], "status": {"status_str": "success", "completed": True}})
        fixture.save_records()
        fixtures.write_json(self.batch / "status.json", {"collected": list(fixtures.IMPORTER.NAMES),
                                                       "submitted": [], "generation_failed": []})
        self.proposed = copy.deepcopy(self.profiles)
        for profile in self.proposed.values():
            profile["eye_polygons"].append([[10, 5], [20, 5], [20, 8], [10, 8]])
        self.proposed_path = self.root / "build/proposed-profiles.json"
        fixtures.write_json(self.proposed_path, self.proposed)

    def plan(self):
        return R.prepare_plan([self.batch], self.proposed_path, "brows-v2")

    def test_recompose_keeps_generation_evidence_and_only_updates_selected_style(self):
        plan, config, old, new = self.plan()
        before = R.snapshot_batch(self.batch)
        self.assertFalse((self.batch / "revisions").exists())
        R.apply_plan(plan, config, old, new, "brows-v2")
        backup = self.batch / "revisions/brows-v2"
        for name, data in before.items():
            self.assertEqual((backup / name).read_bytes(), data)
        current = R.G.read_json(config)
        self.assertEqual(current["cream_knit"], self.proposed["cream_knit"])
        self.assertEqual(current["winter"], self.profiles["winter"])
        self.assertEqual(current["christmas"], self.profiles["christmas"])
        self.assertFalse((self.batch / "visual-review.json").exists())
        self.assertTrue((self.batch / "expression-preview.png").exists())
        self.assertTrue((self.batch / "desktop-preview.png").exists())
        revised = R.G.read_json(self.batch / "jobs.json")
        original = json.loads(before["jobs.json"])
        for first, second in zip(original["jobs"], revised["jobs"]):
            for field in ("prompt_id", "seed", "workflow", "workflow_sha256", "status"):
                self.assertEqual(first[field], second[field])
            self.assertNotEqual(first["output_sha256"], second["output_sha256"])
        for name, data in before.items():
            if name.endswith((".history.json", ".api.json", "_generated.png")):
                self.assertEqual((self.batch / name).read_bytes(), data)
        self.fixture.assets = R.G.read_json(self.batch / "manifest.json")["assets"]
        fixtures.write_json(self.batch / "visual-review.json", {
            "schema_version": 1, "style": "cream_knit", "batch": "fixture", "status": "assistant_reviewed",
            "user_acceptance": "待用户验收", "manifest_sha256": R.G.sha(self.batch / "manifest.json"),
            "assets": [{"name": asset["name"], "sha256": asset["sha256"], "verdict": "pass"}
                       for asset in self.fixture.assets]})
        import_plan, _ = fixtures.IMPORTER.prepare_plan([self.batch])
        self.assertEqual(len(import_plan), 18)

    def test_pending_collector_state_is_rejected_before_backup(self):
        self.fixture.jobs[-1]["status"] = "submitted"
        self.fixture.save_records()
        with self.assertRaises(ValueError):
            self.plan()
        self.assertFalse((self.batch / "revisions").exists())

    def test_changed_source_profile_is_rejected(self):
        self.proposed["winter"]["source_sha256"] = "changed"
        fixtures.write_json(self.proposed_path, self.proposed)
        with self.assertRaises(ValueError):
            self.plan()

    def test_changed_batch_after_preflight_is_rejected(self):
        plan, config, old, new = self.plan()
        (self.batch / "status.json").write_text("{}", encoding="utf-8")
        with self.assertRaises(ValueError):
            R.apply_plan(plan, config, old, new, "brows-v2")
        self.assertFalse((self.batch / "revisions").exists())
        self.assertEqual(config.read_bytes(), old)

    def test_write_failure_restores_current_candidates_from_snapshot(self):
        plan, config, old, new = self.plan()
        before = R.snapshot_batch(self.batch)
        actual_write = R.atomic_write
        calls = 0
        def fail_once(path, data):
            nonlocal calls
            calls += 1
            if calls == 3:
                raise OSError("simulated write failure")
            actual_write(path, data)
        with mock.patch.object(R, "atomic_write", side_effect=fail_once):
            with self.assertRaises(OSError):
                R.apply_plan(plan, config, old, new, "brows-v2")
        self.assertEqual(R.snapshot_batch(self.batch), before)
        self.assertEqual(config.read_bytes(), old)
        self.assertTrue((self.batch / "revisions/brows-v2/revision.json").exists())

    def test_shared_operation_lock_rejects_concurrent_writer(self):
        with R.G.exclusive_operation():
            with self.assertRaises(RuntimeError):
                with R.G.exclusive_operation():
                    self.fail("A second writer acquired the operation lock")


class ProcessGuardTests(unittest.TestCase):
    def process(self, script, *, cwd=None, pid=91001, name="python.exe", prefix=("-B",)):
        process = mock.Mock()
        process.info = {"pid": pid, "name": name}
        process.cmdline.return_value = ["python.exe", *prefix, str(script), "collect", "--watch"]
        process.cwd.return_value = str(cwd or R.G.ROOT)
        return process

    def test_current_workspace_absolute_or_relative_script_is_blocked(self):
        for script in (R.G.ROOT / "scripts/generate-expanded-expressions.py",
                       Path("scripts/generate-expanded-expressions.py")):
            with self.subTest(script=script):
                with mock.patch.object(R.psutil, "process_iter", return_value=[self.process(script)]):
                    with self.assertRaises(ValueError):
                        R.no_generator_process()

    def test_other_workspace_parent_shell_self_and_code_string_are_ignored(self):
        others = [
            self.process(R.G.ROOT.parent / "other/scripts/generate-expanded-expressions.py"),
            self.process("scripts/generate-expanded-expressions.py", cwd=R.G.ROOT.parent / "other"),
            self.process("scripts/generate-expanded-expressions.py", name="powershell.exe"),
            self.process("scripts/generate-expanded-expressions.py", pid=R.os.getpid()),
            self.process("generate-expanded-expressions.py", prefix=("-c",)),
            self.process("other.py", prefix=("-B",))]
        with mock.patch.object(R.psutil, "process_iter", return_value=others):
            R.no_generator_process()

    def test_a_process_exiting_during_inspection_is_ignored(self):
        process = self.process("scripts/generate-expanded-expressions.py")
        process.cmdline.side_effect = R.psutil.NoSuchProcess(process.info["pid"])
        with mock.patch.object(R.psutil, "process_iter", return_value=[process]):
            R.no_generator_process()


if __name__ == "__main__":
    unittest.main()
