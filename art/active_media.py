"""Create the independent, temporary hand-action media patch for Steam 27430232.
The game owns OnOpened/OnEnd. Keep a decodable, short, silent chroma sample
instead of deleting the media source or redirecting general movie playback.
"""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'character/movies'))
sys.path.insert(0, str(ROOT))
from pack import MOUNT, DEFAULT_TOOL, unreal, verify
from fam_session import TableSession, GAME_HASH, digest

# Items 1..10. Kiss is in CS_Battle_Trick_PukeyKiss_AfterCheer. The
# similarly named PRAY_SOUL and BLOODVOMIT belong to exploration.
SKILLS = ('LIGHTER_A','TWOHAND_A','ICEPICK_A','PRAY_A','BELL_A','HAMMER_A',
          'DOPING_A','COINTOSS_A_01','PUKEYKISS_A','RESETSHOT_A')
PATHS = ['Player/T_PLAYER_'+name+'.mp4' for name in SKILLS]


def build():
    tool = Path(os.getenv('UNREALPAK') or shutil.which('UnrealPak') or DEFAULT_TOOL)
    folder = ROOT / TableSession.folder
    folder.mkdir(exist_ok=True)
    source = ROOT/'art/originals/T_PLAYER_DOPING_A_000034.png'
    target = folder / TableSession.files[0]
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        tmp = Path(tmp)
        # The key is a uniform patch from an existing game frame, outside
        # both the border and the animated region. No hand or soundtrack.
        media = tmp/'silent.mp4'
        subprocess.run(['ffmpeg','-v','error','-loop','1','-framerate','24','-i',source,
                        '-frames:v','5','-an','-vf','crop=16:16:340:330,scale=2560:1440:out_color_matrix=bt709,format=yuv420p,setsar=1',
                        '-c:v','libx264','-bf','0','-profile:v','main','-level:v','5.0','-video_track_timescale','24000',
                        '-movflags','+faststart',media],check=True)
        stream, = json.loads(subprocess.check_output(['ffprobe','-v','error','-show_streams','-of','json',media]))['streams']
        assert stream['codec_name']=='h264' and stream['nb_frames']=='5' and stream['avg_frame_rate']=='24/1'
        assert (stream['width'],stream['height'])==(2560,1440)
        pixels = subprocess.check_output(['ffmpeg','-v','error','-i',media,'-pix_fmt','rgb24','-f','rawvideo','-'])
        assert len(pixels)==2560*1440*5*3
        assert max(pixels[0::3])<32 and min(pixels[1::3])>245 and max(pixels[2::3])<32
        files = {}
        for rel in PATHS:
            file = tmp/rel
            file.parent.mkdir(exist_ok=True)
            shutil.copyfile(media,file)
            files[MOUNT+rel] = file
        response = tmp/'patch.txt'
        response.write_text(''.join(f'"{file}" "{path}"\n' for path,file in files.items()),encoding='utf-8-sig')
        pak = tmp/target.name
        unreal(tool,pak,f'-Create={response}','-patchpaddingalign=2048')
        version = verify(tool,pak,files,tmp/'readback')
        pak.replace(target)
    record = {'game_utoc_sha256': GAME_HASH, 'files': {target.name:digest(target)},
              'paths':PATHS, 'frames':5, 'fps':24, 'audio':False, 'pak':version}
    (folder/'manifest.json').write_text(json.dumps(record,indent=2)+'\n',encoding='utf-8')
    print('PASS ten exact player media paths, key-only frames, no audio, UnrealPak extraction and byte comparison')


if __name__=='__main__':
    build()
