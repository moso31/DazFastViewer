#pragma once
#include "render_ir/scene.h"
#include <memory>

namespace dfv::runtime {
struct HdNippleSettings {
  int frames=20;
  double frequency_hz=3,damping_ratio=.65;
  bool play_frames=false;
  bool operator==(const HdNippleSettings &) const=default;
};
void validate_hd_nipples(const HdNippleSettings &settings);
// 采用或预览的形变保存在蒙皮前的网格局部空间，以米为单位。
struct HdGraftShape {
  std::shared_ptr<const std::vector<ir::Vec3>> offsets;
  bool operator==(const HdGraftShape &s)const{
    return offsets==s.offsets||(offsets&&s.offsets&&*offsets==*s.offsets);
  }
};
void validate_hd_graft_shape(const HdGraftShape &shape,const ir::Mesh &mesh);
}
