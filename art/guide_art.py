"""Build the controller illustrations. Runtime loads the rendered sheets only.

Run from this checkout with resvg_py and fontTools. Read the same local game
fonts as the title screen and the hand/card images in art/originals. The SVG
paths contain just the glyphs used by this UI, no font files are distributed.
"""
from functools import lru_cache
from pathlib import Path
from io import BytesIO
import math, sys, random
from fontTools.ttLib import TTFont
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.roundingPen import RoundingPen
import resvg_py
ART=Path(__file__).resolve().parent
OUT=ART/'guides'
PAK=ART.parents[2]/'GameAssets/Pak/PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/Gameplay/Font'
OUT.mkdir(exist_ok=True)
INK='#180e1a'
WHITE='#fff9ef'
PINK='#ee004a'
WINE='#8d1035'
RED='#cd063f'
GOLD='#e9b87f'
TEAL='#3beac5'
SILVER='#b2a8b2'
DARK='#322735'
HI='#685962'
NAMES=['OpenXR','Steam Frame','Valve Index','Quest Touch','VIVE Wand','Windows MR','Simple']
body=[]
add=body.append

@lru_cache(None)
def typeface(n):
    b=next(PAK.rglob(n+'.ufont')).read_bytes()
    f=TTFont(BytesIO(b[4:4+int.from_bytes(b[:4],'little')]))
    return f.getGlyphSet(),f.getBestCmap(),f['head'].unitsPerEm
def txt(s,x,y,px,color=INK,face=0,anchor='middle',limit=800,space=0,stroke=0):
    g,cmap,em=typeface(['MiSans-Demibold','NotoSerifSC-Black','Amarante-Regular','Oswald-Medium'][face])
    seq=[g[cmap[ord(c)]] for c in s]
    sy=px/em
    sx=min(sy,(limit-space*(len(seq)-1))/sum(c.width for c in seq))
    w=sum(c.width for c in seq)*sx+space*(len(seq)-1)
    if anchor=='middle':x-=w/2
    if anchor=='end':x-=w
    dest=SVGPathPen(g)
    for c in seq:
        c.draw(TransformPen(RoundingPen(dest,roundFunc=lambda v:round(v,1)),(sx,0,0,-sy,x,y)))
        x+=sx*c.width+space
    path(dest.getCommands(),color,color if stroke else 'none',stroke)
def path(d,f=INK,s='none',w=0,opt=''):
    add(f'<path d="{d}" fill="{f}" stroke="{s}" stroke-width="{w}" {opt}/>')
def line(d,col=INK,w=3,opt=''):path(d,'none',col,w,opt)
def oval(x,y,rx,ry,f,s='none',w=0,opt=''):
    add(f'<ellipse cx="{x}" cy="{y}" rx="{rx}" ry="{ry}" fill="{f}" stroke="{s}" stroke-width="{w}" {opt}/>')
def box(x,y,w,h,f,r=0,s='none',sw=0):
    add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="{f}" stroke="{s}" stroke-width="{sw}"/>')
def group(t='',a=1):add(f'<g transform="{t}" opacity="{a}">')
def end():add('</g>')
def img(n,x,y,w,h,extra=''):
    name=next((ART/'originals').glob(n+'*.png')).name
    add(f'<image x="{x}" y="{y}" width="{w}" height="{h}" preserveAspectRatio="none" xlink:href="../originals/{name}" {extra}/>')
def sparkle(x,y,r,col):
    group(f'translate({x},{y}) scale({r/20})')
    path('M0 -28Q2 -4 19 0Q2 1 0 28Q-3 2 -19 0Q-3 -2 0 -28',col)
    end()
def edge(y,dy,seed):
    rnd=random.Random(seed)
    return ' '.join(f'{x},{round(y+dy*x/1360+rnd.uniform(-3,3),1)}' for x in range(0,1361,8))
