"""PUKEY VR launcher -- one window, no commands.

Double-click PukeVR.exe (built from this file) and it does the whole sequence the
documented way: flags first, the OpenXR presenter up while the game is still on disk, the
game injected the moment its process exists, the window handed over once it is stable.
The status pane shows each step as it happens; three buttons cover everything that would
otherwise be a typed command:

    进对局      writes out\\vr_mode.txt  -> the presenter swaps to the gameplay shape
                (world layer only, ui_float off, HUD fused in the scene at hud_depth)
    重摆面板    touches panel_reanchor  -> the floating menu is placed in front of you again
    停止        stops the game and the presenter and clears every flag

Same file is still usable as a CLI for headless work:

    python vr_boot.py sbs 600 panel     # seconds, then "panel" or "nopanel"
    python vr_boot.py --gui             # the window (what the exe does)
"""
import os
import queue
import shutil
import shlex
import subprocess
import sys
import threading
import time
from pathlib import Path
from fam_session import FamSession, PromptSession, TableSession, read_switches, write_switches
from game_paths import detect_build, discover_game, mod_root, steam_roots, steam_libraries, python_interpreters
import win32api
import win32con
import win32event
import win32gui
import win32process

GAME_DIR = ""
EXE_NAME = "PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe"
EXE = ""

# The injected DLLs read their flags from this fixed path (it is compiled into them),
# so the switches always belong here no matter where the launcher itself lives.
ROOT = str(mod_root())


def _self_dir():
    """Folder this launcher runs from (frozen exe or the .py next to it)."""
    if getattr(sys, "frozen", False):
        return os.path.dirname(os.path.abspath(sys.executable))
    return os.path.dirname(os.path.abspath(__file__))


SELF = _self_dir()
# Binaries come from next to this launcher: a kept-aside version must inject ITS OWN
# pukevr_aim.dll / panelrecv.exe instead of whatever B:\vr demon\build was rebuilt into.
_LOCAL_BUILD = os.path.join(SELF, "build")
B = _LOCAL_BUILD if os.path.isdir(_LOCAL_BUILD) else os.path.join(ROOT, "build")
OUT = os.path.join(ROOT, "out")
INJ = os.path.join(B, "pukevr_inject.exe")
PUK = os.path.join(B, "pukevr.dll")
AIM = os.path.join(B, "pukevr_aim.dll")
UIPIPE = os.path.join(B, "uipipe.dll")
PRESENT = os.path.join(B, "xrpresent_test.exe")
PANEL_PRESENT = os.path.join(B, "panelrecv.exe")
_LOCAL_PAD = os.path.join(SELF, "pukevr_pad.py")
PAD_SCRIPT = _LOCAL_PAD if os.path.exists(_LOCAL_PAD) else os.path.join(ROOT, "pukevr_pad.py")
PAD_FLAG = os.path.join(ROOT, "pad_on")
LEVEL_FILE = os.path.join(ROOT, "level.txt")

HWND_FILE = os.path.join(OUT, "game_hwnd.txt")
MODE_FILE = os.path.join(OUT, "vr_mode.txt")
REANCHOR = os.path.join(ROOT, "panel_reanchor")
TIMELINE = os.path.join(OUT, "boot_timeline.txt")

NO_WINDOW = 0x08000000          # CREATE_NO_WINDOW, so no console flashes up
VERSION = "0.7.5.11 Universal VR"
PROMPTS_ENV = "PUKEVR_PROMPTS_0755"
PROMPTS_EVENT_PREFIX = r"Local\PukeVR_Prompts_0755_"


