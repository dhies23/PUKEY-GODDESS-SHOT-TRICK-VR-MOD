"""Use the original media timelines. Do not merge alternate branches or loop the sip."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from pack import build, game_paths, DEFAULT_TOOL

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root))
from fam_session import TAG, verified_pack
study = root.parents[1] / '梵醺儿_局内动作习作' / '原片动作补充'
raw = Path(os.environ.get('PUKEVR_MOVIE_SOURCE',
           r'B:\ vr mod nicode\_102_pak\PUKEY_GODDESS_SHOT_TRICK\Content\Bacchus\Movie'))
frames = root / 'build/frames'
movies = root / 'build/Movie'


def sample(count, times, poses):
    """Piecewise time warp with exact endpoints and integer, ordered source frames."""
    assert times[0] == 0 and times[-1] == 1 and len(times) == len(poses)
    result = []
    for i in range(count):
        f = i/(count-1)
        j = next(k for k in range(1, len(times)) if f <= times[k])
        a = (f-times[j-1])/(times[j]-times[j-1])
        result.append(round(poses[j-1]*(1-a) + poses[j]*a))
    return result


def plan():
    entries = {}
    def add(path, seq):
        assert path not in entries and path in game_paths(), path
        entries[path] = seq
    with (study/'工程与原片对应表.csv').open(encoding='utf-8-sig', newline='') as f:
        for item, first, last, path, count, note in list(csv.reader(f))[1:]:
            take = int(item[:2])
            if take == 10:
                continue  # 11 is the continuous revision of this same result clip.
            if int(count) == 2:
                assert path.endswith('_CLOSE.mp4')
                last = int(first)+1
            seq = [(take, i) for i in range(int(first), int(last)+1)]
            assert len(seq) == int(count)
            add(Path(path).as_posix(), seq)

    def extra(name, take, times):
        add('Fam/T_FAM_'+name+'.mp4', [(take, t) for t in times])

    extra('BOW_A', 1, sample(34, [0,1], [1,56]))
    extra('CHEERS_A_TYPEA_Still', 19, [1]*6)
    extra('CHEERS_A_TYPEA', 19, sample(24, [0,.55,.83,1], [1,24,34,46]))
    for kind, counts in [('A',(79,86)), ('B',(63,70))]:
        for variant, n in enumerate(counts, 1):
            timing = ([0,.14,.22,.35,.52,.60,.77,.86,1] if variant == 1 else
                      [0,.13,.19,.32,.54,.63,.79,.87,1])
            times = sample(n, timing, [46,65,74,85,110,124,146,157,181])
            add(f'Fam/T_FAM_DRINK_{kind}_TYPEA_0{variant}.mp4',
                [(20 if kind == 'B' and t < 65 else 19, t) for t in times])
    return entries


def probe(path):
    output = subprocess.check_output(['ffprobe','-v','error','-show_streams','-of','json',path])
    return json.loads(output)['streams']


def encode(path, seq):
    source = raw/path
    dest = movies/path
    dest.parent.mkdir(parents=True, exist_ok=True)
    streams = probe(source)
    v = streams[0]
    assert (v['width'], v['height'], int(v['nb_frames']), v['avg_frame_rate']) == (2560,1440,len(seq),'24/1')
    # Match the game's BT.709 green screen, AVC Main (no B-frames) and packet clock.
    # Copy only the original, user-provided audio for this exact media source.
    cmd = ['ffmpeg','-v','error','-y','-framerate','24','-f','image2pipe','-c:v','png','-i','-',
           '-i',source,'-map','0:v:0','-map','1:a?','-map_metadata','-1','-c:a','copy',
           '-vf','scale=out_color_matrix=bt709,format=yuv420p,setsar=1',
           '-c:v','libx264','-preset','fast','-crf','14','-bf','0','-g','24',
           '-profile:v','main','-level:v','5.0','-video_track_timescale','24000',
           '-movflags','+faststart',dest]
    images = b''.join((frames/str(take)/f'{n:04}.png').read_bytes() for take, n in seq)
    subprocess.run(cmd, input=images, check=True)
    video = probe(dest)[0]
    assert video['nb_frames'] == v['nb_frames'] and video['duration'] == v['duration'], path
    print('Encoded', path, len(seq), flush=True)


def publish(entries):
    from check_media import verify_all
    report = verify_all(entries, raw, movies)
    fam = root/'fam'
    manifest = json.loads((fam/'manifest.json').read_text(encoding='utf-8'))
    output = fam/(TAG+'.pak')
    tool = os.environ.get('UNREALPAK') or shutil.which('UnrealPak') or DEFAULT_TOOL
    build(movies, output, tool)
    manifest['files'][output.name] = hashlib.sha256(output.read_bytes()).hexdigest()
    manifest['movies'] = report
    (fam/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
    verified_pack(fam)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--publish', action='store_true', help='Check all staged movies and replace the empty companion pak')
    parser.add_argument('terms', nargs='*', help='Render only matching filename substrings')
    args = parser.parse_args()
    entries = plan()
    if args.publish:
        publish(entries)
    else:
        for path, seq in entries.items():
            if not args.terms or any(name in path for name in args.terms):
                encode(path,seq)
        print('Planned:',len(entries),sum(map(len,entries.values())))