def defs():
    add('<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="1360" height="1360" viewBox="0 0 1360 1360" stroke-linejoin="round" stroke-linecap="round"><defs>')
    for code,a,b in [('paper','#fff9ef','#f2dbcf'),('gun','#6f6271','#251b2a'),('porcelain','#ffffff','#e6dfe5'),('cherry','#f62056','#a70032'),('dark','#2b121f','#110c15')]:
        add(f'<linearGradient id="{code}" x1="0%" y1="0%" x2="65%" y2="100%"><stop stop-color="{a}"/><stop offset="1" stop-color="{b}"/></linearGradient>')
    add('<pattern id="dots" width="8" height="8" patternUnits="userSpaceOnUse" patternTransform="rotate(22)"><circle cx="3" cy="3" r="1.45" fill="#7f233c"/></pattern>')
    add('<pattern id="strap" width="6" height="6" patternUnits="userSpaceOnUse"><path d="M0 0L6 6M0 6L6 0" stroke="#b5a1a5" stroke-width="1"/></pattern>')
    add('<pattern id="knurl" width="6" height="6" patternUnits="userSpaceOnUse" patternTransform="rotate(35)"><path d="M0 0V6" stroke="#170d18" stroke-width="3"/></pattern>')
    # Crops defined in source frame coordinates (640 x 360).
    add('<clipPath id="flame"><path d="M228 216Q228 206 245 210L277 224 266 201Q262 184 282 190L301 193 310 152 315 196 321 179 334 181 337 207 346 201 369 218 393 229 426 241 453 268 470 309 297 309 289 304Q265 307 268 278L275 272 256 261 264 245 235 229Z"/></clipPath>')
    add('</defs>')
def joystick(x,y,r=34):
    group(f'translate({x} {y}) scale({r/34})')
    oval(0,2,44,40,'#968697',INK,4)
    oval(0,0,41,37,INK)
    oval(0,2,33,30,'#372d3d')
    oval(0,1,24,23,INK)
    path('M-32 -19V-5C-32 32 32 29 32 -5V-19Z','#59505c',INK,5)
    path('M-32 -19V-5C-32 32 32 29 32 -5V-19Z','url(#knurl)')
    oval(0,-19,34,29,'#796e78',INK,5)
    oval(0,-18,28,24,'url(#gun)',INK,2)
    line('M-21 -29Q-13 -43 8 -38','#e5d9df',3)
    line('M-24 -8Q-17 7 6 5','#918997',1.8)
    oval(0,-18,17,14,'none','#514554',1.5)
    end()
def button(x,y,letter,side,r=19,active=False):
    group(f'translate({x} {y})')
    oval(0,5,r+2,r+2,INK,INK,3)
    oval(0,0,r,r,'url(#cherry)' if active else DARK,INK,3)
    line(f'M{-r*.77} -5Q{-r*.52} {-r} {r*.43} {-r*.80}', '#ff9aac' if active else '#a292a2',2)
    group(f'scale({side} 1)')
    if letter=='menu':
        for v in [-6,0,6]:line(f'M-8 {v}H8',WHITE,2.6)
    elif letter=='view':
        box(-9,-8,12,10,'none',1,WHITE,2);box(-4,-3,12,10,INK,1,WHITE,2)
    elif letter=='system':oval(0,0,r*.48,r*.25,'none',SILVER,2)
    elif letter=='windows':
        for u in [-7,1]:
            for v in [-7,1]:box(u,v,6,6,WHITE)
    elif letter:txt(letter,0,r*.39,r*1.12,WHITE,3,stroke=.6)
    end();end()
def grip(d,glint):
    path(d,'url(#cherry)',INK,5)
    line(glint,'#ffafad',3.2)
def strap(x,y):
    group(f'translate({x} {y})')
    line('M-9 0C-36 63 -76 65 -61 32Q-49 11 -4 0',INK,6)
    line('M-8 0Q-30 49 -54 49','#b79399',1.6)
    end()
def handle(white=False,block=False):
    d='M-82 35C-57 121 -77 211 -54 278C-43 320 22 316 41 267C70 206 43 123 101 38Z'
    path(d,'url(#porcelain)' if white else 'url(#gun)',INK,7)
    path('M-80 51C-58 106 -75 206 -55 268Q-36 327 13 284C-24 278 -28 205 -13 145Q11 82 74 79Z','#aea2b3' if white else '#271d2c')
    path('M-38 150C-42 241 -36 288 2 290Q-50 313 -54 221Z','#756b83' if white else '#4e4053')
    line('M-39 146C-41 206 -37 278 -11 288',INK,2.3)
    line('M67 96C27 151 60 244 17 276',WHITE if white else '#ac92a1',4)
    path('M24 125Q2 168 12 242L33 166 40 110Z',WHITE if white else '#635667')
    line('M4 288Q19 284 28 268',INK,2.2)
    oval(-4,292,10,4,INK)
    strap(-4,292)
    if block:grip('M-58 111Q-91 94 -95 119L-96 159Q-89 170 -61 164Z','M-86 124V149')
    else:grip('M-56 103Q-83 90 -91 118L-96 168Q-96 191 -68 185L-56 169Z','M-76 112Q-88 119 -88 158')