# ---------------------------------------------------------------------------
# the whole boot, callable from a thread
# ---------------------------------------------------------------------------
class Boot:
    def __init__(self, mode="sbs", seconds=0, panel=True, say=None):
        self.mode = mode
        self.seconds = seconds or 86400
        self.panel = panel
        self._say = say or (lambda m: None)
        self._stop = threading.Event()
        self._pre = None
        self._game = None
        self._log = None
        self.injected = set()
        self.t0 = time.time()
        self._lines = []
        self._pad = None
        self.frame_input = None
        self._retry_notice = False
        self._next_input_check = 0
        self._cleanup_lock = threading.Lock()
        self._active = None
        self._fam = None
        self._prompt = None
        self._prompt_events = {}
        self._prompt_event_lock = threading.Lock()
        self._owns_session = False

    # -- helpers -----------------------------------------------------------
    def _open_prompt_event(self, pid):
        with self._prompt_event_lock:
            if self._stop.is_set():
                return None
            if pid in self._prompt_events:
                return self._prompt_events[pid]
            name = "%s%d" % (PROMPTS_EVENT_PREFIX, pid)
            try:
                handle = win32event.CreateEvent(None, True, True, name)
            except Exception as error:
                try:
                    self.say("  prompt event %s unavailable: %s" % (name, error))
                except Exception:
                    pass
                return None
            if handle is None:
                try:
                    self.say("  prompt event %s unavailable" % name)
                except Exception:
                    pass
                return None
            self._prompt_events[pid] = handle
            return handle

    def _close_prompt_events(self):
        with self._prompt_event_lock:
            handles = self._prompt_events
            self._prompt_events = {}
            for pid, handle in handles.items():
                try:
                    handle.Close()
                except Exception as error:
                    try:
                        self.say("  prompt event close failed for pid %d: %s" % (pid, error))
                    except Exception:
                        pass

    def say(self, msg):
        line = "+%6.1fs  %s" % (time.time() - self.t0, msg)
        self._lines.append(line)
        self._lines = self._lines[-400:]
        try:
            with open(TIMELINE, "w", encoding="utf-8") as f:
                f.write("\n".join(self._lines) + "\n")
        except OSError:
            pass
        self._say(line)

    def game_pids(self, strict=False):
        # pywin32's EnumProcesses raised "(8, 'EnumProcesses', 'not enough memory')" after the
        # desktop (DWM) crash on 2026-12-11.  The exception propagated and, worse, an empty
        # list made the launcher believe the game had exited and tear the session down --
        # every "game exited" today came from that, not from the game.  tasklist costs a few
        # milliseconds and never lies about a running process.
        out = []
        try:
            raw = subprocess.run(["tasklist", "/FO", "CSV", "/NH"], capture_output=True,
                                 text=True, errors="replace",
                                 creationflags=NO_WINDOW, check=True).stdout
            if strict and '","' not in raw:
                raise OSError("无法确认游戏是否已关闭")
        except Exception:
            if strict:
                raise
            raw = ""
        for line in raw.splitlines():
            parts = [p.strip('"') for p in line.split('","')]
            if len(parts) >= 2 and parts[0].lower() == EXE_NAME.lower():
                try:
                    out.append(int(parts[1]))
                except ValueError:
                    pass
        return out

    def game_windows(self):
        pids = set(self.game_pids())
        hits = []

        def cb(hwnd, _):
            _, pid = win32process.GetWindowThreadProcessId(hwnd)
            if pid not in pids or not win32gui.IsWindowVisible(hwnd):
                return
            r = win32gui.GetClientRect(hwnd)
            if r[2] - r[0] > 800 and r[3] - r[1] > 400:
                hits.append((hwnd, pid, r[2] - r[0], r[3] - r[1]))

        win32gui.EnumWindows(cb, None)
        hits.sort(key=lambda t: t[2] * t[3], reverse=True)
        return hits

    def kill_game(self):
        for pid in self.game_pids():
            subprocess.run(["taskkill", "/F", "/PID", str(pid)],
                           capture_output=True, creationflags=NO_WINDOW)
        # Also clean any stale presenter processes
        for name in ("panelrecv.exe", "xrpresent_test.exe", "xrpresent_new.exe"):
            subprocess.run(["taskkill", "/F", "/IM", name],
                           capture_output=True, creationflags=NO_WINDOW)

    def fix_steam_theater(self):
        """Ensure Steam & SteamVR do not pop up Desktop Game Theater over our VR game."""
        import json, glob, re
        msgs = []
        # 0. Global SteamVR default config
        steam = next(iter(steam_roots()), None)
        if steam is None:
            return
        steamvr = next((path / "steamapps/common/SteamVR" for path in steam_libraries()
                        if (path / "steamapps/common/SteamVR").is_dir()), steam / "steamapps/common/SteamVR")
        def_svr_path = str(steamvr / "resources/settings/default.vrsettings")
        if os.path.exists(def_svr_path):
            try:
                with open(def_svr_path, "r", encoding="utf-8") as f:
                    def_cfg = json.load(f)
                def_dash = def_cfg.setdefault("dashboard", {})
                if def_dash.get("autoShowGameTheater") is not False:
                    def_dash["autoShowGameTheater"] = False
                    with open(def_svr_path, "w", encoding="utf-8") as f:
                        json.dump(def_cfg, f, indent=4)
                    msgs.append("SteamVR default autoShowGameTheater -> false")
            except Exception as e:
                pass

        # 1. User SteamVR settings: dashboard.autoShowGameTheater = false
        svr_path = str(steam / "config/steamvr.vrsettings")
        if os.path.exists(svr_path):
            try:
                with open(svr_path, "r", encoding="utf-8") as f:
                    cfg = json.load(f)
                dash = cfg.setdefault("dashboard", {})
                if dash.get("autoShowGameTheater") is not False:
                    dash["autoShowGameTheater"] = False
                    with open(svr_path, "w", encoding="utf-8") as f:
                        json.dump(cfg, f, indent=3)
                    msgs.append("SteamVR autoShowGameTheater -> false")
            except Exception as e:
                msgs.append("steamvr.vrsettings err: %s" % e)

        # 2. Register game as native VR app in steamapps.vrmanifest
        manifest_path = str(steam / "config/steamapps.vrmanifest")
        if EXE and os.path.exists(manifest_path):
            try:
                with open(manifest_path, "r", encoding="utf-8") as f:
                    mdata = json.load(f)
                apps = mdata.setdefault("applications", [])
                if not any(a.get("app_key") == "steam.app.4150720" for a in apps):
                    apps.append({
                        "app_key": "steam.app.4150720",
                        "launch_type": "binary",
                        "binary_path_windows": EXE,
                        "strings": {
                            "en_us": {
                                "name": "PUKEY GODDESS SHOT TRICK (VR)"
                            }
                        },
                        "url": "steam://launch/4150720/VR"
                    })
                    with open(manifest_path, "w", encoding="utf-8") as f:
                        json.dump(mdata, f, indent=2)
                    msgs.append("steamapps.vrmanifest: registered 4150720 as VR app")
            except Exception as e:
                msgs.append("vrmanifest err: %s" % e)

        # 3. Steam user localconfig: DisableLaunchInVR -> 1
        for fpath in glob.glob(str(steam / "userdata/*/config/localconfig.vdf")):
            try:
                with open(fpath, "r", encoding="utf-8", errors="ignore") as f:
                    txt = f.read()
                new_txt, cnt = re.subn(r'(\"DisableLaunchInVR\"\s*)\"0\"', r'\1\"1\"', txt)
                if cnt > 0:
                    with open(fpath, "w", encoding="utf-8") as f:
                        f.write(new_txt)
                    msgs.append("localconfig DisableLaunchInVR -> 1")
            except Exception as e:
                pass

        if msgs:
            for m in msgs:
                self.say("  [theater] " + m)

    def write_flags(self, allow_override=True):
        """Everything the game needs must exist before its process does."""
        self.fix_steam_theater()
        for name in ("stereo_on", "aim_on"):
            open(os.path.join(ROOT, name), "w").write("1")
        # 2026-12-11 investigation leftovers.  Left behind, hud_dup_once would force
        # pukevr back to ONE untransformed Slate draw -- the UI then spans the eye seam
        # instead of being duplicated per eye.  Every launch clears them.
        for name in ("hud_dup_once", "hud_dup_noscale", "hud_dup_nodraw",
                     "no_hud_dup", "hud_quad", "ui_frame", "buttons_only",
                     "frame_native"):
            try:
                os.remove(os.path.join(ROOT, name))
            except OSError:
                pass
        open(os.path.join(ROOT, "hud_depth"), "w").write("1.6\n")
        hud_dup = os.path.join(ROOT, "hud_dup")
        if self.panel and self.mode == "sbs":
            if os.path.exists(hud_dup):
                os.remove(hud_dup)          # panel mode must not double the UI
            open(os.path.join(ROOT, "ui_panel"), "w").write("1")
            os.makedirs(OUT, exist_ok=True)
            # B:\vr demon\uipipe_override.txt, when present, replaces the cfg verbatim.
            # Used to bisect uipipe's paths without editing the launcher each time.
            override = os.path.join(ROOT, "uipipe_override.txt")
            with open(os.path.join(OUT, "uipipe_cfg.txt"), "w") as f:
                if allow_override and os.path.exists(override):
                    with open(override, "r", encoding="utf-8", errors="replace") as g:
                        f.write(g.read())
                    self.say("  uipipe cfg: override file in use")
                else:
                    f.write("srcx=290\nsrcy=1020\ncycle=0\ndump=0\nfull=0\n"
                            "ui_float=1\npanel=1\npubms=33\nshare=1\ndump=0\n")
        else:
            open(hud_dup, "w").write("1")
            try:
                os.remove(os.path.join(ROOT, "ui_panel"))
            except OSError:
                pass
        for f in (HWND_FILE, MODE_FILE):
            try:
                os.remove(f)
            except OSError:
                pass
        if self.panel and self.mode == "sbs":
            # 明确要求菜单形态（酒馆背景 + 浮空菜单）；按「进对局」会把它改成 play
            with open(MODE_FILE, "w") as f:
                f.write("menu\n")

    def clean_flags(self):
        for name in ("stereo_on", "hud_dup", "aim_on", "ui_panel", "hud_depth",
                     "pad_on", "frame_native"):
            try:
                os.remove(os.path.join(ROOT, name))
            except OSError:
                pass

    def _pythonw(self):
        """An interpreter that runs without a console window."""
        cands = []
        exe = sys.executable or ""
        if exe.lower().endswith("python.exe"):
            cands.append(exe[:-len("python.exe")] + "pythonw.exe")
        cands += python_interpreters()
        which = shutil.which("pythonw") or shutil.which("python")
        if which:
            cands.append(which)
        for c in cands:
            if c and os.path.exists(c):
                return c
        return None

    def start_pad(self):
        if self._pad and self._pad.poll() is None:
            return
        helper = os.path.join(ROOT, "PukeVRInput.exe")
        py = self._pythonw() if not os.path.isfile(helper) else None
        command = [helper] if os.path.isfile(helper) else [py, PAD_SCRIPT]
        if not os.path.isfile(helper) and (not py or not os.path.exists(PAD_SCRIPT)):
            self.say("  pad: python or pukevr_pad.py missing - keyboard fallback stays on")
            try:
                os.remove(PAD_FLAG)
            except OSError:
                pass
            return
        open(PAD_FLAG, "w").write("1")
        try:
            os.remove(os.path.join(OUT, "pad_stop"))
        except OSError:
            pass
        self._pad = subprocess.Popen(command, cwd=ROOT,
                                     stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL,
                                     creationflags=NO_WINDOW)
        self.say("  pad: Universal VR keyboard helper started (pid %d)" % self._pad.pid)

    def stop_pad(self):
        try:
            os.remove(PAD_FLAG)
        except OSError:
            pass
        stop_file = os.path.join(OUT, "pad_stop")
        if self._pad and self._pad.poll() is None:
            try:
                open(stop_file, "w").write("1")
            except OSError:
                pass
            # give it ~1.2 s to release held keys by exiting cleanly
            for _ in range(12):
                if self._pad.poll() is not None:
                    break
                time.sleep(0.1)
            if self._pad.poll() is None:
                try:
                    self._pad.terminate()
                except Exception:
                    pass
            try:
                os.remove(stop_file)
            except OSError:
                pass
        self._pad = None

    def promote_builds(self):
        """Copy a freshly built *_new.dll over the live name.

        The live DLL is mapped by a running game, so rebuilding it in place fails while
        the user is playing.  Builds are therefore written to <name>_new.dll and promoted
        here, after the game is gone and before anything is injected."""
        for name in ("pukevr", "pukevr_aim", "uipipe", "panelrecv"):
            ext = ".exe" if name == "panelrecv" else ".dll"
            new = os.path.join(B, name + "_new" + ext)
            cur = os.path.join(B, name + ext)
            if not os.path.exists(new):
                continue
            try:
                shutil.copy2(new, cur)
                os.remove(new)
                self.say("  promoted %s_new.dll -> %s.dll" % (name, name))
            except OSError as e:
                self.say("  cannot promote %s: %s" % (name, e))

    def inject(self, dll):
        if not os.path.exists(dll):
            self.say("  %s missing - skipped" % os.path.basename(dll))
            return
        r = subprocess.run([INJ, dll], capture_output=True, text=True,
                           creationflags=NO_WINDOW)
        ok = "injected" in (r.stdout or "")
        self.say("  inject %-16s %s" % (os.path.basename(dll),
                                       "ok" if ok else (r.stdout or r.stderr or "?").strip()[:60]))

    # -- the sequence ------------------------------------------------------
    def run(self):
        # Share the original lock so older character launchers cannot mount in parallel.
        import win32event
        guard = win32event.CreateMutex(None, False, r"Local\PukeVR_076_Session")
        if win32event.WaitForSingleObject(guard, 0) not in (0, 128):
            self._say("已有 VR 会话运行，未重复启动。")
            return
        try:
            self._run_guarded()
        finally:
            with self._cleanup_lock:
                self._owns_session = False
                win32event.ReleaseMutex(guard)

    def _run_guarded(self):
        """Try the whole launch twice.

        This game starts twice (bootstrap -> real process) and the injected DLLs race on
        who creates the shared memory section; losing that race used to abort the start
        with no dialog.  One retry turns a flaky start into a working one, and the second
        attempt runs with the winning order already established.
        """
        for attempt in (1, 2):
            if self._stop.is_set():
                return
            if self.game_pids(strict=True):
                self.say("游戏正在运行，请先退出游戏再启动 VR。")
                return
            self._owns_session = True
            self.say("launch attempt %d" % attempt)
            try:
                if self._launch_once():
                    return
            finally:
                self._close_session()
            if self._stop.is_set():
                return
            if attempt == 2:
                self.say("VR 启动失败，已重试一次。请查看 out/boot_present.txt 和 log/pukevr.log。")
                return
            self.say("startup failed - retrying once")
            self._stop.wait(2.0)

    def _check_input(self):
        if self._stop.is_set() or not self._pre or self._pre.poll() is not None:
            return
        now = time.monotonic()
        if now < self._next_input_check:
            return
        self._next_input_check = now + 3
        if self.frame_input is not None:
            code = self.frame_input.poll()
            if code in (3, 7):
                from frame_runtime import start_frame
                if not self._retry_notice:
                    self.say("SteamVR input disconnected. Retrying every 3 seconds. See log/frame.log")
                    self._retry_notice = True
                self.frame_input = start_frame(ROOT, self._pre.pid, self.say, retry=True)
            elif code is None and self._retry_notice:
                self.say("SteamVR input process running again.")
                self._retry_notice = False
            elif code is not None:
                self.say("SteamVR input stopped (%s). See log/frame.log" % code)
                self.frame_input = None
        if self._pad is not None and self._pad.poll() is not None:
            self.say("Input helper stopped. Restarting.")
            self.start_pad()

    def _launch_once(self):
        global EXE, GAME_DIR
        if getattr(sys, "frozen", False) and not Path(ROOT, "PukeVRInput.exe").is_file():
            self.say("Missing PukeVRInput.exe. Extract the complete Universal VR archive.")
            return True
        override = os.environ.get("PUKEVR_GAME_DIR")
        if not override:
            try:
                override = Path(ROOT, "game_directory.txt").read_text(encoding="utf-8").strip()
            except OSError:
                pass
        try:
            EXE = str(discover_game(override=override))
        except FileNotFoundError as error:
            self.say(str(error))
            return True
        GAME_DIR = os.path.dirname(EXE)
        for folder in ("out", "log", "state"):
            os.makedirs(os.path.join(ROOT, folder), exist_ok=True)
        self.say("游戏目录 " + GAME_DIR)
        if self._stop.is_set():
            return True
        self._close_prompt_events()
        self.injected.clear()
        self.t0 = time.time()
        panel = self.panel and self.mode == "sbs"
        build = detect_build(EXE) if self.mode == 'sbs' else None
        if self.mode == 'sbs' and not build:
            self.say('未识别的游戏版本，已停止 VR 启动。请检查 PukeVR 兼容版本。')
            return True
        if build:
            self.say('Steam Build %d' % build.steam)
        allow_override = bool(build and build.steam == 27263398)
        self.say("mode=%s%s" % (self.mode, "  panel" if panel else ""))
        if self._stop.is_set():
            return True
        self.promote_builds()
        self.write_flags(allow_override)

        capture_env = os.environ.copy()
        # The prompt switch belongs only to this launch's game process.
        capture_env.pop(PROMPTS_ENV, None)
        game_env = os.environ.copy()
        game_env.pop(PROMPTS_ENV, None)
        window_panel = panel and not (allow_override and os.path.exists(os.path.join(ROOT, "uipipe_override.txt")))
        if window_panel:
            capture_env["PUKEVR_WINDOW_PANEL"] = "1"
        exe = PANEL_PRESENT if (panel and os.path.exists(PANEL_PRESENT)) else PRESENT
        argv = [exe, "--mode", self.mode, "--seconds", str(self.seconds),
                "--hwnd-file", HWND_FILE, "--hwnd-wait", "300000"]
        if panel:
            argv.append("--panel=game")
        self.start_pad()
        self._log = open(os.path.join(OUT, "boot_present.txt"), "w")
        self._pre = subprocess.Popen(argv, stdout=self._log, stderr=subprocess.STDOUT,
                                     cwd=ROOT, creationflags=NO_WINDOW,
                                     env=capture_env)
        self.say("presenter up (pid %d), waiting for the window" % self._pre.pid)
        from frame_runtime import start_frame
        self.say("Automatic controller input: Steam Frame / Index / Touch / Vive / Motion / Simple")
        self.frame_input = start_frame(ROOT, self._pre.pid, self.say)
        self._retry_notice = False
        self._next_input_check = time.monotonic() + 3

        # Debug: B:\vr demon\level.txt is appended to the game's command line.  Either a map
        # URL ("/Game/Bacchus/Maps/...") or engine switches such as
        # -ini:Engine:[/Script/EngineSettings.GameMapsSettings]:GameDefaultMap=/Game/...
        # The names came out of the running process (tools/memscan.py): /Game/Bacchus/Maps/Boot
        # is the title map, LV_Sandbox_MainGame is the play level.
        level = ""
        try:
            with open(LEVEL_FILE, encoding="utf-8") as f:
                level = f.read().strip()
        except OSError:
            level = ""
        extra = shlex.split(level) if level else []
        game_argv = [EXE] + extra
        with self._cleanup_lock:
            if self._stop.is_set():
                return True
            if self._pre.poll() is not None:
                self.say("VR 显示程序已退出，本次未启动游戏。")
                return False
            if self.game_pids(strict=True):
                self.say("游戏已经启动，未重复启动或挂载角色包。")
                return True
            prompt_mounted = False
            if build:
                self._fam = FamSession(EXE, SELF, self.say)
                self._fam.mount(build.steam)
                import ctypes
                enabled = ctypes.windll.kernel32.GetPrivateProfileIntW(
                    "table", "Enabled", 1, str(Path(SELF, "frame.ini")))
                self._active = TableSession(EXE, SELF, self.say)
                self._active.mount(build.steam, enabled=bool(enabled and panel))
                self._prompt = PromptSession(EXE, SELF, self.say)
                try:
                    prompt_mounted = self._prompt.mount(build.steam)
                except Exception as error:
                    self.say(self._prompt.title + "未挂载。 " + str(error))
                    self._prompt.close()
                    prompt_mounted = False
                if prompt_mounted:
                    game_env[PROMPTS_ENV] = "1"
            if self._stop.is_set():
                return True
            self._game = subprocess.Popen(game_argv, cwd=GAME_DIR,
                                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                          env=game_env)
        self.say("game launched" + ("  (%s)" % level if level else ""))

        dlls = []
        if self.mode == "sbs":
            dlls = [PUK, AIM]
            if panel and not window_panel:
                dlls.append(UIPIPE)
        hwnd = None
        stable_since = None
        handed = False
        deadline = time.time() + 120.0

        while not self._stop.is_set() and time.time() < deadline:
            if self._pre.poll() is not None:
                self.say("Presenter exited before game window was ready")
                return False
            self._check_input()
            # Inject into the process that owns the big game window, one process at a time.
            # This game starts twice (a bootstrap that hands off to the real one); injecting
            # into both makes the shared-memory section race between them, and whichever
            # process wins the create also wins the failure mode.  Waiting for the window
            # makes the target unambiguous.
            wins_now = self.game_windows()
            for pid in self.game_pids():
                if pid in self.injected:
                    continue
                if not wins_now or pid != wins_now[0][1]:
                    continue
                self.injected.add(pid)
                self.say("game process %d appeared (owns the window)" % pid)
                time.sleep(0.2)                     # past CRT init, before the first frame
                with self._cleanup_lock:
                    if self._stop.is_set():
                        break
                    if prompt_mounted:
                        self._open_prompt_event(pid)
                    for dll in dlls:
                        self.inject(dll)

            wins = self.game_windows()
            if wins:
                h, pid, w, hh = wins[0]
                if h != hwnd:
                    hwnd = h
                    stable_since = time.time()
                    self.say("window candidate 0x%X (pid %d, %dx%d)" % (h, pid, w, hh))
                elif stable_since and time.time() - stable_since >= 1.2:
                    tmp = HWND_FILE + ".tmp"
                    with open(tmp, "w") as f:
                        f.write("0x%X\n" % hwnd)
                    os.replace(tmp, HWND_FILE)
                    self.say("window 0x%X handed to the presenter" % hwnd)
                    handed = True
                    break
            else:
                hwnd = None
                stable_since = None
            time.sleep(0.1)

        if not handed:
            self.say("the presenter never got a window")
            return False
        time.sleep(3.0)
        if not self.game_pids():
            self.say("game exited during startup")
            return False
        self.say("running - put the headset on")
        missed = 0
        while not self._stop.is_set():
            self._check_input()
            # Two consecutive misses, because a single empty enumeration (process table busy,
            # tooling hiccup) used to end the session from the launcher's side.
            if self.game_pids():
                missed = 0
            else:
                missed += 1
                if missed >= 3:
                    self.say("game exited")
                    break
            if self._pre.poll() is not None:
                self.say("presenter exited (%s)" % self._pre.returncode)
                return False
            time.sleep(1.0)
        return True

    # -- actions -----------------------------------------------------------
    def switch_to_play(self):
        os.makedirs(OUT, exist_ok=True)
        with open(MODE_FILE, "w") as f:
            f.write("play\n")
        self.say("-> 进对局：presenter 会把面板退役、ui_float 关掉（世界 + 场景内 HUD）")

    def switch_to_menu(self):
        # The presenter now switches shapes BOTH ways: writing "menu" makes it
        # rewrite uipipe_cfg back to ui_float=1 panel=1, re-enable the floating
        # panel and drop hud_dup, so the menu comes back without a restart.
        os.makedirs(OUT, exist_ok=True)
        with open(MODE_FILE, "w") as f:
            f.write("menu\n")
        self.say("-> 回菜单形态：酒馆背景 + 浮空菜单面板已恢复")

    def reanchor(self):
        open(REANCHOR, "w").write("1")
        self.say("-> 面板重摆到当前正前方")

    def _close_session(self, stopping=False):
        with self._cleanup_lock:
            try:
                if stopping and not self._owns_session:
                    return
                if self._game is not None:
                    if self.game_pids():
                        self.kill_game()
                    self._game = None
                if self._fam or self._active or self._prompt:
                    for _ in range(15):
                        if not self.game_pids():
                            break
                        time.sleep(.1)
                    else:
                        self.say("游戏仍在运行，保留会话资源至下次启动。")
                    if not self.game_pids():
                        if self._prompt:
                            self._prompt.close()
                        if self._active:
                            self._active.close()
                        if self._fam:
                            self._fam.close()
                    self._prompt = None
                    self._active = None
                    self._fam = None
                self.stop_pad()
                for proc in (self._pre, self.frame_input):
                    if proc is not None and proc.poll() is None:
                        try:
                            if proc is self._pre:
                                proc.terminate()
                            proc.wait(timeout=1)
                        except subprocess.TimeoutExpired:
                            proc.terminate()
                        except OSError:
                            pass
                if self._log:
                    self._log.close()
                    self._log = None
                self.clean_flags()
                Path(MODE_FILE).unlink(missing_ok=True)
            finally:
                self._close_prompt_events()

    def stop(self):
        self._stop.set()
        self._close_session(stopping=True)


