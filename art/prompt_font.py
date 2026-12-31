"""Author native UE keycaps and the matching palm ink from the local game art.
Build with Python + fontTools + Pillow + UnrealPak. No game install is written.
"""
import json, os, shutil, struct, sys, tempfile
from io import BytesIO
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
from fontTools.ttLib import TTFont
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.reverseContourPen import ReverseContourPen
from fontTools.pens.recordingPen import DecomposingRecordingPen

ART = Path(__file__).resolve().parent
ROOT = ART.parent
ASSETS = ART.parents[2]/'GameAssets/Pak/PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/Gameplay/Font'
DEST = '../../../PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/Gameplay/Font/promptfont/promptfont.ufont'
sys.path[:0] = [str(ROOT), str(ROOT/'character/movies')]
from pack import DEFAULT_TOOL, unreal, verify
from fam_session import GAME_HASH, digest

# Stable PUA ids shared by native_prompts.h and vr_buttons.h. Use the same
# silhouettes on the VR-only palm choices and the game's own UTextBlocks.
# Each profile has its own press surface, including Index squeeze straps,
# Wand trackpad, Frame D-pad, Touch face layout and Simple Select.
MODELS=['OpenXR','Steam Frame','Valve Index','Quest Touch','VIVE Wand','Windows MR','Simple']
ACTIONS=['Trigger','L Trigger','R Trigger','Grip','L Grip','R Grip','Back','Interact','Move','Navigate']
KEYS=[model+' '+act for model in MODELS for act in ACTIONS]
START = 0xe700
# The original keyboard, Xbox, PlayStation and Nintendo defaults in 27430232.
# Back has no text in this build. Respect the widget's own collapsed state.
CODES = ((0x242f,0x21fb,0x21e8,0x21fe), (0x242e,0x21d3,0x21e3,0x21d2),
         (0x2424,0x21ce), (0xff25,), (0x21f1,))
# During startup, before the first OpenXR profile arrives, use the common
# controller layout. The original 4-key movement run is resolved by UMG.
DEFAULT = (6,0,9,7,8)

def read_font(name):
    d = next(ASSETS.rglob(name+'.ufont')).read_bytes()
    n = int.from_bytes(d[:4],'little')
    f = TTFont(BytesIO(d[4:4+n]),recalcTimestamp=False)
    return f,d[4+n:]

from fontTools.svgLib.path import parse_path
from fontTools.pens.areaPen import AreaPen
from fontTools.pens.recordingPen import RecordingPen