def trigger(x,y):
    group(f'translate({x} {y})')
    grip('M-36 24Q-53 -7 -31 -35L13 -45Q32 -44 31 -21L29 12Z','M-31 -23Q-22 -32 7 -36')
    line('M-26 -13L14 -21',WINE,3);end()
def shell(white=False):
    path('M-117 -33C-147 61 -78 119 -27 118Q74 140 115 35L118 -21Z','#b6aabc' if white else '#2a2131',INK,7)
    path('M-107 3C-101 99 -23 126 38 100Q-73 109 -70 11Z',WHITE if white else '#574a5d')
    line('M-99 60Q-60 130 34 109',INK,2)
def circular(side,style):
    quest=style==3
    handle(quest,style==1)
    trigger(36,-87)
    shell(quest)
    oval(0,-4,122,111,'#fbf5ee' if quest else '#524155',INK,7)
    oval(-2,-6,115,104,'url(#gun)',INK,3)
    path('M-108 -29C-98 -113 7 -128 73 -76Q-22 -99 -108 -29Z','#7b6d7c')
    path('M-108 23C-66 119 67 124 108 14Q45 80 -108 23Z','#211927')
    line('M-98 -53Q-45 -129 59 -93','#f8e7db',3.4)
    line('M85 50Q66 82 17 92','#938095',1.8)
    if style==1:
        joystick(-48,15,33)
        if side>0:
            for (x,y),label in zip([(52,-36),(86,-3),(53,32),(19,-3)],'YBAX'):
                button(x,y,label,side,16,label=='B')
        else:
            group('translate(49 0)')
            path('M-15 -50H15V-16H49V16H15V50H-15V16H-49V-16H-15Z','#413646',INK,7)
            for k in range(4):
                group(f'rotate({90*k})')
                path('M-8 -28L0 -38 8 -28Z',WHITE);end()
            oval(0,0,10,10,'#292331');end()
        button(-8,-51,'menu' if side==1 else 'view',side,15)
        button(-2,62,'system',side,16)
        return [(29,-118),(88,-2) if side>0 else (61,-2),(-51,14),(-82,139)]
    joystick(-49,-23,34)
    button(62,-36,'B' if side>0 else 'Y',side,22,side>0)
    button(37,17,'A' if side>0 else 'X',side,23)
    button(-13,64,'system' if side>0 else 'menu',side,14)
    oval(-66,43,24,16,'#342d39',INK,1.4)
    for i in range(4):
        for j in range(2):oval(-77+i*7,39+j*7,1.8,1.8,'#847886')
    oval(2,-77,4,4,TEAL)
    return [(29,-118),(83,-37) if side>0 else (-35,-50),(-42,-2) if side>0 else (-28,70),(-83,150)]

