"""Show two silent example branches from the actual staged game movies."""
from pathlib import Path
import json
import subprocess
from encode import movies,root
from fam_session import digest


def make():
    data=json.loads((root/'fam/manifest.json').read_text(encoding='utf-8'))['movies']
    names=[]
    for kind in ('A','B'):
        names += [f'CHEERS_A_TYPE{kind}',f'DRINK_{kind}_TYPEA_02']+[f'RESULT_A_TYPE{kind}_02']*3
    cmd=['ffmpeg','-v','error','-y']
    count=0
    for name in names:
        key='Fam/T_FAM_'+name+'.mp4'
        assert digest(movies/key)==data[key]['sha256']
        count+=data[key]['frames']
        cmd+=['-i',movies/key]
    joined=''.join(f'[{i}:v]' for i in range(len(names)))
    graph=(f'{joined}concat=n={len(names)}:v=1:a=0,'
           'chromakey=0xad2b1a:0.105:0.045:1,scale=1600:900:flags=lanczos[fg];'
           'color=c=0x2d1828:size=1600x900:rate=24[bg];'
           '[bg][fg]overlay=shortest=1,format=yuv420p[v]')
    output=root/'character/match.mp4'
    subprocess.run(cmd+['-filter_complex',graph,'-map','[v]','-an','-c:v','libx264','-crf','16',
                        '-movflags','+faststart',output],check=True)
    info=json.loads(subprocess.check_output(['ffprobe','-v','error','-show_streams','-of','json',output]))
    assert int(info['streams'][0]['nb_frames'])==count
    print(output,count,'frames')


if __name__=='__main__':
    make()