def keycap(model,action):
    """100 unit design grid. Solid press surface, outlined adjacent controls."""
    pen=TTGlyphPen(None)
    wand=model==4
    simple=model==6
    axis=action in (8,9)
    face=action in (6,7) and not (action==7 and model>=4)
    dpad=model==1 and action==9
    left=action in (1,4,8) or dpad
    side=action in (1,2,4,5,6,8,9) or (action==7 and model<4)
    gap=43 if side else 0
    def paint(d,hole=False,offset=0):
        r=RecordingPen()
        parse_path(d,r)
        a=AreaPen()
        r.replay(a)
        t=TransformPen(pen,(10,0,0,-10,22+10*offset,790))
        r.replay(ReverseContourPen(t) if (a.value<0)!=hole else t)
    def path(d,hole=False):paint(d,hole,gap)
    def oval(x,y,rx,ry=None,hole=False):
        ry=ry or rx
        e=.4142
        a=.7071
        path(f'M{x} {y-ry} Q{x+e*rx} {y-ry} {x+a*rx} {y-a*ry} Q{x+rx} {y-e*ry} {x+rx} {y} Q{x+rx} {y+e*ry} {x+a*rx} {y+a*ry} Q{x+e*rx} {y+ry} {x} {y+ry} Q{x-e*rx} {y+ry} {x-a*rx} {y+a*ry} Q{x-rx} {y+e*ry} {x-rx} {y} Q{x-rx} {y-e*ry} {x-a*rx} {y-a*ry} Q{x-e*rx} {y-ry} {x} {y-ry} Z',hole)
    if side:
        # L/R are engraved full-size, independent of the highlight colour.
        if left:paint('M3 24H15V65H35V76H3Z')
        else:
            paint('M1 24H20Q36 24 36 40 Q36 51 26 55 L38 76H24L14 58H12V76H1Z')
            paint('M12 34H19Q25 34 25 41Q25 48 19 48H12Z',True)
    if face:
        if model>=4:
            # Menu, with the three bars stamped on the round physical button.
            oval(46,50,43)
            for y in (27,45,63):path(f'M20 {y}h52v10h-52Z',True)
            w=92
        else:
            # Place the selected key like the controller face, relative to
            # its unlit neighbour. Frame has a diamond rather than a pair.
            a=action==7
            if model==1:
                if a:
                    x,y=46,62
                    dots=[(46,10),(11,25),(81,25)]
                else:
                    x,y=62,50
                    dots=[(26,12),(10,50),(26,88)]
            elif model==2:
                x,y=39 if a else 36,62 if a else 38
                dots=[(63,15 if a else 85)]
            else:
                x,y=(37,62) if a else (61,38)
                dots=[(87,26) if a else (11,74)]
            for u,v in dots:
                oval(u,v,10)
                oval(u,v,4.6,hole=True)
            oval(x,y,36)
            def letter(d,cut=True):
                p=RecordingPen()
                parse_path(d,TransformPen(p,(1,0,0,1,x,y)))
                area=AreaPen()
                p.replay(area)
                dest=TransformPen(pen,(10,0,0,-10,22+10*gap,790))
                p.replay(ReverseContourPen(dest) if (area.value<0)!=cut else dest)
            if a:
                letter('M-24 22L-7 -23H7L24 22H11L8 13H-8L-11 22Z')
                letter('M-5 4L0 -11L5 4Z',False)
            else:
                letter('M-17 -22H3Q18 -22 18 -10Q18 -3 11 -1Q20 1 20 10Q20 22 4 22H-17Z')
                letter('M-6 -13H2Q7 -13 7 -9Q7 -5 2 -5H-6Z',False)
                letter('M-6 4H3Q9 4 9 9Q9 13 3 13H-6Z',False)
            w=100 if model!=2 else 77
    elif simple and action==8:
        # No thumbstick on Simple. Never advertise a nonexistent input.
        oval(48,50,44)
        oval(48,50,35,hole=True)
        path('M16 26L24 18L80 74L72 82Z')
        w=96
    elif simple:
        # Large round Select above the smaller menu key on a simple remote.
        path('M37 98V24Q37 2 61 2Q85 2 85 24V85 Q85 98 72 98Z')
        path('M44 91V25Q44 9 61 9Q78 9 78 25V84Q78 91 72 91Z',True)
        oval(61,29,13)
        oval(61,63,8)
        oval(61,63,3,hole=True)
        path('M0 23H15V13L33 29L15 45V35H0Z')
        w=86
    elif axis:
        if wand or dpad:
            if wand:
                oval(51,50,46)
                oval(51,50,39,hole=True)
            # Actual cross on Frame and recessed disc on the Vive.
            path('M40 14H62V39H87V61H62V86H40V61H15V39H40Z')
            oval(51,50,6,hole=True)
        else:
            # Thumbstick, with a distinct cap and a recessed oval base.
            path('M10 75Q10 58 35 55L32 65Q20 69 20 75Q20 87 51 87Q82 87 82 75Q82 68 68 65L71 55Q92 59 92 75Q92 96 51 96Q10 96 10 75Z')
            path('M31 26Q31 15 57 15Q83 15 83 26V32Q83 41 66 43L59 76Q51 82 40 76L49 43Q31 41 31 32Z')
            path('M0 33L15 18V27H25V39H15V48Z')
            path('M110 33L95 18V27H87V39H95V48Z')
        w=102 if wand or dpad else 111
    else:
        # Controller side view. An arrow terminates at the index trigger
        # or the long side squeeze. The non-target is only a thin outline.
        grip=action in (3,4,5)
        if wand:
            path('M40 36Q18 0 54 1L80 5Q103 7 99 32L94 46L91 90Q91 98 82 98H63Q56 98 56 91L55 47Z')
            path('M46 28Q32 6 55 9L77 12Q95 14 91 29L87 45L84 90H63L62 42Z',True)
            path('M42 26L93 20L94 28L44 34Z')
        else:
            if model==5:
                path('M41 25Q27 0 68 1Q102 2 104 36L93 39Q96 12 69 9Q39 6 49 22Z')
            if model==2:
                path('M92 34Q120 35 111 69Q106 90 83 93L86 84Q101 81 104 62Q107 45 93 43Z')
                path('M48 18Q32 12 32 1H42Q43 8 57 10Z')
            if model==1:
                path('M38 16V6H58V12H67V3H79V14Z')
            if model in (0,3):
                path('M49 13V4H70V13Z')
                path('M82 13V6H93V13Z')
            path('M32 16L91 14Q107 14 100 28L92 42L95 85Q96 98 82 98H73Q62 98 60 85L54 44L36 39Q28 36 29 26Z')
            path('M38 24L92 22L84 40L87 85Q87 90 81 90H73Q69 90 68 84L61 38L38 32Z',True)
        if grip:
            if model==2:
                path('M43 50L54 48L60 88L47 89Q39 72 43 50Z')
            else:
                path('M38 55Q40 47 49 50L54 85Q45 89 42 81Z')
            path('M1 61H17V49L36 67L17 85V73H1Z')
        else:
            path('M31 42L49 48Q51 62 35 72L28 65Q37 54 31 42Z')
            path('M1 47H12V37L28 53L12 69V59H1Z')
        w=120 if model==2 else 107
    return pen.glyph(),int(44+10*(w+gap))