def index(side):
    # Index. Open crescent on the outside and a separate woven strap.
    path('M52 -80C172 -97 178 86 154 160C140 216 90 279 0 304L-16 263C88 230 115 150 114 90Q111 -4 58 -5Z','url(#gun)',INK,8)
    path('M127 -38C197 123 117 262 0 304L-4 285C83 258 171 139 127 -38','#291c2e')
    line('M99 -53Q149 -23 145 73M113 201Q86 244 42 266','#c3acb7',4)
    for x,y in [(114,-37),(141,12),(151,81),(140,152),(117,202),(70,248),(19,274)]:
        oval(x,y,4,6,INK)
    path('M61 36C109 143 62 216 8 257L-9 227Q49 172 22 70Z','#1c1521',INK,6)
    path('M58 63Q100 137 55 215L18 194Q52 125 12 80Z','#786a79',INK,4)
    path('M58 63Q100 137 55 215L18 194Q52 125 12 80Z','url(#strap)')
    line('M60 74Q92 146 49 205',SILVER,2,'stroke-dasharray="4 5"')
    trigger(16,-94)
    path('M-87 18C-69 110 -108 136 -95 209L-71 278Q-34 332 18 286L29 256Q-21 177 37 56Z','url(#gun)',INK,8)
    path('M-77 52C-66 99 -97 158 -89 208L-69 266Q-52 288 -25 289C-69 197 -47 108 -33 57Z','#231a27')
    path('M-66 246Q-38 267 -5 240L15 275Q-15 312 -55 281Z','#514754',INK,3)
    line('M-30 107Q-55 173 -21 236','#887b8d',4)
    grip('M-80 90C-102 103 -120 186 -92 228L-73 226Q-86 151 -61 103Z','M-84 116Q-101 162 -93 198')
    for j in range(3):line(f'M-101 {144+19*j}l19 3',WINE,2)
    strap(-17,291)
    path('M-98 12C-91 121 32 117 90 12L68 -60 -70 -64Z','#473649',INK,7)
    path('M-103 -30Q-89 -100 -14 -110C51 -124 98 -88 104 -31C114 43 22 96 -50 62Q-117 45 -103 -30','url(#gun)',INK,7)
    line('M-95 -28Q-76 -106 9 -104M90 -47Q104 4 54 39','#b2a8b2',3)
    path('M-27 -55C-21 -103 13 -94 21 -66C30 -35 9 24 -5 27C-38 30 -35 -28 -27 -55',INK,INK,3)
    path('M-23 -48C-19 -91 11 -89 15 -61C23 -28 1 20 -8 19C-32 17 -26 -19 -23 -48','#726276',INK,2)
    line('M-13 -67Q0 -78 7 -63','#c9bac2',2)
    joystick(61,-24,30)
    button(-64,-42,'B',side,20,side>0)
    button(-57,8,'A',side,20)
    button(-3,48,'',side,11)
    oval(25,44,4,4,TEAL)
    return [(10,-126),(89,-32),(-53,28) if side<0 else (-65,-25),(-95,170)]
def touchpad(x,y,r):
    group(f'translate({x} {y}) scale({r/60})')
    oval(0,0,63,63,'#85778a',INK,5)
    oval(0,0,58,58,'url(#gun)',INK,3)
    line('M-52 -16Q-32 -66 20 -51','#d5c9cd',3)
    for i in range(4):
        group(f'rotate({i*90})')
        path('M-6 -40L0 -46 6 -40Z',SILVER);end()
    oval(0,0,13,13,'none',HI,2)
    end()
def wand(side):
    # Vive's flared lighthouse head, with recessed optical sensors.
    strap(0,295)
    path('M-74 -25L-48 268Q-43 314 0 310Q49 312 51 267L73 -22Z','url(#gun)',INK,8)
    path('M-65 9L-48 267Q-44 308 8 306L-14 250L-29 25Z','#302334')
    path('M30 83L50 34L38 260Q28 293 -6 292L14 262Z','#746775')
    line('M40 94L30 247M-35 205L-30 264',INK,2)
    line('M-31 277Q0 298 34 276','#b4a2b5',3)
    for sign in [-1,1]:
        group(f'scale({sign} 1)')
        grip('M-50 77L-65 86L-58 179L-43 178Z','M-58 99L-54 153');end()
    path('M-81 -58L-136 -143C-181 -239 182 -236 136 -143L77 -49Z','#3b3043',INK,8)
    path('M-134 -153C-130 -75 126 -75 133 -153Q111 -96 71 -66H-74Z','#1c1623')
    oval(0,-166,141,64,'url(#gun)',INK,7)
    oval(0,-166,90,37,'#1b1122',INK,6)
    oval(0,-159,81,28,'#f8e9e0',INK,2)
    line('M-129 -174Q-92 -237 61 -218','#b0a5b6',4)
    for k in range(12):
        a=k*math.pi/6;x=113*math.cos(a);y=-167+49*math.sin(a)
        oval(x,y,10,6,INK,'#807080',1.5)
        oval(x,y,5,3,'#443347')
    trigger(17,-92)
    path('M-81 -38Q-82 -116 -49 -109L47 -109Q88 -103 80 -14L68 40Q53 114 0 135Q-61 112 -69 28Z','url(#gun)',INK,7)
    line('M-70 -41Q-68 -100 -49 -101M71 -1Q61 89 0 124','#9b8a9b',3)
    touchpad(0,0,61)
    button(0,-84,'menu',side,16,side>0)
    button(0,92,'',side,15)
    oval(0,118,4,3,TEAL)
    path('M-13 205L0 184L13 205Z','none','#b2a0b4',3)
    return [(22,-123),(18,-83),(55,5),(-58,135)]
