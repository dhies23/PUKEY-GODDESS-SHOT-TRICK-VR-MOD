#!/usr/bin/env python3
"""道具静态资源只读检查；仅依赖 Python 标准库，不启动 Blender/游戏。

检查 art/sources.json 的原画副本、可选的 ../../GameAssets 原件，以及
art/Table.pvm 的 PVM2 布局、逻辑纹理映射和浮点几何数据。
"""
from __future__ import annotations

import sys

sys.dont_write_bytecode = True

import hashlib
import json
import math
import re
import struct
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath


HERE = Path(__file__).resolve().parent
HEADER = struct.Struct("<4sIII")
RANGE = struct.Struct("<5I")
VERTEX = struct.Struct("<8f")
NAME_BYTES = 112
assert (HEADER.size, RANGE.size, VERTEX.size) == (16, 20, 32)

# 与渲染器 held_props.h 和 Blender 导出器的纹理数量上限保持一致。
MIN_TEXTURES = 19
MAX_TEXTURES = 64
MAX_PARTS = 256
MAX_VERTICES = 600000
POSITION_LIMIT_M = 0.19
NORMAL_EPSILON = 1.0e-4
UV_EPSILON = 1.0e-4
MIN_TRIANGLE_AREA_M2 = 1.0e-15
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")

# 0.8.3 硬币回归：PVM 顶点单位是米，局部 +Z 是白色骷髅 TYPEA 面。
# TYPEB 除 -Z 面外还包住侧壁（侧壁顶点可到局部 +Z），必须按三角法线判面。
COIN_KIND = 9
COIN_DIAMETER_M = 0.030
COIN_THICKNESS_M = 0.003
COIN_SIZE_TOLERANCE_M = 5.0e-5  # ±0.05 mm，只容忍“约”和浮点导出误差
COIN_FACE_EPS = 1.0e-6  # 绕序法线 |n_z| 不超过此值视为侧壁

# Mode: Solid, Front, Glass, Wine, Flame, Decal, Plunger
SOLID, FRONT, GLASS_MODE, WINE_MODE, FLAME_MODE, DECAL, PLUNGER_MODE, SHARD_MODE, SPILL_MODE = range(9)
REQUIRED_MODES = frozenset((FRONT, GLASS_MODE, WINE_MODE, FLAME_MODE, PLUNGER_MODE))
MODE_LABELS = {
    SOLID: "opaque/Solid",
    FRONT: "card/Front",
    GLASS_MODE: "glass/Glass",
    WINE_MODE: "liquid/Wine",
    FLAME_MODE: "fire/Flame",
    DECAL: "decal/Decal",
    PLUNGER_MODE: "plunger/Plunger",
    SHARD_MODE: "shard/Glass",
    SPILL_MODE: "spill/Wine",
}

# cards_model.py: BACK 加十八张牌牌面，顺序也是运行期 kind=2 的牌面索引。
BACK = "T_CARD_I_99_Background.uasset.png"
SKILL_FRONTS = (
    "T_CARD_I_00_Check_010_LEVEL1.uasset.png",
    "T_CARD_I_00_Twohand_020_LEVEL1.uasset.png",
    "T_CARD_I_01_Cooldown_030_LEVEL1.uasset.png",
    "T_CARD_I_01_Demonblessing_090_LEVEL1.uasset.png",
    "T_CARD_I_01_Madnessbell_060_LEVEL1.uasset.png",
    "T_CARD_I_01_Breakthrough_080_LEVEL1.uasset.png",
    "T_CARD_I_01_Doping_110_LEVEL1.uasset.png",
    "T_CARD_I_01_Heavenhell_050_LEVEL1.uasset.png",
    "T_CARD_I_01_Pukeykiss_070_LEVEL1.uasset.png",
    "T_CARD_I_01_Resetshot_100_LEVEL1.uasset.png",
)
SKILL_FRONTS += tuple([f"T_CARD_I_02_{name}_LEVEL{level}.uasset.png"
    for name in ("Demonliver_500", "Baddrunk_510") for level in range(1, 5)])
CARD_POOL = (BACK,) + SKILL_FRONTS
SKILL_LABELS = (
    "Check", "Twohand", "Cooldown", "Demonblessing", "Madnessbell",
    "Breakthrough", "Doping", "Heavenhell", "Pukeykiss", "Resetshot",
)

# tools_model.py / cards_model.py 中的道具纹理。
GLASS = "T_GLASS_A_TYPEB_0001.uasset.png"
HAMMER = "T_PLAYER_HAMMER_A_000012.png"
LIGHTER = "T_PLAYER_LIGHTER_A_000012.png"
FLAME = "T_PLAYER_LIGHTER_A_000045.png"
PICK = "T_PLAYER_ICEPICK_A_000012.png"
DOSE = "T_PLAYER_DOPING_A_000034.png"
KEY = "T_KEY_I_01_GoldKey.uasset.png"
HEADS = "T_COINFLIP_I_TYPEA.uasset.png"
TAILS = "T_COINFLIP_I_TYPEB.uasset.png"
BELL = "T_PLAYER_BELL_A_000012.png"

