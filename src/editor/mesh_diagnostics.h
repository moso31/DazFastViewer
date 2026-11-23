#pragma once
#include "render_ir/scene.h"
#include <cmath>
#include <optional>
#include <span>
#include <ppl.h>

namespace dfv::editor {
inline std::vector<uint32_t> region_vertices(const ir::Mesh &mesh,std::span<const int> face_regions,int region) {
  std::vector<uint32_t> indices;
  if(region<0)return indices;
  std::vector<uint8_t> included(mesh.positions.size());
  for(size_t f=0;f<face_regions.size();++f)if(face_regions[f]==region)
    for(auto v:mesh.triangles.at(f).vertices)included[v]=1;
  for(size_t v=0;v<included.size();++v)if(included[v])indices.push_back(uint32_t(v));
  return indices;
}
inline ir::Bounds world_vertex_bounds(std::span<const ir::Vec3> positions,const ir::Transform &world,
    std::optional<std::span<const uint32_t>> indices=std::nullopt) {
  const size_t count=indices?indices->size():positions.size();
  auto measure=[&](size_t first,size_t length){
    ir::Bounds bounds;
    if(indices){for(auto v:indices->subspan(first,length))bounds.add(world.point(positions[v]));}
    else {for(auto p:positions.subspan(first,length))bounds.add(world.point(p));}
    return bounds;
  };
  constexpr size_t block_size=16384;
  if(count<=block_size)return measure(0,count);
  std::vector<ir::Bounds> blocks((count+block_size-1)/block_size);
  Concurrency::parallel_for(size_t(0),blocks.size(),[&](size_t i){
    const size_t first=i*block_size;blocks[i]=measure(first,std::min(block_size,count-first));
  });
  ir::Bounds bounds;
  for(const auto &block:blocks){bounds.add(block.minimum);bounds.add(block.maximum);}
  return bounds;
}
// Vertex displacement is meaningful only when both arrays address the same
// vertices. A procedural remesh can also change identities without changing size.
inline std::optional<double> vertex_displacement(std::span<const ir::Vec3> reference,
    std::span<const ir::Vec3> evaluated,bool corresponding_vertices) {
  if(!corresponding_vertices||reference.size()!=evaluated.size())return std::nullopt;
  double maximum=0;
  for(size_t i=0;i<reference.size();++i){
    const double x=double(evaluated[i].x)-reference[i].x,y=double(evaluated[i].y)-reference[i].y,z=double(evaluated[i].z)-reference[i].z;
    maximum=std::max(maximum,std::sqrt(x*x+y*y+z*z));
  }
  return maximum;
}
}
