"""Offline lifecycle tests for the prompt-font session and launcher wiring.

All game/package paths are temporary fixtures.  These tests never package, build,
launch the game, or inspect the player's real installation.
"""
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch
import unittest

import fam_session as fam
import frame_runtime
import vr_boot as boot


class FakeProcess:
    def __init__(self, poll_result=1):
        self.pid = 4242
        self.poll_result = poll_result

    def poll(self):
        return self.poll_result

    def wait(self, timeout=None):
        return self.poll_result

    def terminate(self):
        self.poll_result = 1


class FakeEventHandle:
    def __init__(self, name):
        self.name = name
        self.closed = False
        self.close_calls = 0

    def Close(self):
        self.close_calls += 1
        self.closed = True


class PromptLifecycleTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory(prefix="VR Prompt Lifecycle ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        for name in ("out", "log", "build", "fam"):
            (self.root / name).mkdir()
        (self.root / "fam" / "disabled").touch()
        (self.root / "frame.ini").write_text(
            "[table]\nEnabled=0\n", encoding="utf-8")
        self.exe = self.root / "game/Binaries/Win64/Demo.exe"
        self.exe.parent.mkdir(parents=True)
        self.exe.write_bytes(b"MZ")
        self.paks = self.root / "game/Content/Paks"
        self.paks.mkdir(parents=True)
        self.game_utoc = self.paks / fam.GAME
        self.game_utoc.write_bytes(b"original game utoc")
        self.game_hash = fam.digest(self.game_utoc)
        change = patch.object(fam, "GAME_HASH", self.game_hash)
        change.start()
        self.addCleanup(change.stop)

        self.prompt_source = self.root / "prompts"
        self.prompt_source.mkdir()
        hashes = {}
        for name in fam.PromptSession.files:
            path = self.prompt_source / name
            path.write_bytes(b"mock prompt font pak")
            hashes[name] = fam.digest(path)
        (self.prompt_source / "manifest.json").write_text(
            json.dumps(dict(game_utoc_sha256=self.game_hash, files=hashes)),
            encoding="utf-8")
        self.mods = self.paks / "~mods"
        self.prompt_pak = self.mods / fam.PromptSession.files[0]
        self.prompt_receipt = self.mods / (fam.PromptSession.tag + ".session.json")

    def launch(self, *, mode="sbs", steam=27430232, table_enabled=False):
        (self.root / "frame.ini").write_text(
            "[table]\nEnabled=%d\n" % (1 if table_enabled else 0),
            encoding="utf-8")
        calls = []
        session_events = {}
        pre = FakeProcess(poll_result=None)
        frame_input = FakeProcess(poll_result=1)
        game_process = FakeProcess(poll_result=0)

        def popen(argv, **kwargs):
            argv = list(argv)
            env = kwargs.get("env")
            env = dict(env) if env is not None else None
            calls.append((argv, env))
            if argv[0] == str(self.exe):
                session_events["game_launched"] = True
                session_events["mounted_at_launch"] = self.prompt_pak.is_file()
                session_events["game_env"] = env
                pre.poll_result = 1          # let _launch_once return immediately
                return game_process
            session_events["presenter_env"] = env
            return pre

        boot_obj = boot.Boot(mode=mode, panel=True, say=lambda message: None)

        def detect_build(_path):
            self.assertEqual(mode, "sbs")
            return SimpleNamespace(steam=steam)

        with patch.multiple(
                boot, ROOT=str(self.root), SELF=str(self.root),
                OUT=str(self.root / "out"), TIMELINE=str(self.root / "out/timeline"),
                LEVEL_FILE=str(self.root / "no-level"), PAD_FLAG=str(self.root / "pad_on"),
                PRESENT=str(self.root / "presenter.exe"),
                PANEL_PRESENT=str(self.root / "missing-panel.exe"),
                B=str(self.root / "build"), EXE="", GAME_DIR="",
                MODE_FILE=str(self.root / "out/vr_mode.txt")), \
                patch.object(boot, "discover_game", return_value=self.exe), \
                patch.object(boot, "detect_build", side_effect=detect_build), \
                patch.object(boot.subprocess, "Popen", side_effect=popen), \
                patch.object(frame_runtime, "start_frame", return_value=frame_input), \
                patch.object(boot.Boot, "promote_builds", return_value=None), \
                patch.object(boot.Boot, "write_flags", return_value=None), \
                patch.object(boot.Boot, "start_pad", return_value=None), \
                patch.object(boot.Boot, "stop_pad", return_value=None), \
                patch.object(boot.Boot, "clean_flags", return_value=None), \
                patch.object(boot.Boot, "game_pids", return_value=[]):
            try:
                boot_obj._launch_once()
            finally:
                boot_obj._close_session()

        session_events["presenter_calls"] = len(calls) - 1
        session_events["mods_after_cleanup"] = self.mods.exists()
        session_events["mods_empty_after_cleanup"] = (
            not self.mods.exists() or not any(self.mods.iterdir()))
        session_events["prompt_after_cleanup"] = self.prompt_pak.exists()
        session_events["receipt_after_cleanup"] = self.prompt_receipt.exists()
        session_events["boot"] = boot_obj
        return session_events

    def launch_with_window(self, *, pid=42028, event_factory=None,
                           prompt_disabled=False, boot_obj=None):
        """Drive the real launcher through window ownership and injection."""
        if prompt_disabled:
            (self.prompt_source / "disabled").touch()
        messages = []
        trace = {
            "created": [], "order": [], "injected": [], "handles": [],
            "game_env": None, "mounted_at_launch": False,
        }
        state = {"launched": False, "pid_calls": 0}
        pre = FakeProcess(poll_result=None)
        frame_input = FakeProcess(poll_result=1)
        game_process = FakeProcess(poll_result=0)
        boot_obj = boot_obj or boot.Boot(
            mode="sbs", panel=True, say=messages.append)
        boot_obj._say = messages.append

        def popen(argv, **kwargs):
            env = kwargs.get("env")
            env = dict(env) if env is not None else None
            if argv[0] == str(self.exe):
                state["launched"] = True
                trace["mounted_at_launch"] = self.prompt_pak.is_file()
                trace["game_env"] = env
                return game_process
            return pre

        def create_event(attributes, manual_reset, initial_state, name):
            if event_factory:
                handle = event_factory(
                    attributes, manual_reset, initial_state, name)
            else:
                handle = FakeEventHandle(name)
            trace["created"].append(
                (attributes, manual_reset, initial_state, name))
            if handle is not None:
                trace["handles"].append(handle)
            trace["order"].append(("event", name))
            return handle

        def inject(dll):
            name = Path(dll).name
            trace["injected"].append(name)
            trace["order"].append(("inject", name))
            trace["closed_at_inject"] = [
                handle.closed for handle in trace["handles"]]

        def game_pids(strict=False):
            if not state["launched"]:
                return []
            state["pid_calls"] += 1
            return [pid] if state["pid_calls"] <= 5 else []

        def game_windows():
            if state["launched"] and state["pid_calls"] < 5:
                return [(0x100, pid, 2560, 1440)]
            return []

        clock = [100.0]

        def tick():
            clock[0] += 1.0
            return clock[0]

        with patch.multiple(
                boot, ROOT=str(self.root), SELF=str(self.root),
                OUT=str(self.root / "out"),
                TIMELINE=str(self.root / "out/timeline"),
                HWND_FILE=str(self.root / "out/game_hwnd.txt"),
                LEVEL_FILE=str(self.root / "no-level"),
                PAD_FLAG=str(self.root / "pad_on"),
                PRESENT=str(self.root / "presenter.exe"),
                PANEL_PRESENT=str(self.root / "missing-panel.exe"),
                B=str(self.root / "build"), EXE="", GAME_DIR="",
                MODE_FILE=str(self.root / "out/vr_mode.txt")), \
                patch.object(boot, "discover_game", return_value=self.exe), \
                patch.object(boot, "detect_build",
                             return_value=SimpleNamespace(steam=27430232)), \
                patch.object(boot.subprocess, "Popen", side_effect=popen), \
                patch.object(frame_runtime, "start_frame",
                             return_value=frame_input), \
                patch.object(boot.win32event, "CreateEvent",
                             side_effect=create_event), \
                patch.object(boot.time, "sleep", return_value=None), \
                patch.object(boot.time, "time", side_effect=tick), \
                patch.object(boot_obj, "promote_builds", return_value=None), \
                patch.object(boot_obj, "write_flags", return_value=None), \
                patch.object(boot_obj, "start_pad", return_value=None), \
                patch.object(boot_obj, "stop_pad", return_value=None), \
                patch.object(boot_obj, "clean_flags", return_value=None), \
                patch.object(boot_obj, "game_pids", side_effect=game_pids), \
                patch.object(boot_obj, "game_windows",
                             side_effect=game_windows), \
                patch.object(boot_obj, "_check_input", return_value=None), \
                patch.object(boot_obj, "inject", side_effect=inject):
            try:
                trace["completed"] = boot_obj._launch_once()
            finally:
                trace["closed_before_cleanup"] = [
                    handle.closed for handle in trace["handles"]]
                boot_obj._close_session()
        trace["closed_after_cleanup"] = [
            handle.closed for handle in trace["handles"]]
        trace["messages"] = messages
        trace["prompt_after_cleanup"] = self.prompt_pak.exists()
        trace["mods_empty_after_cleanup"] = (
            not self.mods.exists() or not any(self.mods.iterdir()))
        trace["boot"] = boot_obj
        return trace

    def test_mount_for_sbs_with_table_and_character_off_then_cleanup(self):
        # Leave an old session behind, as an interrupted previous launch would.
        previous = fam.PromptSession(self.exe, self.root, lambda message: None)
        self.assertTrue(previous.mount(27430232))

        with patch.dict(os.environ, {
                "PUKEVR_PROMPTS_0755": "stale-parent",
                "PUKEVR_TEST_KEEP": "yes"}):
            result = self.launch(mode="sbs", table_enabled=False)
            self.assertEqual(os.environ["PUKEVR_PROMPTS_0755"], "stale-parent")
            self.assertEqual(os.environ["PUKEVR_TEST_KEEP"], "yes")

        self.assertTrue(result["game_launched"])
        self.assertTrue(result["mounted_at_launch"])
        self.assertEqual(result["game_env"].get("PUKEVR_PROMPTS_0755"), "1")
        self.assertEqual(result["game_env"].get("PUKEVR_TEST_KEEP"), "yes")
        self.assertNotIn("PUKEVR_PROMPTS_0755", result["presenter_env"] or {})
        self.assertFalse(result["prompt_after_cleanup"])
        self.assertFalse(result["receipt_after_cleanup"])
        self.assertTrue(result["mods_empty_after_cleanup"])
        self.assertEqual(self.game_utoc.read_bytes(), b"original game utoc")

    def test_wrong_steam_build_and_changed_game_hash_do_not_block_launch(self):
        with patch.dict(os.environ, {
                "PUKEVR_PROMPTS_0755": "stale-parent",
                "PUKEVR_TEST_KEEP": "yes"}):
            wrong_steam = self.launch(mode="sbs", steam=27263398)
            self.assertEqual(os.environ["PUKEVR_PROMPTS_0755"], "stale-parent")
            self.assertTrue(wrong_steam["game_launched"])
            self.assertNotIn("PUKEVR_PROMPTS_0755", wrong_steam["game_env"])
            self.assertFalse(wrong_steam["mounted_at_launch"])
            self.assertTrue(wrong_steam["mods_empty_after_cleanup"])

            self.game_utoc.write_bytes(b"changed game build")
            wrong_hash = self.launch(mode="sbs", steam=27430232)
            self.assertEqual(os.environ["PUKEVR_PROMPTS_0755"], "stale-parent")
            self.assertTrue(wrong_hash["game_launched"])
            self.assertNotIn("PUKEVR_PROMPTS_0755", wrong_hash["game_env"])
            self.assertFalse(wrong_hash["mounted_at_launch"])
            self.assertTrue(wrong_hash["mods_empty_after_cleanup"])

    def test_disabled_prompt_does_not_block_table_or_game(self):
        (self.prompt_source / "disabled").touch()
        with patch.object(fam.TableSession, "mount", autospec=True,
                          return_value=True) as table_mount, \
                patch.dict(os.environ, {"PUKEVR_PROMPTS_0755": "stale-parent"}):
            result = self.launch(mode="sbs", table_enabled=True)
            self.assertEqual(os.environ["PUKEVR_PROMPTS_0755"], "stale-parent")
        self.assertTrue(result["game_launched"])
        self.assertNotIn("PUKEVR_PROMPTS_0755", result["game_env"])
        self.assertFalse(result["mounted_at_launch"])
        table_mount.assert_called_once()
        self.assertTrue(table_mount.call_args.kwargs["enabled"])
        self.assertTrue(result["mods_empty_after_cleanup"])

    def test_mono_does_not_mount_or_leak_prompt_variable(self):
        with patch.dict(os.environ, {"PUKEVR_PROMPTS_0755": "stale-parent"}):
            result = self.launch(mode="mono")
            self.assertEqual(os.environ["PUKEVR_PROMPTS_0755"], "stale-parent")
        self.assertTrue(result["game_launched"])
        self.assertNotIn("PUKEVR_PROMPTS_0755", result["game_env"])
        self.assertFalse(result["mounted_at_launch"])
        self.assertTrue(result["mods_empty_after_cleanup"])

    def test_prompt_event_is_ready_before_injection_then_closed_at_cleanup(self):
        trace = self.launch_with_window(pid=42028)

        self.assertTrue(trace["completed"])
        self.assertEqual(len(trace["created"]), 1)
        attributes, manual_reset, initial_state, name = trace["created"][0]
        self.assertIsNone(attributes)
        self.assertIs(manual_reset, True)
        self.assertIs(initial_state, True)
        self.assertEqual(name, r"Local\PukeVR_Prompts_0755_42028")
        self.assertEqual(trace["order"], [
            ("event", name),
            ("inject", "pukevr.dll"),
            ("inject", "pukevr_aim.dll"),
        ])
        self.assertEqual(trace["closed_at_inject"], [False])
        self.assertEqual(trace["closed_before_cleanup"], [False])
        self.assertEqual(trace["closed_after_cleanup"], [True])
        self.assertEqual(trace["handles"][0].close_calls, 1)
        self.assertEqual(
            trace["game_env"].get("PUKEVR_PROMPTS_0755"), "1")
        self.assertFalse(trace["prompt_after_cleanup"])
        self.assertTrue(trace["mods_empty_after_cleanup"])

    def test_prompt_event_creation_failure_does_not_block_injection(self):
        def fail_create_event(*_args):
            raise OSError("CreateEvent denied")

        trace = self.launch_with_window(
            pid=42028, event_factory=fail_create_event)

        self.assertTrue(trace["completed"])
        self.assertEqual(
            trace["injected"], ["pukevr.dll", "pukevr_aim.dll"])
        self.assertEqual(trace["handles"], [])
        self.assertTrue(any(
            "prompt event" in message and "unavailable" in message
            for message in trace["messages"]))
        self.assertEqual(
            trace["game_env"].get("PUKEVR_PROMPTS_0755"), "1")
        self.assertTrue(trace["mods_empty_after_cleanup"])

    def test_unmounted_prompt_does_not_create_event_but_still_injects(self):
        trace = self.launch_with_window(
            pid=42028, prompt_disabled=True)

        self.assertTrue(trace["completed"])
        self.assertEqual(trace["created"], [])
        self.assertEqual(
            trace["injected"], ["pukevr.dll", "pukevr_aim.dll"])
        self.assertFalse(trace["mounted_at_launch"])
        self.assertNotIn("PUKEVR_PROMPTS_0755", trace["game_env"])

    def test_second_launch_uses_new_pid_event_after_first_cleanup(self):
        session_boot = boot.Boot(
            mode="sbs", panel=True, say=lambda _message: None)
        first = self.launch_with_window(pid=42028, boot_obj=session_boot)
        first_handle = first["handles"][0]
        self.assertEqual(
            first["created"][0][3], r"Local\PukeVR_Prompts_0755_42028")
        self.assertTrue(first_handle.closed)
        self.assertEqual(first_handle.close_calls, 1)

        second = self.launch_with_window(pid=43117, boot_obj=session_boot)
        second_handle = second["handles"][0]
        self.assertEqual(
            second["created"][0][3], r"Local\PukeVR_Prompts_0755_43117")
        self.assertNotEqual(
            second["created"][0][3], first["created"][0][3])
        self.assertEqual(second["closed_at_inject"], [False])
        self.assertTrue(second_handle.closed)
        self.assertEqual(second_handle.close_calls, 1)
        self.assertEqual(first_handle.close_calls, 1)

    def test_retry_closes_event_between_attempts_and_cleans_second(self):
        session_boot = boot.Boot(say=lambda _message: None)
        handles = []
        attempts = []

        def create_event(_attributes, _manual_reset, _initial_state, name):
            handle = FakeEventHandle(name)
            handles.append((name, handle))
            return handle

        def launch_once():
            attempts.append(len(attempts) + 1)
            session_boot._open_prompt_event(50000 + len(attempts))
            return len(attempts) == 2

        with patch.multiple(
                boot, ROOT=str(self.root), OUT=str(self.root / "out"),
                TIMELINE=str(self.root / "out/timeline"),
                MODE_FILE=str(self.root / "out/vr_mode.txt")), \
                patch.object(session_boot, "game_pids", return_value=[]), \
                patch.object(session_boot, "_launch_once",
                             side_effect=launch_once), \
                patch.object(session_boot, "clean_flags", return_value=None), \
                patch.object(session_boot._stop, "wait", return_value=None), \
                patch.object(boot.win32event, "CreateEvent",
                             side_effect=create_event):
            session_boot._run_guarded()

        self.assertEqual(attempts, [1, 2])
        self.assertEqual([item[0] for item in handles], [
            r"Local\PukeVR_Prompts_0755_50001",
            r"Local\PukeVR_Prompts_0755_50002",
        ])
        self.assertTrue(all(handle.closed for _, handle in handles))
        self.assertEqual(session_boot._prompt_events, {})

    def test_multiple_pid_handles_are_kept_and_cleanup_continues_on_error(self):
        class FailingClose(FakeEventHandle):
            def Close(self):
                self.close_calls += 1
                raise OSError("close failed")

        session_boot = boot.Boot(say=lambda _message: None)
        first = FakeEventHandle("first")
        second = FailingClose("second")
        third = FakeEventHandle("third")
        handles = [first, second, third]
        with patch.object(boot.win32event, "CreateEvent",
                          side_effect=handles) as create_event:
            self.assertIs(session_boot._open_prompt_event(101), first)
            self.assertIs(session_boot._open_prompt_event(202), second)
            self.assertIs(session_boot._open_prompt_event(303), third)
            self.assertEqual([
                call.args[3] for call in create_event.call_args_list
            ], [
                r"Local\PukeVR_Prompts_0755_101",
                r"Local\PukeVR_Prompts_0755_202",
                r"Local\PukeVR_Prompts_0755_303",
            ])
        self.assertFalse(first.closed)
        self.assertFalse(third.closed)

        session_boot._close_prompt_events()

        self.assertEqual(first.close_calls, 1)
        self.assertEqual(second.close_calls, 1)
        self.assertEqual(third.close_calls, 1)
        self.assertTrue(first.closed)
        self.assertTrue(third.closed)
        self.assertFalse(second.closed)
        self.assertEqual(session_boot._prompt_events, {})
        session_boot._close_prompt_events()
        self.assertEqual(first.close_calls, 1)
        self.assertEqual(third.close_calls, 1)

    def test_stopped_session_does_not_create_a_late_prompt_event(self):
        session_boot = boot.Boot(say=lambda _message: None)
        session_boot._stop.set()
        with patch.object(boot.win32event, "CreateEvent") as create_event:
            self.assertIsNone(session_boot._open_prompt_event(42028))
        create_event.assert_not_called()
        self.assertEqual(session_boot._prompt_events, {})

    def test_running_game_keeps_prompt_until_next_launch_recovers(self):
        session_obj = fam.PromptSession(self.exe, self.root, lambda message: None)
        self.assertTrue(session_obj.mount(27430232))
        boot_obj = boot.Boot(say=lambda message: None)
        with patch.multiple(
                boot, ROOT=str(self.root), OUT=str(self.root / "out"),
                TIMELINE=str(self.root / "out/timeline"),
                PAD_FLAG=str(self.root / "pad_on"),
                MODE_FILE=str(self.root / "out/vr_mode.txt")), \
                patch.object(boot_obj, "game_pids", return_value=[1234]), \
                patch.object(boot.time, "sleep", return_value=None):
            boot_obj._prompt = session_obj
            boot_obj._close_session()
        self.assertTrue(self.prompt_pak.is_file())
        self.assertTrue(self.prompt_receipt.is_file())
        self.assertIsNone(boot_obj._prompt)

        replacement = fam.PromptSession(self.exe, self.root, lambda message: None)
        self.assertTrue(replacement.mount(27430232))
        self.assertTrue(replacement.close())
        self.assertFalse(any(self.mods.iterdir()))

    def test_external_edit_is_preserved_and_does_not_block_launch(self):
        session_obj = fam.PromptSession(self.exe, self.root, lambda message: None)
        self.assertTrue(session_obj.mount(27430232))
        self.prompt_pak.write_bytes(b"external prompt edit")
        self.assertFalse(session_obj.close())
        with patch.dict(os.environ, {"PUKEVR_PROMPTS_0755": "stale-parent"}):
            result = self.launch(mode="sbs", table_enabled=True)
            self.assertEqual(os.environ["PUKEVR_PROMPTS_0755"], "stale-parent")
        self.assertTrue(result["game_launched"])
        self.assertNotIn("PUKEVR_PROMPTS_0755", result["game_env"])
        self.assertEqual(self.prompt_pak.read_bytes(), b"external prompt edit")
        self.assertTrue(self.prompt_receipt.is_file())


if __name__ == "__main__":
    if "--offline" in sys.argv:
        sys.argv.remove("--offline")
    unittest.main(verbosity=2)
