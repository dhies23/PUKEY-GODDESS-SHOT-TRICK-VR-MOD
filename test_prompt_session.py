"""Offline tests for the independent temporary prompt-font package.

Every test builds its own temporary game tree.  Nothing here opens the installed
game, runs a packaged executable, or creates a real prompt package.
"""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import unittest

import fam_session as fam

ORIGINAL_GAME_HASH = fam.GAME_HASH


class PromptSessionTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory(prefix="VR Prompts ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.exe = self.root / "game/Binaries/Win64/Demo.exe"
        self.messages = []
        self.session_obj = self.session()
        self.session_obj.paks.mkdir(parents=True)
        self.game_utoc = self.session_obj.paks / fam.GAME
        self.game_utoc.write_bytes(b"original game utoc")
        self.game_hash = fam.digest(self.game_utoc)
        game_hash = patch.object(fam, "GAME_HASH", self.game_hash)
        game_hash.start()
        self.addCleanup(game_hash.stop)

        self.session_obj.source.mkdir()
        hashes = {}
        for name in fam.PromptSession.files:
            path = self.session_obj.source / name
            path.write_bytes(b"mock prompt font pak " + name.encode())
            hashes[name] = fam.digest(path)
        self.manifest = {"game_utoc_sha256": self.game_hash, "files": hashes}
        self.write_manifest()

    def session(self):
        return fam.PromptSession(self.exe, self.root, self.messages.append)

    def write_manifest(self):
        (self.session_obj.source / "manifest.json").write_text(
            json.dumps(self.manifest), encoding="utf-8")

    def test_prompt_session_contract(self):
        self.assertTrue(issubclass(fam.PromptSession, fam.FamSession))
        self.assertEqual(fam.PromptSession.tag, "PukeVR_Prompts_0755_P")
        self.assertEqual(fam.PromptSession.folder, "prompts")
        self.assertEqual(fam.PromptSession.title, "手柄按键")
        self.assertEqual(fam.PromptSession.files, ("PukeVR_Prompts_0755_P.pak",))
        self.assertEqual(ORIGINAL_GAME_HASH,
                         "6a4290fe24af158daa1630ae76bb4a34b855ae01df088b4e911c7aec40ba89e0")
        self.assertIsNot(fam.PromptSession, fam.TableSession)

    def test_read_only_check_mount_close_and_idempotence(self):
        self.assertEqual(set(self.session_obj.check(27430232)),
                         set(fam.PromptSession.files))
        self.assertFalse(self.session_obj.mods.exists())
        self.assertTrue(self.session_obj.mount(27430232), self.messages)
        self.assertTrue(self.session_obj.mount(27430232))
        self.assertEqual({path.name for path in self.session_obj.mods.iterdir()},
                         {fam.PromptSession.files[0], self.session_obj.receipt.name})
        for name in fam.PromptSession.files:
            self.assertEqual(
                (self.session_obj.mods / name).read_bytes(),
                (self.session_obj.source / name).read_bytes())
        self.assertTrue(self.session_obj.close())
        self.assertTrue(self.session_obj.close())
        self.assertFalse(self.session_obj.mods.exists())
        self.assertEqual(self.game_utoc.read_bytes(), b"original game utoc")

    def test_version_and_game_hash_are_required(self):
        self.assertFalse(self.session_obj.mount(27263398), self.messages)
        self.assertFalse(self.session_obj.mods.exists())

        self.game_utoc.write_bytes(b"different game build")
        replacement = self.session()
        self.assertFalse(replacement.mount(27430232), self.messages)
        self.assertFalse(replacement.mods.exists())

    def test_manifest_is_bound_to_tag_game_hash_and_exact_file(self):
        wrong_game = dict(self.manifest, game_utoc_sha256="0" * 64)
        (self.session_obj.source / "manifest.json").write_text(
            json.dumps(wrong_game), encoding="utf-8")
        self.assertFalse(self.session().mount(), self.messages)

        old_tag = dict(self.manifest)
        old_tag["files"] = {
            name.replace(fam.PromptSession.tag, "PukeVR_Prompts_086_P"): digest
            for name, digest in self.manifest["files"].items()
        }
        (self.session_obj.source / "manifest.json").write_text(
            json.dumps(old_tag), encoding="utf-8")
        self.assertFalse(self.session().mount(), self.messages)

        extra = dict(self.manifest)
        extra["files"] = dict(self.manifest["files"])
        extra["files"]["extra.pak"] = "0" * 64
        (self.session_obj.source / "manifest.json").write_text(
            json.dumps(extra), encoding="utf-8")
        self.assertFalse(self.session().mount(), self.messages)
        self.assertFalse(self.session_obj.mods.exists())

        self.write_manifest()
        (self.session_obj.source / fam.PromptSession.files[0]).write_bytes(
            b"tampered source")
        self.assertFalse(self.session().mount(), self.messages)
        self.assertFalse(self.session_obj.mods.exists())

    def test_independent_of_character_and_table_switches(self):
        (self.root / "fam").mkdir()
        (self.root / "fam" / "disabled").touch()
        fam.write_switches(self.root, False, False)
        (self.root / "frame.ini").write_text(
            "[table]\nEnabled=0\n", encoding="utf-8")
        self.assertTrue(self.session_obj.mount(27430232), self.messages)
        self.assertTrue((self.session_obj.mods / fam.PromptSession.files[0]).is_file())
        self.assertTrue(self.session_obj.close())
        self.assertFalse(self.session_obj.mods.exists())

    def test_disabled_rejects_mount_and_recovers_previous_session(self):
        self.assertTrue(self.session_obj.mount(27430232), self.messages)
        (self.session_obj.source / "disabled").touch()
        replacement = self.session()
        self.assertFalse(replacement.mount(27430232), self.messages)
        self.assertFalse((self.session_obj.mods / fam.PromptSession.files[0]).exists())
        self.assertFalse(replacement.receipt.exists())
        self.assertTrue(replacement.check(27430232, compatibility_only=True))
        self.assertFalse(any(self.session_obj.mods.iterdir()))

    def test_enabled_false_recovers_without_mounting(self):
        self.assertTrue(self.session_obj.mount(27430232), self.messages)
        replacement = self.session()
        self.assertFalse(replacement.mount(enabled=False), self.messages)
        self.assertFalse(replacement.receipt.exists())
        self.assertFalse(any(self.session_obj.mods.iterdir()))

    def test_prior_crash_and_partial_are_recovered(self):
        self.assertTrue(self.session_obj.mount(27430232), self.messages)
        target = self.session_obj.mods / fam.PromptSession.files[0]
        target.rename(target.with_name(target.name + ".partial"))

        replacement = self.session()
        self.assertTrue(replacement.mount(27430232), self.messages)
        self.assertTrue((replacement.mods / fam.PromptSession.files[0]).is_file())
        self.assertFalse(any(path.name.endswith(".partial")
                             for path in replacement.mods.iterdir()))
        self.assertTrue(replacement.close())
        self.assertFalse(any(self.session_obj.mods.iterdir()))

    def test_external_edit_and_inode_substitution_are_preserved(self):
        self.assertTrue(self.session_obj.mount(27430232), self.messages)
        target = self.session_obj.mods / fam.PromptSession.files[0]
        target.write_bytes(b"external edit")
        self.assertFalse(self.session_obj.close())
        self.assertEqual(target.read_bytes(), b"external edit")
        self.assertTrue(self.session_obj.receipt.exists())
        self.assertFalse(self.session().mount(27430232), self.messages)
        self.assertEqual(target.read_bytes(), b"external edit")

        target.unlink()
        replacement = self.session()
        self.assertTrue(replacement.mount(27430232), self.messages)
        target = replacement.mods / fam.PromptSession.files[0]
        retained = replacement.mods / "retained-original"
        target.rename(retained)
        target.write_bytes((replacement.source / fam.PromptSession.files[0]).read_bytes())
        self.assertFalse(self.session().mount(27430232), self.messages)
        self.assertTrue(retained.exists())
        self.assertTrue(target.exists())
        self.assertEqual(target.read_bytes(),
                         (replacement.source / fam.PromptSession.files[0]).read_bytes())

    def test_same_prefix_conflict_and_unrelated_pack(self):
        self.session_obj.mods.mkdir()
        conflict = self.session_obj.mods / "PukeVR_Prompts_085_P.pak"
        conflict.write_bytes(b"keep old pack")
        self.assertFalse(self.session_obj.mount(27430232), self.messages)
        self.assertEqual(conflict.read_bytes(), b"keep old pack")
        conflict.unlink()
        unrelated = self.session_obj.mods / "Other_P.pak"
        unrelated.write_bytes(b"keep unrelated")
        self.assertTrue(self.session_obj.mount(27430232), self.messages)
        self.assertTrue(self.session_obj.close())
        self.assertEqual(unrelated.read_bytes(), b"keep unrelated")

    def test_bad_receipt_is_not_claimed(self):
        self.session_obj.mods.mkdir()
        self.session_obj.receipt.write_bytes(b'{"tag":null}')
        self.assertFalse(self.session_obj.mount(27430232), self.messages)
        self.assertEqual(self.session_obj.receipt.read_bytes(), b'{"tag":null}')

    def test_copy_and_publish_faults_leave_no_partial(self):
        with patch("fam_session.shutil.copyfileobj",
                   side_effect=OSError("disk full")):
            self.assertFalse(self.session().mount(27430232), self.messages)
        self.assertFalse(self.session_obj.mods.exists())

        with patch.object(Path, "rename",
                          side_effect=PermissionError("access denied")):
            self.assertFalse(self.session().mount(27430232), self.messages)
        self.assertFalse(self.session_obj.mods.exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
