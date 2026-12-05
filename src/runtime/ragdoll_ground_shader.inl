R"(
struct Vertex {float3 position; uint start; uint count; uint reference;};
struct Influence {uint joint; float weight;};
struct Bone {float4 row0, row1, row2, real, dual;};
StructuredBuffer<Vertex> vertices : register(t0);
StructuredBuffer<Influence> weights : register(t1);
StructuredBuffer<Bone> bones : register(t2);
RWStructuredBuffer<float> minima : register(u0);
cbuffer Parameters : register(b0) {float4 worldZ; uint vertexCount, useDual; uint2 reserved;};
groupshared float heights[128];
float4 product(float4 a,float4 b) {
  return float4(a.w*b.xyz+b.w*a.xyz+cross(a.xyz,b.xyz),a.w*b.w-dot(a.xyz,b.xyz));
}
[numthreads(128,1,1)]
void main(uint id : SV_DispatchThreadID,uint lane : SV_GroupIndex,uint3 group : SV_GroupID) {
  float height=3.4028234e38;
  if(id<vertexCount){
    Vertex v=vertices[id];
    float3 p=v.position;
    if(v.count){
      float4 source=float4(p,1), real=0, dual=0;
      float4 reference=bones[v.reference].real;
      p=0;
      for(uint k=0;k<v.count;++k){
        Influence w=weights[v.start+k];
        Bone b=bones[w.joint];
        p+=w.weight*float3(dot(b.row0,source),dot(b.row1,source),dot(b.row2,source));
        if(useDual){
          float signedWeight=dot(b.real,reference)<0?-w.weight:w.weight;
          real+=signedWeight*b.real;
          dual+=signedWeight*b.dual;
        }
      }
      if(useDual){
        float norm=rsqrt(dot(real,real));
        real*=norm; dual*=norm; dual-=real*dot(real,dual);
        float4 conjugate=float4(-real.xyz,real.w);
        p=product(product(real,float4(p,0))+2*dual,conjugate).xyz;
      }
    }
    height=dot(worldZ,float4(.01*float3(p.x,-p.z,p.y),1));
  }
  heights[lane]=height;
  GroupMemoryBarrierWithGroupSync();
  for(uint stride=64;stride>0;stride>>=1){
    if(lane<stride)heights[lane]=min(heights[lane],heights[lane+stride]);
    GroupMemoryBarrierWithGroupSync();
  }
  if(lane==0)minima[group.x]=heights[0];
}
)"
