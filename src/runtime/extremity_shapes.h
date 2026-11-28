#pragma once
#include "runtime/morph.h"
#include "runtime/formula.h"

namespace dfv::runtime {
// 静止网格上的纵向采样。0～4、5～9 分别为左右五趾，最后两项为左右内侧前掌。
struct FootShapeProfiles {
  static constexpr uint8_t left_forefoot=10,right_forefoot=11;
  static constexpr float toe_position=27,toe_span=78,forefoot_span=58;
  struct Sample {uint32_t vertex;uint8_t region;float along;ir::Vec3 delta;};
  struct Scope {uint16_t regions;size_t strength,position,span;};
  struct Window {float position=0,span=0;bool operator==(const Window &) const=default;};
  using Windows=std::array<Window,right_forefoot+1>;
  static constexpr Window neutral(size_t region){return region<left_forefoot?Window{toe_position,toe_span}:Window{0,forefoot_span};}
  uint16_t sampled_regions=0;
  std::vector<Scope> scopes;
  std::map<size_t,uint16_t> control_regions;
  std::vector<Sample> samples;
  void add_scope(Scope scope);
  Windows windows(const std::vector<float> &weights) const;
  OffsetBuffer offsets(uint16_t regions,const Windows &windows) const;
};
// 按骨架局部坐标生成手足 Morph，指长同时修正关节中心和端点。
void append_extremity_shapes(Target &target,FormulaGraph &graph,const ir::Mesh &mesh,const Skin &skin);
bool extremity_shape(const Morph &m);
}
