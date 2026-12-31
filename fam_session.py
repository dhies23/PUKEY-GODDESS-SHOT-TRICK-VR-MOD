"""Own only PukeVR's verified session containers, from just before boot until game exit.

Exploration 3D (the IoStore .ucas/.utoc pair) and match 3D (the movie .pak) are
separate switches stored as [VR] Explore3D/Match3D in vr_settings.ini.  A missing
key falls back to the legacy fam/disabled marker.  UE needs a same-named .pak to
mount an IoStore container, so exploration without the movie pack uses the
verified tiny empty shell pak instead of the movie pak.
"""
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil

TAG = "PukeVR_Fam_084_P"
GAME = "PUKEY_GODDESS_SHOT_TRICK-Windows.utoc"
GAME_HASH = "6a4290fe24af158daa1630ae76bb4a34b855ae01df088b4e911c7aec40ba89e0"
FILES = tuple(TAG + ext for ext in (".ucas", ".utoc", ".pak"))
MARKERS = tuple("PukeVR_FamPat" + hand + ".flag" for hand in "LRHC")
RECEIPT = TAG + ".session.json"

# Exploration is the IoStore pair; match is the movie pak.
EXPLORE_FILES = (TAG + ".ucas", TAG + ".utoc")
MATCH_FILE = TAG + ".pak"
# UnrealPak v12 empty shell (0 files), used as the .pak companion in explore-only.
SHELL_PAK = TAG + ".empty.pak"
SHELL_HASH = "bbf5cf2e3c49e6621f1a6b5c8b06ef5763a2812e1a946ef368cfe5e683529a7f"

SETTINGS = "vr_settings.ini"
VR_SECTION = "VR"
EXPLORE_KEY = "Explore3D"
MATCH_KEY = "Match3D"


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def linked(path):
    # Do not follow an existing Windows junction out of the game's mount directory.
    return bool(getattr(path.lstat(), "st_file_attributes", 0) & 0x400) or path.is_symlink()


def _read_manifest(folder, files):
    manifest = json.loads((Path(folder) / "manifest.json").read_text(encoding="utf-8"))
    if (not isinstance(manifest, dict) or manifest.get("game_utoc_sha256") != GAME_HASH
            or not isinstance(manifest.get("files"), dict)
            or set(manifest["files"]) != set(files)):
        raise ValueError("资源包清单不匹配")
    return manifest


def verified_pack(folder, files=FILES):
    manifest = _read_manifest(folder, files)
    for name in files:
        if digest(Path(folder) / name) != manifest["files"][name]:
            raise ValueError("资源包校验失败 " + name)
    return manifest["files"]


def verified_shell(folder):
    path = Path(folder) / SHELL_PAK
    try:
        bad = not path.is_file() or linked(path)
    except OSError:
        bad = True
    if bad or digest(path) != SHELL_HASH:
        raise ValueError("空壳占位包校验失败 " + SHELL_PAK)
    return SHELL_HASH


def settings_path(root):
    return os.path.abspath(os.path.join(os.fspath(root), SETTINGS))


def _checked_settings_path(root):
    path = Path(settings_path(root))
    if path.is_symlink() or (path.exists() and (not path.is_file() or linked(path))):
        raise ValueError(SETTINGS + " 不是普通文件")
    return str(path)


def _legacy_enabled(root):
    return not (Path(root) / "fam" / "disabled").exists()


_INI = None


def _win_ini():
    global _INI
    if _INI is None:
        from ctypes import wintypes
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        get = kernel32.GetPrivateProfileIntW
        get.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.INT, wintypes.LPCWSTR]
        get.restype = wintypes.UINT
        put = kernel32.WritePrivateProfileStringW
        put.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.LPCWSTR]
        put.restype = wintypes.BOOL
        _INI = (kernel32, get, put)
    return _INI[1], _INI[2]


def read_switches(root):
    """Return (Explore3D, Match3D); missing keys fall back to legacy fam/disabled.

    Uses GetPrivateProfileIntW so the file has exactly the semantics of the
    in-game settings page.  Both values are booleans (0/1 are what we write).
    """
    legacy = 1 if _legacy_enabled(root) else 0
    path = _checked_settings_path(root)
    get, _ = _win_ini()
    explore = int(get(VR_SECTION, EXPLORE_KEY, legacy, path)) != 0
    match = int(get(VR_SECTION, MATCH_KEY, legacy, path)) != 0
    return explore, match


