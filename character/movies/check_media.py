"""Decode every replacement, compare the actual video planes and audio with the local source."""
import hashlib
import json
from pathlib import Path
import subprocess

import numpy as np


def inspect(path):
    streams = json.loads(subprocess.check_output(
        ['ffprobe','-v','error','-show_streams','-of','json',path]))['streams']
    audio = [s for s in streams if s['codec_type']=='audio']
    assert len(audio) <= 1
    pcm = subprocess.check_output(['ffmpeg','-v','error','-xerror','-i',path,'-map','0:a:0',
                                   '-f','s16le','-']) if audio else None
    return streams[0], pcm


def planes(path, length):
    raw = subprocess.check_output(['ffmpeg','-v','error','-xerror','-i',path,'-an',
                                   '-vf','scale=640:360:flags=area','-pix_fmt','yuv420p',
                                   '-f','rawvideo','-'])
    pixels = 640*360
    data = np.frombuffer(raw, np.uint8).reshape(length, pixels*3//2)
    y = data[:, :pixels].reshape(-1,360,640)
    u = data[:, pixels:pixels*5//4].reshape(-1,180,320)
    v = data[:, pixels*5//4:].reshape(-1,180,320)
    # The original 1.0.2 screen keys at approximately 173/43/26, not BT.601 green.
    for plane, expected in zip((y,u,v),(173,43,26)):
        assert np.max(np.abs(plane[:,:8,:8].astype(int)-expected)) <= 3, path
    mask = (v > 75) | (u > 85)
    area = mask.mean((1,2))
    assert np.all((area > .10) & (area < .55)), (path, area.min(), area.max())
    assert not mask[:,0].any() and not mask[:,:,[0,-1]].any(), ('cropped',path)
    return np.stack((y[:,::2,::2],u,v),axis=-1).astype(np.int16)


def delta(a,b):
    return round(float(np.abs(a-b).mean()),4)


def verify_all(entries, raw, movies):
    assert set(entries) == {p.relative_to(movies).as_posix() for p in movies.rglob('*.mp4')}
    report, cuts = {}, {}
    for name, seq in entries.items():
        path = movies/name
        original, before = inspect(raw/name)
        current, after = inspect(path)
        for key in ('codec_name','width','height','avg_frame_rate','nb_frames','pix_fmt','duration'):
            assert current[key] == original[key], (name,key,current[key],original[key])
        assert current['profile'] == 'Main' and current['has_b_frames'] == 0
        assert current['start_time'] == '0.000000' and current['time_base'] == '1/24000'
        assert before == after, ('audio',name,len(before or b''),len(after or b''))
        frames = planes(path, len(seq))
        movement = [delta(a,b) for a,b in zip(frames, frames[1:])]
        label = path.stem[6:]
        if 'Still' not in label and 'CLOSE' not in label:
            assert max(movement) > .05, ('still', label, max(movement))
        cuts[label] = (frames[0].copy(),frames[-1].copy())
        loop = delta(frames[-1],frames[0])
        print(label,len(seq),'frames, max step',max(movement),'wrap',loop,flush=True)
        report[name] = dict(frames=len(seq),sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                            takes=sorted({take for take, _ in seq}))
    for prefix in ('A','B'):
        cheer = 'CHEERS_A_TYPE' + prefix
        for sub in ('01','02'):
            drink = f'DRINK_{prefix}_TYPEA_{sub}'
            error = delta(cuts[cheer][1], cuts[drink][0])
            assert error < .65, ('toast to drink cut',drink,error)
            print(cheer,drink,'join',error,'to result A/B',
                  *[delta(cuts[drink][1], cuts[f'RESULT_A_TYPE{i}_02'][0]) for i in 'AB'])
    assert delta(cuts['CHEERS_A_TYPEA_Still'][1], cuts['CHEERS_A_TYPEA'][0]) < .65
    print('Decoded',sum(map(len,entries.values())),'frames in',len(entries),'movies')
    return report


if __name__ == '__main__':
    from encode import plan, raw, movies
    verify_all(plan(), raw, movies)