def make_font():
    f,suffix=read_font('promptfont')
    assert suffix==bytes(4) and f['head'].unitsPerEm==1000
    cm=dict(f.getBestCmap())
    assigned={}
    for i,name in enumerate(KEYS):
        code=START+i
        assert code not in cm
        glyph,width=keycap(i//10,i%10)
        key=f'vrKey{i}'
        f['glyf'][key]=glyph
        glyph.recalcBounds(f['glyf'])
        f['hmtx'][key]=(width,glyph.xMin)
        assigned[code]=key
    for codes,idx in zip(CODES,DEFAULT):
        for code in codes:
            assert code in cm
            assigned[code]=assigned[START+idx]
    for sub in f['cmap'].tables:
        if sub.isUnicode() and sub.format in (4,12):
            sub.cmap.update(assigned)
    # Collapse the default WASD cluster in the same font even before the
    # first game-thread profile update. Keep single W/A/S/D letters intact.
    # Insert substitution ahead of the existing ligatures without rebuilding
    # unrelated font features.
    from fontTools.otlLib.builder import buildLigatureSubstSubtable,buildLookup
    table=f['GSUB'].table
    groups=[item.Feature for item in table.FeatureList.FeatureRecord if item.FeatureTag in ('liga','rlig')]
    if groups:
        wasd=tuple(cm[c] for c in (0xff37,0xff21,0xff33,0xff24))
        lookup=buildLookup([buildLigatureSubstSubtable({wasd:assigned[START+8]})])
        idx=len(table.LookupList.Lookup)
        table.LookupList.Lookup.append(lookup)
        table.LookupList.LookupCount=idx+1
        for feature in groups:
            feature.LookupListIndex.insert(0,idx)
            feature.LookupCount+=1
    # Keep the original OFL artwork for all unrelated bindings, including
    # arbitrary remapped movement letters. The derived face has a new family.
    nt=f['name']
    nt.names=[n for n in nt.names if n.nameID not in (0,1,3,4,6,13,16,17)]
    license_text=(ART/'OFL.txt').read_text(encoding='utf8')
    for key,value in {0:license_text.split('This Font')[0],1:'PukeVR Keys',
                      3:'PukeVR Keys 0755',4:'PukeVR Keys',6:'PukeVRKeys',13:license_text}.items():
        nt.setName(value,key,3,1,0x409)
    out=BytesIO()
    f.save(out)
    data=out.getvalue()
    check=TTFont(BytesIO(data))
    assert len(check.getBestCmap())==len(cm)+len(KEYS)
    for code,g in assigned.items():
        assert check.getBestCmap()[code]==g
    for ix in range(len(KEYS)):
        glyph=check['glyf'][assigned[START+ix]]
        assert -210<=glyph.yMin<glyph.yMax<=790
        assert 0<=glyph.xMin<glyph.xMax<check['hmtx'][assigned[START+ix]][0],(ix,glyph.xMin,glyph.xMax,check['hmtx'][assigned[START+ix]])
    return data,struct.pack('<I',len(data))+data+suffix

def render_ink(data):
    # Fixed-size four-bit coverage, supersampled offline. Avoid font loading,
    # shaping and GDI allocations on controller swaps at run time.
    lines=['// Generated by art/prompt_font.py. See art/OFL.txt.',
           'static constexpr int keyHeight=48;',
           'static const char* const coverage[]={']
    for i in range(len(KEYS)):
        font=ImageFont.truetype(BytesIO(data),4*46)
        c=chr(START+i)
        w=round(font.getlength(c)/4)
        im=Image.new('L',(w*4,48*4))
        ImageDraw.Draw(im).text((0,148),c,font=font,anchor='ls',fill=255)
        im=im.resize((w,48),Image.Resampling.LANCZOS)
        assert im.getextrema()==(0,255)
        lines.append(f'    // {i}  {KEYS[i]}')
        for j in range(48):
            row=''.join(format((im.getpixel((x,j))+8)//17,'x') for x in range(w))
            lines.append('    "'+row+'"'+(',' if j==47 else ''))
    lines.append('};')
    (ROOT/'source/vr_key_ink.inc').write_text('\n'.join(lines)+'\n',encoding='utf8')

def preview(data):
    im=Image.new('RGB',(1200,868),'#211322')
    d=ImageDraw.Draw(im)
    def text(x,y,s,size,fill,face='msyhbd.ttc',anchor='lm'):
        d.text((x,y),s,font=ImageFont.truetype(face,size),fill=fill,anchor=anchor)
    def stamp(x,y,code,px=60):
        text(x,y,chr(code),px,'#fff4e5',BytesIO(data),'mm')
    text(54,57,'手柄按键',40,'#fff4e5')
    text(316,63,'L 左手    R 右手    箭头指向按压位置',23,'#f3c9d3')
    text(1145,57,'PUKEVR     /     0.7.5.11',24,'#edb781',anchor='rm')
    d.line((54,105,1146,105),'#ae4763',2)
    for j,model in enumerate([3,2,1,4,5,6]):
        row=MODELS[model]
        items=[model*10+i for i in (6,7,2,5,8,9)]
        y=211+j*81
        text(55,y,row,25,'#f3c9d3')
        for col,idx in enumerate(items):
            x=314+col*154
            if j==0:text(x,144,['菜单','互动','右扳机 / 选择','右握把','移动','导航'][col],24,'#f6c583',anchor='mm')
            if model==6 and col>2:
                text(x,y,'—',26,'#aa8491',anchor='mm')
            else:
                stamp(x,y,START+idx,68)
    d.line((54,691,1146,691),'#ae4763',2)
    for col,(idx,action) in enumerate([(5,'选择 / 撤销'),(2,'确认弃牌'),(1,'左侧选项')]):
        x=62+col*370
        d.rounded_rectangle((x,729,x+339,818),10,fill='#ba1045' if col==1 else '#4a2539')
        stamp(x+85,773,START+30+idx,76)
        text(x+159,773,action,29,'#fff4e5')
    im.save(ART/'prompts.png')

def build():
    font,payload=make_font()
    render_ink(font)
    preview(font)
    tool=Path(os.getenv('UNREALPAK') or shutil.which('UnrealPak') or DEFAULT_TOOL)
    folder=ROOT/'prompts'
    folder.mkdir(exist_ok=True)
    target=folder/'PukeVR_Prompts_0755_P.pak'
    with tempfile.TemporaryDirectory(dir=folder) as td:
        tmp=Path(td)
        src=tmp/'promptfont.ufont'
        src.write_bytes(payload)
        response=tmp/'font-files.txt'
        response.write_text(f'"{src}" "{DEST}"\n',encoding='utf-8-sig')
        pak=tmp/target.name
        unreal(tool,pak,f'-Create={response}','-patchpaddingalign=2048')
        version=verify(tool,pak,{DEST:src},tmp/'unpacked')
        pak.replace(target)
    manifest={'game_utoc_sha256': GAME_HASH,'files':{target.name:digest(target)},
              'paths':[DEST],'pak':version,'keycaps':KEYS}
    (folder/'manifest.json').write_text(json.dumps(manifest,indent=2,ensure_ascii=False)+'\n',encoding='utf8')
    print('PASS checked font metrics, key mapping, single native font path and byte-for-byte UE readback')

if __name__=='__main__':
    build()



