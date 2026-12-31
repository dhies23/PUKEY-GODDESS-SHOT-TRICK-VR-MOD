"""Mount only in temporary test trees. Never write to an installed game."""
from pathlib import Path
import json
from tempfile import TemporaryDirectory
from unittest.mock import patch
import unittest
import fam_session as fam


class MountTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory(prefix="VR Fam ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.exe = self.root / "game/Binaries/Win64/Demo.exe"
        self.messages = []
        self.s = self.session()
        self.s.paks.mkdir(parents=True)
        self.s.source.mkdir()
        toc = self.s.paks / fam.GAME
        toc.write_bytes(b"test game")
        self.game_hash = fam.digest(toc)
        change = patch.object(fam, "GAME_HASH", self.game_hash)
        change.start()
        self.addCleanup(change.stop)
        hashes = {}
        for name in fam.FILES:
            path = self.s.source / name
            path.write_bytes(b"mock " + name.encode())
            hashes[name] = fam.digest(path)
        shell = self.s.source / fam.SHELL_PAK
        shell.write_bytes(b"mock empty shell pak")
        shell_hash = patch.object(fam, "SHELL_HASH", fam.digest(shell))
        shell_hash.start()
        self.addCleanup(shell_hash.stop)
        (self.s.source / "manifest.json").write_text(json.dumps(
            dict(game_utoc_sha256=self.game_hash, files=hashes)), encoding="utf-8")

    def session(self):
        return fam.FamSession(self.exe, self.root, self.messages.append)

    def test_read_only(self):
        self.assertEqual(set(self.s.check(27430232)), set(fam.FILES))
        self.assertFalse(self.s.mods.exists())
        self.assertTrue(self.s.mount())
        with self.assertRaises(ValueError):
            self.session().check(27430232)
        self.assertTrue(self.s.receipt.exists())
        self.assertTrue(all((self.s.mods / name).exists() for name in fam.FILES))
        self.assertTrue(self.s.close())

    def test_clean(self):
        self.assertTrue(self.s.mount())
        self.assertTrue(self.s.mount())
        for n in fam.FILES:
            self.assertEqual((self.s.mods/n).read_bytes(), (self.s.source/n).read_bytes())
        self.assertTrue(self.s.close())
        self.assertTrue(self.s.close())
        self.assertFalse(self.s.mods.exists())
        self.assertEqual(fam.digest(self.s.paks/fam.GAME), self.game_hash)

    def test_conflicts(self):
        self.s.mods.mkdir()
        for name in (*fam.FILES, *fam.MARKERS, "Fam3D_008_P.pak", "fam3d_004_p.utoc",
                     "PukeVR_Fam_076_P.pak", "PukeVR_Fam_076_P.ucas.partial"):
            path = self.s.mods / name
            path.write_bytes(b"keep")
            self.assertFalse(self.s.mount())
            self.assertEqual(path.read_bytes(), b"keep")
            path.unlink()
        unrelated = self.s.mods / "Other_P.pak"
        unrelated.write_bytes(b"keep")
        self.assertTrue(self.s.mount())
        self.s.close()
        self.assertEqual(unrelated.read_bytes(), b"keep")

    def test_old_manifest_cannot_publish(self):
        manifest = self.s.source / "manifest.json"
        data = json.loads(manifest.read_text(encoding="utf-8"))
        data["files"] = {name.replace(fam.TAG, "PukeVR_Fam_076_P"): sha
                         for name, sha in data["files"].items()}
        manifest.write_text(json.dumps(data), encoding="utf-8")
        self.assertFalse(self.s.mount())
        self.assertFalse(self.s.mods.exists())

    def test_aborted(self):
        self.assertTrue(self.s.mount())
        # Interrupted just before the final .pak became visible.
        name = fam.FILES[-1]
        (self.s.mods / name).rename(self.s.mods / (name + ".partial"))
        replacement = self.session()
        self.assertTrue(replacement.mount(), self.messages)
        self.assertTrue(replacement.close())
        self.assertEqual(list(self.s.mods.iterdir()), [])

    def test_preserve_edits(self):
        self.assertTrue(self.s.mount())
        path = self.s.mods / fam.FILES[-1]
        path.write_bytes(b"user edited after install")
        self.assertFalse(self.s.close())
        self.assertFalse(self.session().mount())
        self.assertEqual(path.read_bytes(), b"user edited after install")

    def test_substitute(self):
        self.assertTrue(self.s.mount())
        name = fam.FILES[-1]
        path = self.s.mods / name
        path.rename(self.s.mods / 'retained')
        path.write_bytes((self.s.source / name).read_bytes())
        self.assertFalse(self.session().mount())
        self.assertTrue(path.exists())

    def test_bad_archive_and_version(self):
        self.assertFalse(self.s.mount(27263398))
        disabled = self.s.source / 'disabled'
        disabled.touch()
        self.assertFalse(self.s.mount())
        disabled.unlink()
        (self.s.paks / fam.GAME).write_bytes(b"Different")
        self.assertFalse(self.s.mount())
        (self.s.paks / fam.GAME).write_bytes(b"test game")
        (self.s.source / fam.FILES[-1]).write_bytes(b"Different")
        self.assertFalse(self.s.mount())
        self.assertFalse(self.s.mods.exists())

    def test_fault(self):
        with patch("fam_session.shutil.copyfileobj",side_effect=OSError("disk full")):
            self.assertFalse(self.s.mount())
        self.assertFalse(self.s.mods.exists())
        with patch.object(Path,"rename",side_effect=PermissionError("access denied")):
            self.assertFalse(self.s.mount())
        self.assertFalse(self.s.mods.exists())

    def test_receipt(self):
        self.s.mods.mkdir()
        self.s.receipt.write_bytes(b'{"tag":null}')
        self.assertFalse(self.s.mount())
        self.assertEqual(self.s.receipt.read_bytes(), b'{"tag":null}')

    def test_explore_only_mounts_empty_shell_as_pak(self):
        fam.write_switches(self.root, True, False)
        self.assertTrue(self.s.mount())
        self.assertEqual((self.s.mods / fam.MATCH_FILE).read_bytes(),
                         (self.s.source / fam.SHELL_PAK).read_bytes())
        for name in fam.EXPLORE_FILES:
            self.assertEqual((self.s.mods / name).read_bytes(),
                             (self.s.source / name).read_bytes())
        self.assertEqual({p.name for p in self.s.mods.iterdir()},
                         set(fam.FILES) | {self.s.receipt.name})
        self.assertTrue(self.s.close())
        self.assertFalse(self.s.mods.exists())

    def test_match_only_mounts_movie_pak_only(self):
        fam.write_switches(self.root, False, True)
        self.assertTrue(self.s.mount())
        self.assertEqual({p.name for p in self.s.mods.iterdir()},
                         {fam.MATCH_FILE, self.s.receipt.name})
        self.assertEqual((self.s.mods / fam.MATCH_FILE).read_bytes(),
                         (self.s.source / fam.MATCH_FILE).read_bytes())
        self.assertTrue(self.s.close())
        self.assertFalse(self.s.mods.exists())

    def test_recover_prior_combination_before_mounting_new_one(self):
        fam.write_switches(self.root, True, True)
        self.assertTrue(self.s.mount())
        fam.write_switches(self.root, False, True)   # crash left all three behind
        replacement = self.session()
        self.assertTrue(replacement.mount(), self.messages)
        self.assertFalse(any((self.s.mods / name).exists() for name in fam.EXPLORE_FILES))
        self.assertEqual({p.name for p in self.s.mods.iterdir()},
                         {fam.MATCH_FILE, self.s.receipt.name})
        self.assertTrue(replacement.close())
        self.assertTrue(not self.s.mods.exists() or not any(self.s.mods.iterdir()))

    def test_disabled_setting_recovers_prior_explore_only_session(self):
        fam.write_switches(self.root, True, False)
        self.assertTrue(self.s.mount())
        fam.write_switches(self.root, False, False)
        replacement = self.session()
        self.assertFalse(replacement.mount())
        self.assertFalse(self.s.receipt.exists())
        self.assertFalse(any(self.s.mods.iterdir()))

    def test_shell_is_only_needed_for_explore_only(self):
        (self.s.source / fam.SHELL_PAK).unlink()
        fam.write_switches(self.root, True, False)
        self.assertFalse(self.s.mount())
        self.assertFalse(self.s.mods.exists())
        fam.write_switches(self.root, False, True)
        second = self.session()
        self.assertTrue(second.mount())
        self.assertTrue(second.close())
        self.assertFalse(self.s.mods.exists())

    def test_each_switch_verifies_only_its_own_resources(self):
        movie = self.s.source / fam.MATCH_FILE
        movie_bytes = movie.read_bytes()
        movie.unlink()
        fam.write_switches(self.root, True, False)
        explore = self.session()
        self.assertTrue(explore.mount(), self.messages)
        self.assertTrue(explore.close())
        movie.write_bytes(movie_bytes)
        (self.s.source / fam.EXPLORE_FILES[0]).write_bytes(b"changed exploration")
        fam.write_switches(self.root, False, True)
        match = self.session()
        self.assertTrue(match.mount(), self.messages)
        self.assertEqual((match.mods / fam.MATCH_FILE).read_bytes(), movie_bytes)
        self.assertTrue(match.close())


if __name__ == "__main__":
    unittest.main(verbosity=2)