def wmr(side):
    strap(-3,294)
    path('M-74 -7L-58 253L-24 300L19 306L54 272L69 2Z','url(#gun)',INK,7)
    path('M-65 33L-57 250L-23 294L-23 149Z','#211728')
    path('M-21 153L42 105L30 262L-11 278Z','#5d5267')
    line('M46 102L38 258L15 279M-41 175L-35 254','#ad98a8',3)
    grip('M-49 93L-74 84L-71 150L-55 175L-44 162Z','M-65 105L-61 145')
    # LED halo passes behind the tray.
    oval(0,-124,140,97,'none',INK,33)
    oval(0,-124,140,97,'none','#584d5f',23)
    for k in range(32):
        a=k*math.pi/16;x=140*math.cos(a);y=-124+97*math.sin(a)
        oval(x,y,7,7,INK);oval(x,y,4.5,4.5,WHITE)
    trigger(23,-90)
    path('M-101 -45L-55 -110L27 -102L92 -38L85 58L37 125L-45 100L-94 32Z','#514257',INK,7)
    path('M-101 -45L-55 -110L27 -102L92 -38L55 76L-50 68L-93 29Z','url(#gun)',INK,4)
    line('M-92 -47L-52 -101L23 -94L74 -45M75 58L33 113','#b5a7bb',3)
    touchpad(26,7,52)
    joystick(-45,-30,30)
    button(30,-68,'menu',side,17,side>0)
    button(-51,39,'windows',side,15)
    return [(18,-126),(45,-68),(-33,-9),(-64,133)]
def simple(side):
    strap(0,281)
    path('M-66 -57Q-66 -126 0 -126Q66 -125 66 -67L61 216Q61 279 0 288Q-66 283 -66 218Z','url(#gun)',INK,7)
    path('M-61 -65L-48 220Q-40 269 6 282Q-57 278 -60 227Z','#281b2b')
    box(-55,-113,110,246,INK,52)
    box(-51,-110,102,232,'url(#gun)',51)
    button(0,-45,'',side,39,True)
    line('M-17 -44L-6 -32L16 -59',WHITE,6)
    button(0,57,'menu',side,25)
    line('M47 142V220Q47 255 20 266','#baacbb',3)
    for i in range(5):oval(0,179+i*12,3,3,INK)
    return [(40,-45),(24,57)]

def labels(n,side):
    if n==6:
        return [('左 Select','持物时点火'),('左 Menu','返回')] if side<0 else [('右 Select','点击或取牌'),('右 Menu','取消或返回')]
    if side<0:
        middle=[
            [('左摇杆','移动'),('菜单键','打开设置')],
            [('十字键','选择方向'),('左摇杆','移动')],
            [('左摇杆','移动'),('左 A / B','切换选项')],
            [('左摇杆','移动'),('菜单键','打开设置')],
            [('菜单键','打开设置'),('触控板','控制移动')],
            [('菜单键','打开设置'),('左摇杆','移动')]][n]
        return [('左扳机','左手选项'),*middle,('压力握把' if n==2 else '左握把','菜单中返回')]
    cancel=('右菜单键' if n in (4,5) else '右 B 键' if n!=0 else 'B 或菜单')
    motion=('右触控板' if n==4 else '右摇杆','转向或导航')
    actions=[(cancel,'取消或返回'),motion]
    if n==2:actions.reverse()
    return [('右扳机','确认选择'),*actions,('压力握把' if n==2 else '右握把','取牌或拿杯')]
@lru_cache(None)
def button_ink():
    from prompt_font import make_font
    f=TTFont(BytesIO(make_font()[0]))
    return f.getGlyphSet(),f.getBestCmap()

def mark(x,y,n,action):
    glyphs,cmap=button_ink()
    glyph=glyphs[cmap[0xe700+n*10+action]]
    dst=SVGPathPen(glyphs)
    scale=min(.057,83/glyph.width)
    glyph.draw(TransformPen(RoundingPen(dst,roundFunc=lambda v:round(v,1)),
        (scale,0,0,-scale,x-glyph.width*scale/2,y+290*scale)))
    path(dst.getCommands(),RED)