# 每个 (kind, mode) 的材质的语义纹理。kind=2/Front 的 p.image 是导出时的
# 首张牌面占位（Check）；真正绘制时由 held_props.h 按实例牌值选择 CARD_POOL[1..18]。
ALLOWED_TEXTURES = {
    (1, SOLID): frozenset((GLASS,)),
    (1, GLASS_MODE): frozenset((GLASS,)),
    (1, WINE_MODE): frozenset((GLASS,)),
    (2, SOLID): frozenset((BACK,)),
    (2, FRONT): frozenset((SKILL_FRONTS[0],)),
    (3, SOLID): frozenset((PICK,)),
    (4, SOLID): frozenset((BELL,)),
    (5, SOLID): frozenset((LIGHTER,)),
    (5, FLAME_MODE): frozenset((FLAME,)),
    (6, SOLID): frozenset((DOSE,)),
    (6, PLUNGER_MODE): frozenset((DOSE,)),
    (7, SOLID): frozenset((KEY,)),
    (8, SOLID): frozenset((HAMMER,)),
    (9, SOLID): frozenset((HEADS, TAILS)),
    (42, SOLID): frozenset(("GUI_Item_340pxSQ_StuffedAnimal.uasset.png",)),
    (10, SOLID): frozenset(('T_PLAYER_RESETSHOT_A_000034.png',)),
}
ALLOWED_TEXTURES.update({(i, SHARD_MODE): frozenset((GLASS,)) for i in range(11,39)})
ALLOWED_TEXTURES.update({(i, SPILL_MODE): frozenset((GLASS,)) for i in range(39,42)})
ALL_ROLES = frozenset().union(*ALLOWED_TEXTURES.values())


@dataclass(frozen=True)
class Part:
    kind: int
    mode: int
    image: int
    first: int
    num: int


@dataclass
class Audit:
    errors: list[str] = field(default_factory=list)
    lines: list[tuple[str, str]] = field(default_factory=list)
    summary: dict | None = None


def _sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _safe_flat_name(value: object) -> bool:
    return (
        isinstance(value, str)
        and bool(value)
        and value not in (".", "..")
        and ".." not in value
        and not any(ch in value for ch in "/\\:")
    )


def _relative_posix(value: object) -> PurePosixPath | None:
    if not isinstance(value, str) or not value or "\\" in value or ":" in value:
        return None
    pieces = value.split("/")
    if any(piece in ("", ".", "..") for piece in pieces):
        return None
    path = PurePosixPath(value)
    return path if not path.is_absolute() else None


def load_manifest(path: Path, errors: list[str]) -> dict | None:
    try:
        raw = path.read_bytes()
    except OSError as exc:
        errors.append(f"无法读取 art/sources.json：{exc}")
        return None
    try:
        doc = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        errors.append(f"art/sources.json 不是合法 UTF-8 JSON：{exc}")
        return None
    if not isinstance(doc, dict):
        errors.append("art/sources.json 顶层必须是对象")
        return None
    return doc


def verify_originals(
    manifest: dict,
    art_dir: Path,
    game_dir: Path,
    errors: list[str],
    lines: list[tuple[str, str]],
) -> None:
    files = manifest.get("files")
    if not isinstance(files, dict) or not files:
        errors.append("art/sources.json 的 files 必须是非空对象")
        return
    copies_dir = art_dir / "originals"
    records: list[tuple[str, PurePosixPath]] = []
    good = 0
    failed_before = len(errors)

    for key, entry in files.items():
        if not _safe_flat_name(key):
            errors.append(f"art/sources.json 原画键名不安全：{key!r}")
            continue
        if not isinstance(entry, dict):
            errors.append(f"原画 {key} 的记录必须是对象")
            continue
        expected = entry.get("sha256")
        if not isinstance(expected, str) or SHA256_RE.fullmatch(expected) is None:
            errors.append(f"原画 {key} 的 sha256 不是 64 位小写十六进制")
        rel = _relative_posix(entry.get("path"))
        if rel is None:
            errors.append(f"原画 {key} 的 path 不是安全的相对 POSIX 路径")
        copy_path = copies_dir / key
        try:
            data = copy_path.read_bytes()
        except OSError as exc:
            errors.append(f"原画副本无法读取 {key}：{exc}")
            continue
        if data[:8] != PNG_SIGNATURE:
            errors.append(f"原画副本不是 PNG：{key}")
        actual = _sha256(data)
        if actual != expected:
            errors.append(f"原画副本 SHA-256 不符 {key}：清单 {expected!r}，实际 {actual}")
        else:
            good += 1
        if rel is not None:
            records.append((key, rel))

    if len(errors) == failed_before:
        lines.append(("PASS", f"原画副本 SHA-256：{good}/{len(files)} 张与 art/sources.json 一致"))

    # 这是可选的本地开发原件；整理解压环境可以没有这个目录。
    if not game_dir.exists():
        lines.append(("SKIP", "可选本地 ../../GameAssets 未提供；已跳过原件逐字节对照（随包副本 SHA 已核对）"))
        return
    if not game_dir.is_dir():
        errors.append(f"可选原件路径存在但不是目录：{game_dir}")
        return

    external_before = len(errors)
    compared = 0
    game_root = game_dir.resolve()
    for key, rel in records:
        try:
            source_path = (game_dir.joinpath(*rel.parts)).resolve(strict=True)
        except OSError:
            errors.append(f"本地 GameAssets 原件缺失：{key} ({rel})")
            continue
        try:
            source_path.relative_to(game_root)
        except ValueError:
            errors.append(f"本地 GameAssets 原画越出根目录：{key} ({rel})")
            continue
        try:
            source_bytes = source_path.read_bytes()
            copy_bytes = (copies_dir / key).read_bytes()
        except OSError as exc:
            errors.append(f"本地原件/副本无法读取 {key}：{exc}")
            continue
        if source_bytes != copy_bytes:
            errors.append(f"GameAssets 原件与随包副本不逐字节一致：{key} ({rel})")
        else:
            compared += 1
    if len(errors) == external_before:
        lines.append(("PASS", f"可选本地 ../../GameAssets：{compared}/{len(records)} 张原件与随包副本逐字节一致"))


