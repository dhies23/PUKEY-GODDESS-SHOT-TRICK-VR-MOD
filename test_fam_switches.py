"""Offline tests for independent 3D switches, vr_settings.ini and --check-paths."""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch
import unittest

import fam_session as fam
import vr_boot as boot


def win_get(section, key, default, path):
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    f = k.GetPrivateProfileIntW
    f.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.INT, wintypes.LPCWSTR]
    f.restype = wintypes.UINT
    return int(f(section, key, default, path))


def win_put(section, key, value, path):
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    f = k.WritePrivateProfileStringW
    f.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.LPCWSTR]
    f.restype = wintypes.BOOL
    if not f(section, key, value, path):
        raise OSError("WritePrivateProfileStringW failed")


class SettingsTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory(prefix="VR Fam Settings ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root / "fam").mkdir()
        self.ini = self.root / "vr_settings.ini"

    def test_missing_keys_follow_legacy_marker(self):
        marker = self.root / "fam" / "disabled"
        marker.touch()
        self.assertEqual(fam.read_switches(self.root), (False, False))
        marker.unlink()
        self.assertEqual(fam.read_switches(self.root), (True, True))

    def test_each_missing_key_falls_back_independently(self):
        win_put("VR", "Explore3D", "0", str(self.ini))
        marker = self.root / "fam" / "disabled"
        marker.touch()
        self.assertEqual(fam.read_switches(self.root), (False, False))
        marker.unlink()   # Match3D is still missing -> legacy enabled
        self.assertEqual(fam.read_switches(self.root), (False, True))
        win_put("VR", "Match3D", "1", str(self.ini))
        marker.touch()    # explicit keys win over the legacy marker
        self.assertEqual(fam.read_switches(self.root), (False, True))

    def test_write_uses_win_api_and_preserves_other_fields(self):
        self.ini.write_bytes(
            b"; top comment\r\n[Other]\r\nKeep = hello\r\nNumber=7\r\n"
            b"[VR]\r\nExtra=42\r\n")
        self.assertEqual(fam.read_switches(self.root), (True, True))
        fam.write_switches(self.root, False, True)
        self.assertEqual(fam.read_switches(self.root), (False, True))
        self.assertEqual(win_get("Other", "Number", 0, str(self.ini)), 7)
        self.assertEqual(win_get("VR", "Extra", 0, str(self.ini)), 42)
        self.assertEqual(win_get("VR", "Explore3D", 9, str(self.ini)), 0)
        self.assertEqual(win_get("VR", "Match3D", 9, str(self.ini)), 1)
        text = self.ini.read_text(encoding="utf-8")
        for expected in ("[Other]", "Keep = hello", "Number=7", "Extra=42", "; top comment"):
            self.assertIn(expected, text)
        fam.write_switches(self.root, True, True)
        self.assertEqual(win_get("VR", "Explore3D", 9, str(self.ini)), 1)
        self.assertEqual(win_get("VR", "Match3D", 9, str(self.ini)), 1)
        self.assertEqual(win_get("Other", "Number", 0, str(self.ini)), 7)

    def test_write_creates_file_and_overrides_marker(self):
        marker = self.root / "fam" / "disabled"
        marker.touch()
        fam.write_switches(self.root, True, False)
        self.assertTrue(self.ini.is_file())
        self.assertEqual(fam.read_switches(self.root), (True, False))
        self.assertTrue(marker.exists())   # the legacy marker is not edited
        self.assertIn("[VR]", self.ini.read_text(encoding="utf-8"))
        fam.write_switches(self.root, False, False)
        self.assertEqual(fam.read_switches(self.root), (False, False))

    def test_settings_path_must_be_regular_file(self):
        self.ini.mkdir()
        with self.assertRaises(ValueError):
            fam.read_switches(self.root)
        with self.assertRaises(ValueError):
            fam.write_switches(self.root, True, False)


class CombinationTests(unittest.TestCase):
    def make_tree(self):
        temp = TemporaryDirectory(prefix="VR Fam Combo ")
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        exe = root / "game/Binaries/Win64/Demo.exe"
        log = []
        session = fam.FamSession(exe, root, log.append)
        session.paks.mkdir(parents=True)
        session.source.mkdir()
        toc = session.paks / fam.GAME
        toc.write_bytes(b"test game")
        game_hash = fam.digest(toc)
        hashes = {}
        for name in fam.FILES:
            path = session.source / name
            path.write_bytes(b"mock movie " if name == fam.MATCH_FILE else b"mock " + name.encode())
            hashes[name] = fam.digest(path)
        shell = session.source / fam.SHELL_PAK
        shell.write_bytes(b"mock empty shell pak")
        shell_hash = fam.digest(shell)
        (session.source / "manifest.json").write_text(json.dumps(
            dict(game_utoc_sha256=game_hash, files=hashes)), encoding="utf-8")
        return root, session, game_hash, shell_hash, log

    def test_four_combinations_in_separate_temp_trees(self):
        expected = {
            (False, False): set(),
            (True, False): set(fam.FILES),
            (False, True): {fam.MATCH_FILE},
            (True, True): set(fam.FILES),
        }
        for explore, match in [(False, False), (True, False), (False, True), (True, True)]:
            with self.subTest(explore=explore, match=match):
                root, session, game_hash, shell_hash, log = self.make_tree()
                with patch.object(fam, "GAME_HASH", game_hash), \
                        patch.object(fam, "SHELL_HASH", shell_hash):
                    fam.write_switches(root, explore, match)
                    self.assertEqual(fam.read_switches(root), (explore, match))
                    mounted = session.mount()
                    if not (explore or match):
                        self.assertFalse(mounted, log)
                        self.assertFalse(session.mods.exists())
                        continue
                    self.assertTrue(mounted, log)
                    names = {p.name for p in session.mods.iterdir()} - {session.receipt.name}
                    self.assertEqual(names, expected[(explore, match)])
                    self.assertFalse(any(p.suffix == ".partial" for p in session.mods.iterdir()))
                    pak = session.mods / fam.MATCH_FILE
                    source = session.source / (fam.SHELL_PAK if explore and not match else fam.MATCH_FILE)
                    self.assertEqual(pak.read_bytes(), source.read_bytes())
                    if not explore:
                        for name in fam.EXPLORE_FILES:
                            self.assertFalse((session.mods / name).exists())
                    self.assertTrue(session.close())
                    self.assertFalse(session.mods.exists())

    def test_legacy_marker_without_keys_still_controls_both(self):
        root, session, game_hash, shell_hash, log = self.make_tree()
        marker = root / "fam" / "disabled"
        marker.touch()
        with patch.object(fam, "GAME_HASH", game_hash), \
                patch.object(fam, "SHELL_HASH", shell_hash):
            self.assertFalse(session.mount(), log)
            self.assertFalse(session.mods.exists())
            marker.unlink()
            self.assertTrue(session.mount(), log)
            self.assertEqual({p.name for p in session.mods.iterdir()} - {session.receipt.name},
                             set(fam.FILES))
            self.assertEqual((session.mods / fam.MATCH_FILE).read_bytes(),
                             (session.source / fam.MATCH_FILE).read_bytes())
            self.assertTrue(session.close())


class CheckPathsTests(unittest.TestCase):
    def test_old_fields_and_new_switches_are_reported_read_only(self):
        with TemporaryDirectory(prefix="VR Fam Paths ") as directory:
            root = Path(directory)
            exe_dir = root / "game/Binaries/Win64"
            exe_dir.mkdir(parents=True)
            (exe_dir / boot.EXE_NAME).write_bytes(b"MZ")
            paks = root / "game/Content/Paks"
            paks.mkdir(parents=True)
            toc = paks / fam.GAME
            toc.write_bytes(b"test game utoc")
            game_hash = fam.digest(toc)
            source = root / "fam"
            source.mkdir()
            hashes = {}
            for name in fam.FILES:
                path = source / name
                path.write_bytes(b"pack " + name.encode())
                hashes[name] = fam.digest(path)
            (source / "manifest.json").write_text(json.dumps(
                dict(game_utoc_sha256=game_hash, files=hashes)), encoding="utf-8")
            marker = source / "disabled"
            marker.touch()
            with patch.object(fam, "GAME_HASH", game_hash), \
                    patch.object(boot, "ROOT", str(root)), \
                    patch.object(boot, "SELF", str(root)), \
                    patch.object(boot, "OUT", str(root / "out")), \
                    patch.object(boot, "B", str(root / "build")), \
                    patch.object(boot, "detect_build", return_value=SimpleNamespace(steam=27430232)), \
                    patch.object(sys, "argv", ["vr_boot.py", "--check-paths"]), \
                    patch.dict(os.environ, {"PUKEVR_GAME_DIR": str(root / "game")}):
                self.assertEqual(boot._main(), 0)
                info = json.loads((root / "path_check.json").read_text(encoding="utf-8"))
                self.assertEqual(info["steam_build"], 27430232)
                self.assertEqual(info["build"], str(root / "build"))
                self.assertEqual(info["fam_enabled"], False)
                self.assertEqual(info["explore3d_enabled"], False)
                self.assertEqual(info["match3d_enabled"], False)
                self.assertEqual(info["fam_compatible"], True)

                marker.unlink()   # no keys -> old enabled behavior
                self.assertEqual(boot._main(), 0)
                info = json.loads((root / "path_check.json").read_text(encoding="utf-8"))
                self.assertEqual((info["explore3d_enabled"], info["match3d_enabled"],
                                  info["fam_enabled"]), (True, True, True))

                marker.touch()    # explicit keys override the old marker
                fam.write_switches(root, True, False)
                self.assertEqual(boot._main(), 0)
                info = json.loads((root / "path_check.json").read_text(encoding="utf-8"))
                self.assertEqual((info["explore3d_enabled"], info["match3d_enabled"],
                                  info["fam_enabled"]), (True, False, True))
                self.assertTrue(info["fam_compatible"])
                self.assertNotIn("fam_reason", info)
                # Check-paths never writes resources or changes their hashes.
                fam.verified_pack(source)


class LauncherWidgetTests(unittest.TestCase):
    def test_two_checkboxes_write_both_switches(self):
        import tkinter as tk
        with TemporaryDirectory(prefix="VR Fam GUI ") as directory:
            root = Path(directory)
            (root / "fam").mkdir()
            marker = root / "fam" / "disabled"
            marker.touch()
            tkroot = tk.Tk()
            tkroot.withdraw()
            self.addCleanup(tkroot.destroy)
            messages = []
            group = boot.fam_switches(tkroot, root, messages.append)
            try:
                self.assertEqual(len(group.boxes), 2)
                texts = [str(box.cget("text")) for box in group.boxes]
                self.assertIn("探索", texts[0])
                self.assertIn("摸头", texts[0])
                self.assertIn("击掌", texts[0])
                self.assertIn("对局", texts[1])
                self.assertEqual(fam.read_switches(root), (False, False))
                group.boxes[0].invoke()
                self.assertEqual(fam.read_switches(root), (True, False))
                group.boxes[1].invoke()
                self.assertEqual(fam.read_switches(root), (True, True))
                group.boxes[0].invoke()
                self.assertEqual(fam.read_switches(root), (False, True))
                self.assertTrue(any("下次启动游戏生效" in message for message in messages))
                group.set_enabled(False)
                self.assertTrue(all("disabled" in box.state() for box in group.boxes))
                group.set_enabled(True)
                self.assertTrue(all("disabled" not in box.state() for box in group.boxes))
            finally:
                group.destroy()

    def test_legacy_single_switch_still_toggles_marker(self):
        import tkinter as tk
        with TemporaryDirectory(prefix="VR Fam Old GUI ") as directory:
            root = Path(directory)
            (root / "fam").mkdir()
            marker = root / "fam" / "disabled"
            tkroot = tk.Tk()
            tkroot.withdraw()
            self.addCleanup(tkroot.destroy)
            box = boot.fam_switch(tkroot, root, lambda message: None)
            try:
                self.assertFalse(marker.exists())
                box.invoke()
                self.assertTrue(marker.exists())
                box.invoke()
                self.assertFalse(marker.exists())
            finally:
                box.destroy()


if __name__ == "__main__":
    unittest.main(verbosity=2)
