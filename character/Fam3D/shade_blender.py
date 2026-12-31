from model4 import *
import moderngl as gl
from PIL import ImageFilter
def paint():
 ctx=gl.create_standalone_context()
 p,n,uv,faces,ids=pose()
 pos=world(p);n=n[:,[0,2,1]]
 atlas_img=atlas().convert('RGBA')
 atlas_img.paste(atlas_img.crop((460,108,740,390)),(1280,3328))
 tex=ctx.texture(atlas_img.size,4,atlas_img.tobytes());tex.use(0)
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

 if(prepass){color=vec4(contact(n),1.,0.,1.);return;}
 vec2 m=texelFetch(mask,ivec2(gl_FragCoord.xy),0).rg;
 float ao=m.r/max(.05,m.g);
 float light=dot(n,normalize(vec3(-.36,.73,-.65)));
 float lit=S(-.25,.48,light);
 float soft=S(-.82,.84,light);
 float key=S(.08,.13,light);
 float shadow=1.-S(.05,.52,ao);
 float depth=mix(.68,1.,shadow);
 vec3 c;
 if((id>=700&&id<=800)||id==506||id==507){
  float tip=1.-S(133.,203.,raw.g);
  c=mix(vec3(182,88,134)+(raw.g-214.)*.31,vec3(213,142,194),tip);
  if(l<145.)c=vec3(55,32,51)+(l-95.)*.52;
  float streak=abs(P.y-11.75+.52*abs(P.x)+.065*sin(P.x*6.));
  if(id>=700&&id<708)c+=vec3(20,26,23)*(1.-S(.024,.055,streak))*lit;
  c*=mix(.82,1.01,key*.6+soft*.4)*mix(.73,1.,shadow);
  if(id>=700&&id<708)c=mix(c,vec3(67,23,48),.52*S(.35,.7,ao));
 }else if(id==504||id==505){
  c=(id==504?vec3(122,63,94):vec3(41,18,36))+(l-177.)*.73;
  c*=mix(.78,1.07,soft);
 }else if(id==502||id==503){
  // White fabric wraps right around the fingertips. Only the occluded
  // folds pick up the cool grey from the original model's shadow ramp.
  float cloth=S(-.57,-.30,light+.22*shadow);
  c=mix(vec3(189,183,199),vec3(246,241,251),cloth);
  c*=mix(.92,1.,shadow);
 }else if(id==501||id==1102||id==1101||(id==500&&raw.r-raw.g>15.)){
  c=vec3(205,129,170)+(raw.g-(id==500||id==501?181.:228.))*vec3(.47,.68,.58);
  if(id==1102){
   float cheek=length((vec2(abs(P.x),P.y)-vec2(.425,10.77))*vec2(4.8,9.));
   c+=vec3(4,-14,-8)*(1.-S(.1,1.,cheek));
  }
  c*=mix(.88,1.01,lit)*mix(.86,1.,shadow);
  if(l<75.)c=vec3(15,2,9);
 }else if(id==1103){
  c=vec3(218,143,185)*mix(.87,1.,S(10.8,11.28,P.y));
 }else if(id>=1000&&id<=1009){
  c=vec3(12,2,10);
  if(id==1000)c=mix(vec3(142,19,53),vec3(219,49,95),S(42.,71.,raw.g));
  if(raw.g>99.)c=vec3(255,219,239);
 }else if(id==900){
  c=(vec3(18,8,17)+l*vec3(.74,.68,.83))*mix(.76,1.07,soft);
 }else{
  c=vec3(4,0,6)+l*vec3(.78,.63,.82);
  if(id==600||id==650)c*=mix(1.,.77,S(104.,208.,l));
  if(id==500)c=vec3(7,2,10)+l*vec3(.66,.56,.73);
  if(id==508||id==509)c=vec3(12,4,12)+l*vec3(.56,.48,.63);
  if(id>=604&&id<=606)c=vec3(18,4,10)+l*vec3(.79,.65,.8);
  c*=mix(.73,1.05,soft*.61+lit*.39)*depth;
  if(id==500||id==600||id==650)c+=vec3(6,4,8)*S(.73,.98,light);
 }
 color=vec4(clamp(c,vec3(3),vec3(255))/255.,1.);
 }
 """)
 shader['depths']=1;shader['base']=0;shader['views'].write(b''.join(directions))
 vao=ctx.vertex_array(shader,[(geom,'3f 3f 2f 1f','pos','norm','uv','part')],indices)
 fb=ctx.simple_framebuffer(atlas_img.size,components=4);fb.use();fb.clear()
 shader['mask']=2;shader['prepass']=True;vao.render()
 smooth=Image.frombytes('RGBA',atlas_img.size,fb.read(components=4)).filter(ImageFilter.GaussianBlur(1.85))
 mask_tex=ctx.texture(atlas_img.size,4,smooth.tobytes());mask_tex.use(2)
 shader['prepass']=False;fb.clear();vao.render()
 mat=np.frombuffer(fb.read(components=4),dtype=np.uint8).reshape(atlas_img.height,atlas_img.width,4).copy()
 # Extend island edges across the half-float UV and BC7 filter footprint.
 for _ in range(4):
  valid=mat[:,:,3].copy()
  for axis,dist in [(0,-1),(1,1),(0,1),(1,-1)]:
   mask=(np.roll(valid,dist,axis)>0)&(mat[:,:,3]==0)
   yy,xx=np.where(mask)
   mat[yy,xx]=mat[(yy-dist*(axis==0))%atlas_img.height,(xx-dist*(axis==1))%atlas_img.width]
 original=np.array(atlas_img)
 empty=mat[:,:,3]==0
 mat[empty,:3]=original[empty,:3]*[.67,.52,.72]
 mat[:,:,3]=original[:,:,3]
 mat[3550:3610,1680:1740,:3]=[15,2,8]
 out=Image.fromarray(mat);out.save(w/'atlas4.png')
