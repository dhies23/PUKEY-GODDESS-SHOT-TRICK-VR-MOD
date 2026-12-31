"""Local command-line client for the VR table debug protocol.

The client only talks to the VR layer through two files under ``<root>/out``:

* ``table_debug.cmd``  - one ASCII command line written by this client.
* ``table_debug.state`` - JSON heartbeat/state written by the VR layer.

It uses only the Python standard library and never starts a game, service,
network connection, or background process.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import secrets
import sys
import tempfile
import time
import unicodedata
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Optional, Sequence


PROTOCOL = "PVRDBG1"
DEFAULT_MINUTES = 30
MIN_MINUTES = 1
MAX_MINUTES = 240
MAX_NONCE = 0xFFFFFFFF
STATE_STALE_AFTER = 2.0  # seconds; the VR layer writes every 200 ms
POLL_INTERVAL = 0.05
DEFAULT_ROOT = Path(__file__).resolve().parent

MODE_OFF = 0
MODE_CARD = 1
MODE_TOOL = 2

SKILLS = {
    1: {
        "name": "查验打火机",
        "aliases": (
            "查验", "打火机", "验酒",
            "lighter", "check", "inspect", "verify", "fire",
            "lighter_check", "check_lighter", "inspect_lighter", "verify_lighter",
        ),
    },
    2: {
        "name": "双杯双饮",
        "aliases": (
            "双杯", "双饮", "双杯饮",
            "double", "double_drink", "double_cup", "double_cups",
            "two_cups", "both_cups", "double_cup_drink", "double_drinking",
            "two_drinks", "double_cup_double_drink", "two_cups_two_drinks",
        ),
    },
    3: {
        "name": "冷静冰锥",
        "aliases": (
            "冷静", "冰锥",
            "calm", "icepick", "ice_pick", "ice", "calm_icepick", "icicle",
        ),
    },
    4: {
        "name": "恶魔的祝福",
        "aliases": (
            "恶魔祝福", "祝福",
            "blessing", "bless", "demon", "demon_blessing",
            "demon_blessings", "devils_blessing", "devil_blessing",
            "demons_blessing", "blessing_of_demon",
        ),
    },
    5: {
        "name": "错乱之钟铃铛",
        "aliases": (
            "错乱之钟", "错乱钟", "钟铃", "铃铛",
            "bell", "chaos_bell", "chaotic_bell", "disordered_bell",
            "clock_bell", "bell_of_chaos", "chaos_clock", "confused_bell",
        ),
    },
    6: {
        "name": "碎杯破局锤子",
        "aliases": (
            "碎杯破局", "碎杯", "锤子", "破局",
            "hammer", "cup_breaker", "cup_break", "smash_cup", "break_cup",
            "glass_breaker", "smash_glass", "breaker", "cup_smash", "break_glass",
        ),
    },
    7: {
        "name": "兴奋剂针筒",
        "aliases": (
            "兴奋剂", "针筒", "注射器",
            "syringe", "stimulant", "stim", "injector", "adrenaline",
            "stimulant_syringe", "adrenaline_syringe", "injection",
        ),
    },
    8: {
        "name": "天堂地狱硬币",
        "aliases": (
            "天堂地狱", "硬币",
            "coin", "heaven_hell", "heaven_or_hell", "heaven_and_hell",
            "paradise_hell", "heavenhell", "heaven_coin",
            "heaven_hell_coin", "heaven_or_hell_coin", "heaven_and_hell_coin",
        ),
    },
    9: {
        "name": "呕吐之吻",
        "aliases": (
            "呕吐吻", "呕吐", "吻",
            "kiss", "vomit_kiss", "puke_kiss", "throw_up_kiss",
            "vomit", "puke", "kiss_of_vomit", "vomiting_kiss",
        ),
    },
    10: {
        "name": "重置一饮",
        "aliases": (
            "重置", "重饮", "再饮", "重新一饮",
            "reset_drink", "reset_drinking", "drink_reset", "refill",
            "reset", "drink_reset_card", "reset_one_drink", "reset_the_drink",
        ),
    },
}

# (canonical command, aliases, help text)
COMMAND_SPECS = (
    (
        "card",
        ("卡", "卡牌", "牌", "手牌", "抽牌", "发牌", "抽卡", "生成卡牌",
         "发一张牌", "playcard", "drawcard", "cardmode", "leftcard"),
        "生成一张左手卡牌（card <卡号>)",
    ),
    (
        "tool",
        ("道具", "工具", "物品", "拿道具", "取道具", "直接拿道具",
         "prop", "item", "object", "take_tool", "gettool"),
        "直接拿一个道具（tool <卡号>)",
    ),
    (
        "reset",
        ("重置", "重发", "重新生成", "重新生成上次卡", "重来", "再发",
         "重放", "replay", "again", "redo", "resend"),
        "读取当前 cmd，用新 nonce 重发上次命令",
    ),
    (
        "off",
        ("关闭", "关", "停止", "停", "退出", "取消", "关掉",
         "stop", "close", "disable", "clear", "cancel"),
        "立即关闭调试卡牌/道具",
    ),
    (
        "status",
        ("状态", "查询", "查询状态", "查看状态", "显示状态", "状态查询",
         "state", "info", "show", "checkstatus"),
        "读取并报告 out/table_debug.state",
    ),
)


def _alias_key(text: str) -> str:
    """Normalize a human alias: case, width, spaces and separators ignored."""
    text = unicodedata.normalize("NFKC", str(text)).strip().lower()
    return "".join(
        ch for ch in text
        if not ch.isspace() and ch not in "_-'’\""
    )


SKILL_ALIASES = {}
for _number, _info in SKILLS.items():
    for _alias in (_info["name"], *_info["aliases"]):
        _key = _alias_key(_alias)
        _previous = SKILL_ALIASES.get(_key)
        if _previous is not None and _previous != _number:
            raise RuntimeError(f"duplicate skill alias {_alias!r}: {_previous} and {_number}")
        SKILL_ALIASES[_key] = _number


class TableDebugError(Exception):
    """Base class for expected file/protocol errors."""


class CommandFileError(TableDebugError):
    """The command file is missing, unreadable, or malformed."""


class CommandFileMissing(CommandFileError):
    """No command file exists yet."""


class StateFileError(TableDebugError):
    """The state file is missing, unreadable, malformed, or invalid JSON."""


class StateFileMissing(StateFileError):
    """No state file exists yet."""


@dataclass(frozen=True)
class Command:
    nonce: int
    mode: int
    skill: int
    expires: int


def out_dir(root: Path) -> Path:
    return Path(root) / "out"


def command_path(root: Path) -> Path:
    return out_dir(root) / "table_debug.cmd"


def state_path(root: Path) -> Path:
    return out_dir(root) / "table_debug.state"


def mode_name(mode: int) -> str:
    return {MODE_OFF: "off", MODE_CARD: "card", MODE_TOOL: "tool"}.get(mode, str(mode))


def describe_command(mode: int, skill: int) -> str:
    if mode == MODE_OFF:
        return "off"
    name = SKILLS.get(skill, {}).get("name", "?")
    return f"{mode_name(mode)} {skill} ({name})"


def format_time(unix_seconds: float) -> str:
    try:
        return datetime.fromtimestamp(unix_seconds, timezone.utc).strftime(
            "%Y-%m-%d %H:%M:%S UTC"
        )
    except (OverflowError, OSError, ValueError):
        return str(unix_seconds)


def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value: object) -> bool:
    return (
        isinstance(value, (int, float))
        and not isinstance(value, bool)
        and math.isfinite(float(value))
    )


def parse_skill(value: str) -> int:
    """Return skill 1..10 from a number, Chinese name/alias, or English alias."""
    if value is None:
        raise ValueError("缺少卡号")
    text = unicodedata.normalize("NFKC", str(value)).strip()
    if text.isascii() and text.isdigit():
        number = int(text)
        if 1 <= number <= 10:
            return number
        raise ValueError(f"卡号必须在 1..10 之间，收到 {value!r}")
    number = SKILL_ALIASES.get(_alias_key(text))
    if number is not None:
        return number
    raise ValueError(f"无法识别卡牌/道具 {value!r}；可用 1..10 或中文/英文别名")


def new_nonce(previous: Optional[int] = None) -> int:
    """Return a random non-zero uint32, different from ``previous`` if given."""
    for _ in range(16):
        nonce = secrets.randbelow(MAX_NONCE) + 1
        if 1 <= nonce <= MAX_NONCE and nonce != previous:
            return nonce
    # Only reachable with a broken/monkeypatched RNG; still guarantee progress.
    candidate = 1
    while candidate == previous:
        candidate += 1
    return candidate


def _parse_uint(text: str, label: str, low: int, high: int) -> int:
    if not (text.isascii() and text.isdigit()):
        raise CommandFileError(f"{label} 不是十进制无符号整数: {text!r}")
    value = int(text)
    if not (low <= value <= high):
        raise CommandFileError(f"{label} 超出范围 {low}..{high}: {value}")
    return value


def _validate_mode_skill(mode: int, skill: int, error_type=CommandFileError) -> None:
    if mode not in (MODE_OFF, MODE_CARD, MODE_TOOL):
        raise error_type(f"mode 必须是 0、1 或 2，收到 {mode}")
    if mode == MODE_OFF:
        if skill != 0:
            raise error_type(f"off 的 skill 必须是 0，收到 {skill}")
    elif not 1 <= skill <= 10:
        raise error_type(f"{mode_name(mode)} 的 skill 必须在 1..10，收到 {skill}")


def read_command(root: Path) -> Command:
    path = command_path(root)
    try:
        raw = path.read_bytes()
    except FileNotFoundError as exc:
        raise CommandFileMissing(f"未找到命令文件: {path}") from exc
    except OSError as exc:
        raise CommandFileError(f"无法读取命令文件 {path}: {exc}") from exc
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError as exc:
        raise CommandFileError(f"命令文件不是 ASCII: {path}") from exc

    if text.endswith("\r\n"):
        text = text[:-2]
    elif text.endswith("\n"):
        text = text[:-1]
    if "\n" in text or "\r" in text:
        raise CommandFileError("命令文件必须恰好是一行")
    parts = text.split()
    if len(parts) != 5:
        raise CommandFileError(
            f"命令文件应有 5 个字段，实际 {len(parts)} 个: {text!r}"
        )
    magic, nonce_text, mode_text, skill_text, expires_text = parts
    if magic != PROTOCOL:
        raise CommandFileError(f"命令文件标识必须是 {PROTOCOL}，收到 {magic!r}")
    nonce = _parse_uint(nonce_text, "nonce", 1, MAX_NONCE)
    mode = _parse_uint(mode_text, "mode", 0, 2)
    skill = _parse_uint(skill_text, "skill", 0, 10)
    _validate_mode_skill(mode, skill)
    expires = _parse_uint(expires_text, "expires", 0, 2**63 - 1)
    return Command(nonce=nonce, mode=mode, skill=skill, expires=expires)


def write_command(root: Path, nonce: int, mode: int, skill: int, expires: int) -> Path:
    """Atomically replace ``out/table_debug.cmd`` using a same-directory temp file."""
    if not _is_int(nonce) or not 1 <= nonce <= MAX_NONCE:
        raise ValueError(f"nonce 必须是 1..{MAX_NONCE} 的整数")
    if not _is_int(mode) or mode not in (MODE_OFF, MODE_CARD, MODE_TOOL):
        raise ValueError("mode 必须是 0、1 或 2")
    _validate_mode_skill(mode, skill, ValueError)
    if not _is_int(expires) or not 0 <= expires <= 2**63 - 1:
        raise ValueError("expires 必须是非负整数")

    directory = out_dir(root)
    directory.mkdir(parents=True, exist_ok=True)
    target = command_path(root)
    payload = f"{PROTOCOL} {nonce} {mode} {skill} {expires}\n".encode("ascii")
    fd, tmp_name = tempfile.mkstemp(
        prefix=".table_debug.cmd.", suffix=".tmp", dir=str(directory)
    )
    try:
        with os.fdopen(fd, "wb") as handle:
            handle.write(payload)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(tmp_name, str(target))
    except BaseException:
        try:
            os.unlink(tmp_name)
        except FileNotFoundError:
            pass
        raise
    return target


def read_state(root: Path) -> tuple[dict, str]:
    """Return ``(parsed_state, raw_text)`` without modifying the state file."""
    path = state_path(root)
    try:
        raw_bytes = path.read_bytes()
    except FileNotFoundError as exc:
        raise StateFileMissing(f"未找到状态文件: {path}") from exc
    except OSError as exc:
        raise StateFileError(f"无法读取状态文件 {path}: {exc}") from exc
    try:
        raw_text = raw_bytes.decode("utf-8-sig")
    except UnicodeDecodeError as exc:
        raise StateFileError(f"状态文件不是 UTF-8: {path}") from exc
    try:
        data = json.loads(raw_text)
    except json.JSONDecodeError as exc:
        raise StateFileError(f"状态 JSON 解析失败: {exc}") from exc
    if not isinstance(data, dict):
        raise StateFileError("状态 JSON 顶层必须是对象")

    nonce = data.get("nonce")
    if not _is_int(nonce) or not 1 <= nonce <= MAX_NONCE:
        raise StateFileError(f"state.nonce 必须是 1..{MAX_NONCE} 的整数")
    updated = data.get("updated")
    if not _is_number(updated):
        raise StateFileError("state.updated 必须是有限的 Unix 秒数")
    if "mode" in data:
        mode = data["mode"]
        if not _is_int(mode) or mode not in (MODE_OFF, MODE_CARD, MODE_TOOL):
            raise StateFileError("state.mode 必须是 0、1 或 2")
    if "skill" in data:
        skill = data["skill"]
        if not _is_int(skill) or not 0 <= skill <= 10:
            raise StateFileError("state.skill 必须是 0..10 的整数")
    if "mode" in data and "skill" in data:
        _validate_mode_skill(data["mode"], data["skill"], StateFileError)
    for key in ("target", "second"):
        if key in data and not _is_int(data[key]):
            raise StateFileError(f"state.{key} 必须是整数")
    if "event" in data and not isinstance(data["event"], str):
        raise StateFileError("state.event 必须是字符串")
    return data, raw_text


def wait_for_state(
    root: Path, nonce: int, timeout: float, poll_interval: float = POLL_INTERVAL
) -> tuple[Optional[dict], Optional[str]]:
    """Wait for a valid state with the same nonce. Returns ``(state, error)``."""
    if timeout <= 0:
        return None, "未启用等待"
    deadline = time.monotonic() + timeout
    last_error = None
    while True:
        try:
            state, _raw = read_state(root)
        except StateFileError as exc:
            last_error = str(exc)
        else:
            if state["nonce"] == nonce:
                return state, None
            last_error = f"当前 state.nonce={state['nonce']}，等待 nonce={nonce}"
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return None, last_error or "未收到同 nonce 的状态"
        time.sleep(min(poll_interval, remaining))


def _state_summary(state: dict) -> str:
    return (
        f"nonce={state['nonce']} event={state.get('event', '?')} "
        f"mode={state.get('mode', '?')} skill={state.get('skill', '?')} "
        f"target={state.get('target', '?')} second={state.get('second', '?')} "
        f"updated={state['updated']} ({format_time(float(state['updated']))})"
    )


def status_report(root: Path, now: Optional[float] = None) -> tuple[int, list[str]]:
    """Build status lines and an exit code: 0 only for a fresh, matching state."""
    now = time.time() if now is None else now
    cmd_path = command_path(root)
    st_path = state_path(root)
    lines: list[str] = []

    cmd = None
    cmd_error = None
    try:
        cmd = read_command(root)
    except CommandFileMissing:
        pass
    except CommandFileError as exc:
        cmd_error = str(exc)

    if cmd is not None:
        lines.append(
            f"命令: {describe_command(cmd.mode, cmd.skill)} "
            f"(nonce={cmd.nonce}, 过期时间={format_time(cmd.expires)})"
        )
    elif cmd_error:
        lines.append(f"命令文件无效: {cmd_error}")

    try:
        state, raw_text = read_state(root)
    except StateFileMissing:
        lines.insert(0, f"状态: 无状态（未找到 {st_path}；VR 层可能尚未运行）")
        if cmd is not None and now >= cmd.expires:
            lines.append(f"注意: 命令已过期（{format_time(cmd.expires)}）")
        return 1, lines
    except StateFileError as exc:
        lines.insert(0, f"状态: 状态文件无效（{st_path}：{exc}）")
        return 1, lines

    lines.append(f"状态文件: {st_path}")
    lines.append(f"JSON: {raw_text.rstrip(chr(13) + chr(10))}")
    lines.append(f"状态字段: {_state_summary(state)}")

    if cmd_error:
        lines.insert(0, f"状态: 未运行（命令文件无效：{cmd_error}）")
        return 1, lines
    if cmd is None:
        lines.insert(0, f"状态: 未运行（未找到命令文件 {cmd_path}）")
        return 1, lines
    if now >= cmd.expires:
        lines.insert(0, f"状态: 已过期（命令于 {format_time(cmd.expires)} 过期）")
        return 1, lines
    if state["nonce"] != cmd.nonce:
        lines.insert(
            0,
            f"状态: 未运行（state.nonce={state['nonce']} 与 "
            f"cmd.nonce={cmd.nonce} 不一致）",
        )
        return 1, lines
    if "mode" in state and state["mode"] != cmd.mode:
        lines.insert(
            0,
            f"状态: 未运行（state.mode={state['mode']} 与 cmd.mode={cmd.mode} 不一致）",
        )
        return 1, lines
    if "skill" in state and state["skill"] != cmd.skill:
        lines.insert(
            0,
            f"状态: 未运行（state.skill={state['skill']} 与 cmd.skill={cmd.skill} 不一致）",
        )
        return 1, lines
    age = now - float(state["updated"])
    if age > STATE_STALE_AFTER:
        lines.insert(
            0,
            f"状态: 未运行（state 已 {age:.1f} 秒未更新，"
            f"超过 {STATE_STALE_AFTER:g} 秒阈值）",
        )
        return 1, lines
    remaining = max(0, int(cmd.expires - now))
    lines.insert(
        0,
        f"状态: 运行中（{describe_command(cmd.mode, cmd.skill)}，nonce={cmd.nonce}）",
    )
    lines.append(f"剩余有效期: {remaining} 秒")
    return 0, lines


def _add_common_options(parser: argparse.ArgumentParser, *, suppress: bool) -> None:
    default = argparse.SUPPRESS if suppress else None
    parser.add_argument(
        "--root",
        metavar="PATH",
        default=default if suppress else str(DEFAULT_ROOT),
        help="游戏模组根目录（默认: 脚本所在目录）",
    )
    parser.add_argument(
        "--minutes",
        type=int,
        metavar="N",
        default=default,
        help=f"命令有效期分钟数，{MIN_MINUTES}..{MAX_MINUTES}（默认 {DEFAULT_MINUTES}）",
    )
    parser.add_argument(
        "--wait",
        type=float,
        metavar="SECONDS",
        default=default if suppress else 0.0,
        help="等待同 nonce 的新状态秒数，默认不等待",
    )


def build_parser() -> argparse.ArgumentParser:
    epilog = "卡号: " + "；".join(
        f"{number} {info['name']}" for number, info in SKILLS.items()
    )
    parser = argparse.ArgumentParser(
        prog="table_debug.py",
        description="AI 调试模式本地客户端：通过 out/table_debug.cmd 控制 VR 层。",
        epilog=epilog + "\n示例: python table_debug.py card 1 --wait 2",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    _add_common_options(parser, suppress=False)
    subparsers = parser.add_subparsers(
        dest="command",
        metavar="{card,tool,reset,off,status}",
        required=True,
    )
    for name, aliases, help_text in COMMAND_SPECS:
        sub = subparsers.add_parser(
            name,
            aliases=list(aliases),
            help=help_text,
            description=help_text,
        )
        sub.set_defaults(action=name)
        if name in ("card", "tool"):
            sub.add_argument(
                "skill",
                nargs="?",
                metavar="卡号|别名",
                help="1..10 或中文/英文卡牌名",
            )
        _add_common_options(sub, suppress=True)
    return parser


def _run_status(root: Path, wait_seconds: float) -> int:
    if wait_seconds > 0:
        try:
            cmd = read_command(root)
        except CommandFileError:
            cmd = None
        if cmd is not None:
            state, error = wait_for_state(root, cmd.nonce, wait_seconds)
            if state is None:
                print(
                    f"等待状态超时（nonce={cmd.nonce}，已等待 {wait_seconds:g} 秒）："
                    f"{error}",
                    file=sys.stderr,
                )
                return 1
    code, lines = status_report(root)
    print("\n".join(lines))
    return code


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    action = args.action
    root = Path(args.root).expanduser().resolve()

    wait_seconds = args.wait
    if not math.isfinite(wait_seconds) or wait_seconds < 0:
        parser.error("--wait 必须是非负有限秒数")

    if action == "status":
        if args.minutes is not None:
            parser.error("status 不接受 --minutes")
        return _run_status(root, wait_seconds)

    minutes = DEFAULT_MINUTES if args.minutes is None else args.minutes
    if not MIN_MINUTES <= minutes <= MAX_MINUTES:
        parser.error(
            f"--minutes 必须在 {MIN_MINUTES}..{MAX_MINUTES} 之间"
        )

    previous_nonce = None
    if action == "card":
        if args.skill is None:
            parser.error("card 需要卡号 1..10 或卡牌名称/别名")
        try:
            skill = parse_skill(args.skill)
        except ValueError as exc:
            parser.error(str(exc))
        mode = MODE_CARD
    elif action == "tool":
        if args.skill is None:
            parser.error("tool 需要卡号 1..10 或卡牌名称/别名")
        try:
            skill = parse_skill(args.skill)
        except ValueError as exc:
            parser.error(str(exc))
        mode = MODE_TOOL
    elif action == "off":
        mode = MODE_OFF
        skill = 0
    else:  # reset
        try:
            old = read_command(root)
        except CommandFileError as exc:
            print(f"重置失败：{exc}", file=sys.stderr)
            return 1
        mode = old.mode
        skill = old.skill
        previous_nonce = old.nonce

    nonce = new_nonce(previous_nonce)
    expires = int(time.time()) + minutes * 60
    try:
        target = write_command(root, nonce, mode, skill, expires)
    except (OSError, ValueError) as exc:
        print(f"写入命令失败：{exc}", file=sys.stderr)
        return 1

    print(
        f"已写入 {target}：{describe_command(mode, skill)}，"
        f"nonce={nonce}，过期时间={format_time(expires)}（{minutes} 分钟）"
    )

    if wait_seconds > 0:
        state, error = wait_for_state(root, nonce, wait_seconds)
        if state is None:
            print(
                f"等待状态超时（nonce={nonce}，已等待 {wait_seconds:g} 秒）：{error}",
                file=sys.stderr,
            )
            return 1
        print(f"等待成功：收到同 nonce 的新状态（{_state_summary(state)}）")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
