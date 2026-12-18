import os
from pathlib import Path
import re
import sys
from typing import NamedTuple

EXE_NAME = "PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe"
APP_ID = "4150720"


class GameBuild(NamedTuple):
    steam: int
    objects: int
    selector: int
    selector_class: int
    glass: int


BUILDS = {
    0xe5534ab5: GameBuild(27263398, 0x891db00, 0x7858c00, 0x8afbf48, 0x7907f90),
    0x8ed99cff: GameBuild(27430232, 0x891bb00, 0x78579f0, 0x8af9f48, 0x7907000),
}


def detect_build(path):
    with open(path, 'rb') as exe:
        header = exe.read(64)
        offset = int.from_bytes(header[60:64], 'little')
        if header[:2] != b'MZ' or not 64 <= offset <= 4096:
            return None
        exe.seek(offset)
        pe = exe.read(84)
    if len(pe) != 84 or pe[:6] != b'PE\0\0\x64\x86' or pe[24:26] != b'\x0b\x02':
        return None
    build = BUILDS.get(int.from_bytes(pe[8:12], 'little'))
    size = int.from_bytes(pe[80:84], 'little')
    if not build or size < build.selector_class + 8 or (build.steam == 27430232 and size != 0x93de000):
        return None
    return build


def mod_root():
    return Path(sys.executable if getattr(sys, "frozen", False) else __file__).resolve().parent


def steam_roots():
    roots = []
    try:
        import winreg
        for hive, key, value in [
            (winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam", "SteamPath"),
            (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath"),
            (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam", "InstallPath"),
        ]:
            try:
                with winreg.OpenKey(hive, key) as handle:
                    roots.append(Path(winreg.QueryValueEx(handle, value)[0]))
            except OSError:
                pass
    except ImportError:
        pass
    for variable in ("ProgramFiles(x86)", "ProgramFiles"):
        if os.environ.get(variable):
            roots.append(Path(os.environ[variable]) / "Steam")
    return list(dict.fromkeys(path.resolve() for path in roots if path.is_dir()))


def vdf_pairs(text):
    for match in re.finditer(r'"((?:\\.|[^"\\])*)"\s*"((?:\\.|[^"\\])*)"', text):
        yield tuple(value.replace(r"\\", "\\").replace(r'\"', '"') for value in match.groups())


def steam_libraries(roots=None):
    libraries = []
    for root in steam_roots() if roots is None else roots:
        root = Path(root)
        libraries.append(root)
        try:
            text = (root / "steamapps/libraryfolders.vdf").read_text(encoding="utf-8-sig")
            libraries.extend(Path(value) for key, value in vdf_pairs(text)
                             if key.lower() == "path" or (key.isdigit() and ("/" in value or "\\" in value)))
        except (OSError, UnicodeError):
            pass
    return list(dict.fromkeys(path.resolve() for path in libraries))


def executable_at(path):
    path = Path(path)
    for candidate in (path, path / EXE_NAME,
                      path / "Binaries/Win64" / EXE_NAME,
                      path / "PUKEY_GODDESS_SHOT_TRICK/Binaries/Win64" / EXE_NAME):
        if candidate.name == EXE_NAME and candidate.is_file():
            return candidate.resolve()
    return None


def discover_game(roots=None, override=None):
    if override:
        found = executable_at(override)
        if found:
            return found
        raise FileNotFoundError("选择的目录内没有找到游戏程序。请选择游戏安装文件夹或 Shipping.exe。")
    for library in steam_libraries(roots):
        manifest = library / "steamapps" / ("appmanifest_" + APP_ID + ".acf")
        try:
            fields = dict(vdf_pairs(manifest.read_text(encoding="utf-8-sig")))
            install = fields.get("installdir")
            if install and Path(install).name == install and install not in (".", ".."):
                found = executable_at(library / "steamapps/common" / install)
                if found:
                    return found
        except (OSError, UnicodeError):
            pass
        found = executable_at(library / "steamapps/common/PUKEY_GODDESS_SHOT_TRICK")
        if found:
            return found
    raise FileNotFoundError("没有在 Steam 游戏库中找到游戏。请点击“选择游戏目录”。")


def python_interpreters():
    import shutil
    candidates = []
    if not getattr(sys, "frozen", False):
        candidates.append(sys.executable)
    for name in ("pythonw", "python"):
        found = shutil.which(name)
        if found:
            candidates.append(found)
    local = Path(os.environ.get("LOCALAPPDATA", "")) / "Programs/Python"
    candidates.extend(str(path) for path in sorted(local.glob("Python*/pythonw.exe"), reverse=True))
    return list(dict.fromkeys(path for path in candidates if Path(path).is_file()))
