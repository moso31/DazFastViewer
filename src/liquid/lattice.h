#pragma once
#include "liquid/math.h"

namespace dfv::liquid {
struct Cell {
  int x=0,y=0,z=0;
  Cell operator+(Cell c) const {return {x+c.x,y+c.y,z+c.z};}
  bool operator==(const Cell &) const=default;
};
inline constexpr Cell directions[]={{-1,0,0},{1,0,0},{0,-1,0},{0,1,0},{0,0,-1},{0,0,1}};
inline constexpr Cell corners[]={{0,0,0},{1,0,0},{0,1,0},{1,1,0},{0,0,1},{1,0,1},{0,1,1},{1,1,1}};
struct CellHash {
  size_t operator()(Cell c) const noexcept {
    uint64_t v=uint32_t(c.x)*0x9e3779b185ebca87ULL ^ uint32_t(c.y)*0xc2b2ae3d27d4eb4fULL ^ uint32_t(c.z)*0x165667b19e3779f9ULL;
    return size_t(v^(v>>32));
  }
};
inline Cell cell_at(Vec3 p) {
  constexpr double limit=double(1<<29);
  if(!finite(p)||std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})>limit)
    throw std::runtime_error("液体坐标超出当前空间分辨率可表达的范围");
  return {int(std::floor(p.x)),int(std::floor(p.y)),int(std::floor(p.z))};
}
inline Vec3 position(Cell c,double h) {return {float(c.x*h),float(c.y*h),float(c.z*h)};}
inline float component(Vec3 p,int axis) {return axis==0?p.x:(axis==1?p.y:p.z);}
}
