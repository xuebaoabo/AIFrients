"""CPU-only installer checks. Temporary synthetic fixtures never enter real assets."""
from __future__ import annotations

from fractions import Fraction
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import uuid

import av
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts/install-xiaomian-sofa-life.py"
spec = importlib.util.spec_from_file_location("xiaomian_installer", SCRIPT)
installer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(installer)


def files_snapshot(folder):
    return {str(path.relative_to(folder)): installer.sha_file(path) for path in folder.rglob("*") if path.is_file()}


@unittest.skipUnless(sys.platform == "win32", "Windows publication permissions regression")
class PublicationPermissionChecks(unittest.TestCase):
    @staticmethod
    def acl(path):
        # Pass paths through the child environment, never interpolate them as
        # PowerShell code. Get-Acl is read-only and needs no elevation.
        powershell = Path(os.environ["SystemRoot"]) / "System32/WindowsPowerShell/v1.0/powershell.exe"
        command = (
            "$ErrorActionPreference = 'Stop'; "
            "$acl = Get-Acl -LiteralPath $env:AIFRIENDS_ACL_TEST_PATH; "
            "[pscustomobject]@{ "
            "dacl = $acl.GetSecurityDescriptorSddlForm([System.Security.AccessControl.AccessControlSections]::Access); "
            "inherited = @($acl.Access | Where-Object IsInherited).Count "
            "} | ConvertTo-Json -Compress"
        )
        # Windows PowerShell must discover its own 5.1 modules when the parent
        # test was launched from PowerShell 7. This changes only the child env.
        child_environment = {key: value for key, value in os.environ.items() if key.casefold() != "psmodulepath"}
        child_environment["AIFRIENDS_ACL_TEST_PATH"] = str(path)
        result = subprocess.run(
            [str(powershell), "-NoProfile", "-NonInteractive", "-Command", command],
            env=child_environment,
            capture_output=True, text=True, encoding="utf-8", errors="replace")
        if result.returncode:
            raise RuntimeError(f"Read-only ACL inspection failed: {result.stderr or result.stdout}")
        return json.loads(result.stdout)

    def test_private_staging_permissions_do_not_reach_published_files(self):
        # Ordinary mkdir inherits the public build parent's ACL. In contrast,
        # Python's Windows TemporaryDirectory deliberately has a private DACL.
        build = (ROOT / "build").resolve()
        public = build / ("asset-publication-acl-" + uuid.uuid4().hex)
        public.mkdir()
        try:
            control = public / "directly-created.bin"
            content = b"Synthetic permission fixture; never a character asset.\n"
            control.write_bytes(content)
            expected_acl = self.acl(control)
            self.assertGreater(expected_acl["inherited"], 0)
            with tempfile.TemporaryDirectory(prefix="private-staging-", dir=public) as temporary:
                staging = Path(temporary)
                source = staging / "source.bin"
                source.write_bytes(content)
                private_acl = self.acl(source)
                self.assertNotEqual(private_acl["dacl"], expected_acl["dacl"])

                legacy = public / "legacy-hard-link.bin"
                os.link(source, legacy)
                self.assertTrue(os.path.samefile(source, legacy))
                legacy_acl = self.acl(legacy)
                self.assertNotEqual(legacy_acl["dacl"], expected_acl["dacl"])
                self.assertEqual(legacy_acl["inherited"], 0)

                for operation in ("link", "replace"):
                    with self.subTest(publication=operation):
                        target = public / (operation + ".bin")
                        if operation == "replace":
                            target.write_bytes(b"Prior manifest bytes")
                        with installer.published_copy(source, target) as pending:
                            self.assertEqual(pending.parent, public)
                            self.assertFalse(os.path.samefile(source, pending))
                            self.assertEqual(pending.read_bytes(), content)
                            self.assertEqual(self.acl(pending), expected_acl)
                            if operation == "link":
                                os.link(pending, target)
                            else:
                                pending.replace(target)
                        self.assertEqual(target.read_bytes(), content)
                        self.assertEqual(self.acl(target), expected_acl)
                        self.assertFalse(pending.exists())
                        self.assertEqual(source.read_bytes(), content)
            self.assertEqual(list(public.glob(".asset-publish-*.tmp")), [])
        finally:
            # Remove only the exact isolated directory created by this test.
            assert public.resolve().parent == build and public.name.startswith("asset-publication-acl-")
            shutil.rmtree(public)


class InstallerChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix=".installer-xiaomian-test-", dir=ROOT / "output")
        cls.scratch = Path(cls.temporary.name).resolve()
        assert cls.scratch.is_relative_to((ROOT / "output").resolve())
        cls.original_dest = installer.DEST
        cls.image = cls.scratch / "source.png"
        Image.new("RGB", (1024, 576), "#334455").save(cls.image)
        cls.make_candidate("greet", with_audio=True)
        cls.make_candidate("greet_blue", with_audio=True)
        cls.make_candidate("stand_cream", with_audio=False)
        cls.make_candidate("sit_cream", with_audio=False)
        cls.make_candidate("leave_cream", with_audio=False)
        cls.original_reviews = {
            action: json.loads((cls.scratch / action / "qa/visual-review.json").read_text(encoding="utf-8"))
            for action in ("greet", "greet_blue", "stand_cream", "sit_cream", "leave_cream")}

    @classmethod
    def tearDownClass(cls):
        installer.select_scene("realistic_xiaomian_sofa_v3")
        installer.DEST = cls.original_dest
        # TemporaryDirectory only owns this exact generated output subtree.
        assert cls.scratch.is_relative_to((ROOT / "output").resolve())
        cls.temporary.cleanup()

    @classmethod
    def make_candidate(cls, action, with_audio):
        directory = cls.scratch / action
        (directory / "qa").mkdir(parents=True)
        video = directory / "sample.mp4"
        with av.open(str(video), "w") as output:
            stream = output.add_stream("libx264", rate=24)
            stream.width, stream.height, stream.pix_fmt = 1024, 576, "yuv420p"
            stream.options = {"preset": "ultrafast", "crf": "20", "bf": "0"}
            audio = output.add_stream("aac", rate=32000) if with_audio else None
            if audio:
                audio.layout = "stereo"
            pixels = np.zeros((576, 1024, 3), dtype=np.uint8)
            pixels[:] = [51, 68, 85]
            for index in range(24):
                frame = av.VideoFrame.from_ndarray(pixels, format="rgb24")
                frame.pts, frame.time_base = index, Fraction(1, 24)
                for packet in stream.encode(frame):
                    output.mux(packet)
            for packet in stream.encode():
                output.mux(packet)
            if audio:
                frame = av.AudioFrame.from_ndarray(np.zeros((2, 32000), dtype=np.float32), format="fltp", layout="stereo")
                frame.sample_rate, frame.pts, frame.time_base = 32000, 0, Fraction(1, 32000)
                for packet in audio.encode(frame):
                    output.mux(packet)
                for packet in audio.encode():
                    output.mux(packet)
        with av.open(str(video)) as source:
            next(source.decode(video=0)).to_image().save(directory / "qa/first-frame.png")
        start, end, _, _ = installer.ACTIONS[action]
        review = {"test_only": "Synthetic CPU fixture; not a reviewed character resource",
                  "scene_id": installer.SCENE, "action": action, "from": start, "to": end,
                  "video_sha256": installer.sha_file(video), "caption": "", "frames": 24,
                  "decision": "usable_native_av_preview" if action in ("greet", "greet_blue") else "usable_sofa_transition_candidate",
                  "input_image": {"source": str(cls.image), "sha256": installer.sha_file(cls.image)}}
        (directory / "qa/visual-review.json").write_bytes(installer.json_bytes(review))

    def setUp(self):
        installer.select_scene("realistic_xiaomian_sofa_v3")
        self.case = self.scratch / self.id().rsplit(".", 1)[-1]
        self.case.mkdir()
        installer.DEST = self.case / "assets/scenes" / installer.SCENE
        self.poster = self.scratch / "greet/qa/first-frame.png"
        for action, review in self.original_reviews.items():
            (self.scratch / action / "qa/visual-review.json").write_bytes(installer.json_bytes(review))

    def entry(self, action):
        return f"{action}={self.scratch / action / 'sample.mp4'}"

    def review(self, clip_action, **changes):
        current = {**self.original_reviews[clip_action], **changes}
        (self.scratch / clip_action / "qa/visual-review.json").write_bytes(installer.json_bytes(current))

    def reject(self, expression, actions=("greet",), poster=None):
        with self.assertRaisesRegex(ValueError, expression):
            installer.build_plan([self.entry(action) for action in actions], poster or self.poster)
        self.assertFalse(installer.DEST.exists())

    def test_default_cli_is_read_only(self):
        before = files_snapshot(self.original_dest)
        # Exercise the real argument parser/default in a fresh process, but use
        # the isolated destination. Real installed clips may legitimately differ
        # from this synthetic fixture and must never influence this test.
        bootstrap = (
            "import runpy,sys; from pathlib import Path; "
            "script,destination=sys.argv[1:3]; del sys.argv[1:3]; "
            "namespace=runpy.run_path(script); "
            "namespace['main'].__globals__['DEST']=Path(destination); namespace['main']()"
        )
        completed = subprocess.run([sys.executable, "-c", bootstrap, str(SCRIPT), str(installer.DEST),
                                    "--clip", self.entry("greet"), "--poster", str(self.poster)],
                                   capture_output=True, text=True, encoding="utf-8", check=True)
        result = json.loads(completed.stdout)
        self.assertFalse(result["installed"])
        self.assertEqual(result["checked_actions"], ["greet"])
        self.assertFalse(installer.DEST.exists())
        self.assertEqual(files_snapshot(self.original_dest), before)

    def test_silent_audio_track_has_measured_zero_levels(self):
        manifest, _, payload, _ = installer.build_plan([self.entry("greet")], self.poster)
        speech = json.loads(payload["clips/greet.speech.json"])
        self.assertEqual(speech["caption"], "")
        self.assertTrue(speech["levels"] and all(level == 0 for level in speech["levels"]))
        self.assertEqual(manifest["clips"][0]["audio_streams"], 1)
        self.assertEqual(manifest["user_acceptance"], "pending")
        self.assertFalse(installer.DEST.exists())

    def test_existing_realistic_profile_remains_the_default(self):
        self.assertEqual(installer.SCENE, "realistic_xiaomian_sofa_v3")
        self.assertEqual(installer.AVATAR_CROP, (560, 24, 816, 280))
        self.assertEqual(installer.SCENE_TITLE, "真人小棉·奶油针织（小样）")

    def test_cartoon_profile_has_separate_review_folder_and_avatar(self):
        installer.select_scene("cartoon_xiaomian_sofa_v1")
        self.assertEqual(installer.DEST, ROOT / "assets/scenes/cartoon_xiaomian_sofa_v1")
        installer.DEST = self.case / "assets/scenes/cartoon_xiaomian_sofa_v1"
        self.review("greet", scene_id=installer.SCENE)
        manifest, _, payload, _ = installer.build_plan([self.entry("greet")], self.poster)
        self.assertEqual(manifest["scene_id"], "cartoon_xiaomian_sofa_v1")
        self.assertEqual(manifest["title"], "卡通小棉·沙发生活（小样）")
        self.assertEqual(manifest["avatar_crop"], [528, 8, 816, 296])
        with Image.open(io.BytesIO(payload["avatar.png"])) as avatar:
            self.assertEqual(avatar.size, (288, 288))
        self.assertEqual(manifest["clips"][0]["caption"], "")
        self.assertEqual(manifest["clips"][0]["review"]["decision"], "usable_native_av_preview")
        self.assertFalse(installer.DEST.exists())

    def test_cartoon_profile_cannot_accept_realistic_review(self):
        installer.select_scene("cartoon_xiaomian_sofa_v1")
        installer.DEST = self.case / "assets/scenes/cartoon_xiaomian_sofa_v1"
        self.reject("Review has not accepted this scene/action/from/to")

    def test_scene_selection_is_a_closed_allowlist(self):
        prior = (installer.SCENE, installer.DEST, installer.AVATAR_CROP)
        for scene in ("../realistic_xiaomian_sofa_v3", "unreviewed_scene", "C:/outside"):
            with self.subTest(scene=scene), self.assertRaisesRegex(ValueError, "Unsupported sofa scene"):
                installer.select_scene(scene)
            self.assertEqual((installer.SCENE, installer.DEST, installer.AVATAR_CROP), prior)
        completed = subprocess.run([sys.executable, str(SCRIPT), "--scene", "../outside",
                                    "--clip", self.entry("greet"), "--poster", str(self.poster)],
                                   capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(completed.returncode, 2)
        self.assertIn("invalid choice", completed.stderr)
        self.assertFalse(installer.DEST.exists())

    def test_silent_video_has_no_fabricated_speech_file(self):
        manifest, _, payload, _ = installer.build_plan([self.entry("stand_cream")], self.poster)
        self.assertNotIn("clips/stand_cream.speech.json", payload)
        self.assertEqual(manifest["clips"][0]["audio_streams"], 0)
        self.assertEqual(manifest["poster_frame_source_action"], "stand_cream")
        self.assertFalse(installer.DEST.exists())

    def test_blue_greeting_uses_blue_state_and_same_interaction(self):
        self.review("greet_blue", caption="Blue greeting test line")
        manifest, _, payload, _ = installer.build_plan([self.entry("greet"), self.entry("greet_blue")], self.poster)
        blue = next(record for record in manifest["clips"] if record["action"] == "greet_blue")
        self.assertEqual((blue["from"], blue["to"]), ("seated_blue", "seated_blue"))
        self.assertEqual(blue["interaction"], "desktop.greet")
        self.assertEqual(blue["review"]["decision"], "usable_native_av_preview")
        self.assertEqual(blue["file"], "clips/greet_blue.mp4")
        speech = json.loads(payload["clips/greet_blue.speech.json"])
        self.assertEqual(speech["caption"], "Blue greeting test line")
        self.assertEqual(speech["video_sha256"], blue["sha256"])
        self.assertEqual(manifest["poster_frame_source_action"], "greet")
        self.assertFalse(installer.DEST.exists())

    def test_blue_greeting_cannot_establish_initial_poster(self):
        self.reject("Poster must exactly match", ("greet_blue",), self.scratch / "greet_blue/qa/first-frame.png")

    def test_blue_greeting_rejects_cream_pose_or_transition_decision(self):
        self.review("greet_blue", **{"from": "seated_cream"})
        self.reject("Review has not accepted this scene/action/from/to", ("greet_blue",))
        self.review("greet_blue", decision="usable_sofa_transition_candidate")
        self.reject("Review has not accepted this scene/action/from/to", ("greet_blue",))

    def test_wrong_hash_rejected(self):
        self.review("greet", video_sha256="0" * 64)
        self.reject("Review does not match exact video bytes")

    def test_wrong_scene_rejected(self):
        self.review("greet", scene_id="realistic_sofa_close_v2")
        self.reject("Review has not accepted this scene/action/from/to")

    def test_greeting_cannot_masquerade_as_a_transition(self):
        self.review("stand_cream", action="greet")
        self.reject("Review has not accepted this scene/action/from/to", ("stand_cream",))

    def test_wrong_state_rejected(self):
        self.review("greet", **{"from": "standing_cream"})
        self.reject("Review has not accepted this scene/action/from/to")

    def test_wrong_decision_rejected(self):
        self.review("greet", decision="usable_sofa_transition_candidate")
        self.reject("Review has not accepted this scene/action/from/to")

    def test_wrong_generation_image_hash_rejected(self):
        self.review("greet", input_image={"source": str(self.image), "sha256": "0" * 64})
        self.reject("Generation input image changed")

    def test_run_binds_both_reference_images_and_workflow(self):
        directory = self.scratch / "greet"
        workflow = directory / "workflow-reference.api.json"
        workflow.write_bytes(b"{}\n")
        run = {"run_id": "synthetic-test-only", "source_image": str(self.image),
               "source_image_sha256": installer.sha_file(self.image), "source_last_image": str(self.image),
               "last_image_sha256": installer.sha_file(self.image), "workflow_sha256": installer.sha_file(workflow),
               "video_sha256": installer.sha_file(directory / "sample.mp4")}
        run_path = directory / "run.json"
        try:
            run_path.write_bytes(installer.json_bytes(run))
            manifest, _, _, _ = installer.build_plan([self.entry("greet")], self.poster)
            source = manifest["clips"][0]["input_image"]
            self.assertEqual(source["last_frame"]["sha256"], run["last_image_sha256"])
            self.assertEqual(source["workflow_sha256"], run["workflow_sha256"])
            run["last_image_sha256"] = "0" * 64
            run_path.write_bytes(installer.json_bytes(run))
            self.reject("Final reference image changed")
        finally:
            run_path.unlink(missing_ok=True)
            workflow.unlink(missing_ok=True)

    def test_wrong_reviewed_frame_count_rejected(self):
        self.review("greet", frames=25)
        self.reject("Reviewed frame count differs")

    def test_wrong_reviewed_duration_rejected(self):
        self.review("greet", duration_seconds=2.0)
        self.reject("Reviewed duration differs")

    def test_silent_video_cannot_claim_spoken_words(self):
        self.review("stand_cream", caption="These words have no audio track.")
        self.reject("without audio cannot claim spoken captions", ("stand_cream",))

    def test_poster_must_match_actual_seated_first_frame(self):
        wrong = self.case / "wrong.png"
        Image.new("RGB", (1024, 576), "white").save(wrong)
        self.reject("Poster must exactly match", poster=wrong)

    def test_noninitial_action_cannot_establish_poster(self):
        self.reject("Poster must exactly match", ("sit_cream",))

    def test_duplicate_actions_rejected(self):
        self.reject("Use one known action", ("greet", "greet"))

    def test_installed_different_bytes_are_not_replaced(self):
        target = installer.DEST / "clips/greet.mp4"
        target.parent.mkdir(parents=True)
        target.write_bytes(b"existing different asset")
        with self.assertRaisesRegex(ValueError, "Refusing to replace installed video"):
            installer.build_plan([self.entry("greet")], self.poster)
        self.assertEqual(target.read_bytes(), b"existing different asset")

    def test_incremental_plan_preserves_existing_reviewed_clips(self):
        manifest, videos, payload, _ = installer.build_plan([self.entry("greet")], self.poster)
        # A fake existing installation lives only in this temporary test subtree;
        # the production install function is never invoked by these checks.
        for name, source in videos.items():
            target = installer.DEST / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
        for name, data in payload.items():
            target = installer.DEST / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        (installer.DEST / "manifest.json").write_bytes(installer.json_bytes(manifest))
        before = files_snapshot(installer.DEST)
        for addition in ("leave_cream", "greet_blue"):
            with self.subTest(addition=addition):
                extended, _, new_payload, _ = installer.build_plan([self.entry(addition)], self.poster)
                self.assertEqual([record["action"] for record in extended["clips"]], ["greet", addition])
                self.assertEqual(extended["clips"][0], manifest["clips"][0])
                self.assertIn("stand_cream", extended["missing_clips"])
                self.assertNotIn("clips/leave_cream.speech.json", new_payload)
                self.assertEqual(files_snapshot(installer.DEST), before)


if __name__ == "__main__":
    unittest.main(verbosity=2)