# ---------------------------------------------------------------------------
# the window
# ---------------------------------------------------------------------------
def fam_switch(parent, folder, say):
    """Legacy one-click helper (fam/disabled); kept for old installs/callers."""
    import tkinter as tk
    from tkinter import ttk

    marker = Path(folder, "fam", "disabled")
    enabled = tk.BooleanVar(parent, value=not marker.exists())

    def toggle():
        try:
            if enabled.get():
                if marker.exists():
                    if marker.is_symlink() or not marker.is_file() or marker.stat().st_size:
                        raise ValueError("请先检查 fam/disabled，已保留该文件")
                    marker.unlink()
            else:
                marker.touch(exist_ok=False)
        except (ValueError, OSError) as error:
            enabled.set(not marker.exists())
            say("模型设置未保存：" + str(error))
            return
        say("下次启动游戏： " + ("法姆 3D 模型与对局动画" if enabled.get() else "原版角色与对局动画"))

    return ttk.Checkbutton(parent, text="启用法姆 3D 模型", variable=enabled, command=toggle)


def fam_switches(parent, folder, say):
    """Two independent switches, persisted in vr_settings.ini [VR]."""
    import tkinter as tk
    from tkinter import ttk

    class Switches(ttk.Frame):
        def __init__(self):
            super().__init__(parent)
            self.root = Path(folder)
            self.load_error = ""
            try:
                explore, match = read_switches(self.root)
            except (OSError, ValueError) as error:
                # Do not block the launcher because of a bad settings file; show
                # the legacy effective state and keep the error for the log pane.
                legacy = not (self.root / "fam" / "disabled").exists()
                explore = match = legacy
                self.load_error = str(error)
            self.explore = tk.BooleanVar(self, value=explore)
            self.match = tk.BooleanVar(self, value=match)
            self.boxes = []

            def changed():
                want_explore = bool(self.explore.get())
                want_match = bool(self.match.get())
                try:
                    write_switches(self.root, want_explore, want_match)
                except (OSError, ValueError) as error:
                    try:
                        now_explore, now_match = read_switches(self.root)
                    except (OSError, ValueError):
                        now = not (self.root / "fam" / "disabled").exists()
                        now_explore = now_match = now
                    self.explore.set(now_explore)
                    self.match.set(now_match)
                    say("模型设置未保存：" + str(error))
                    return
                say("下次启动游戏生效：探索 3D 女主 %s；对局 3D 女主 %s。" %
                    ("开启" if want_explore else "关闭", "开启" if want_match else "关闭"))

            self.boxes.append(ttk.Checkbutton(
                self, text="探索 3D 女主（可摸头、击掌）",
                variable=self.explore, command=changed))
            self.boxes.append(ttk.Checkbutton(
                self, text="对局 3D 女主（动作视频）",
                variable=self.match, command=changed))
            for box in self.boxes:
                box.pack(side="left", padx=(0, 14))

        def set_enabled(self, enabled):
            for box in self.boxes:
                box.state(["!disabled"] if enabled else ["disabled"])

    return Switches()


