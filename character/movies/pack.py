"""Build a verified, uncompressed UE 5.8 movie patch from a staged Movie/Fam tree."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile


MOUNT = "../../../PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/Movie/"
DEFAULT_TOOL = Path(r"K:\vr demon\UE_5.8\Engine\Binaries\Win64\UnrealPak.exe")


def game_paths():
    """Exact relative spellings in the 1.0.2 game archive, including 'Still' and 'CLOSED'."""
    names = """
        BOW_A CHEERS_A_TYPEA CHEERS_A_TYPEA_Still CHEERS_A_TYPEB CHEERS_A_TYPEC_01
        CHEERS_A_TYPEC_02 DRINK_A_KEY DRINK_A_TYPEA_01 DRINK_A_TYPEA_02 DRINK_A_TYPEC_01
        DRINK_A_TYPEC_02 DRINK_B_TYPEA_01 DRINK_B_TYPEA_02 PUKE_A_03 PUKE_A_04 PUKE_A_05
        PUKE_A_06 RESULT_A_TYPEA_02 RESULT_A_TYPEB_02 RESULT_A_TYPEC RULE_CUTIN
        SHUFFLE_A_TYPEB STANDBY_A_TYPEB STANDBY_A_TYPEB_02 STANDBY_A_TYPEC_01
        STANDBY_A_TYPEC_03 STANDBY_A_TYPEC_04 STANDBY_A_TYPEC_05 STANDBY_A_TYPEC_06
        STANDBY_A_TYPEC_07 SUGGEST_A_TYPEA SUGGEST_A_TYPEB SUGGEST_A_TYPEC WIN_A_TYPEB
        YES_A_TYPEA YES_A_TYPEB YES_A_TYPEC
    """
    paths = {"Fam/T_FAM_" + name + ".mp4" for name in names.split()}
    for suffix in [f"{i:02d}" for i in range(1, 16)] + ["MABATAKI", "CLOSE"]:
        name = "T_FAM_STANDBY_A_TYPEA_" + suffix
        folder = name + ("D" if suffix == "CLOSE" else "")
        paths.add(f"Fam/STANDBY_A_TYPEA_20261014/{folder}/{name}.mp4")
    return paths


def collect(root):
    paths = game_paths()
    files = {}
    for path in sorted((root / "Fam").rglob("*")):
        if path.suffix.lower() != ".mp4" or not path.is_file():
            continue
        name = path.relative_to(root).as_posix()
        if name not in paths or not path.resolve().is_relative_to(root):
            raise ValueError(f"Not a 1.0.2 Fam movie path: {name}")
        with path.open("rb") as stream:
            if stream.read(12)[4:8] != b"ftyp":
                raise ValueError(f"Not an MP4: {name}")
        files[MOUNT + name] = path
    if not files:
        raise ValueError(f"No movies in {root / 'Fam'}")
    return files


def unreal(tool, pak, *args):
    command = [tool, pak, *args, "-unattended", "-UTF8Output"]
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, encoding="utf-8", errors="replace")
    if result.returncode:
        raise RuntimeError(result.stdout)
    return result.stdout


def verify(tool, pak, files, output):
    # UE 5.8 and the 1.0.2 game use v12 (UTF-8 directory). v11 is still readable.
    with pak.open("rb") as stream:
        stream.seek(-221, os.SEEK_END)
        flags, magic, version = struct.unpack("<17sII", stream.read(25))
        if any(flags) or magic != 0x5A6F12E1 or version not in (11, 12):
            raise ValueError("Expected an unencrypted v11 or v12 pak")
    unreal(tool, pak, "-Test")
    listing = unreal(tool, pak, "-List")
    match = re.search(r'with mount point "([^"]+)"', listing)
    if not match:
        raise ValueError(listing)
    mount = match[1]
    records = re.findall(r'"([^"]+)" offset: (\d+), size: (\d+) bytes, sha1: \w+, compression: None\.', listing)
    entries = [name for name, _, _ in records]
    if sorted(mount + entry for entry in entries) != sorted(files):
        raise ValueError(f"Wrong mount, file list or compression:\n{listing}")
    for name, offset, size in records:
        if int(size) >= 2048 and int(offset) % 2048:
            raise ValueError(f"Unaligned movie entry: {name}")
    unreal(tool, pak, "-Extract", output)
    contents = {p.relative_to(output).as_posix(): p for p in output.rglob("*") if p.is_file()}
    if sorted(contents) != sorted(entries):
        raise ValueError("Extracted file set differs from index")
    for name, path in contents.items():
        if path.read_bytes() != files[mount + name].read_bytes():
            raise ValueError(f"Readback mismatch: {name}")
    return version


def build(root, target, tool):
    root, target, tool = (Path(p).resolve() for p in (root, target, tool))
    if target.suffix.lower() != ".pak":
        raise ValueError("Output must be a .pak file")
    if not tool.is_file():
        raise FileNotFoundError("Set UNREALPAK to the UE 5.8 UnrealPak.exe path")
    files = collect(root)
    target.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as folder:
        temp = Path(folder)
        response = temp / "movies.txt"
        response.write_text("".join(f'"{path}" "{name}"\n' for name, path in files.items()),
                            encoding="utf-8-sig")
        pak = temp / target.name
        unreal(tool, pak, f"-Create={response}", "-patchpaddingalign=2048")
        version = verify(tool, pak, files, temp / "readback")
        pak.replace(target)
    print(f"Verified {len(files)} movies (v{version}): {target} sha256={hashlib.sha256(target.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="staging directory containing Fam/")
    parser.add_argument("output", type=Path)
    parser.add_argument("--tool", default=os.environ.get("UNREALPAK") or shutil.which("UnrealPak") or DEFAULT_TOOL)
    args = parser.parse_args()
    build(args.root, args.output, args.tool)
