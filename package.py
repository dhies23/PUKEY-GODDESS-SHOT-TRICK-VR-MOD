from pathlib import Path
import hashlib,json,zipfile
import win32api
from fam_session import FILES, SHELL_PAK, verified_pack, verified_shell, TableSession, PromptSession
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
for n in ['table_debug.py','frame_runtime.py','vr_boot.py','game_paths.py','play.py','test_controls.bat','test_frame.bat','build/test_universal.exe','build/check_runtime_profiles.exe','check_openxr.bat','pad_confirm.py','cup_assist.py','pukevr_pad.py','README.md','README.en.md','test_glasses.py','frame.ini','build/PukeVRHands072.exe','build/panelrecv.exe']:
 files[n]=(root/n).read_bytes()
files['build/pukevr.dll']=(root/'build/pukevr.dll').read_bytes()
files['build/pukevr_aim.dll']=(root/'build/pukevr_aim.dll').read_bytes()
verified_pack(root/'fam')
verified_shell(root/'fam')
verified_pack(root/'active', TableSession.files)
for n in ('manifest.json', *TableSession.files):
 files['active/'+n]=(root/'active'/n).read_bytes()
verified_pack(root/'prompts', PromptSession.files)
for n in ('manifest.json', *PromptSession.files):
 files['prompts/'+n]=(root/'prompts'/n).read_bytes()
movies=json.loads((root/'fam/manifest.json').read_text(encoding='utf-8')).get('movies',{})
if len(movies)!=38 or sum(item['frames'] for item in movies.values())!=1349:
 raise ValueError("Incomplete character movies. Run character/movies/encode.py --publish first.")
files['fam/disabled']=b''
for n in ('fam_session.py','fam/manifest.json','character/README.md','character/preview.png',
          'character/salute.png','character/salute.mp4','character/match.mp4'):
 files[n]=(root/n).read_bytes()
for name in (*FILES, SHELL_PAK):
 files['fam/'+name]=(root/'fam'/name).read_bytes()
for f in [*root.glob('character/Fam3D/*.py'),root/'character/Fam3D/requirements.txt',
          *root.glob('character/movies/*.py'),*root.glob('character/movies/*.md')]:
 files[f.relative_to(root).as_posix()]=f.read_bytes()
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
for name in ('Tailcoat.blend','studio.py','tailor.py','hand_paint.py','Gloves.png','tailored.png','grip.png','hammer-demo.mp4','grips.png'):
 files['art/'+name]=(art/name).read_bytes()
files['art/guide_art.py']=(art/'guide_art.py').read_bytes()
for name in [f'{i}.{ext}' for i in range(7) for ext in ('png','svg')]:
 files['art/guides/'+name]=(art/'guides'/name).read_bytes()
catalog=json.loads((art/'sources.json').read_text(encoding='utf-8'))
for name,entry in catalog['files'].items():
 if Path(name).name!=name or not name.endswith('.png'):raise ValueError(name)
 data=(art/'originals'/name).read_bytes()
 if hashlib.sha256(data).hexdigest()!=entry['sha256']:raise ValueError('Original art changed: '+name)
 files['art/originals/'+name]=data
if hashlib.sha256((art/'Table.pvm').read_bytes()).hexdigest()!=catalog['sha256']:raise ValueError('Re-export Table.blend')
for name in ('Table.blend','Table.pvm','table_model.py','blessing_model.py','tools_model.py','cards_model.py','active_media.py',
             'sources.json','label_sources.json','Blender.png','doll.png'):
 files['art/'+name]=(art/name).read_bytes()
for name in ('prompt_font.py','prompts.png','OFL.txt'):
 files['art/'+name]=(art/name).read_bytes()
for name in ('table.png','confirm.png','coin.png','overflow.png','pair.png','test_skill_cards.png','test_props.png','test_shatter.png','test_grips.png'):
 files['art/'+name]=(root/'build'/name).read_bytes()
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