def _record_geo_issue(issues: dict[str, tuple[int, str]], category: str, detail: str) -> None:
    count, first = issues.get(category, (0, detail))
    issues[category] = (count + 1, first)


def check_coin_regression(
    raw: bytes,
    parts: list[Part],
    names: list[str],
    payload_base: int,
    n_vertices: int,
    errors: list[str],
) -> dict | None:
    """kind=9 回归：实测直径/厚度，并按绕序法线判局部 +Z/-Z 面的纹理归属。

    TYPEB(TAILS，红色恶魔) 既覆盖 -Z 面也覆盖侧壁，侧壁顶点最高到局部 +Z，
    所以不能按单个顶点的 z 正负判面。这里对每个三角用 (b-a)x(c-a) 的 Z 分量
    区分朝 +Z 的面、朝 -Z 的面和 |n_z|≈0 的侧壁，再对照 PVM 名称表的纹理名。
    """
    coin_parts = [
        (index, part, names[part.image])
        for index, part in enumerate(parts)
        if part.kind == COIN_KIND and 0 <= part.image < len(names)
    ]
    if not coin_parts:
        errors.append("kind=9 硬币回归：没有带有效纹理名的硬币分组")
        return None

    positions: list[tuple[float, float, float]] = []
    counts = {name: Counter() for name in (HEADS, TAILS)}
    face_z = {name: {"+Z": [], "-Z": [], "side": []} for name in (HEADS, TAILS)}
    for part_index, part, texture in coin_parts:
        if part.first > n_vertices or part.num > n_vertices - part.first:
            errors.append(
                f"kind=9 硬币回归：分组[{part_index}] 顶点区间 first={part.first}, num={part.num} "
                "越界，无法测量"
            )
            return None
        corners = [
            VERTEX.unpack_from(raw, payload_base + (part.first + local) * VERTEX.size)
            for local in range(part.num)
        ]
        if any(not all(math.isfinite(value) for value in v[:3]) for v in corners):
            errors.append(
                f"kind=9 硬币回归：分组[{part_index}] 含非有限坐标顶点，无法测量"
            )
            return None
        positions.extend((v[0], v[1], v[2]) for v in corners)
        if texture not in counts:
            errors.append(
                f"kind=9 硬币回归：纹理 {texture!r} 不是 TYPEA/TYPEB 硬币原画，无法判面"
            )
            continue
        for local in range(0, len(corners) - len(corners) % 3, 3):
            a, b, c = corners[local : local + 3]
            abx, aby, abz = b[0] - a[0], b[1] - a[1], b[2] - a[2]
            acx, acy, acz = c[0] - a[0], c[1] - a[1], c[2] - a[2]
            cx = aby * acz - abz * acy
            cy = abz * acx - abx * acz
            cz = abx * acy - aby * acx
            length = math.sqrt(cx * cx + cy * cy + cz * cz)
            if not math.isfinite(length) or length <= 0.0:
                errors.append(
                    f"kind=9 硬币回归：分组[{part_index}] 顶点 {part.first + local} "
                    "起的三角退化，无法按绕序法线判面"
                )
                continue
            nz = cz / length
            face = "+Z" if nz > COIN_FACE_EPS else "-Z" if nz < -COIN_FACE_EPS else "side"
            counts[texture][face] += 1
            face_z[texture][face].extend((a[2], b[2], c[2]))

    if not positions:
        errors.append("kind=9 硬币回归：没有可测量的顶点")
        return None
    xs = [p[0] for p in positions]
    ys = [p[1] for p in positions]
    zs = [p[2] for p in positions]
    span_x = max(xs) - min(xs)
    span_y = max(ys) - min(ys)
    diameter = 2.0 * max(math.hypot(x, y) for x, y in zip(xs, ys))
    thickness = max(zs) - min(zs)
    tolerance_mm = COIN_SIZE_TOLERANCE_M * 1000.0
    if abs(diameter - COIN_DIAMETER_M) > COIN_SIZE_TOLERANCE_M:
        errors.append(
            f"kind=9 硬币直径实测 {diameter * 1000.0:.3f} mm，应为约 "
            f"{COIN_DIAMETER_M * 1000.0:g} mm（±{tolerance_mm:g} mm）"
        )
    if (
        abs(span_x - COIN_DIAMETER_M) > COIN_SIZE_TOLERANCE_M
        or abs(span_y - COIN_DIAMETER_M) > COIN_SIZE_TOLERANCE_M
    ):
        errors.append(
            f"kind=9 硬币 X/Y 跨度实测 {span_x * 1000.0:.3f}/{span_y * 1000.0:.3f} mm，"
            f"圆面应位于局部 XY 平面且均约为 {COIN_DIAMETER_M * 1000.0:g} mm（±{tolerance_mm:g} mm）"
        )
    if abs(thickness - COIN_THICKNESS_M) > COIN_SIZE_TOLERANCE_M:
        errors.append(
            f"kind=9 硬币沿局部 Z 的厚度实测 {thickness * 1000.0:.3f} mm，应为约 "
            f"{COIN_THICKNESS_M * 1000.0:g} mm（±{tolerance_mm:g} mm）"
        )

    heads, tails = counts[HEADS], counts[TAILS]
    if heads["+Z"] == 0:
        errors.append("kind=9 硬币回归：局部 +Z 面缺少朝 +Z 的 TYPEA(HEADS，白色骷髅) 三角")
    if heads["-Z"] or heads["side"]:
        errors.append(
            f"kind=9 硬币回归：TYPEA(HEADS，白色骷髅) 应只在局部 +Z 面，实际另有 "
            f"-Z 朝向 {heads['-Z']} 个、侧壁 {heads['side']} 个三角"
        )
    if tails["-Z"] == 0:
        errors.append("kind=9 硬币回归：局部 -Z 面缺少朝 -Z 的 TYPEB(TAILS，红色恶魔) 三角")
    if tails["+Z"]:
        errors.append(
            f"kind=9 硬币回归：朝 +Z 的面出现 TYPEB(TAILS) {tails['+Z']} 个三角，应为 TYPEA(HEADS)"
        )
    if tails["side"] == 0:
        errors.append(
            "kind=9 硬币回归：TYPEB(TAILS，红色恶魔) 应同时包覆侧壁，实际没有法线垂直于 Z 的侧壁三角"
        )
    top_z = face_z[HEADS]["+Z"]
    bottom_z = face_z[TAILS]["-Z"]
    if top_z and min(top_z) <= 0.0:
        errors.append(
            f"kind=9 硬币回归：朝 +Z 的 TYPEA 面未全部位于局部 +Z 半空间，最低 z={min(top_z) * 1000.0:.3f} mm"
        )
    if bottom_z and max(bottom_z) >= 0.0:
        errors.append(
            f"kind=9 硬币回归：朝 -Z 的 TYPEB 面未全部位于局部 -Z 半空间，最高 z={max(bottom_z) * 1000.0:.3f} mm"
        )

    side_z = face_z[TAILS]["side"]
    return {
        "diameter_mm": diameter * 1000.0,
        "span_x_mm": span_x * 1000.0,
        "span_y_mm": span_y * 1000.0,
        "thickness_mm": thickness * 1000.0,
        "z_min_mm": min(zs) * 1000.0,
        "z_max_mm": max(zs) * 1000.0,
        "faces": {"TYPEA": dict(heads), "TYPEB": dict(tails)},
        "typeb_side_z_max_mm": max(side_z) * 1000.0 if side_z else float("nan"),
    }


