#pragma once
#include "runtime/conform.h"

namespace dfv::runtime {
// 仅作用于角色蒙皮后的控制笼。拓扑在绑定时构建，运行时副本各自保留最近的位移。
class AbdomenCorrection {
  struct Topology;
  std::shared_ptr<const Topology> topology_;
  bool enabled_=true;
  std::vector<ir::Vec3> offsets_;
  struct Garment {
    size_t follower;
    uint32_t instance;
    std::vector<uint32_t> vertices;
    std::shared_ptr<const std::vector<ir::Vec3>> skinned;
    bool pending=false;
  };
  std::vector<Garment> garments_;
public:
  AbdomenCorrection(size_t actor,const ir::Scene &scene,const std::vector<Target> &targets,
                    const Skin &skin,const ConformRuntime &conform);
  bool set_enabled(bool enabled);
  void evaluate(ir::Scene &scene,ir::Delta &delta,const Target &target,const FormulaGraph &graph,
                const FormulaRuntime &formulas,const std::vector<JointPose> &pose,
                const std::vector<ir::Vec3> &source,const ConformRuntime &conform,const std::vector<bool> &required);
};
}
