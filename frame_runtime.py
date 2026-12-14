import json
import os
import subprocess
from pathlib import Path


def runtime_dll():
    cfg = Path(os.environ['LOCALAPPDATA']) / 'openvr/openvrpaths.vrpath'
    paths = json.loads(cfg.read_text(encoding='utf-8-sig'))['runtime']
    for path in paths:
        dll = Path(path) / 'bin/win64/openvr_api.dll'
        if dll.is_file():
            return str(dll)
    raise FileNotFoundError('SteamVR openvr_api.dll')


def test_controls(root):
    try:
        return subprocess.call([str(Path(root)/'build/frame_input_probe.exe'), '30'],
            cwd=root, env=dict(os.environ, PUKEVR_OPENVR_DLL=runtime_dll()))
    except (OSError, ValueError, KeyError, TypeError) as error:
        print('SteamVR input unavailable:', error)
        return 2


def steamvr_runtime():
    runtime = os.environ.get("XR_RUNTIME_JSON")
    if not runtime:
        import winreg
        try:
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Khronos\OpenXR\1") as key:
                runtime = winreg.QueryValueEx(key, "ActiveRuntime")[0]
        except OSError:
            return True
    return "steamxr" in runtime.lower() or "steamvr" in runtime.lower()


def start_frame(root, parent, say, seconds=86400, retry=False):
    root = Path(root)
    try:
        if not steamvr_runtime():
            say("Using native OpenXR runtime.")
            return None
        dll = runtime_dll()
        (root / 'log').mkdir(exist_ok=True)
        with (root / 'log/frame.log').open('ab' if retry else 'wb') as out:
            proc = subprocess.Popen([str(root / 'build/frame_input_probe.exe'),
                '--bridge', str(seconds), str(parent)], cwd=root,
                env=dict(os.environ, PUKEVR_OPENVR_DLL=str(dll)),
                stdout=out, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
        if not retry: say('正在自动检测 Steam Frame 手柄，详见 log/frame.log')
        return proc
    except (OSError, ValueError, KeyError, StopIteration, TypeError) as err:
        say('未找到 SteamVR 输入组件，使用 OpenXR 基础操作。' + str(err))
        return None
