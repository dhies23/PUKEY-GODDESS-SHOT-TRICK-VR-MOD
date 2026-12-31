"""Offline tests for table_debug.py. All writes stay in temporary directories."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import table_debug


BASE_DIR = Path(__file__).resolve().parent
SCRIPT = BASE_DIR / "table_debug.py"


def test_env() -> dict[str, str]:
    env = os.environ.copy()
    env.update(
        {
            "PYTHONDONTWRITEBYTECODE": "1",
            "PYTHONUTF8": "1",
            "PYTHONIOENCODING": "utf-8",
        }
    )
    return env


def run_argv(*args: object) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, "-B", str(SCRIPT), *(str(arg) for arg in args)],
        cwd=str(BASE_DIR),
        env=test_env(),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=10,
    )


def run_cli(root: Path, *args: object) -> subprocess.CompletedProcess[str]:
    return run_argv("--root", str(root), *args)


def start_cli(*args: object) -> subprocess.Popen[str]:
    return subprocess.Popen(
        [sys.executable, "-B", str(SCRIPT), *(str(arg) for arg in args)],
        cwd=str(BASE_DIR),
        env=test_env(),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
    )


def cmd_bytes(
    nonce: int,
    mode: int,
    skill: int,
    expires: int,
) -> bytes:
    return f"PVRDBG1 {nonce} {mode} {skill} {expires}\n".encode("ascii")


def write_cmd(root: Path, nonce: int, mode: int, skill: int, expires: int) -> None:
    out = root / "out"
    out.mkdir(parents=True, exist_ok=True)
    (out / "table_debug.cmd").write_bytes(cmd_bytes(nonce, mode, skill, expires))


def read_cmd(root: Path) -> tuple[str, int, int, int, int]:
    raw = (root / "out" / "table_debug.cmd").read_bytes()
    if not raw.endswith(b"\n") or raw.count(b"\n") != 1:
        raise AssertionError(f"bad command line ending: {raw!r}")
    if not raw.isascii():
        raise AssertionError(f"command is not ASCII: {raw!r}")
    magic, nonce, mode, skill, expires = raw[:-1].decode("ascii").split(" ")
    return magic, int(nonce), int(mode), int(skill), int(expires)


def write_state(
    root: Path,
    nonce: int,
    mode: int = 1,
    skill: int = 1,
    updated: int | None = None,
    **extra: object,
) -> str:
    data = {
        "nonce": nonce,
        "mode": mode,
        "skill": skill,
        "event": "ready",
        "target": 0,
        "second": 0,
        "updated": int(time.time()) if updated is None else updated,
    }
    data.update(extra)
    raw = json.dumps(data, separators=(",", ":"), ensure_ascii=True)
    out = root / "out"
    out.mkdir(parents=True, exist_ok=True)
    (out / "table_debug.state").write_text(raw, encoding="utf-8")
    return raw


class TempRootTest(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def out_files(self) -> list[str]:
        out = self.root / "out"
        if not out.exists():
            return []
        return sorted(path.name for path in out.iterdir())


class WriteCommandTests(TempRootTest):
    def test_card_writes_protocol_line_and_default_expiry(self) -> None:
        before = time.time()
        result = run_cli(self.root, "card", "1")
        after = time.time()
        self.assertEqual(result.returncode, 0, result.stderr)
        magic, nonce, mode, skill, expires = read_cmd(self.root)
        self.assertEqual((magic, mode, skill), ("PVRDBG1", 1, 1))
        self.assertGreaterEqual(nonce, 1)
        self.assertLessEqual(nonce, 0xFFFFFFFF)
        self.assertGreaterEqual(expires, int(before) + 30 * 60)
        self.assertLessEqual(expires, int(after) + 30 * 60 + 1)
        self.assertEqual(self.out_files(), ["table_debug.cmd"])
        self.assertIn(str(nonce), result.stdout)
        self.assertIn("查验打火机", result.stdout)

    def test_tool_and_custom_minutes(self) -> None:
        before = time.time()
        result = run_cli(self.root, "tool", "3", "--minutes", "5")
        after = time.time()
        self.assertEqual(result.returncode, 0, result.stderr)
        magic, nonce, mode, skill, expires = read_cmd(self.root)
        self.assertEqual((magic, mode, skill), ("PVRDBG1", 2, 3))
        self.assertGreaterEqual(nonce, 1)
        self.assertGreaterEqual(expires, int(before) + 5 * 60)
        self.assertLessEqual(expires, int(after) + 5 * 60 + 1)

    def test_minutes_bounds_and_off(self) -> None:
        for minutes in ("1", "240"):
            with self.subTest(minutes=minutes):
                result = run_cli(self.root, "off", "--minutes", minutes)
                self.assertEqual(result.returncode, 0, result.stderr)
                magic, nonce, mode, skill, expires = read_cmd(self.root)
                self.assertEqual((magic, mode, skill), ("PVRDBG1", 0, 0))
                self.assertGreaterEqual(nonce, 1)
                self.assertGreater(expires, int(time.time()))

    def test_options_before_or_after_command(self) -> None:
        first = run_argv(
            "--root", self.root, "--minutes", "7", "card", "2", "--wait", "0"
        )
        self.assertEqual(first.returncode, 0, first.stderr)
        _, _, mode, skill, _ = read_cmd(self.root)
        self.assertEqual((mode, skill), (1, 2))

        second = run_argv(
            "tool", "--root", self.root, "--minutes", "6", "--wait", "0", "4"
        )
        self.assertEqual(second.returncode, 0, second.stderr)
        _, _, mode, skill, _ = read_cmd(self.root)
        self.assertEqual((mode, skill), (2, 4))

    def test_invalid_input_is_rejected_without_writing(self) -> None:
        cases = [
            ("card", "0"),
            ("card", "11"),
            ("card", "abc"),
            ("card",),
            ("card", "1", "2"),
            ("tool", "0"),
            ("tool", "-1"),
            ("tool", "11"),
            ("tool",),
            ("off", "extra"),
            ("reset", "extra"),
            ("status", "--minutes", "1"),
            ("--minutes", "0", "card", "1"),
            ("--minutes", "241", "card", "1"),
            ("--minutes", "abc", "card", "1"),
            ("--wait", "-1", "card", "1"),
            ("--wait", "nan", "card", "1"),
            ("--wait", "inf", "card", "1"),
            ("unknown",),
        ]
        for args in cases:
            with self.subTest(args=args):
                result = run_cli(self.root, *args)
                self.assertNotEqual(result.returncode, 0, result.stdout)
                self.assertFalse((self.root / "out" / "table_debug.cmd").exists())

    def test_nonce_generation_is_nonzero_uint32_and_can_avoid_previous(self) -> None:
        values = {table_debug.new_nonce() for _ in range(50)}
        self.assertGreater(len(values), 1)
        self.assertTrue(all(1 <= value <= 0xFFFFFFFF for value in values))
        with mock.patch.object(table_debug.secrets, "randbelow", return_value=0):
            self.assertEqual(table_debug.new_nonce(previous=1), 2)
        with mock.patch.object(
            table_debug.secrets, "randbelow", return_value=table_debug.MAX_NONCE
        ):
            self.assertEqual(table_debug.new_nonce(), 1)

    def test_default_root_is_script_directory(self) -> None:
        self.assertEqual(table_debug.DEFAULT_ROOT, BASE_DIR.resolve())

    def test_atomic_replace_uses_same_directory_and_preserves_on_failure(self) -> None:
        out = self.root / "out"
        out.mkdir()
        target = out / "table_debug.cmd"
        target.write_bytes(b"PVRDBG1 1 1 1 1\n")
        real_replace = table_debug.os.replace
        seen: list[tuple[Path, Path]] = []

        def spy(src: object, dst: object) -> None:
            seen.append((Path(src), Path(dst)))
            real_replace(src, dst)

        with mock.patch.object(table_debug.os, "replace", side_effect=spy):
            returned = table_debug.write_command(self.root, 42, 1, 3, 9999999999)
        self.assertEqual(returned, target)
        self.assertEqual(len(seen), 1)
        temp_path, dest_path = seen[0]
        self.assertEqual(temp_path.parent, out)
        self.assertEqual(dest_path, target)
        self.assertNotEqual(temp_path, target)
        self.assertEqual(target.read_bytes(), cmd_bytes(42, 1, 3, 9999999999))
        self.assertEqual(self.out_files(), ["table_debug.cmd"])

        before = target.read_bytes()
        with mock.patch.object(
            table_debug.os, "replace", side_effect=OSError("replace failed")
        ):
            with self.assertRaises(OSError):
                table_debug.write_command(self.root, 43, 2, 7, 9999999999)
        self.assertEqual(target.read_bytes(), before)
        self.assertEqual(self.out_files(), ["table_debug.cmd"])


class AliasTests(TempRootTest):
    def test_all_numbers_and_chinese_full_names(self) -> None:
        for number, info in table_debug.SKILLS.items():
            with self.subTest(number=number):
                self.assertEqual(table_debug.parse_skill(str(number)), number)
                self.assertEqual(table_debug.parse_skill(info["name"]), number)

    def test_english_and_short_chinese_aliases(self) -> None:
        aliases = {
            "lighter": 1,
            "查验": 1,
            "DOUBLE-DRINK": 2,
            "双杯": 2,
            "Ice Pick": 3,
            "冷静": 3,
            "demon blessing": 4,
            "祝福": 4,
            "chaos bell": 5,
            "错乱之钟": 5,
            "cup breaker": 6,
            "锤子": 6,
            "stimulant": 7,
            "针筒": 7,
            "heaven and hell": 8,
            "硬币": 8,
            "vomit kiss": 9,
            "呕吐": 9,
            "reset drink": 10,
            "重置": 10,
        }
        for alias, number in aliases.items():
            with self.subTest(alias=alias):
                self.assertEqual(table_debug.parse_skill(alias), number)
        with self.assertRaises(ValueError):
            table_debug.parse_skill("不是卡牌")

    def test_chinese_commands_and_aliases_end_to_end(self) -> None:
        result = run_cli(self.root, "卡牌", "查验打火机")
        self.assertEqual(result.returncode, 0, result.stderr)
        _, _, mode, skill, _ = read_cmd(self.root)
        self.assertEqual((mode, skill), (1, 1))

        result = run_cli(self.root, "道具", "双杯双饮")
        self.assertEqual(result.returncode, 0, result.stderr)
        _, _, mode, skill, _ = read_cmd(self.root)
        self.assertEqual((mode, skill), (2, 2))

        result = run_cli(self.root, "关闭")
        self.assertEqual(result.returncode, 0, result.stderr)
        _, _, mode, skill, _ = read_cmd(self.root)
        self.assertEqual((mode, skill), (0, 0))

        result = run_cli(self.root, "状态")
        self.assertEqual(result.returncode, 1)
        self.assertIn("无状态", result.stdout)

    def test_english_commands_end_to_end(self) -> None:
        result = run_cli(self.root, "card", "lighter")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(read_cmd(self.root)[2:4], (1, 1))

        result = run_cli(self.root, "tool", "syringe")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(read_cmd(self.root)[2:4], (2, 7))

        result = run_cli(self.root, "stop")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(read_cmd(self.root)[2:4], (0, 0))


class ResetTests(TempRootTest):
    def test_reset_replays_expired_card_with_new_nonce_and_expiry(self) -> None:
        write_cmd(self.root, 12345, 1, 4, int(time.time()) - 5)
        before = time.time()
        result = run_cli(self.root, "重置")
        after = time.time()
        self.assertEqual(result.returncode, 0, result.stderr)
        magic, nonce, mode, skill, expires = read_cmd(self.root)
        self.assertEqual((magic, mode, skill), ("PVRDBG1", 1, 4))
        self.assertNotEqual(nonce, 12345)
        self.assertGreaterEqual(expires, int(before) + 30 * 60)
        self.assertLessEqual(expires, int(after) + 30 * 60 + 1)
        self.assertEqual(self.out_files(), ["table_debug.cmd"])

    def test_reset_tool_and_minutes(self) -> None:
        write_cmd(self.root, 77, 2, 8, int(time.time()) + 100)
        before = time.time()
        result = run_cli(self.root, "reset", "--minutes", "3")
        after = time.time()
        self.assertEqual(result.returncode, 0, result.stderr)
        _, nonce, mode, skill, expires = read_cmd(self.root)
        self.assertEqual((mode, skill), (2, 8))
        self.assertNotEqual(nonce, 77)
        self.assertGreaterEqual(expires, int(before) + 3 * 60)
        self.assertLessEqual(expires, int(after) + 3 * 60 + 1)

    def test_reset_without_command_fails_cleanly(self) -> None:
        result = run_cli(self.root, "reset")
        self.assertEqual(result.returncode, 1)
        self.assertIn("重置失败", result.stderr)
        self.assertFalse((self.root / "out" / "table_debug.cmd").exists())

    def test_reset_rejects_malformed_command_without_replacing_it(self) -> None:
        out = self.root / "out"
        out.mkdir()
        path = out / "table_debug.cmd"
        cases = [
            b"",
            b"PVRDBG2 1 1 1 9999999999\n",
            b"PVRDBG1 0 1 1 9999999999\n",
            b"PVRDBG1 1 3 1 9999999999\n",
            b"PVRDBG1 1 0 1 9999999999\n",
            b"PVRDBG1 1 1 11 9999999999\n",
            b"PVRDBG1 1 1 1 9999999999\nextra\n",
            b"\xff\n",
        ]
        for content in cases:
            with self.subTest(content=content):
                path.write_bytes(content)
                result = run_cli(self.root, "reset")
                self.assertEqual(result.returncode, 1)
                self.assertIn("重置失败", result.stderr)
                self.assertEqual(path.read_bytes(), content)
                self.assertEqual(self.out_files(), ["table_debug.cmd"])

    def test_reset_after_off_replays_off(self) -> None:
        self.assertEqual(run_cli(self.root, "off").returncode, 0)
        old_nonce = read_cmd(self.root)[1]
        result = run_cli(self.root, "reset")
        self.assertEqual(result.returncode, 0, result.stderr)
        _, nonce, mode, skill, _ = read_cmd(self.root)
        self.assertEqual((mode, skill), (0, 0))
        self.assertNotEqual(nonce, old_nonce)


class StatusTests(TempRootTest):
    def issue_card(self, skill: int = 1) -> tuple[int, str]:
        result = run_cli(self.root, "card", str(skill))
        self.assertEqual(result.returncode, 0, result.stderr)
        _, nonce, mode, actual_skill, expires = read_cmd(self.root)
        return nonce, json.dumps(
            {
                "nonce": nonce,
                "mode": mode,
                "skill": actual_skill,
                "event": "ready",
                "target": 0,
                "second": 0,
                "updated": int(time.time()),
            },
            separators=(",", ":"),
        )

    def test_status_active_shows_path_fresh_fields_and_raw_json(self) -> None:
        nonce, raw = self.issue_card()
        write_state(
            self.root,
            nonce=nonce,
            mode=1,
            skill=1,
            extra_field="kept",
        )
        raw_with_extra = json.dumps(
            json.loads(raw) | {"extra_field": "kept"},
            separators=(",", ":"),
        )
        (self.root / "out" / "table_debug.state").write_text(
            raw_with_extra, encoding="utf-8"
        )
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("运行中", result.stdout)
        self.assertIn(str(self.root / "out" / "table_debug.state"), result.stdout)
        self.assertIn(raw_with_extra, result.stdout)
        self.assertIn("event=ready", result.stdout)
        self.assertIn(f"nonce={nonce}", result.stdout)

    def test_status_no_state(self) -> None:
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("无状态", result.stdout)
        self.assertIn("table_debug.state", result.stdout)

    def test_status_with_state_but_no_command_is_not_running(self) -> None:
        raw = write_state(self.root, nonce=123, updated=int(time.time()))
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("未运行", result.stdout)
        self.assertIn(raw, result.stdout)

    def test_status_reports_expired_command(self) -> None:
        write_cmd(self.root, 321, 1, 1, int(time.time()) - 1)
        raw = write_state(self.root, nonce=321, mode=1, skill=1)
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("已过期", result.stdout)
        self.assertIn(raw, result.stdout)

    def test_status_expired_and_no_state_reports_both(self) -> None:
        write_cmd(self.root, 322, 1, 1, int(time.time()) - 1)
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("无状态", result.stdout)
        self.assertIn("命令已过期", result.stdout)

    def test_status_reports_stale_state_as_not_running(self) -> None:
        write_cmd(self.root, 333, 1, 1, int(time.time()) + 600)
        write_state(
            self.root,
            nonce=333,
            mode=1,
            skill=1,
            updated=int(time.time()) - 10,
        )
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("未运行", result.stdout)
        self.assertIn("未更新", result.stdout)

    def test_status_reports_nonce_or_mode_mismatch(self) -> None:
        write_cmd(self.root, 444, 1, 1, int(time.time()) + 600)
        write_state(self.root, nonce=445, mode=1, skill=1)
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("未运行", result.stdout)
        self.assertIn("不一致", result.stdout)

        write_state(self.root, nonce=444, mode=2, skill=1)
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("未运行", result.stdout)
        self.assertIn("state.mode", result.stdout)

        write_state(self.root, nonce=444, mode=1, skill=2)
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("未运行", result.stdout)
        self.assertIn("state.skill", result.stdout)

    def test_status_invalid_state_and_invalid_command_are_clear(self) -> None:
        write_cmd(self.root, 555, 1, 1, int(time.time()) + 600)
        state = self.root / "out" / "table_debug.state"
        state.write_bytes(b'{"nonce": 555,')
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("无效", result.stdout)
        self.assertIn("JSON", result.stdout)

        state.write_text(
            json.dumps({"nonce": "555", "updated": int(time.time())}),
            encoding="utf-8",
        )
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("无效", result.stdout)
        self.assertIn("state.nonce", result.stdout)

        (self.root / "out" / "table_debug.cmd").write_bytes(b"bad\n")
        write_state(self.root, nonce=555, mode=1, skill=1)
        result = run_cli(self.root, "status")
        self.assertEqual(result.returncode, 1)
        self.assertIn("未运行", result.stdout)
        self.assertIn("命令文件无效", result.stdout)


class WaitTests(TempRootTest):
    def wait_for_command(self, timeout: float = 3.0) -> tuple[str, int, int, int, int]:
        deadline = time.monotonic() + timeout
        path = self.root / "out" / "table_debug.cmd"
        while time.monotonic() < deadline:
            if path.exists():
                try:
                    return read_cmd(self.root)
                except (OSError, ValueError):
                    pass
            time.sleep(0.01)
        self.fail("command file was not written in time")

    def test_wait_returns_after_same_nonce_state(self) -> None:
        process = start_cli(
            "--root", self.root, "card", "1", "--wait", "2"
        )
        try:
            _, nonce, mode, skill, _ = self.wait_for_command()
            time.sleep(0.08)
            write_state(self.root, nonce=nonce, mode=mode, skill=skill)
            stdout, stderr = process.communicate(timeout=5)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()
        self.assertEqual(process.returncode, 0, stdout + stderr)
        self.assertIn("等待成功", stdout)
        self.assertIn(f"nonce={nonce}", stdout)
        self.assertIn("event=ready", stdout)

    def test_wait_times_out_and_keeps_command(self) -> None:
        started = time.monotonic()
        result = run_cli(self.root, "card", "2", "--wait", "0.2")
        elapsed = time.monotonic() - started
        self.assertEqual(result.returncode, 1)
        self.assertIn("超时", result.stderr)
        self.assertGreaterEqual(elapsed, 0.18)
        self.assertTrue((self.root / "out" / "table_debug.cmd").exists())
        _, nonce, mode, skill, _ = read_cmd(self.root)
        self.assertIn(f"nonce={nonce}", result.stderr)
        self.assertEqual((mode, skill), (1, 2))
        self.assertEqual(self.out_files(), ["table_debug.cmd"])

    def test_wait_ignores_old_nonce_state(self) -> None:
        self.assertEqual(run_cli(self.root, "card", "1").returncode, 0)
        _, old_nonce, old_mode, old_skill, _ = read_cmd(self.root)
        old_raw = write_state(
            self.root, nonce=old_nonce, mode=old_mode, skill=old_skill
        )
        result = run_cli(self.root, "reset", "--wait", "0.2")
        self.assertEqual(result.returncode, 1)
        self.assertIn("超时", result.stderr)
        _, new_nonce, _, _, _ = read_cmd(self.root)
        self.assertNotEqual(new_nonce, old_nonce)
        self.assertEqual(
            (self.root / "out" / "table_debug.state").read_text(encoding="utf-8"),
            old_raw,
        )

    def test_status_wait_follows_current_command_nonce(self) -> None:
        write_cmd(self.root, 4242, 1, 1, int(time.time()) + 600)
        process = start_cli(
            "--root", self.root, "status", "--wait", "2"
        )
        try:
            time.sleep(0.12)
            write_state(self.root, nonce=4242, mode=1, skill=1)
            stdout, stderr = process.communicate(timeout=5)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()
        self.assertEqual(process.returncode, 0, stdout + stderr)
        self.assertIn("运行中", stdout)
        self.assertIn("JSON:", stdout)

    def test_default_write_does_not_wait_for_state(self) -> None:
        started = time.monotonic()
        result = run_cli(self.root, "card", "1")
        elapsed = time.monotonic() - started
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertLess(elapsed, 2.0)
        self.assertFalse((self.root / "out" / "table_debug.state").exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
