"""Render the game pose replay at 60 fps from the front and from her left."""
from functools import lru_cache
from pathlib import Path
import subprocess
from test_steps import Footwork,slots
from soft_model import arms,face,torso,garment,shell,geometry,atlas_soft,rot,np
import moderngl as gl


def record():
    ctx=gl.create_standalone_context()
    w,h=1600,900
    scene=ctx.simple_framebuffer((w,h),samples=4)
    flat=ctx.simple_framebuffer((w,h))
    ctx.enable(gl.DEPTH_TEST|gl.CULL_FACE)
    prog=ctx.program(vertex_shader="""
        #version 330
        in vec3 xyz;
        in vec2 uv;
        out vec2 tex;
        uniform mat4 transform;
        void main(){ gl_Position=transform*vec4(xyz,1.0); tex=uv; }
    """,fragment_shader="""
        #version 330
        in vec2 tex;
        out vec4 colour;
        uniform sampler2D atlas;
        uniform bool ink;
        void main(){ colour=ink ? vec4(.012,.002,.009,1) : vec4(texture(atlas,tex).rgb,1); }
    """)
    img=atlas_soft().convert('RGB')
    texture=ctx.texture(img.size,3,img.tobytes(),alignment=1)
    texture.build_mipmaps()
    texture.use()
    @lru_cache(None)
    def part(name,idx):
        if name=='arms':g=arms(idx)
        elif name in ('head','eyes'):g=face(idx,name=='eyes')
        elif name=='torso':g=torso()
        elif name=='skirt':g=shell('BarRoom',*garment()[1])
        else:g=geometry(name)
        v,_,uv,f,split,_=g
        center={'arms':[0,8.36,-.41],'torso':[0,8.36,-.41],'head':[0,10.35,-.1],
                'eyes':[0,10.35,-.1],'skirt':[0,6.18,0],'Tail000':[0,7.08,.61]}
        pos=(v-center.get(name,[0,0,0]))[:,[0,2,1]]*[33.2,-33.2,33.2]
        buf=ctx.buffer(np.column_stack([pos,uv]).astype('f4').tobytes())
        indices=ctx.buffer(f[:,::-1].astype('i4').tobytes())
        return ctx.vertex_array(prog,[(buf,'3f 2f','xyz','uv')],indices),3*split,3*len(f)

    sim=Footwork()
    def val(key):
        return sim.vars[slots[key]]
    def draw(view,name,idx,at,rotation=(0,0,0),scale=(1,1,1)):
        mesh,split,total=part(name,idx)
        roll,pitch,yaw=rotation
        mat=np.eye(4)
        mat[:3,:3]=rot(-roll,-pitch,yaw)*scale
        mat[:3,3]=at
        prog['transform'].write((view@mat).T.astype('f4').tobytes())
        prog['ink']=False
        mesh.render(vertices=split)
        prog['ink']=True
        mesh.render(vertices=total-split,first=split)

    target=Path('salute.mp4')
    cmd=['ffmpeg','-v','error','-y','-f','rawvideo','-pix_fmt','rgb24','-s',f'{w}x{h}',
         '-r','60','-i','-','-vf','vflip','-c:v','libx264','-crf','16','-pix_fmt','yuv420p',
         '-movflags','+faststart',str(target)]
    with subprocess.Popen(cmd,stdin=subprocess.PIPE) as enc:
        for frame in range(-90,180):
            flags='H' if 22<=frame<64 else 'HC' if 64<=frame<93 else ''
            sim.tick(1/60,0,distance=65,look=None,height=177,touch=flags)
            if frame<0:continue
            scene.use()
            scene.clear(.178,.093,.155,1)
            for pane,angle in enumerate((0,-66)):
                ctx.viewport=(pane*w//2,0,w//2,h)
                view=np.eye(4)
                view[:3,:3]=(rot(0,0,angle)*[.005,-.005,.005])[[0,2,1]]/np.array([.58,.6525,2])[:,None]
                view[:3,3]=[0,-1.485/.6525,0]
                draw(view,'skirt',0,val('bloc'),scale=np.array(val('bscale'))[[0,2,1]]/[2.22,2.22,4.312])
                for leg in ('LegL000','LegR000'):
                    draw(view,leg,0,[0,0,10.424])
                draw(view,'Tail000',0,val('tloc'),val('tr'))
                for part_name,index in [('torso',0),('arms',sim.hands)]:
                    draw(view,part_name,index,val('chestLoc'),val('chestRot'),val('chestScale'))
                draw(view,'head',sim.blink[0],val('origin'),val('hr'))
                draw(view,'eyes',sim.blink[1],val('eloc'),val('hr'))
            ctx.copy_framebuffer(flat,scene)
            enc.stdin.write(flat.read(components=3,alignment=1))
    if enc.returncode:raise RuntimeError('preview encoder failed')
    print(target.resolve())


if __name__=='__main__':
    record()
