"""Local checks using original game media as temporary input, never a shipped archive."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

import pack


MOVIE = Path(r"B:\ vr mod nicode\_102_pak\PUKEY_GODDESS_SHOT_TRICK\Content\Bacchus\Movie")
BUILD = Path(__file__).resolve().parents[2] / "build"


class MoviePakTest(unittest.TestCase):
    def setUp(self):
        BUILD.mkdir(exist_ok=True)
        folder = tempfile.TemporaryDirectory(dir=BUILD)
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "stage with spaces"
        (self.root / "Fam").mkdir(parents=True)

    def test_invalid(self):
        with self.assertRaises(ValueError):
            pack.collect(self.root)
        for name in ["T_FAM_CHEERS_A_TYPEA_STILL.mp4", "T_FAM_OPENING.mp4", "T_FAM_BOW_A.mp4"]:
            with self.subTest(name=name):
                f = self.root / "Fam" / name
                f.write_bytes(b"not an MP4" if "BOW" in name else bytes(4) + b"ftypmp42")
                with self.assertRaises(ValueError):
                    pack.collect(self.root)
                f.unlink()

    @unittest.skipUnless(MOVIE.is_dir(), "needs extracted 1.0.2 game assets")
    def test_catalogue(self):
        self.assertEqual(pack.game_paths(), {
            p.relative_to(MOVIE).as_posix() for p in (MOVIE / "Fam").rglob("*.mp4")
        })

    @unittest.skipUnless(MOVIE.is_dir() and pack.DEFAULT_TOOL.is_file(), "needs UE 5.8 and game assets")
    def test_round_trip(self):
        output = self.root.parent / "PukeVR_Test_P.pak"
        for suffix in ["T_FAM_RESULT_A_TYPEB_02.mp4", "T_FAM_STANDBY_A_TYPEA_CLOSE.mp4",
                       "T_FAM_CHEERS_A_TYPEA_Still.mp4"]:
            name, = [p for p in pack.game_paths() if p.endswith(suffix)]
            destination = self.root / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(MOVIE / name, destination)
        subprocess.run([sys.executable, pack.__file__, self.root, output], check=True)
        self.assertTrue(output.is_file())


if __name__ == "__main__":
    unittest.main()