def check_pvm(raw: bytes, manifest: dict | None, errors: list[str]) -> dict | None:
    """只读解析并验证 PVM2；所有总数从文件头、分组和清单实测。"""
    list_before = len(errors)
    size = len(raw)
    if size < HEADER.size:
        errors.append(f"Table.pvm 太短：{size} 字节，不足 PVM2 头")
        return None
    magic, n_images, n_parts, n_vertices = HEADER.unpack_from(raw, 0)
    if magic != b"PVM2":
        errors.append(f"Table.pvm 魔数错误：{magic!r}，应为 b'PVM2'")
    if not (
        size
        == HEADER.size
        + n_images * NAME_BYTES
        + n_parts * RANGE.size
        + n_vertices * VERTEX.size
    ):
        expected = (
            HEADER.size
            + n_images * NAME_BYTES
            + n_parts * RANGE.size
            + n_vertices * VERTEX.size
        )
        errors.append(
            f"Table.pvm 长度错误：实际 {size} 字节，按头应为 {expected} 字节（截断/尾随/计数不符）"
        )

    if n_images < MIN_TEXTURES:
        errors.append(f"纹理数 {n_images} 小于运行期下限 {MIN_TEXTURES}")
    if n_images > MAX_TEXTURES:
        errors.append(f"纹理数 {n_images} 超过道具表上限 {MAX_TEXTURES}（运行期总上限为 64）")
    if not (1 <= n_parts <= MAX_PARTS):
        errors.append(f"分组数 {n_parts} 不在 1..{MAX_PARTS}")
    if not (1 <= n_vertices <= MAX_VERTICES):
        errors.append(f"顶点数 {n_vertices} 不在 1..{MAX_VERTICES}")
    if n_vertices % 3:
        errors.append(f"顶点数 {n_vertices} 不是 3 的倍数")
    if not (
        HEADER.size + n_images * NAME_BYTES + n_parts * RANGE.size <= size
    ):
        # 表头本身不可信或文件不足以容纳名称表/分组表；不再猜偏移读几何。
        return None

    names: list[str] = []
    seen_names: set[str] = set()
    name_base = HEADER.size
    for index in range(n_images):
        slot = raw[name_base + index * NAME_BYTES : name_base + (index + 1) * NAME_BYTES]
        nul = slot.find(b"\x00")
        if slot[-1] != 0:
            errors.append(f"纹理名[{index}] 第 112 字节不是 NUL")
        if nul <= 0:
            errors.append(f"纹理名[{index}] 为空或缺少 NUL 终止")
            name = f"<invalid-{index}>"
        else:
            if any(slot[nul:]):
                errors.append(f"纹理名[{index}] 的 NUL 之后存在非零填充")
            try:
                name = slot[:nul].decode("ascii")
            except UnicodeDecodeError:
                errors.append(f"纹理名[{index}] 不是 ASCII：{slot[:nul]!r}")
                name = f"<invalid-{index}>"
            if not _safe_flat_name(name) or any(not 0x20 <= ord(ch) <= 0x7E for ch in name):
                errors.append(f"纹理名[{index}] 不安全或为空：{name!r}")
        if name in seen_names:
            errors.append(f"纹理名重复：{name!r}")
        seen_names.add(name)
        names.append(name)

    range_base = name_base + n_images * NAME_BYTES
    payload_base = range_base + n_parts * RANGE.size
    parts = [
        Part(*RANGE.unpack_from(raw, range_base + index * RANGE.size))
        for index in range(n_parts)
    ]

    used_vertices = 0
    parts_present: set[tuple[int, int]] = set()
    kinds_seen: set[int] = set()
    modes_seen: set[int] = set()
    mode_triangles: Counter[int] = Counter()
    kind_triangles: Counter[int] = Counter()
    pair_roles: dict[tuple[int, int], set[str]] = defaultdict(set)
    rendered_indices: set[int] = set()
    authored_keys: list[tuple[int, int, int]] = []

    for index, part in enumerate(parts):
        label = f"分组[{index}]"
        before = used_vertices
        used_vertices += part.num
        authored_keys.append((part.kind, part.mode, part.image))
        if not (1 <= part.kind <= 42):
            errors.append(f"{label} kind={part.kind} 越出 1..42")
        else:
            kinds_seen.add(part.kind)
        if not (0 <= part.mode <= SPILL_MODE):
            errors.append(f"{label} mode={part.mode} 越出 0..6")
        else:
            modes_seen.add(part.mode)
        if part.mode == FRONT and part.kind != 2:
            errors.append(f"{label} Front 模式只能属于 kind=2，实际 kind={part.kind}")
        if part.image >= n_images:
            errors.append(f"{label} 纹理索引 {part.image} 越界（0..{n_images - 1}）")
        if part.first != before:
            errors.append(f"{label} first={part.first}，应为连续累计顶点偏移 {before}")
        if part.num == 0:
            errors.append(f"{label} num=0，不允许空分组")
        if part.num % 3:
            errors.append(f"{label} num={part.num} 不是 3 的倍数")
        if part.num > n_vertices - before:
            errors.append(f"{label} num={part.num} 超出剩余顶点 {max(0, n_vertices - before)}")

        valid_pair = 1 <= part.kind <= 42 and 0 <= part.mode <= SPILL_MODE
        if valid_pair:
            pair = (part.kind, part.mode)
            parts_present.add(pair)
            if part.num % 3 == 0:
                mode_triangles[part.mode] += part.num // 3
                kind_triangles[part.kind] += part.num // 3

            if part.image < n_images:
                actual_name = names[part.image]
                allowed = ALLOWED_TEXTURES.get(pair)
                if allowed is None:
                    errors.append(
                        f"{label} 非预期 kind/mode=({part.kind},{part.mode})；{MODE_LABELS.get(part.mode, part.mode)}"
                    )
                elif actual_name not in allowed:
                    errors.append(
                        f"{label} kind={part.kind} {MODE_LABELS[part.mode]} 纹理索引 {part.image} "
                        f"指向 {actual_name!r}，应为 {'/'.join(sorted(allowed))!r}"
                    )
                else:
                    pair_roles[pair].add(actual_name)
                # Front 真正采样的是 textures[m.card]；其它模式采样 textures[p.image]。
                if part.mode != FRONT:
                    rendered_indices.add(part.image)

    if n_vertices % 3:
        errors.append(f"分组实际顶点数 {used_vertices}（头声明 {n_vertices}）不是 3 的倍数")
    if used_vertices != n_vertices:
        errors.append(f"分组顶点数累计 {used_vertices} 与文件头 {n_vertices} 不符")
    if not (1 <= n_parts <= MAX_PARTS) or not (1 <= n_vertices <= MAX_VERTICES):
        # 超出运行期数组上限时先报告头计数，不再把不可信区间当合法顶点展开。
        return None
    missing_kinds = sorted(set(range(1, 43)) - kinds_seen)
    if missing_kinds:
        errors.append(f"缺少 kind：{missing_kinds}")
    missing_pairs = sorted(set(ALLOWED_TEXTURES) - parts_present)
    if missing_pairs:
        errors.append(
            "缺少必需 kind/mode 分组："
            + ", ".join(f"({k},{MODE_LABELS[m]})" for k, m in missing_pairs)
        )
    missing_modes = sorted(REQUIRED_MODES - modes_seen)
    if missing_modes:
        errors.append(
            "缺少必需材质模式：" + ", ".join(MODE_LABELS[m] for m in missing_modes)
        )
    if authored_keys != sorted(authored_keys):
        errors.append("分组未按 (kind,mode,image) 升序排列（不符合 table_model.py 导出布局）")
    if len(set(authored_keys)) != len(authored_keys):
        errors.append("存在重复的 (kind,mode,image) 分组键（不符合 table_model.py 导出布局）")
    if size != payload_base + n_vertices * VERTEX.size:
        # 文件被截短或带尾随字节时，无法可靠读取完整顶点表；上方已逐项报告
        # 偏移/范围/计数问题，不再误读几何或校验基于坏数据的几何汇总。
        return None

    # 运行期 card 索引：牌值 2..19 -> textures[1..18]；其它值 -> textures[0]。
    # Front 分组的 p.image 不参与运行期选图，但导出器把它填成首张牌面索引 1。
    if len(names) >= len(CARD_POOL):
        actual_pool = tuple(names[: len(CARD_POOL)])
        if actual_pool != CARD_POOL:
            for pos, (actual_name, wanted) in enumerate(zip(actual_pool, CARD_POOL)):
                if actual_name != wanted:
                    errors.append(
                        f"纹理名[{pos}] 应为 {wanted!r}，实际 {actual_name!r}（牌背/十八张牌顺序）"
                    )
                    break
        for value in range(2, len(CARD_POOL) + 1):
            runtime_index = value - 1
            wanted = SKILL_FRONTS[value - 2]
            if runtime_index >= len(names) or names[runtime_index] != wanted:
                actual_name = names[runtime_index] if runtime_index < len(names) else "<越界>"
                errors.append(
                    f"运行期牌值 {value} 映射索引 {runtime_index} 指向 {actual_name!r}，应为 {wanted!r}"
                )
            else:
                rendered_indices.add(runtime_index)
    else:
        errors.append(f"纹理池不足 {len(CARD_POOL)} 项，无法容纳牌背和十八张牌面")

    # 所有纹理索引都必须被某一有效 kind/mode 或十八张牌面实际使用，
    # 且所有声明的语义角色都必须出现。
    rendered_names = {
        names[index] for index in rendered_indices if 0 <= index < len(names)
    }
    unused_indices = sorted(set(range(n_images)) - rendered_indices)
    if unused_indices:
        errors.append(
            "未被逻辑映射使用的纹理索引："
            + ", ".join(f"{index}={names[index]}" for index in unused_indices)
        )
    missing_roles = sorted(ALL_ROLES - rendered_names)
    if missing_roles:
        errors.append("未覆盖的语义纹理角色：" + ", ".join(missing_roles))
    # 第 9 个 kind 的硬币必须双面齐全；kind=9 只允许 HEADS/TAILS。
    if (9, SOLID) in parts_present and pair_roles.get((9, SOLID)) != {HEADS, TAILS}:
        errors.append("kind=9 硬币必须同时使用 TYPEA(HEADS) 和 TYPEB(TAILS) 两张原画")

    # ---- 几何：逐顶点范围/法线/UV，再逐三角检查面积、绕序与法线方向 ----
    geo_issues: dict[str, tuple[int, str]] = {}
    max_position_norm = 0.0
    max_normal_error = 0.0
    min_area = math.inf
    uv_min = [math.inf, math.inf]
    uv_max = [-math.inf, -math.inf]
    checked_triangles = 0

    for part_index, part in enumerate(parts):
        if part.first > n_vertices or part.num > n_vertices - part.first:
            errors.append(
                f"分组[{part_index}] 顶点区间 first={part.first}, num={part.num} 越出 {n_vertices} 顶点"
            )
            continue
        vertices: list[tuple[float, ...] | None] = []
        all_finite: list[bool] = []
        for local_index in range(part.num):
            global_index = part.first + local_index
            fields = VERTEX.unpack_from(raw, payload_base + global_index * VERTEX.size)
            vertices.append(fields)
            if not all(math.isfinite(value) for value in fields):
                all_finite.append(False)
                _record_geo_issue(
                    geo_issues,
                    "含非有限浮点",
                    f"分组[{part_index}] 顶点 {global_index}：{fields!r}",
                )
                continue
            all_finite.append(True)
            px, py, pz, nx, ny, nz, u, v = fields
            pos_norm_sq = px * px + py * py + pz * pz
            pos_norm = math.sqrt(pos_norm_sq)
            max_position_norm = max(max_position_norm, pos_norm)
            if pos_norm_sq >= POSITION_LIMIT_M * POSITION_LIMIT_M:
                _record_geo_issue(
                    geo_issues,
                    f"位置越界(|p|>={POSITION_LIMIT_M:g}m)",
                    f"分组[{part_index}] 顶点 {global_index}：|p|={pos_norm:.9g}",
                )
            normal_len = math.sqrt(nx * nx + ny * ny + nz * nz)
            normal_error = abs(normal_len - 1.0)
            max_normal_error = max(max_normal_error, normal_error)
            if normal_error > NORMAL_EPSILON:
                _record_geo_issue(
                    geo_issues,
                    "法线非单位长度",
                    f"分组[{part_index}] 顶点 {global_index}：|n|={normal_len:.9g}",
                )
            uv_min[0] = min(uv_min[0], u)
            uv_min[1] = min(uv_min[1], v)
            uv_max[0] = max(uv_max[0], u)
            uv_max[1] = max(uv_max[1], v)
            if not (-UV_EPSILON <= u <= 1.0 + UV_EPSILON and -UV_EPSILON <= v <= 1.0 + UV_EPSILON):
                _record_geo_issue(
                    geo_issues,
                    "UV越界",
                    f"分组[{part_index}] 顶点 {global_index}：uv=({u:.9g},{v:.9g})",
                )

        for local_start in range(0, part.num - part.num % 3, 3):
            checked_triangles += 1
            if not all(all_finite[local_start : local_start + 3]):
                continue
            a, b, c = (vertices[local_start + offset] for offset in range(3))
            abx, aby, abz = b[0] - a[0], b[1] - a[1], b[2] - a[2]
            acx, acy, acz = c[0] - a[0], c[1] - a[1], c[2] - a[2]
            cx = aby * acz - abz * acy
            cy = abz * acx - abx * acz
            cz = abx * acy - aby * acx
            cross_sq = cx * cx + cy * cy + cz * cz
            area = 0.5 * math.sqrt(cross_sq)
            global_start = part.first + local_start
            if not math.isfinite(area) or area <= MIN_TRIANGLE_AREA_M2:
                _record_geo_issue(
                    geo_issues,
                    f"退化三角形(面积<={MIN_TRIANGLE_AREA_M2:g}m^2)",
                    f"分组[{part_index}] 顶点 {global_start} 起的三角形：面积={area:.9g}",
                )
                continue
            min_area = min(min_area, area)
            for vertex in (a, b, c):
                dot = cx * vertex[3] + cy * vertex[4] + cz * vertex[5]
                if dot <= 0.0:
                    _record_geo_issue(
                        geo_issues,
                        "顶点法线与三角绕序不同向",
                        f"分组[{part_index}] 顶点 {global_start} 起的三角形：dot={dot:.9g}",
                    )

    for category, (count, first_detail) in geo_issues.items():
        errors.append(f"几何{category}：{count} 处；首处 {first_detail}")

    total_triangles = n_vertices // 3
    if checked_triangles != sum(part.num // 3 for part in parts):
        errors.append(
            f"实际展开三角数 {checked_triangles} 与分组应得数 {sum(part.num // 3 for part in parts)} 不符"
        )

    coin = check_coin_regression(raw, parts, names, payload_base, n_vertices, errors)

    summary = {
        "size": size,
        "images": names,
        "image_count": n_images,
        "part_count": n_parts,
        "vertex_count": n_vertices,
        "triangle_count": total_triangles,
        "parts": parts,
        "kind_triangles": dict(kind_triangles),
        "mode_triangles": dict(mode_triangles),
        "rendered_indices": sorted(rendered_indices),
        "pvm_sha256": _sha256(raw),
        "coin": coin,
        "max_position_norm": max_position_norm,
        "max_normal_error": max_normal_error,
        "min_area": min_area,
        "uv_min": tuple(uv_min),
        "uv_max": tuple(uv_max),
        "geometry_ok": len(errors) == list_before,
    }
    return summary


def _summary_usable(summary: dict | None) -> bool:
    return (
        isinstance(summary, dict)
        and set(summary)
        >= {"images", "triangle_count", "kind_triangles", "pvm_sha256"}
        and len(summary["kind_triangles"]) == 42
    )


def check_manifest_metadata(
    manifest: dict,
    raw: bytes,
    summary: dict,
    errors: list[str],
) -> None:
    expected_fields = (("format", "PVM2"), ("units", "metres"), ("sourceRoot", "GameAssets"))
    for key, wanted in expected_fields:
        if manifest.get(key) != wanted:
            errors.append(f"art/sources.json 的 {key} 应为 {wanted!r}，实际 {manifest.get(key)!r}")

    actual_sha = _sha256(raw)
    if manifest.get("sha256") != actual_sha:
        errors.append(
            f"art/sources.json 的 PVM SHA-256 不符：清单 {manifest.get('sha256')!r}，实际 {actual_sha}"
        )

    images = summary["images"]
    if manifest.get("images") != images:
        errors.append("art/sources.json 的 images 与 Table.pvm 纹理名（顺序）不一致")
    expected_cards = list(CARD_POOL)
    if manifest.get("cardFronts") != expected_cards:
        errors.append("art/sources.json 的 cardFronts 应为牌背加十八张牌面，且顺序固定")

    triangles = manifest.get("triangles")
    if type(triangles) is not int or triangles != summary["triangle_count"]:
        errors.append(
            f"art/sources.json 的 triangles={triangles!r} 与 PVM 实读 {summary['triangle_count']} 不符"
        )

    models = manifest.get("models")
    if not isinstance(models, dict) or not models:
        errors.append("art/sources.json 的 models 必须是非空对象")
        return
    model_triangles: Counter[int] = Counter()
    for name, metadata in models.items():
        if not isinstance(metadata, dict):
            errors.append(f"models[{name!r}] 必须是对象")
            continue
        kind = metadata.get("kind")
        count = metadata.get("triangles")
        if type(kind) is not int or not (1 <= kind <= 42):
            errors.append(f"models[{name!r}].kind 非法：{kind!r}")
            continue
        if type(count) is not int or count <= 0:
            errors.append(f"models[{name!r}].triangles 非法：{count!r}")
            continue
        model_triangles[kind] += count
    for kind in range(1, 43):
        actual = summary["kind_triangles"].get(kind, 0)
        if model_triangles.get(kind, 0) != actual:
            errors.append(
                f"kind={kind} 的 models 三角汇总 {model_triangles.get(kind, 0)} 与 PVM 分组实得 {actual} 不符"
            )


def _append_pvm_lines(audit: Audit, summary: dict) -> None:
    mode_tris = summary["mode_triangles"]
    audit.lines.append(
        (
            "PASS",
            f"PVM2：{summary['image_count']}/{MAX_TEXTURES} 项纹理、{summary['part_count']} 个连续分组、"
            f"{summary['vertex_count']} 顶点、{summary['triangle_count']} 三角；"
            f"文件 {summary['size']} 字节且边界精确",
        )
    )
    audit.lines.append(
        (
            "PASS",
            "卡片索引：0=牌背；1..10="
            + " -> ".join(SKILL_LABELS),
        )
    )
    audit.lines.append(
        (
            "PASS",
            f"逻辑纹理：11 件道具、28 块杯体碎片和 3 组酒液网格；模式 opaque/Front/Glass/Wine/Flame/Plunger 齐全；"
            f"{len(summary['rendered_indices'])}/{summary['image_count']} 个索引均被有效映射；"
            f"fire {mode_tris.get(FLAME_MODE, 0)} 三角、plunger {mode_tris.get(PLUNGER_MODE, 0)}、"
            f"liquid {mode_tris.get(WINE_MODE, 0)}、glass {mode_tris.get(GLASS_MODE, 0)}",
        )
    )
    audit.lines.append(
        (
            "PASS",
            f"几何：{summary['triangle_count']} 三角非退化（最小面积 {summary['min_area']:.3g} m^2）；"
            f"|p|max={summary['max_position_norm']:.6f} m < {POSITION_LIMIT_M:g} m；"
            f"法线最大长度误差 {summary['max_normal_error']:.3g}；"
            f"UV u=[{summary['uv_min'][0]:.6f}, {summary['uv_max'][0]:.6f}] "
            f"v=[{summary['uv_min'][1]:.6f}, {summary['uv_max'][1]:.6f}]；"
            "三顶点法线均与绕序同向",
        )
    )
    coin = summary.get("coin")
    if coin is not None:
        typea = coin["faces"]["TYPEA"]
        typeb = coin["faces"]["TYPEB"]
        audit.lines.append(
            (
                "PASS",
                f"kind=9 硬币回归：实测直径 Ø{coin['diameter_mm']:.3f} mm"
                f"（X/Y 跨度 {coin['span_x_mm']:.3f}/{coin['span_y_mm']:.3f} mm）、"
                f"厚 {coin['thickness_mm']:.3f} mm（z {coin['z_min_mm']:+.3f}..{coin['z_max_mm']:+.3f} mm）；"
                f"按实际顶点绕序法线判面：局部 +Z 面 {typea.get('+Z', 0)} 三角为 TYPEA(HEADS，白色骷髅)，"
                f"-Z 面 {typeb.get('-Z', 0)} 三角为 TYPEB(TAILS，红色恶魔)，"
                f"侧壁 {typeb.get('side', 0)} 三角亦为 TYPEB"
                f"（侧壁顶点 z 最高 {coin['typeb_side_z_max_mm']:+.3f} mm，不按顶点 z 正负判面）",
            )
        )
    audit.lines.append(
        (
            "PASS",
            "sources.json：PVM SHA-256、images/cardFronts、按实读计算的 triangles、"
            "models 按 kind 的三角汇总全部一致",
        )
    )


def audit_table_art(root: Path = HERE, game_dir: Path | None = None) -> Audit:
    """执行全部只读检查。game_dir=None 时使用 table_model.py 的 ../../GameAssets。"""
    root = Path(root)
    art_dir = root / "art"
    if game_dir is None:
        game_dir = art_dir.parents[2] / "GameAssets"
    result = Audit()

    manifest = load_manifest(art_dir / "sources.json", result.errors)
    if manifest is not None:
        verify_originals(manifest, art_dir, Path(game_dir), result.errors, result.lines)

    raw: bytes | None
    try:
        raw = (art_dir / "Table.pvm").read_bytes()
    except OSError as exc:
        result.errors.append(f"无法读取 art/Table.pvm：{exc}")
        raw = None

    if raw is not None:
        summary = check_pvm(raw, manifest, result.errors)
        result.summary = summary
        if summary is not None:
            if manifest is not None and _summary_usable(summary):
                check_manifest_metadata(manifest, raw, summary, result.errors)
            if len(result.errors) == 0:
                _append_pvm_lines(result, summary)
    return result


def main() -> int:
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except (AttributeError, ValueError):
        pass
    result = audit_table_art()
    print("道具离线资源只读检查（art/sources.json + art/Table.pvm）")
    if result.errors:
        for message in result.errors:
            print(f"[FAIL] {message}")
        print(f"结果：FAIL（{len(result.errors)} 项失败）")
        return 1
    for level, message in result.lines:
        print(f"[{level}] {message}")
    print("结果：PASS（只读检查，未修改任何入参）")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
