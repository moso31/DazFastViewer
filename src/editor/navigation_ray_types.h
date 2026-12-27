#pragma once
namespace dfv_ray {
using Ptr=unsigned long long;
struct Face {
  unsigned short slot,n0,n1,n2;
};
struct Mesh {
  Ptr faces,uv,slots;
  unsigned first,count;
};
struct Material {
  float scale[2],offset[2],alpha;
  int mask;
};
constexpr int mask_side=256;
struct Params {
  Ptr root,meshes,output,materials,masks;
  float eye[3],right[3],up[3],forward[3],light[3];
  float near_z;
  int lighting;
  Ptr field;
  float lower[3],step;
  int nx,ny,nz;
};
}
