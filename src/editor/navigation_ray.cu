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
extern "C" __global__ void __anyhit__cutout(){
  const auto &mesh=((const Mesh*)view.meshes)[optixGetInstanceId()];
  const unsigned index=optixGetPrimitiveIndex()-mesh.first;
  if(index>=mesh.count){optixIgnoreIntersection();return;}
  const Hit h(mesh,index);
  const auto &m=((const Material*)view.materials)[h.id];
  float a=m.alpha;
  if(m.mask>=0){
    const float2 uv=h.texcoord();
    const int x=int(floorf(uv.x*mask_side))&(mask_side-1),y=int(floorf(uv.y*mask_side))&(mask_side-1);
    a*=((const unsigned char*)view.masks)[(m.mask*mask_side+y)*mask_side+x]*(1.f/255);
  }
  if(a<.28f)optixIgnoreIntersection();
}
extern "C" __global__ void __closesthit__surface(){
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
static __forceinline__ __device__ float3 mix3(float3 a,float3 b,float f){return mad(sub(b,a),f,a);}
static __forceinline__ __device__ float3 load_motion(int i){
  const auto v=((const float4*)view.field)[i];
  return make_float3(v.x,v.y,v.z);
}
static __forceinline__ __device__ float3 motion(float3 p){
  p=sub(p,xyz(view.lower));
  const float x=fminf(view.nx-1.f,fmaxf(0.f,p.x/view.step));
  const float y=fminf(view.ny-1.f,fmaxf(0.f,p.y/view.step));
  const float z=fminf(view.nz-1.f,fmaxf(0.f,p.z/view.step));
  const int i=min(int(x),view.nx-2),j=min(int(y),view.ny-2),k=min(int(z),view.nz-2);
  const int a=i+view.nx*(j+view.ny*k),b=a+view.nx*view.ny;
  const float3 u=mix3(load_motion(a),load_motion(a+1),x-i);
  const float3 v=mix3(load_motion(a+view.nx),load_motion(a+view.nx+1),x-i);
  const float3 w=mix3(load_motion(b),load_motion(b+1),x-i);
  const float3 q=mix3(load_motion(b+view.nx),load_motion(b+view.nx+1),x-i);
  return mix3(mix3(u,v,y-j),mix3(w,q,y-j),z-k);
}
static __forceinline__ __device__ float dot3(float3 a,float3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static __forceinline__ __device__ float3 unpack16(unsigned code){
  const float x=(code&65535)*(2.f/65535)-1,y=(code>>16)*(2.f/65535)-1,z=1-fabsf(x)-fabsf(y);
  return make_float3(x+copysignf(fmaxf(0,-z),-x),y+copysignf(fmaxf(0,-z),-y),z);
}
static __forceinline__ __device__ void clip(float eye,float dir,float lo,int count,float &start,float &end){
  const float inv=1.f/(fabsf(dir)>1.e-20f?dir:copysignf(1.e-20f,dir));
  const float a=(lo-8*view.step-eye)*inv,b=(lo+(count+7)*view.step-eye)*inv;
  start=fmaxf(start,fminf(a,b));end=fminf(end,fmaxf(a,b));
}
// Map the ray back to the shared surface in segments. Figure, grafts and
// clothing share a curved ray. Merge segments of equal displacement.
static __forceinline__ __device__ bool trace_pose(float3 eye,float3 dir,unsigned &t,unsigned &n,unsigned &id,unsigned &uv){
  float start=view.near_z,end=t?__uint_as_float(t):1.e28f;
  clip(eye.x,dir.x,view.lower[0],view.nx,start,end);
  clip(eye.y,dir.y,view.lower[1],view.ny,start,end);
  clip(eye.z,dir.z,view.lower[2],view.nz,start,end);
  if(!(start<end))return false;
  const int steps=min(128,max(1,int(ceilf((end-start)*sqrtf(dot3(dir,dir))/view.step))));
  float last=start;
  int last_step=0;
  float3 offset=motion(mad(dir,last,eye));
  for(int i=1;i<=steps;++i){
    float next=start+(end-start)*(float(i)/steps);
    float3 sample=motion(mad(dir,next,eye)),diff=sub(sample,offset);
    const bool same=dot3(diff,diff)<view.step*view.step*1.e-12f;
    if(i!=steps&&same)continue;
    // Finish a constant run before bending the ray in the next cell.
    if(!same&&i>last_step+1){
      --i;next=start+(end-start)*(float(i)/steps);
      sample=offset;diff=make_float3(0,0,0);
    }
    last_step=i;
    if(!(next>last))continue;
    const float3 from=mad(dir,last,mad(offset,1,eye));
    const float3 direction=mad(diff,1/(next-last),dir);
    unsigned distance=0,normal=0,material=0,tex=0;
    if(dot3(direction,direction)>1.e-12f)
      optixTrace(view.root,from,direction,0.f,next-last,0,2,OPTIX_RAY_FLAG_NONE,0,1,0,distance,normal,material,tex);
    if(distance){
      const float depth=last+__uint_as_float(distance);
      t=__float_as_uint(depth);id=material;uv=tex;
      // Apply the inverse displacement Jacobian transpose to the surface normal.
      const float3 p=mad(dir,depth,eye),N=unpack16(normal);
      const float h=view.step*.25f;
      const float3 dx=sub(motion(mad(make_float3(1,0,0),h,p)),motion(mad(make_float3(-1,0,0),h,p)));
      const float3 dy=sub(motion(mad(make_float3(0,1,0),h,p)),motion(mad(make_float3(0,-1,0),h,p)));
      const float3 dz=sub(motion(mad(make_float3(0,0,1),h,p)),motion(mad(make_float3(0,0,-1),h,p)));
      n=pack(mad(make_float3(dot3(dx,N),dot3(dy,N),dot3(dz,N)),.5f/h,N));
      return true;
    }
    last=next;offset=sample;
  }
  return false;
}
extern "C" __global__ void __raygen__camera(){
  const uint3 p=optixGetLaunchIndex(),size=optixGetLaunchDimensions();
  const float x=(2.f*p.x+1)/size.x-1,y=(2.f*p.y+1)/size.y-1;
  const float3 eye=xyz(view.eye),dir=mad(xyz(view.right),x,mad(xyz(view.up),y,xyz(view.forward)));
  unsigned t=0,n=0,id=0,uv=0;
  optixTrace(view.root,eye,dir,view.near_z,1.e28f,0,view.field?1:255,OPTIX_RAY_FLAG_NONE,0,1,0,t,n,id,uv);
  if(view.field)trace_pose(eye,dir,t,n,id,uv);
  if(t&&view.lighting){
    const float z=__uint_as_float(t),eps=fmaxf(1.e-7f,z*3.e-5f);
    const float3 origin=mad(dir,z-eps,eye);
    float3 L=xyz(view.light);
    if(view.lighting==1)L=sub(L,origin);
    unsigned occluded=1;
    optixTrace(view.root,origin,L,eps*(view.lighting==1?rsqrtf(fmaxf(1.e-20f,L.x*L.x+L.y*L.y+L.z*L.z)):1),
      view.lighting==1?.9999f:1.e28f,0,view.field?1:255,
      OPTIX_RAY_FLAG_TERMINATE_ON_FIRST_HIT|OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT,0,1,0,occluded);
    if(occluded)id|=0x80000000u;
  }
  ((uint4*)view.output)[p.y*size.x+p.x]=make_uint4(t,n,id,uv);
}
