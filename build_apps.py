from pathlib import Path
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parent
stage = root / "build/dist"
stage.mkdir(parents=True, exist_ok=True)
common = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--onefile",
          "--distpath", str(stage), "--specpath", str(root / "build"),
          "--version-file", str(root / "version_info.txt")]
subprocess.run(common + ["--console", "--name", "PukeVRInput",
                        "--workpath", str(root / "build/offline_pad"),
                        "--exclude-module", "PIL",
                        str(root / "pukevr_pad.py")], cwd=root, check=True)
subprocess.run(common + ["--windowed", "--name", "PukeVR",
                        "--workpath", str(root / "build/offline_launcher"),
                        "--exclude-module", "PIL",
                        str(root / "vr_boot.py")], cwd=root, check=True)
