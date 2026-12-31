"""Check the published payload, not just the font author's source files."""
from pathlib import Path
import json, re, struct
from fam_session import PromptSession,verified_pack

p=Path('prompts')
verified_pack(p,PromptSession.files)
meta=json.loads((p/'manifest.json').read_text('utf8'))
assert meta['paths']==['../../../PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/Gameplay/Font/promptfont/promptfont.ufont']
assert len(meta['keycaps'])==70 and meta['keycaps'][36]=='Quest Touch Back'
data=(p/PromptSession.files[0]).read_bytes()
# UnrealPak single, uncompressed entry with serialized FFontFaceData.
assert data[24:28]==bytes(4)
size=struct.unpack_from('<Q',data,8)[0]
start=data.index(b'\x00\x01\x00\x00\x00\x10\x01\x00')
n=struct.unpack_from('<I',data,start-4)[0]
assert n+8==size and data[start+n:start+n+4]==bytes(4)
tt=data[start:start+n]
sections={}
for i in range(struct.unpack_from('>H',tt,4)[0]):
    tag,_,offset,length=struct.unpack_from('>4sIII',tt,12+16*i)
    sections[tag]=tt[offset:offset+length]
assert {b'cmap',b'loca',b'glyf',b'GSUB',b'head',b'name'}<=sections.keys()
assert 'PukeVR Keys'.encode('utf-16-be') in sections[b'name']
table=sections[b'cmap']
# Verify the BMP cmap the game can use for the new glyphs.
for i in range(struct.unpack_from('>H',table,2)[0]):
    platform,enc,o=struct.unpack_from('>HHI',table,4+8*i)
    if platform==3 and enc==1 and table[o:o+2]==b'\0\4':
        break
else:
    raise AssertionError('Missing Windows Unicode BMP cmap')
def u16(pos):
    return struct.unpack_from('>H',table,o+pos)[0]
def index(c):
    step=u16(6)
    for k in range(14,14+step,2):
        first=u16(k+step+2)
        if first<=c<=u16(k):
            delta=u16(k+step*2+2)
            position=k+step*3+2
            offset=u16(position)
            raw=u16(position+offset+2*(c-first)) if offset else c
            return ((raw+delta)&65535) if raw else 0
    return 0
ids=[index(0xe700+i) for i in range(70)]
assert len(set(ids))==70 and all(ids)
assert index(0x242f)==ids[6] and index(0xff25)==ids[7] and index(0x242e)==ids[0]
assert index(0x2424)==ids[9] and index(0x21f1)==ids[8]
assert all(index(ord(c)) and index(ord(c)) not in ids for c in 'WASD')
ink=Path('source/vr_key_ink.inc').read_text('utf8')
assert len(re.findall(r'^    "[0-9a-f]+"',ink,re.M))==70*48
for i,name in enumerate(meta['keycaps']):
    assert f'// {i}  {name}\n' in ink
for file in ['source/xr_present.cpp','source/hand_labels.h','source/cinema_widgets.h']:
    text=Path(file).read_text('utf8')
    assert all(x not in text for x in ['nativeKeys','keyAxes','paintKey(','VrPage::pack','WidgetRole::Prompt'])
print('PASS 70 native and palm glyphs, original font path, key aliases, no duplicate prompt pass')

