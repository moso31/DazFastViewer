#pragma once
#include "runtime/skeleton.h"
#include <memory>
#include <optional>

namespace dfv::runtime {
class RagdollGround {
  struct Impl;
  std::unique_ptr<Impl> impl_;
public:
  RagdollGround(const Skin &skin,const std::vector<ir::Vec3> &source);
  ~RagdollGround();
  std::optional<float> minimum(const Skin &skin,const std::vector<JointPose> &pose,const ir::Transform &world);
};
}