def run_gui(mode="sbs", panel=True):
    import tkinter as tk
    from tkinter import ttk

    root = tk.Tk()
    root.title("《酒鬼女神的酒诡》 — VR 启动器 " + VERSION)
    root.geometry("680x420")
    root.minsize(560, 320)

    state = {"lines": [], "alive": True}

    def say(line):
        if not state["alive"]:
            return                      # the window is gone; the file log already has it
        state["lines"].append(line)
        state["lines"] = state["lines"][-300:]
        txt.configure(state="normal")
        txt.insert("end", line + "\n")
        txt.see("end")
        txt.configure(state="disabled")

    boot = Boot(mode=mode, panel=panel, say=say)
    try:
        boot.fix_steam_theater()
    except Exception:
        pass

    top = tk.Frame(root)
    top.pack(fill="x")
    header = tk.Label(top, text="戴好头显 → 点击下方「启动游戏」进入 VR",
                      anchor="w", padx=10, pady=6)
    header.pack(fill="x")
    model = fam_switches(top, SELF, say)
    model.pack(fill="x", padx=10, pady=(0, 6))

    txt = tk.Text(root, height=8, wrap="none", font=("Consolas", 9))
    txt.pack(fill="both", expand=True, padx=10)
    txt.configure(state="disabled")
    if model.load_error:
        say("模型设置读取失败，按旧开关显示：" + model.load_error)

    bar = tk.Frame(root)
    bar.pack(fill="x", padx=10, pady=8)

    def do_start():
        if state.get("starting"):
            say("正在启动中，请稍候...")
            return
        state["starting"] = True
        model.set_enabled(False)
        def worker():
            try:
                say("--- 启动 ---")
                boot.run()
            except Exception:
                # This thread has no console, so a raise used to look like
                # "the button does nothing".  Record it and show the reason.
                import traceback
                detail = traceback.format_exc()
                try:
                    os.makedirs(OUT, exist_ok=True)
                    with open(os.path.join(OUT, "launcher_error.txt"), "a",
                              encoding="utf-8") as f:
                        f.write(detail + "\r\n")
                except OSError:
                    pass
                say("启动失败：" + detail.strip().splitlines()[-1])
                say("完整错误已写入 out\\launcher_error.txt")
            finally:
                state["starting"] = False
                if state["alive"]:
                    root.after(0, model.set_enabled, True)
        threading.Thread(target=worker, daemon=True).start()

    def do_stop():
        # stop() shells out to taskkill, so it must not run on the UI thread; and quit()
        # ends mainloop immediately -- destroy() from an after() callback could be skipped
        # when the window was already closing, which left the process alive.
        state["alive"] = False          # no widget writes from here on
        boot._stop.set()  # mainloop finally performs cleanup once
        root.quit()

    def do_fix_theater():
        say("--- 检查并禁用 Steam 影院巨幕 ---")
        boot.fix_steam_theater()
        say("  已完成：SteamVR 自动影院已关闭、游戏已注册为 VR 应用")

    ttk.Button(bar, text="启动游戏", command=do_start).pack(side="left")
    def choose_game():
        from tkinter import filedialog, messagebox
        selected = filedialog.askdirectory(title="选择游戏安装目录")
        if not selected:
            return
        try:
            found = discover_game(override=selected)
            Path(ROOT, "game_directory.txt").write_text(str(found), encoding="utf-8")
            say("已选择游戏 " + str(found))
        except (OSError, ValueError) as error:
            messagebox.showerror("游戏目录", str(error))
    ttk.Button(bar, text="选择游戏目录", command=choose_game).pack(side="left")
    tk.Button(bar, text="回菜单形态", command=boot.switch_to_menu).pack(side="left", padx=4)
    ttk.Button(bar, text="重摆面板", command=boot.reanchor).pack(side="left", padx=4)
    ttk.Button(bar, text="停止并退出", command=do_stop).pack(side="right")

    root.protocol("WM_DELETE_WINDOW", do_stop)
    say("就绪：戴好头显后点击「启动游戏」即可开始。")
    try:
        root.mainloop()
    finally:
        state["alive"] = False
        boot.stop()
        try:
            root.destroy()
        except Exception:
            pass
    return 0


