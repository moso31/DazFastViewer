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
  float transmission;
  int refraction;
};
constexpr int mask_side=512;
// Hit word 2 holds the material ID, opacity and shadow from low to high bits.
constexpr unsigned material_limit=1u<<20;
constexpr unsigned max_layers=4;
// A posed control triangle owns visibility. The reference coordinates only
// locate shading detail in the original, shared acceleration structure.
struct PoseVertex {
  float position[3],reference[3],normal[3];
};
struct PoseTriangle {
  unsigned vertices[3],material;
  float uv[6];
};
struct Params {
  Ptr root,meshes,output,materials,masks;
  float eye[3],right[3],up[3],forward[3],light[3];
  float near_z,card_width;
  int lighting;
  Ptr pose_vertices,pose_triangles;
  unsigned pose_id,layers;
};
}