def write_switches(root, explore, match):
    """Store both switches with WritePrivateProfileStringW, keeping other fields."""
    path = _checked_settings_path(root)
    get, put = _win_ini()
    wanted = ((EXPLORE_KEY, bool(explore)), (MATCH_KEY, bool(match)))
    for key, value in wanted:
        if not put(VR_SECTION, key, "1" if value else "0", path):
            raise OSError("无法写入 " + SETTINGS)
    # Verify persistence too: a read-only or externally replaced file must fail.
    for key, value in wanted:
        if bool(get(VR_SECTION, key, not value, path)) != value:
            raise OSError("配置回读失败 " + SETTINGS)


class FamSession:
    tag, files, folder = TAG, FILES, "fam"
    title = "梵醺儿 3D"
    prefixes = ("fam3d", "pukevr_fam")

    def __init__(self, game, root, say):
        self.root = Path(root)
        self.source = self.root / self.folder
        self.paks = Path(game).parents[2] / "Content/Paks"
        self.mods = self.paks / "~mods"
        self.receipt = self.mods / (self.tag + ".session.json")
        self.say = say or (lambda message: None)
        self.owned = None
        self.created_dir = False

    def _recover(self):
        if self.receipt.is_symlink():
            raise ValueError("已有同名链接")
        if not self.receipt.exists():
            return
        if linked(self.receipt):
            raise ValueError("已有同名链接")
        record = json.loads(self.receipt.read_text(encoding="utf-8"))
        if (not isinstance(record, dict) or record.get("tag") != self.tag or
                not isinstance(record.get("files"), dict) or not record["files"] or
                not set(record["files"]) <= set(self.files)):
            raise ValueError("无法验证上次会话，请检查 " + str(self.receipt))
        # Never take ownership of a third-party file, even with the same name.
        for name, entry in record["files"].items():
            if (not isinstance(entry, list) or len(entry) != 2
                    or not isinstance(entry[0], int) or not entry[0]
                    or not isinstance(entry[1], str)):
                raise ValueError("会话文件身份不可用")
            for path in (self.mods / name, self.mods / (name + ".partial")):
                if path.exists() and (linked(path) or path.stat().st_ino != entry[0]
                                       or digest(path) != entry[1]):
                    raise ValueError("已保留外部更改 " + str(path))
        self.owned = record
        if not self.close():
            raise OSError("上次会话仍在使用")
        self.say("已回收上次异常退出遗留的" + self.title + "资源。")

    def _required(self, explore, match):
        """Source files whose content is needed for the requested switches."""
        names = []
        if explore:
            names += list(EXPLORE_FILES)
        if match:
            names.append(MATCH_FILE)
        return names

    def _needs_shell(self, explore, match):
        return bool(explore and not match)

    def check(self, steam, *, compatibility_only=False, explore=True, match=True):
        """Read-only preflight, also used by the packaged --check-paths."""
        if steam != 27430232 or digest(self.paks / GAME) != GAME_HASH:
            raise ValueError("游戏资源版本不匹配，资源包仅适配 Steam 27430232")
        if self.mods.exists() and linked(self.mods):
            raise ValueError("~mods 是外部链接，跳过自动挂载")
        hashes = _read_manifest(self.source, self.files)["files"]
        for name in self._required(explore, match):
            if digest(self.source / name) != hashes[name]:
                raise ValueError("资源包校验失败 " + name)
        if self._needs_shell(explore, match):
            verified_shell(self.source)
        for file in self.paks.rglob("*"):
            lower = file.name.lower()
            if (lower.startswith(self.prefixes) and
                    file.suffix.lower() in (".pak", ".utoc", ".ucas", ".flag", ".partial")):
                raise ValueError("已有同类资源或残留文件，请检查 " + str(file))
        return hashes

    def _plan(self, enabled, explore, match):
        """Ordered (source, mounted-name) pairs for the two independent switches."""
        if not enabled:
            return [], False, False
        if explore is None or match is None:
            auto_explore, auto_match = read_switches(self.root)
            if explore is None:
                explore = auto_explore
            if match is None:
                match = auto_match
        explore, match = bool(explore), bool(match)
        pairs = []
        if explore:
            pairs += [(EXPLORE_FILES[0], EXPLORE_FILES[0]),
                      (EXPLORE_FILES[1], EXPLORE_FILES[1])]
            source = MATCH_FILE if match else SHELL_PAK
            pairs.append((source, MATCH_FILE))       # companion pak is published last
        elif match:
            pairs.append((MATCH_FILE, MATCH_FILE))
        return pairs, explore, match

    def mount(self, steam=27430232, *, enabled=True, explore=None, match=None):
        if self.owned:
            return True
        partial = []
        try:
            pairs, want_explore, want_match = self._plan(enabled, explore, match)
            if self.mods.is_symlink() or (self.mods.exists() and linked(self.mods)):
                raise ValueError("~mods 是外部链接，跳过自动挂载")
            if self.mods.exists() and not self.mods.is_dir():
                raise ValueError("~mods 不是文件夹")
            if self.mods.exists():
                self._recover()
            if not pairs:
                return False
            hashes = self.check(steam, explore=want_explore, match=want_match)
            if self._needs_shell(want_explore, want_match):
                hashes = dict(hashes)
                hashes[SHELL_PAK] = verified_shell(self.source)
            if not self.mods.exists():
                self.mods.mkdir()
                self.created_dir = True
            record = {"tag": self.tag, "files": {}}
            for src_name, dest_name in pairs:
                path = self.mods / (dest_name + ".partial")
                with (self.source / src_name).open("rb") as src, path.open("xb") as dest:
                    partial.append(path)
                    shutil.copyfileobj(src, dest, 1024 * 1024)
                ino = path.stat().st_ino
                if not ino or digest(path) != hashes[src_name]:
                    raise ValueError("挂载文件校验失败 " + dest_name)
                record["files"][dest_name] = [ino, hashes[src_name]]
            with self.receipt.open("x", encoding="utf-8") as stream:
                json.dump(record, stream)
            self.owned = record
            # Windows rename refuses to overwrite. Publish the .pak last.
            for src, (_, dest_name) in zip(partial, pairs):
                src.rename(self.mods / dest_name)
            self.say(self.title + "已挂载。")
            return True
        except (OSError, ValueError) as error:
            self.say(self.title + "未挂载。 " + str(error))
            if not self.owned:
                for path in partial:
                    try:
                        path.unlink(missing_ok=True)
                    except OSError:
                        pass
            self.close()
            return False

    def close(self):
        if self.owned:
            try:
                if self.mods.exists() and linked(self.mods):
                    raise ValueError("挂载目录已更改")
                for name in reversed(list(self.owned["files"])):
                    ino, sha = self.owned["files"][name]
                    for path in (self.mods / name, self.mods / (name + ".partial")):
                        if not path.exists():
                            continue
                        if linked(path) or path.stat().st_ino != ino or digest(path) != sha:
                            raise ValueError("已保留外部更改 " + str(path))
                        path.unlink()
                if (self.receipt.is_file() and not linked(self.receipt)
                        and json.loads(self.receipt.read_text(encoding="utf-8")) == self.owned):
                    self.receipt.unlink()
                self.owned = None
                self.say(self.title + "已卸载。")
            except (OSError, ValueError) as error:
                self.say(self.title + "清理已暂停，下次启动将再检查。 " + str(error))
                return False
        if self.created_dir:
            try:
                self.mods.rmdir()
            except OSError:
                pass
            self.created_dir = False
        return True


