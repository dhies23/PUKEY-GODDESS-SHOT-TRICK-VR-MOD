"""Rebuild and replay the exploration graph without changing the packaged mod."""
from pathlib import Path
import runpy

import build_solid


def main():
    if not __debug__:
        raise SystemExit("Run without -O; the replay checks depend on assertions.")
    if Path.cwd().resolve() != Path(__file__).resolve().parents[1]:
        raise SystemExit("Run from character: python Fam3D/offline_pat.py")
    target = Path("Fam3D/work/pat_debug")
    if target.resolve() != Path.cwd().resolve() / target:
        raise SystemExit("Refusing redirected debug output.")
    # test_steps imports 'out' when first loaded. Build and run in this
    # process so it verifies the debug container, not the release copy.
    build_solid.out = target
    build_solid.build()
    for module in ("test_pat", "test_solid", "test_follow", "test_side"):
        print("Replay:", module, flush=True)
        runpy.run_module(module, run_name="__main__")
    print("PASS: all offline exploration replays.", target)


if __name__ == "__main__":
    main()