def callout(x,y,k,side,pt,text,n):
    # Connectors are projected from the same local points as the controls.
    a,b=pt
    leader=x-223*side
    elbow=leader-side*26
    d=f'M{leader} {y}H{elbow}L{a:.2f} {b:.2f}'
    if k==1 and side<0 and a>500 and b<372:d=f'M{leader} {y}H{elbow}L{a-92} {b-42}L{a} {b}'
    if k==2 and side<0 and a>540 and b<467:d=f'M{leader} {y}H{elbow}L{a-81} {b+61}L{a} {b}'
    if k==2 and side>0 and a<840 and b<475:d=f'M{leader} {y}H{elbow}L{a+44} {b+77}L{a} {b}'
    line(d,WHITE,7)
    line(d,RED,3.5)
    oval(leader,y,5,5,RED)
    oval(a,b,9,9,WHITE,RED,3)
    oval(a,b,4,4,PINK)
    key,what=text
    anchor='start' if side<0 else 'end'
    code=None
    if '扳机' in key or 'Select' in key:code=1 if side<0 else 2
    elif '握把' in key:code=4 if side<0 else 5
    elif '摇杆' in key or '触控板' in key:code=8 if side<0 else 9
    elif '十字' in key:code=9
    elif side>0 and ('菜单' in key or 'Menu' in key or 'B' in key):code=6
    if code is not None:mark(x-side*174,y-28,n,code)
    txt(key,x,y-9,41,INK,1,anchor,128 if code is not None else 217)
    txt(what,x,y+42,37,WINE,0,anchor,217,1,.8)
def crest(x,y,side):
    group(f'translate({x} {y})')
    path('M-66 -19Q-36 -34 -13 -26L0 -32L13 -26Q36 -34 66 -19L55 -18L64 -10L56 -3L65 6L55 12L61 23Q28 18 0 30Q-30 18 -61 23L-55 10L-66 7L-54 -2L-68 -12L-57 -15Z',INK)
    txt('L 左手' if side<0 else 'R 右手',0,10,31,WHITE,0,limit=103,space=1,stroke=.6)
    end()
def draw_pair(n):
    for side in [-1,1]:
        # Origins lie on the circular plates. The lanyards hang inwards.
        cx=680+side*189
        scale,cy,angle=[(1.16,410,10),(1.16,410,10),(1.12,421,7),(1.16,410,10),
                        (.985,472,5),(.985,472,5),(1.25,413,11)][n]
        r=angle*side*math.pi/180
        def project(p):
            x,y=p
            return (round(cx+scale*(side*x*math.cos(r)-y*math.sin(r)),2),round(cy+scale*(side*x*math.sin(r)+y*math.cos(r)),2))
        ox,oy=project((-5,298))
        oval(ox,oy,106,15,'#ddbfba')
        group(f'translate({cx} {cy}) rotate({angle*side}) scale({scale*side} {scale})')
        if n==0:
            oval(0,-24,140,115,'none',HI,12,'stroke-dasharray="19 12"')
        if n in (0,1,3): points=circular(side,n)
        else: points={2:index,4:wand,5:wmr,6:simple}[n](side)
        end()
        crest(680+side*497,837,side)
        ys=[278,415,549,691] if n!=6 else [360,529]
        for k,(p,t,y) in enumerate(zip(points,labels(n,side),ys)):
            callout(1300 if side>0 else 60,y,k,side,project(p),t,n)
    words='用射线指向菜单，按 Select 确认' if n==6 else '用射线指向菜单，扣扳机确认'
    for x in (269,1091):
        sparkle(x,835,10,RED)
    txt(words,680,850,38,INK,0,limit=774,space=2,stroke=.7)

