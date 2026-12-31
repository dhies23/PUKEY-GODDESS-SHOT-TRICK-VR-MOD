from pathlib import Path
import hashlib,json,zipfile
import win32api
root=Path(__file__).resolve().parent
release=root/'release'
base=root/'vendor'/'PukeVR-0.6.3-Universal-VR.zip'
assert hashlib.sha256(base.read_bytes()).hexdigest()=='8bd0505a691580e00e7f8edcf17781775b9e51535a99fceb6acae05a79c58d17'
version=(root/'VERSION').read_text().strip()
stage=release/f'PukeVR-{version}-Universal-VR'
release.mkdir(exist_ok=True)
files={}
with zipfile.ZipFile(base) as z:
 for name in z.namelist():
  n=name.split('/',1)[1]
  if n.startswith(('licenses/vgamepad/', 'licenses/third_party/ViGEm')):continue
  if n.startswith(('licenses/','build/','out/')) or n=='game_look':
   files[n]=z.read(name)
for n in ['frame_runtime.py','vr_boot.py','game_paths.py','play.py','test_controls.bat','test_frame.bat','build/test_universal.exe','build/check_runtime_profiles.exe','check_openxr.bat','pad_confirm.py','cup_assist.py','pukevr_pad.py','README.md','README.en.md','test_glasses.py','frame.ini','build/PukeVRHands072.exe','build/panelrecv.exe']:
 files[n]=(root/n).read_bytes()
files['build/pukevr.dll']=(root/'build/pukevr.dll').read_bytes()
files['build/pukevr_aim.dll']=(root/'build/pukevr_aim.dll').read_bytes()
files['desktop_view.py']=(root/'desktop_view.py').read_bytes()
files['test_desktop.py']=(root/'test_desktop.py').read_bytes()
for f in [*root.glob('source/*.cpp'),*root.glob('source/*.h'),root/'source/third_party/openvr.h',*root.glob('frame_input/*.json')]:
 if f.is_file():files[f.relative_to(root).as_posix()]=f.read_bytes()
for n in ['PukeVR.exe','PukeVRInput.exe']:
 exe=root/'build/dist'/n
 info=win32api.GetFileVersionInfo(str(exe),'\\')
 for kind in ('FileVersion','ProductVersion'):
  hi,lo=info[kind+'MS'],info[kind+'LS']
  actual=f'{hi>>16}.{hi&65535}.{lo>>16}.{lo&65535}'
  expected=version+'.0' if version.count('.')==2 else version
  if actual!=expected:raise ValueError(f'{n} {kind} {actual} differs from VERSION {version}. Run build_apps.py.')
 files[n]=exe.read_bytes()
if f'VERSION = "{version} Universal VR"'.encode() not in files['vr_boot.py']:
 raise ValueError('Launcher title differs from VERSION')
for f in [*root.glob('source/*.inc'),*root.glob('source/*.bat'),*root.glob('test_*.py'),root/'version_info.txt',root/'build_apps.py',root/'package.py',root/'verify.py']:
 files[f.relative_to(root).as_posix()]=f.read_bytes()
files['requirements.txt']=b'pywin32==312\n'
files['VERSION']=(version+'\n').encode()
art=root/'art' if (root/'art').is_dir() else root.parent/'art'
if (art/'tailored_mesh.inc').exists() and (art/'tailored_mesh.inc').read_bytes()!=files['source/tailored_mesh.inc']:
 raise ValueError("Blender export differs from the mesh used to build the presenter")
for name in ('Tailcoat.blend','studio.py','tailor.py','Gloves.png','tailored.png','grip.png'):
 files['art/'+name]=(art/name).read_bytes()
manifest={'version':version,'edition':'ResourceVR','base':'0.6.5.8','files':{n:{'size':len(b),'sha256':hashlib.sha256(b).hexdigest()} for n,b in files.items()}}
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
