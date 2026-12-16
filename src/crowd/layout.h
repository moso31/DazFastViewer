#pragma once
#include "crowd/model.h"

namespace dfv::crowd {
// 跨出当前视口的部分只保留低模。空间树和逐人筛选必须使用同一个预留范围。
inline constexpr float detail_extent=1.08f,near_extent=2.f,preview_extent=4.f;
inline constexpr float near_stride=5.f,outer_stride=20.f;

// 隐式空间树。每次分割将父块的编号区间分成两个连续区间，不存储逐人数据。
class Layout {
  struct Cell {
    double x0,x1,y0,y1;
    uint32_t z0,z1,first,size;
  };
  Cell root_{};
  double dx_,dy_,dz_;
  uint32_t seed_;
  int stride_=0;
  std::vector<uint32_t> integral_;
  uint32_t weight(const Cell &) const;
  std::pair<Cell,Cell> split(const Cell &) const;
  Person locate(const Config &,const Placement &,Cell,uint32_t) const;
public:
  explicit Layout(const Config &);
  size_t size()const{return root_.size;}
  Person person(const Config &,const Placement &,uint32_t index) const;
  struct Sample {uint32_t index,population;Person person;};
  std::vector<Sample> visible(const Config &,const Placement &,const ir::Camera &,size_t budget) const;
};
}
