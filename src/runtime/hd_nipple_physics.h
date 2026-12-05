#pragma once
#include "runtime/hd_nipple_settings.h"
#include "runtime/pose_edit.h"
#include <optional>

namespace dfv::runtime {
// 左右各三节，按各自的近端到远端排列。胸肌和躯干只提供锚点。
using HdNippleRig=std::array<int,6>;
std::optional<HdNippleRig> hd_nipple_rig(const Skin &skin);
struct HdNippleMotion {
  std::array<double,18> angle{},velocity{}; // 相对于输入姿势的弧度，弧度/秒。
  void apply(const Skin &skin,const HdNippleRig &rig,std::vector<JointPose> &input) const;
};
class HdNippleSprings {
  std::array<double,18> acceleration_{},minimum_{},maximum_{};
  double stiffness_=0,velocity_factor_=0;
public:
  HdNippleSprings(const Skin &skin,const HdNippleRig &rig,const std::vector<JointPose> &input,
                  const std::vector<JointPose> &rest,ir::Transform world,double gravity,const HdNippleSettings &settings);
  // 输入保持不动时一次推进多个 1/60 秒帧，只在需要呈现时写入六节骨骼。
  bool advance(HdNippleMotion &motion,int frames) const;
};
}
