from build import *
import pose2 as rig
import moderngl as gl
from PIL import ImageFilter
def setup():
 data=np.load(work/'data.npz')
 pos,n,faces,uv=[data[k] for k in ('pos','normal','index','uv')]
 ids=np.empty(len(pos),np.float32)
 for i,(_,_,_,a,b,_) in enumerate(rig.mats):ids[faces[a:b]]=i
 return pos,n,faces,uv,ids

def paint():
 ctx=gl.create_standalone_context()
 pos,n,faces,uv,ids=setup()
 atlas=Image.open(work/'atlas.png').convert('RGBA')
 tex=ctx.texture(atlas.size,4,atlas.tobytes());tex.use(0)
 geom=ctx.buffer(np.column_stack((pos,n,uv,ids)).astype('f4').tobytes())
 indices=ctx.buffer(faces.astype('u4').tobytes())
 # Directional depth samples in object space. Bake once, with no extra draw calls in the game.
 depth=ctx.depth_texture((6144,6144));depth.compare_func='';depth.filter=(gl.NEAREST,gl.NEAREST)
 shadow=ctx.framebuffer(depth_attachment=depth)
 shadow.use();shadow.clear();ctx.enable(gl.DEPTH_TEST)
 sun=ctx.program(vertex_shader="""#version 330
 in vec3 pos;uniform mat3 axes;
 void main(){gl_Position=vec4(axes*(pos-vec3(0,6.2,0))/7.,1.);}
 """,fragment_shader="""#version 330
 void main(){}
 """)
 drawer=ctx.vertex_array(sun,[(geom,'3f 24x','pos')],indices)
 directions=[]
 for k in range(36):
  lat=(k+.5)/18.-1;lng=2.399963*k;s=np.sqrt(1-lat*lat)
  z=np.array([s*np.cos(lng),lat,s*np.sin(lng)])
  x=np.array([-np.sin(lng),0.,np.cos(lng)])
  mat=np.array([x,np.cross(z,x),z]).T.astype('f4').tobytes()
  directions.append(mat);sun['axes'].write(mat)
  ctx.viewport=(k%6*1024,k//6*1024,1024,1024)
  drawer.render()
 ctx.disable(gl.DEPTH_TEST);depth.use(1)
 shader=ctx.program(vertex_shader="""#version 330
 in vec3 pos;in vec3 norm;in vec2 uv;in float part;
 out vec3 P;out vec3 N;flat out int id;
 void main(){gl_Position=vec4(uv*2.-1.,0.,1.);P=pos;N=norm;id=int(part);}
 """,fragment_shader="""#version 330
 uniform sampler2D mask;uniform bool prepass;uniform sampler2D base;uniform sampler2D depths;uniform mat3 views[36];
 in vec3 P;in vec3 N;flat in int id;out vec4 color;
 float S(float a,float b,float c){return smoothstep(a,b,c);}
 float contact(vec3 n){
   float oc=0.,total=0.;
   for(int i=0;i<36;i++){
     vec3 p=views[i]*(P-vec3(0.,6.2,0.))/14.+.5;
     float w=max(0.,-(views[i]*n).z);
     vec2 uv=(p.xy+vec2(i%6,i/6))/6.;
     float gap=(p.z-textureLod(depths,uv,0.).x)*14.;
     total+=w;
     oc+=w*S(.009,.027,gap)*(1.-S(.17,.72,gap));
   }
   return oc/max(.5,total);
 }
 void main(){
 vec3 raw=texelFetch(base,ivec2(gl_FragCoord.xy),0).rgb*255.;
 float l=dot(raw,vec3(.3,.55,.15));
 vec3 n=normalize(N);
 if(id==3||id==35||id==36)n=-n;
 if(prepass){color=vec4(contact(n),1.,0.,1.);return;}
 vec2 m=texelFetch(mask,ivec2(gl_FragCoord.xy),0).rg;
 float ao=m.r/max(.05,m.g);
 float light=dot(n,normalize(vec3(-.36,.73,-.65)));
 float lit=S(-.25,.48,light);
 float soft=S(-.82,.84,light);
 float key=S(.08,.13,light);
 float shadow=1.-S(.05,.52,ao);
 vec3 c=raw*vec3(.58,.50,.62);
 if(id<3||id==30||id==31||id==33||id==34){
   vec3 rose=mix(vec3(181,87,133),vec3(212,141,194),clamp((raw.g-163.)/86.,0.,1.));
   float band=abs(P.y-11.84+.21*abs(P.x)+.05*sin(7.*P.x));
   if(id<3)rose+=vec3(14,20,16)*(1.-S(.035,.065,band))*lit;
   if(id==31&&l<150.)rose=vec3(100,54,78);
   c=rose*mix(.79,1.01,.62*key+.38*soft)*mix(.70,1.,shadow);
   c.g-=6.*(1.-shadow);
   if(id<3||id==33)c=mix(c,vec3(42,8,26),.82*S(.36,.68,ao));
   if(id==30)c+=vec3(5,4,6)*S(.84,.93,light);
 }else if(id==4||((id==21||id==22)&&l>155.)){
   c=vec3(205,129,171)+(raw.g-217.)*vec3(.59,.55,.48);
   if(id==4)c=mix(c,vec3(222,154,194),S(220.,250.,raw.g));
   if(l<60.)c=vec3(16,3,11);
   c*=mix(.90,1.012,.48*lit+.52*soft)*mix(.87,1.,S(.16,.5,ao)*(-1.)+1.);
   if(id==4&&l>150.){
    float blush=1.-S(.0,1.,length((vec2(abs(P.x),P.y)-vec2(.375,10.75))*vec2(6.,11.)));
    c+=vec3(6,-11,-7)*blush;
   }
 }else if(id==5){
   c=mix(vec3(13,2,12),mix(vec3(225,54,106),vec3(148,18,57),S(10.91,11.105,P.y)),S(64.,104.,raw.r-raw.g));
   c=mix(c,vec3(255,223,239),S(134.,250.,raw.g));
 }else if(id==32){
   c=mix(vec3(43,22,43),vec3(125,65,95),S(80.,170.,l));
   c+=vec3(.66,.56,.68)*(l-(l>135.?197.:65.));
   c*=mix(.78,1.08,soft)*mix(.68,1.,shadow);
 }else if(id==29){
   c=raw*vec3(.87,.69,.9)*mix(.66,1.,.7*key+.3*soft)*mix(.78,1.,shadow);
 }else{
   if(id==3||id==35||id==36)c=raw*vec3(.68,.61,.72);
   if(id==20)c=raw*vec3(.52,.45,.56);
   if(id==25)c=raw*vec3(.44,.37,.47);
   if(id==26||id==27)c=raw*vec3(.49,.43,.54);
   if(id==28)c=raw*vec3(.49,.4,.57);
   if(id==40)c=raw*vec3(.58,.53,.68);
   if(id==24)c=raw*vec3(.61,.57,.7);
   if(id>=42&&id<=44)c*=1.24;
   if(id==37)c=raw*vec3(.85,.65,.83);
   if(id==41||id==23)c=raw*vec3(.51,.43,.56);
   c*=mix(.65,1.06,.65*soft+.35*lit)*mix(.54,1.,shadow);
   if(id==24||id==26||id==3)c+=vec3(7,5,9)*S(.74,.99,light);
 }
 color=vec4(clamp(c,vec3(3),vec3(255))/255.,1.);
 }
 """)
 shader['depths']=1;shader['base']=0;shader['views'].write(b''.join(directions))
 vao=ctx.vertex_array(shader,[(geom,'3f 3f 2f 1f','pos','norm','uv','part')],indices)
 fb=ctx.simple_framebuffer(atlas.size,components=4);fb.use();fb.clear()
 shader['mask']=2;shader['prepass']=True;vao.render()
 smooth=Image.frombytes('RGBA',atlas.size,fb.read(components=4)).filter(ImageFilter.GaussianBlur(1.85))
 mask_tex=ctx.texture(atlas.size,4,smooth.tobytes());mask_tex.use(2)
 shader['prepass']=False;fb.clear();vao.render()
 mat=np.frombuffer(fb.read(components=4),dtype=np.uint8).reshape(atlas.height,atlas.width,4).copy()
 # Extend island edges across the half-float UV and BC7 filter footprint.
 for _ in range(4):
  valid=mat[:,:,3].copy()
  for axis,dist in [(0,-1),(1,1),(0,1),(1,-1)]:
   mask=(np.roll(valid,dist,axis)>0)&(mat[:,:,3]==0)
   yy,xx=np.where(mask)
   mat[yy,xx]=mat[(yy-dist*(axis==0))%atlas.height,(xx-dist*(axis==1))%atlas.width]
 original=np.array(atlas)
 empty=mat[:,:,3]==0
 mat[empty,:3]=original[empty,:3]*[.67,.52,.72]
 mat[:,:,3]=original[:,:,3]
 # Single-coordinate expression swatches are not triangles in UV space.
 palette=original[760:1458,1460:1788,:3].astype('f4')
 mat[760:1458,1460:1788,:3]=palette*[.69,.49,.69]
 out=Image.fromarray(mat);out.save(work/'atlas3.png')
