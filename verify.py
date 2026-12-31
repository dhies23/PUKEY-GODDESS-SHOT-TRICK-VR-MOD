"""Rebuild, exercise offline tests and verify the distribution."""
import os
from pathlib import Path
import subprocess
import sys
import time

root = Path(__file__).resolve().parent
os.chdir(root)
Path("build").mkdir(exist_ok=True)
os.environ.setdefault("XRI",os.getenv("OPENXR_INCLUDE",r"K:\vr demon\UE_5.8\Engine\Source\ThirdParty\OpenXR\include"))
os.environ["PYTHONUTF8"]="1"
os.environ["PYTHONIOENCODING"]="utf-8"
if not (Path(os.environ["XRI"])/"openxr/openxr.h").is_file():
    sys.exit("Set XRI to the directory with openxr/openxr.h")
version=Path('VERSION').read_text().strip()
log=Path('build')/time.strftime('debug-%Y%m%d-%H%M%S.log')

def run(*args):
    print(version,*args,flush=True)
    with log.open('ab') as output:
        output.write(('\n> '+' '.join(args)+'\n').encode())
        output.flush()
        result=subprocess.run(args,stdout=output,stderr=subprocess.STDOUT,timeout=240)
    if result.returncode:
        print(log.read_bytes().decode('utf-8','replace')[-1800:])
        sys.exit(1)

def batch(name):
    run('cmd.exe','/d','/c','source\\'+name+'.bat')

steps=sys.argv[1:] or ['native','apps','dist']
if 'debug' in steps:
    # _CL_ is appended after the normal release switches. Only test executables are rebuilt.
    previous=os.environ.get('_CL_','')
    os.environ['_CL_']=previous+' /Od /Ob0 /Zi /RTC1'
    try:
        for name in ('test_spatial','test_touch','test_quality'):
            batch(name)
    finally:
        os.environ['_CL_']=previous
if 'native' in steps:
    for name in ('test_direct','test_glasses','test_selection','test_match','test_help_focus','test_cards','test_checks','test_desktop','test_fam_session','test_fam_switches','test_prompt_session','test_prompt_boot','test_prompt_font','test_active_media','test_skill_skip','test_coin','test_table_debug','test_table_art'):
        run(sys.executable,name+'.py')
    for name in ('build_board','test_card_identity','test_table','test_spatial','test_touch','test_quality','build_frame_probe','build_game_look','build_check_profiles','build_universal_test'):
        batch(name)
    run('build\\test_universal.exe')
if 'gpu' in steps:
    run('build\\test_quality.exe','--gpu')
    run('build\\test_props.exe','--gpu')
if 'movies' in steps:
    run(sys.executable,'character/movies/test_pack.py')
    run(sys.executable,'character/movies/check_media.py')
if 'apps' in steps or 'offline_apps' in steps:
    run(sys.executable,'build_apps.py')
    run(sys.executable,'test_lifecycle.py',*(['--offline'] if 'offline_apps' in steps else []))
if 'dist' in steps:
    run(sys.executable,'package.py')
print('PASS',version,log,flush=True)
