#include <optix.h>
#include <cuda_fp16.h>
#include "navigation_ray_types.h"

using namespace dfv_ray;
extern "C" { __constant__ Params view; }
static __forceinline__ __device__ float3 xyz(const float *p){return make_float3(p[0],p[1],p[2]);}
static __forceinline__ __device__ float3 sub(float3 a,float3 b){return make_float3(a.x-b.x,a.y-b.y,a.z-b.z);}
static __forceinline__ __device__ float3 mad(float3 a,float t,float3 b){
  return make_float3(fmaf(a.x,t,b.x),fmaf(a.y,t,b.y),fmaf(a.z,t,b.z));
}
static __forceinline__ __device__ float3 norm(float3 n){
  const float inv=rsqrtf(fmaxf(1e-30f,n.x*n.x+n.y*n.y+n.z*n.z));
  return make_float3(n.x*inv,n.y*inv,n.z*inv);
}
static __forceinline__ __device__ float3 unpack(unsigned short a){
  const float x=(a&255)*(2.f/255)-1,y=(a>>8)*(2.f/255)-1,z=1-fabsf(x)-fabsf(y);
  return make_float3(x+copysignf(fmaxf(0,-z),-x),y+copysignf(fmaxf(0,-z),-y),z);
}
static __forceinline__ __device__ unsigned pack(float3 n){
  const float inv=1/fmaxf(1e-20f,fabsf(n.x)+fabsf(n.y)+fabsf(n.z));
  const float x=n.z<0?copysignf(1-fabsf(n.y)*inv,n.x):n.x*inv;
  const float y=n.z<0?copysignf(1-fabsf(n.x)*inv,n.y):n.y*inv;
  return __float2uint_rn(x*32767.5f+32767.5f)|(__float2uint_rn(y*32767.5f+32767.5f)<<16);
}
struct Hit {
  const Mesh &mesh;
  unsigned i;
  const Face &face;
  unsigned id;
  float2 b;
  __device__ Hit(const Mesh &m,unsigned index):mesh(m),
    i(index),face(((const Face*)mesh.faces)[i]),
    id(((const unsigned*)mesh.slots)[face.slot]),b(optixGetTriangleBarycentrics()){}
  __device__ float2 texcoord()const{
    if(!mesh.uv)return make_float2(0,0);
    const auto *p=((const __half2*)mesh.uv)+i*3;
    const float2 a=__half22float2(p[0]),c=__half22float2(p[1]),d=__half22float2(p[2]);
    const auto &m=((const Material*)view.materials)[id];
    return make_float2((a.x+(c.x-a.x)*b.x+(d.x-a.x)*b.y)*m.scale[0]+m.offset[0],
                      1-((a.y+(c.y-a.y)*b.x+(d.y-a.y)*b.y)*m.scale[1]+m.offset[1]));
  }
};
struct PoseHit {
  const PoseTriangle &face;
  float2 b;
  __device__ PoseHit(unsigned i,float2 bary):face(((const PoseTriangle*)view.pose_triangles)[i]),b(bary){}
  __device__ float2 texcoord()const{
    const float *p=face.uv;
    const auto &m=((const Material*)view.materials)[face.material];
    return make_float2((p[0]+(p[2]-p[0])*b.x+(p[4]-p[0])*b.y)*m.scale[0]+m.offset[0],
                      1-((p[1]+(p[3]-p[1])*b.x+(p[5]-p[1])*b.y)*m.scale[1]+m.offset[1]));
  }
};
struct StrandHit {
  const Mesh &mesh;
  unsigned i;
  const Face &segment;
  unsigned id;
  __device__ StrandHit(const Mesh &m,unsigned index):mesh(m),i(index),
    segment(((const Face*)mesh.faces)[i]),id(((const unsigned*)mesh.slots)[segment.slot]){}
  __device__ float2 texcoord()const{
    if(!mesh.uv)return make_float2(0,0);
    const float2 uv=__half22float2(((const __half2*)mesh.uv)[i]);
    const auto &m=((const Material*)view.materials)[id];
    return make_float2(uv.x*m.scale[0]+m.offset[0],1-(uv.y*m.scale[1]+m.offset[1]));
  }
};
static __forceinline__ __device__ float sample_mask(int layer,float2 uv){
  // Match OpenGL bilinear filtering and repeat addressing on cutout edges.
  const float x=uv.x*mask_side-.5f,y=uv.y*mask_side-.5f;
  const int i=int(floorf(x)),j=int(floorf(y)),mask=mask_side-1;
  const auto *p=(const unsigned char*)view.masks+layer*mask_side*mask_side;
  const auto *a=p+(j&mask)*mask_side,*b=p+((j+1)&mask)*mask_side;
  const float u=x-i,v=y-j;
  return (1.f/255)*((1-v)*((1-u)*a[i&mask]+u*a[(i+1)&mask])+v*((1-u)*b[i&mask]+u*b[(i+1)&mask]));
}
static __forceinline__ __device__ float opacity(const Material &m,float2 uv){
  float a=m.alpha;
  const bool card=m.transmission<0;
  if(m.mask>=0){
    float mask=sample_mask(m.mask,uv);
    if(card&&view.card_width>1.f){
      const float r=fminf(1.5f,(view.card_width-1)*.15f)/mask_side;
      mask=fmaxf(mask,fmaxf(sample_mask(m.mask,make_float2(uv.x-r,uv.y)),sample_mask(m.mask,make_float2(uv.x+r,uv.y))));
      mask=fmaxf(mask,fmaxf(sample_mask(m.mask,make_float2(uv.x,uv.y-r)),sample_mask(m.mask,make_float2(uv.x,uv.y+r))));
    }
    a*=mask;
  }
  if(card){
    if(view.card_width==0)return a>=.28f?1.f:0.f;
    return 1.f-powf(__saturatef(1.f-a),view.card_width);
  }
  if(m.refraction>=0)a*=1-m.transmission*sample_mask(m.refraction,uv);
  return __saturatef(a);
}
template<class T> static __forceinline__ __device__ void cutout(unsigned id,const T &h){
  const auto &m=((const Material*)view.materials)[id];
  const float a=opacity(m,h.texcoord());
  if(a<.5f/255){optixIgnoreIntersection();return;}
  if(!(optixGetRayFlags()&OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT)){
    // Reserve the final layer for opaque geometry behind stacked fabric.
    if(optixGetPayload_0()==0xffffffffu&&a<.998f)optixIgnoreIntersection();
  }else if(a<1){
    const float through=__uint_as_float(optixGetPayload_1())*(1-a);
    if(through>.01f){
      optixSetPayload_1(__float_as_uint(through));
      optixIgnoreIntersection();
    }
  }
}
extern "C" __global__ void __anyhit__strand(){
  const auto &mesh=((const Mesh*)view.meshes)[optixGetInstanceId()];
  const unsigned i=optixGetPrimitiveIndex()-mesh.first;
  if(i>=mesh.count){optixIgnoreIntersection();return;}
  const StrandHit h(mesh,i);cutout(h.id,h);
}
extern "C" __global__ void __closesthit__strand(){
  const auto &mesh=((const Mesh*)view.meshes)[optixGetInstanceId()];
  const unsigned i=optixGetPrimitiveIndex()-mesh.first;
  if(i>=mesh.count){optixSetPayload_0(0);return;}
  const StrandHit h(mesh,i);
  const auto &s=h.segment;
  // Project the view vector onto the strand's normal plane for diffuse lighting.
  const float3 tangent=norm(optixTransformVectorFromObjectToWorldSpace(make_float3(short(s.n0),short(s.n1),short(s.n2))));
  const float3 d=optixGetWorldRayDirection();
  const float3 n=mad(tangent,tangent.x*d.x+tangent.y*d.y+tangent.z*d.z,make_float3(-d.x,-d.y,-d.z));
  const float2 uv=h.texcoord();
  optixSetPayload_0(__float_as_uint(optixGetRayTmax()));
  optixSetPayload_1(pack(n));
  optixSetPayload_2(h.id);
  optixSetPayload_3(__half_as_ushort(__float2half(uv.x))|(unsigned(__half_as_ushort(__float2half(uv.y)))<<16));
}
extern "C" __global__ void __anyhit__cutout(){
  if(view.pose_triangles&&optixGetInstanceId()==view.pose_id){
    const PoseHit h(optixGetPrimitiveIndex(),optixGetTriangleBarycentrics());
    cutout(h.face.material,h);return;
  }
  const auto &mesh=((const Mesh*)view.meshes)[optixGetInstanceId()];
  const unsigned index=optixGetPrimitiveIndex()-mesh.first;
  if(index>=mesh.count){optixIgnoreIntersection();return;}
  const Hit h(mesh,index);cutout(h.id,h);
}
extern "C" __global__ void __closesthit__surface(){
  if(view.pose_triangles&&optixGetInstanceId()==view.pose_id){
    // Negative distance tags a control triangle. Resolve its detail in raygen
    // to keep the pipeline at one trace level, including for ordinary navigation.
    const auto b=optixGetTriangleBarycentrics();
    optixSetPayload_0(__float_as_uint(-optixGetRayTmax()));
    optixSetPayload_1(optixGetPrimitiveIndex());
    optixSetPayload_2(__float_as_uint(b.x));optixSetPayload_3(__float_as_uint(b.y));
    return;
  }
  const auto &mesh=((const Mesh*)view.meshes)[optixGetInstanceId()];
  const unsigned index=optixGetPrimitiveIndex()-mesh.first;
  if(index>=mesh.count){optixSetPayload_0(0);return;}
  const Hit h(mesh,index);
  float3 n;
  if(h.face.n0||h.face.n1||h.face.n2){
    const auto a=norm(unpack(h.face.n0)),c=norm(unpack(h.face.n1)),d=norm(unpack(h.face.n2));
    n=mad(sub(d,a),h.b.y,mad(sub(c,a),h.b.x,a));
  }else{
    float3 p[3];optixGetTriangleVertexData(p);
    const auto u=sub(p[1],p[0]),v=sub(p[2],p[0]);
    n=make_float3(u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x);
  }
  const float2 uv=h.texcoord();
  optixSetPayload_0(__float_as_uint(optixGetRayTmax()));
  optixSetPayload_1(pack(optixTransformNormalFromObjectToWorldSpace(n)));
  optixSetPayload_2(h.id);
  optixSetPayload_3(__half_as_ushort(__float2half(uv.x))|(unsigned(__half_as_ushort(__float2half(uv.y)))<<16));
}
extern "C" __global__ void __miss__sky(){optixSetPayload_0(0);}
static __forceinline__ __device__ float dot3(float3 a,float3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static __forceinline__ __device__ float3 cross3(float3 a,float3 b){
  return make_float3(a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x);
}
static __forceinline__ __device__ float3 unpack16(unsigned code){
  const float x=(code&65535)*(2.f/65535)-1,y=(code>>16)*(2.f/65535)-1,z=1-fabsf(x)-fabsf(y);
  return make_float3(x+copysignf(fmaxf(0,-z),-x),y+copysignf(fmaxf(0,-z),-y),z);
}
struct Frame {
  float3 x,y,z;
  __device__ Frame(float3 u,float3 v):x(norm(u)),z(norm(cross3(u,v))){y=cross3(z,x);}
  __device__ float3 rotate(float3 d,const Frame &to) const{
    return mad(to.x,dot3(d,x),mad(to.y,dot3(d,y),mad(to.z,dot3(d,z),make_float3(0,0,0))));
  }
};
static __forceinline__ __device__ void shade_pose(float3 dir,unsigned &t,unsigned &n,unsigned &id,unsigned &uv){
  const PoseHit h(n,make_float2(__uint_as_float(id),__uint_as_float(uv)));
  const auto *vertices=(const PoseVertex*)view.pose_vertices;
  const auto &a=vertices[h.face.vertices[0]],&b=vertices[h.face.vertices[1]],&c=vertices[h.face.vertices[2]];
  const Frame current(sub(xyz(b.position),xyz(a.position)),sub(xyz(c.position),xyz(a.position)));
  const float3 na=norm(xyz(a.normal)),nb=norm(xyz(b.normal)),nc=norm(xyz(c.normal));
  const float3 smooth=mad(sub(nc,na),h.b.y,mad(sub(nb,na),h.b.x,na));
  t&=0x7fffffffu;
  n=pack(dot3(smooth,smooth)>1.e-10f?smooth:current.z);
  id=h.face.material;
  const float2 tex=h.texcoord();
  uv=__half_as_ushort(__float2half(tex.x))|(unsigned(__half_as_ushort(__float2half(tex.y)))<<16);

  // Only the triangle actually hit can request a detail sample. Never connect
  // two inverse displacements, extend the silhouette or change primary depth.
  const float3 p=xyz(a.reference),u=sub(xyz(b.reference),p),v=sub(xyz(c.reference),p);
  const Frame reference(u,v);
  const float span=.35f*sqrtf(fminf(dot3(u,u),fminf(dot3(v,v),dot3(sub(u,v),sub(u,v)))));
  if(!(span>0.f)||dot3(reference.z,reference.z)<.99f)return;
  const float3 center=mad(v,h.b.y,mad(u,h.b.x,p));
  float3 D=current.rotate(norm(dir),reference);
  if(fabsf(dot3(D,reference.z))<.35f)D=mad(reference.z,-1.f,make_float3(0,0,0));
  unsigned distance=0,normal=0,material=0,detail_uv=0;
  optixTrace(view.root,mad(D,-span,center),D,0.f,2.f*span,0,2,OPTIX_RAY_FLAG_NONE,
             0,1,0,distance,normal,material,detail_uv);
  if(!distance||material!=id)return;
  const auto N=unpack16(normal);
  if(dot3(reference.z,N)<.3f)return;
  // Two fingers can have the same material. Reject detail from another UV
  // island, allowing one local triangle width and the half-float rounding.
  const auto &m=((const Material*)view.materials)[id];
  const float *pUV=h.face.uv;
  const float du=fabsf(m.scale[0])*fmaxf(fabsf(pUV[2]-pUV[0]),fabsf(pUV[4]-pUV[0]));
  const float dv=fabsf(m.scale[1])*fmaxf(fabsf(pUV[3]-pUV[1]),fabsf(pUV[5]-pUV[1]));
  if(detail_uv&&(fabsf(__half2float(__ushort_as_half(detail_uv&65535))-tex.x)>du+.001f*fmaxf(1.f,fabsf(tex.x))||
                 fabsf(__half2float(__ushort_as_half(detail_uv>>16))-tex.y)>dv+.001f*fmaxf(1.f,fabsf(tex.y))))return;
  n=pack(reference.rotate(N,current));
  uv=detail_uv;
}
static __forceinline__ __device__ unsigned shadow(float3 eye,float3 dir,float z){
  const float eps=fmaxf(1.e-7f,z*3.e-5f);
  const float3 origin=mad(dir,z-eps,eye);
  float3 L=xyz(view.light);
  if(view.lighting==1)L=sub(L,origin);
  unsigned occluded=1,through=__float_as_uint(1.f);
  optixTrace(view.root,origin,L,eps*(view.lighting==1?rsqrtf(fmaxf(1.e-20f,dot3(L,L))):1),
    view.lighting==1?.9999f:1.e28f,0,1,
    OPTIX_RAY_FLAG_TERMINATE_ON_FIRST_HIT|OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT,0,1,0,occluded,through);
  return occluded?15u:__float2uint_rn(15*(1-__uint_as_float(through)));
}
extern "C" __global__ void __raygen__camera(){
  const uint3 p=optixGetLaunchIndex(),size=optixGetLaunchDimensions();
  const float x=(2.f*p.x+1)/size.x-1,y=(2.f*p.y+1)/size.y-1;
  const float3 eye=xyz(view.eye),dir=mad(xyz(view.right),x,mad(xyz(view.up),y,xyz(view.forward)));
  auto *output=((uint4*)view.output)+p.y*size.x+p.x;
  float start=view.near_z,remaining=1;
  for(unsigned layer=0;layer<view.layers;++layer){
    unsigned t=layer&&layer+1==view.layers?0xffffffffu:0,n=0,id=0,uv=0;
    optixTrace(view.root,eye,dir,start,1.e28f,0,1,OPTIX_RAY_FLAG_NONE,0,1,0,t,n,id,uv);
    if(!t){*output=make_uint4(0,0,0,0);break;}
    if(t&0x80000000u)shade_pose(dir,t,n,id,uv);
    unsigned alpha=255;
    if(view.layers>1){
      const auto &m=((const Material*)view.materials)[id];
      const float a=opacity(m,make_float2(__half2float(__ushort_as_half(uv&65535)),__half2float(__ushort_as_half(uv>>16))));
      alpha=__float2uint_rn(a*255);
      remaining*=1-a;
      if(remaining<.5f/255)alpha=255;
    }
    const unsigned shade=view.lighting?shadow(eye,dir,__uint_as_float(t)):0;
    *output=make_uint4(t,n,id|(alpha<<20)|(shade<<28),uv);
    if(alpha==255)break;
    output+=size.x*size.y;
    start=__uint_as_float(t+1);
  }
}