# ---------------------------------------------------------------------------
def main():
    try:
        return _main()
    except Exception:
        import traceback
        os.makedirs(OUT, exist_ok=True)
        with open(os.path.join(OUT, "launcher_error.txt"), "w", encoding="utf-8") as f:
            f.write(traceback.format_exc())
        raise


def _main():
    if "--check-paths" in sys.argv:
        import json
        try:
            selected = os.environ.get("PUKEVR_GAME_DIR")
            if not selected and Path(ROOT, "game_directory.txt").is_file():
                selected = Path(ROOT, "game_directory.txt").read_text(encoding="utf-8").strip()
            result = {"root": ROOT, "build": B, "game": str(discover_game(override=selected))}
            build = detect_build(result['game'])
            result['steam_build'] = build.steam if build else None
            try:
                explore, match = read_switches(SELF)
                result['explore3d_enabled'] = explore
                result['match3d_enabled'] = match
                result['fam_enabled'] = explore or match
            except (OSError, ValueError) as error:
                result['explore3d_enabled'] = False
                result['match3d_enabled'] = False
                result['fam_enabled'] = False
                result['fam_switch_reason'] = str(error)
            try:
                FamSession(result['game'], SELF, None).check(result['steam_build'], compatibility_only=True)
                result['fam_compatible'] = True
            except (OSError, ValueError) as error:
                result['fam_compatible'] = False
                result['fam_reason'] = str(error)
            status = 0 if build else 2
        except OSError as error:
            result = {"root": ROOT, "build": B, "error": str(error)}
            status = 1
        Path(ROOT, "path_check.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
        return status
    if len(sys.argv) > 1 and sys.argv[1] not in ("--gui", "-g"):
        # CLI, exactly as before:  vr_boot.py [sbs|mono] [seconds] [panel|nopanel]
        mode = sys.argv[1].lower()
        secs = int(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[2].isdigit() else 86400
        panel = not (len(sys.argv) > 3 and sys.argv[3].lower() == "nopanel")
        b = Boot(mode=mode, seconds=secs, panel=panel, say=print)
        try:
            b.run()
        except KeyboardInterrupt:
            pass
        return 0

    mode = "sbs"
    panel = True
    return run_gui(mode=mode, panel=panel)


if __name__ == "__main__":
    sys.exit(main())