def step_art(n):
    add('<defs><clipPath id="cold"><path d="M196 197Q204 184 242 195L270 200 270 190 254 184Q237 175 246 164Q253 159 285 167L291 163Q313 168 322 173L326 164 349 171 374 166Q387 182 425 211Q431 228 460 263L476 286 479 297 503 313 291 313Q281 301 286 290Q256 287 267 260L275 254 251 243 256 225Q188 218 196 197Z"/></clipPath></defs>')
    for x in [248,680,1112]:
        group(f'translate({x} 1012)')
        oval(0,0,116,94,'#431729')
        oval(0,0,132,91,'none','#ae3e57',2,'transform="rotate(-22)"')
        sparkle(-133,15,13,GOLD)
        sparkle(118,-52,8,PINK)
        end()
    for x in [464,896]:
        group(f'translate({x} 1014)')
        path('M-34 -8L4 -9L-7 -23L32 0L-8 24L3 8L-32 6L-24 0Z',PINK)
        end()
    for offset,angle,opacity in [(-44,-23,.45),(0,-6,1)]:
        group(f'translate({245+offset} 1013) rotate({angle})',opacity)
        img('T_CARD_I_00_Check',-53,-96,106,192)
        end()
    line('M314 1075Q350 1036 337 966',WHITE,5)
    path('M321 988L332 950L360 978L339 973Z',WHITE)
    sparkle(166,964,15,WHITE)
    for i,cx in enumerate([680,1112]):
        group(f'translate({cx-(273 if i==0 else 300)} {813 if i==0 else 786}) scale({.88 if i==0 else .93})')
        add(f'<g clip-path="url(#{"cold" if i==0 else "flame"})">')
        img('T_PLAYER_LIGHTER_A_000045' if i else 'T_PLAYER_LIGHTER_A_000012',0,0,640,360)
        end();end()
        img('T_GLASS_A_TYPEB',cx-254,868,332,332)
        sparkle(cx-128,966,11,WHITE)
        if i==0:
            line(f'M{cx-43} 944l-15 -20m35 11l2 -26m18 33l19 -23',WHITE,5)
            sparkle(cx-35,961,16,WHITE)
        else:
            line(f'M{cx-47} 936l-12 -18m31 0l-3 -12m35 20l18 -19',GOLD,5)
    words=['按住右握把','碰杯至高亮','扣右扳机']
    if n==6:words=['按住右 Select','碰杯至高亮','按左 Select']
    for i,(x,word) in enumerate(zip([248,680,1112],words)):
        txt('0'+str(i+1),x-149,1178,49,GOLD,2)
        txt(word,x+29,1178,45,WHITE,1,limit=287,space=1)
    line('M94 1215H1266','#7d384d',2)
    key=['右 B 或菜单键','右 B 或 View 键','右 B 键','右 B 键','右菜单键','右菜单键','菜单键'][n]
    release='松开右 Select' if n==6 else '松开握把'
    txt(f'点火前，{release}或按{key}取消',680,1284,41,WHITE,0,limit=1080,space=2,stroke=.5)
    for x in (108,1252):sparkle(x,1267,14,PINK)
def page(n):
    body.clear();defs()
    box(0,0,1360,1360,'url(#dark)')
    for x in (45,1315):
        group(f'translate({x} 45) scale({1 if x==45 else -1} 1)')
        line('M-22 85V4Q2 5 2 -21H123',GOLD,2)
        sparkle(-9,-9,10,GOLD);end()
    group('rotate(-2 301 114)')
    path('M143 97L155 85L177 89L539 82L525 90L615 86L592 97L610 104L588 107L598 121L541 119L562 125L144 128L167 116L129 113L152 107Z',PINK)
    end()
    img('Bacchus_GUI_06_HandUI_OK-Cancel-01_normal_Hand_money_coin',49,44,100,100)
    txt('手柄指南',170,117,85,WHITE,1,'start',460,7)
    txt(NAMES[n],1293,114,79,WHITE,2,'end',660,1)
    for x in (33,1327):line(f'M{x} 936V1324',WINE,2)
    line('M39 1329H1321',WINE,2)
    for x in (33,1327):sparkle(x,1328,11,GOLD)
    path(f'M0 178 L{edge(178,-22,41)} L1360 886 L'+' '.join(reversed(edge(900,-14,8).split()))+'Z',PINK)
    path(f'M0 169 L{edge(169,-22,63)} L1360 873 L'+' '.join(reversed(edge(890,-14,15).split()))+'Z','url(#paper)')
    group('',.12)
    for x in (486,874):
        oval(x,527,164,271,'url(#dots)',opt=f'transform="rotate({-11 if x<680 else 11} {x} 527)"')
    end()
    for x in (320,1040):
        for y,r in [(237,13),(597,15),(621,7)]:sparkle(x,y,r,WINE)
    line('M680 215V429M680 561V828','#c59e9b',2)
    for y,r in [(458,10),(495,20),(532,10)]:sparkle(680,y,r,WINE)
    draw_pair(n)
    step_art(n)
    add('</svg>')
    p=OUT/f'{n}.svg'
    p.write_text('\n'.join(body),encoding='utf-8')
    png=resvg_py.svg_to_bytes(svg_path=str(p),resources_dir=str(OUT),width=1536,skip_system_fonts=True)
    p.with_suffix('.png').write_bytes(png)
    print(p.name,len(png))

if __name__=='__main__':
    for n in (map(int,sys.argv[1:]) if len(sys.argv)>1 else range(7)):page(n)
