#pragma once

namespace dfv::editor::navigation {
// 物理模拟、多物体编辑和快照尚未就绪时，基础网格也沿用同一套材质与贴图。
inline constexpr auto preview_vertex=R"GLSL(#version 330 compatibility
uniform int slots[256],count;
out vec3 N;
out vec2 st;
flat out int id;
out vec3 tint;
void main(){
  gl_Position=ftransform();
  N=gl_NormalMatrix*gl_Normal;
  st=gl_MultiTexCoord0.xy;
  int slot=int(gl_MultiTexCoord0.z);
  id=count<0?slot:(slot>=0&&slot<count?slots[slot]:-1);
  tint=gl_Color.rgb;
})GLSL";
inline constexpr auto preview_fragment=R"GLSL(#version 330 compatibility
uniform samplerBuffer paints;
uniform sampler2DArray maps;
in vec3 N;
in vec2 st;
flat in int id;
in vec3 tint;
void main(){
  vec3 c=tint;
  if(id>=0){
    vec4 color=texelFetch(paints,4*id),params=texelFetch(paints,4*id+1);
    vec4 transform=texelFetch(paints,4*id+3);
    vec2 uv=st*transform.xy+transform.zw;
    uv.y=1-uv.y;
    if(params.w>=0)color.a*=texture(maps,vec3(uv,params.w)).r;
    if(color.a<.28)discard;
    c=color.rgb;
    if(params.z>=0)c*=pow(texture(maps,vec3(uv,params.z)).rgb,vec3(2.2));
  }
  float light=.36+.55*abs(dot(normalize(N),normalize(vec3(.3,.5,.8))));
  gl_FragColor=vec4(pow(max(vec3(0),c*light),vec3(1./2.2)),1);
})GLSL";
// 使用与 Cycles 相同的短边视场角和相机局部坐标。先减眼点，避免近景矩阵平移消去有效位。
inline constexpr auto geometry_vertex=R"GLSL(#version 330 compatibility
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 texcoord;
layout(location=3) in uint material;
layout(location=4) in vec4 tx;
layout(location=5) in vec4 ty;
layout(location=6) in vec4 tz;
uniform mat3 axes;
uniform vec3 eye;
uniform vec2 extent;
uniform float near_z;
uniform bool ortho;
out vec3 N;
out vec2 uv;
flat out int id;
void main(){
  mat3 rows=mat3(tx.xyz,ty.xyz,tz.xyz);
  vec3 p=position*rows+(vec3(tx.w,ty.w,tz.w)-eye);
  vec3 v=p*axes;
  gl_Position=ortho?vec4(v.xy/extent,-v.z/extent.x,1):vec4(v.xy/extent,2.0*near_z-v.z,v.z);
  N=inverse(rows)*normal;
  uv=vec2(texcoord.x,1.0-texcoord.y);
  id=int(material)*4;
})GLSL";
inline constexpr auto geometry_fragment=R"GLSL(#version 330 compatibility
uniform samplerBuffer paints;
uniform sampler2DArray maps;
in vec3 N;
in vec2 uv;
flat in int id;
layout(location=0) out vec4 albedo;
layout(location=1) out vec4 surface;
// 漫反射预览只需要八面体编码的法线。
vec2 encode_normal(vec3 n){
  n/=max(1e-9,dot(abs(n),vec3(1)));
  if(n.z<0)n.xy=(1-abs(n.yx))*mix(vec2(-1),vec2(1),greaterThanEqual(n.xy,vec2(0)));
  return n.xy*.5+.5;
}
void main(){
  vec4 color=texelFetch(paints,id),params=texelFetch(paints,id+1),emit=texelFetch(paints,id+2);
  if(params.w>=0.0)color.a*=texture(maps,vec3(uv,params.w)).r;
  if(color.a<0.28)discard;
  vec3 c=color.rgb;
  if(params.z>=0.0)c*=pow(texture(maps,vec3(uv,params.z)).rgb,vec3(2.2));
  bool luminous=any(greaterThan(emit.rgb,vec3(0)));
  albedo=luminous?vec4(emit.rgb,-1):vec4(c,1);
  surface=vec4(encode_normal(N),0,1);
})GLSL";
// 射线返回每个物理像素的深度、法线、材质与 UV。贴图、色彩转换与曝光沿用显示端。
inline constexpr auto hit_fragment=R"GLSL(#version 430 compatibility
uniform usamplerBuffer hits;
uniform samplerBuffer paints;
uniform sampler2DArray maps;
uniform int width;
uniform float near_z;
layout(location=0) out vec4 albedo;
layout(location=1) out vec4 surface;
bool sameSurface(uvec4 a,uvec4 b){
  // 材质编号的最高位是阴影标志。排除背景、其他材质和深度突变。
  float z=uintBitsToFloat(a.x);
  return b.x!=0u&&((a.z^b.z)&0x7fffffffu)==0u&&abs(uintBitsToFloat(b.x)-z)<=.02*z;
}
bool consistent(vec2 a,vec2 b){
  vec2 error=a-b;
  return dot(error,error)<=.25*(dot(a,a)+dot(b,b));
}
// 全屏三角形的硬件导数可能跨过轮廓，甚至跨过同一材质内的 UV 接缝。
// first、last 是当前行或列的有效端点，不能把下一行的开头当成右邻居。
vec2 surfaceGradient(uvec4 hit,int i,int stepSize,int first,int last,vec2 uv,vec2 gradient,float texel2){
  if(dot(gradient,gradient)<=texel2)return gradient;
  uvec4 left=i>first?texelFetch(hits,i-stepSize):uvec4(0);
  uvec4 right=i<last?texelFetch(hits,i+stepSize):uvec4(0);
  bool l=sameSurface(hit,left),r=sameSurface(hit,right);
  if(!l&&!r)return vec2(0);
  vec2 a=uv-unpackHalf2x16(left.w),b=unpackHalf2x16(right.w)-uv;
  if(l&&r&&consistent(a,b)){
    // 粗导数也可能取自同一像素块的另一行或列。
    vec2 local=.5*(a+b);
    return consistent(gradient,local)?gradient:local;
  }
  // 选变化较小的一侧。窄条或拐角处，两侧都可能跨缝，大步长需同侧下一点佐证。
  bool forward=r&&(!l||dot(b,b)<dot(a,a));
  vec2 d=forward?b:a;
  if(dot(d,d)<=texel2)return d;
  int j=forward?i+2*stepSize:i-2*stepSize;
  if(j<first||j>last)return vec2(0);
  uvec4 next=texelFetch(hits,j);
  uvec4 nearHit=forward?right:left;
  vec2 delta=unpackHalf2x16(next.w)-unpackHalf2x16(nearHit.w);
  return sameSurface(nearHit,next)&&consistent(d,forward?delta:-delta)?d:vec2(0);
}
void main(){
  int row=int(gl_FragCoord.y)*width,x=int(gl_FragCoord.x),i=row+x;
  int pixels=textureSize(hits);
  uvec4 hit=x<width&&i<pixels?texelFetch(hits,i):uvec4(0);
  vec2 uv=unpackHalf2x16(hit.w);
  vec2 dx=dFdx(uv),dy=dFdy(uv);
  if(hit.x==0u)discard;
  gl_FragDepth=near_z/uintBitsToFloat(hit.x);
  int id=int(hit.z&0x7fffffffu)*4;
  vec3 c=texelFetch(paints,id).rgb;
  vec4 params=texelFetch(paints,id+1),emit=texelFetch(paints,id+2);
  if(params.z>=0.0){
    float texel=1.0/float(textureSize(maps,0).x);
    dx=surfaceGradient(hit,i,1,row,row+width-1,uv,dx,texel*texel);
    dy=surfaceGradient(hit,i,width,x,pixels-width+x,uv,dy,texel*texel);
    c*=pow(textureGrad(maps,vec3(uv,params.z),dx,dy).rgb,vec3(2.2));
  }
  albedo=any(greaterThan(emit.rgb,vec3(0)))?vec4(emit.rgb,-1):vec4(c,1);
  surface=vec4(unpackUnorm2x16(hit.y),float(hit.z>>31),params.x);
})GLSL";
inline constexpr auto screen_vertex=R"GLSL(#version 330 compatibility
out vec2 uv;
uniform int rim_pass;
void main(){
  // 跳过停稳后的轮廓补光，保留首遍的漫反射画面。
  if(rim_pass>0){gl_Position=vec4(0,0,2,1);return;}
  uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
  gl_Position=vec4(uv*2-1,0,1);
})GLSL";
inline constexpr auto lighting_fragment=R"GLSL(#version 330 compatibility
in vec2 uv;
out vec4 result;
uniform sampler2D base_map,normal_map,depth_map,sky,anchor,balance;
uniform bool measuring,calibrated,ray_surface;
uniform sampler2DArrayShadow shadow_map;
uniform int shadow_count;
uniform mat3 shadow_axes[3];
uniform vec4 shadow_origin[3];
uniform vec3 shadow_scale[3];
uniform mat3 axes,rotation;
uniform vec3 sky_sh[9],backdrop;
uniform vec3 headlamp;
uniform vec2 extent;
uniform float near_z;
uniform bool dome;
uniform int count;
uniform vec4 positions[8],powers[8],directions[8];
const float pi=3.14159265;
vec3 sample_sky(vec3 d){
  d=rotation*d;
  return textureLod(sky,vec2(.5-atan(d.y,d.x)/(2*pi),acos(clamp(d.z,-1.0,1.0))/pi),0).rgb;
}
vec3 irradiance(vec3 d){
  vec3 a=rotation*d;
  return max(vec3(0),sky_sh[0]+sky_sh[1]*a.x+sky_sh[2]*a.y+sky_sh[3]*a.z+
    sky_sh[4]*(a.x*a.y)+sky_sh[5]*(a.y*a.z)+sky_sh[6]*(a.z*a.x)+
    sky_sh[7]*(a.x*a.x-a.y*a.y)+sky_sh[8]*(3*a.z*a.z-1));
}
// 邻域遮蔽按世界半径截断，避免前景在远处投出黑边。
float occlusion(vec3 v,vec3 n){
  vec2 unit=1.0/vec2(textureSize(depth_map,0));
  const vec2 disk[8]=vec2[8](vec2(3,1),vec2(-1,3),vec2(-3,-1),vec2(1,-3),
    vec2(9,12),vec2(-12,9),vec2(-9,-12),vec2(12,-9));
  float sum=0,radius=64.0*v.z*extent.x*unit.x;
  for(int i=0;i<8;i++){
    vec2 q=uv+disk[i]*unit;
    float z=texture(depth_map,q).r;
    vec3 delta=vec3((q*2-1)*extent,1)*(near_z/max(z,1e-12))-v;
    float len=length(delta);
    sum+=max(0.0,dot(n,delta)/max(len,1e-10)-.08)*max(0.0,1-len/radius);
  }
  return max(.35,1-sum*.19);
}
vec3 decode_normal(vec2 encoded){
  vec2 p=encoded*2-1;
  vec3 n=vec3(p,1-abs(p.x)-abs(p.y));
  n.xy-=sign(p)*max(-n.z,0);
  return normalize(n);
}
float visibility(int i,vec3 p,float nl){
  if(i>=shadow_count)return 1;
  vec3 local=(p+shadow_origin[i].xyz)*shadow_axes[i];
  vec3 scale=shadow_scale[i];
  bool ortho=shadow_origin[i].w>0;
  if(!ortho&&local.z<=scale.z)return 1;
  vec2 q=.5+.5*local.xy/scale.xy/(ortho?1:local.z);
  float z=ortho?.5-.5*local.z/scale.x:scale.z/local.z;
  if(any(lessThan(q,vec2(0)))||any(greaterThan(q,vec2(1)))||z<=0||z>=1)return 1;
  float pixel=1.0/float(textureSize(shadow_map,0).x);
  float bias=pixel*(1.0-nl+.5)*(ortho?1.0:2.0*scale.x*z);
  float radius=pixel*(powers[i].w>0?2.0:1.0);
  float sum=0;
  for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)
    sum+=texture(shadow_map,vec4(q+vec2(x,y)*radius,i,z+bias));
  return .08+.92*sum/9;
}
void main(){
  float depth=texture(depth_map,uv).r;
  vec3 ray=vec3((uv*2-1)*extent,1);
  if(depth==0){
    if(measuring){result=vec4(0);return;}
    result=vec4(dome?sample_sky(normalize(axes*ray)):backdrop,1);return;
  }
  vec4 b=texture(base_map,uv);
  if(b.a<0){result=measuring?vec4(0):vec4(b.rgb,1);return;}
  vec3 v=ray*(near_z/depth),p=axes*v;
  vec4 surface=texture(normal_map,uv);
  vec3 N=decode_normal(surface.rg);
  if(dot(N,p)>0)N=-N;
  // 所有材质按底色漫反射，天空贴图只在背景直接显示。
  vec3 light=irradiance(N);
  if(headlamp.x>0){
    vec3 L=-normalize(p);
    float cone=smoothstep(0.0,1.0,(-dot(L,axes[2])-headlamp.y)*headlamp.z);
    light+=vec3(headlamp.x*cone*max(0.0,dot(N,L))/(1.0+dot(v,v)/16.0));
  }
  for(int i=0;i<count;i++){
    int kind=int(positions[i].w);
    vec3 L=positions[i].xyz-p;
    float d2=max(1e-10,dot(L,L)),area=powers[i].w;
    L=kind==3?directions[i].xyz:L*inversesqrt(d2);
    float nl=dot(N,L);
    if(nl<=0)continue;
    float factor=1;
    float cos_light=dot(L,directions[i].xyz);
    if(kind==0)factor=max(0,cos_light)/(pi*d2+area);
    if(kind==1||kind==2)factor=1/(4*pi*d2);
    if(kind==2)factor*=smoothstep(directions[i].w,min(1.0,directions[i].w+.08),cos_light);
    float vis=ray_surface&&i==0?mix(1.0,.08,surface.b):visibility(i,p,nl);
    light+=powers[i].rgb*(factor*nl*vis/pi);
  }
  light*=b.rgb*occlusion(v,N*axes);
  // 同一机位比较两种线性光照，背景、发光材质和极端亮点不参与校准。
  if(measuring){
    vec3 target=textureLod(anchor,uv,2).rgb;
    vec3 ratio=clamp((max(target,vec3(0))+.005)/(light+.005),vec3(.065),vec3(4));
    result=vec4(log2(ratio),1);return;
  }
  if(calibrated){
    vec4 average=textureLod(balance,vec2(.5),7.0);
    vec3 stops=average.rgb/max(.01,average.a);
    light*=exp2(mix(vec3(dot(stops,vec3(.2126,.7152,.0722))),stops,.55)*.9);
  }
  // 半精度目标上的 HDR 亮点不能溢出为无穷，否则后续色调映射会出现黑斑。
  result=vec4(clamp(light,vec3(0),vec3(60000)),1);
})GLSL";
}
