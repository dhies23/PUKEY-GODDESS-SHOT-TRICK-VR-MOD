from pathlib import Path
import hashlib,json,zipfile
root=Path(__file__).resolve().parent
release=root/'release'
base=root/'vendor'/'PukeVR-0.6.3-Universal-VR.zip'
assert hashlib.sha256(base.read_bytes()).hexdigest()=='8bd0505a691580e00e7f8edcf17781775b9e51535a99fceb6acae05a79c58d17'
stage=release/'PukeVR-0.6.3-Universal-VR'
release.mkdir(exist_ok=True)
files={}
with zipfile.ZipFile(base) as z:
 for name in z.namelist():
  n=name.split('/',1)[1]
  if n.startswith(('licenses/vgamepad/', 'licenses/third_party/ViGEm')):continue
  if n.startswith(('licenses/','build/','out/')) or n=='game_look':
   files[n]=z.read(name)
for n in ['frame_runtime.py','vr_boot.py','game_paths.py','play.py','test_controls.bat','test_frame.bat','build/test_universal.exe','build/check_runtime_profiles.exe','check_openxr.bat','pad_confirm.py','cup_assist.py','pukevr_pad.py','README.md','frame.ini','build/frame_input_probe.exe','build/panelrecv.exe']:
 files[n]=(root/n).read_bytes()
files['build/pukevr.dll']=(root/'build/pukevr.dll').read_bytes()
files['build/pukevr_aim.dll']=(root/'build/pukevr_aim.dll').read_bytes()
files['desktop_view.py']=(root/'desktop_view.py').read_bytes()
for f in [*root.glob('source/*.cpp'),*root.glob('source/*.h'),root/'source/third_party/openvr.h',*root.glob('frame_input/*.json')]:
 if f.is_file():files[f.relative_to(root).as_posix()]=f.read_bytes()
for n in ['PukeVR.exe','PukeVRInput.exe']:files[n]=(root/'build/dist'/n).read_bytes()
files['requirements.txt']=b'pywin32==312\n'
files['VERSION']=b'0.6.3\n'
manifest={'version':'0.6.3','edition':'Universal VR','date':'2026-12-13','files':{n:{'size':len(b),'sha256':hashlib.sha256(b).hexdigest()} for n,b in files.items()}}
files['MANIFEST.json']=json.dumps(manifest,indent=2).encode()
archive=release/(stage.name+'.zip')
with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
 for n,b in files.items():
  dest=stage/n;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_bytes(b)
  z.writestr(stage.name+'/'+n,b)
with zipfile.ZipFile(archive) as z:
 assert z.testzip() is None
 assert all(z.read(stage.name+'/'+n)==b for n,b in files.items())
digest=hashlib.sha256(archive.read_bytes()).hexdigest()
archive.with_suffix('.zip.sha256').write_text(digest+'  '+archive.name+'\n')
print(archive,len(files),digest)