class TableSession(FamSession):
    # The ten short media endpoints are independent of the optional character.
    tag = "PukeVR_Active_084_P"
    files = (tag + ".pak",)
    folder = "active"
    title = "手动道具"
    prefixes = ("pukevr_active_",)

    def _required(self, explore, match):
        return list(self.files)

    def _needs_shell(self, explore, match):
        return False

    def _plan(self, enabled, explore, match):
        if not enabled:
            return [], False, False
        return [(self.files[0], self.files[0])], True, True

    def check(self, steam, *, compatibility_only=False, explore=True, match=True):
        if (self.source / "disabled").exists() and not compatibility_only:
            raise ValueError("已停用手动道具媒体包")
        return super().check(steam, compatibility_only=compatibility_only,
                             explore=explore, match=match)


class PromptSession(FamSession):
    """Temporary controller-prompt font pack, independent of table and character."""
    tag = "PukeVR_Prompts_0755_P"
    files = (tag + ".pak",)
    folder = "prompts"
    title = "手柄按键"
    prefixes = ("pukevr_prompts_",)

    def _required(self, explore, match):
        return list(self.files)

    def _needs_shell(self, explore, match):
        return False

    def _plan(self, enabled, explore, match):
        if not enabled:
            return [], False, False
        return [(self.files[0], self.files[0])], True, True

    def check(self, steam, *, compatibility_only=False, explore=True, match=True):
        if (self.source / "disabled").exists() and not compatibility_only:
            raise ValueError("已停用手柄按键字体包")
        return super().check(steam, compatibility_only=compatibility_only,
                             explore=explore, match=match)
