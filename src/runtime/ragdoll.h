#pragma once
#include "runtime/physics_settings.h"
#include "runtime/ragdoll_settings.h"
#include "runtime/pose_edit.h"
#include <functional>
#include <memory>

namespace dfv::runtime {
struct RagdollPart {
  std::string label,bone_name;
  int joint=-1,twist=-1,parent=-1,hinge_axis=-1;
  float mass_fraction=0,swing_degrees=0,twist_degrees=0;
};
struct RagdollLayout {
  std::vector<RagdollPart> parts;
  std::vector<int> owner;
  std::string unavailable;
};
RagdollLayout ragdoll_layout(const Skin &skin);
std::string ragdoll_node_key(const Skin &skin,const RagdollLayout &layout,int joint);
using RagdollLocks=std::map<std::string,RagdollLock>;
RagdollLock ragdoll_node_mode(const Skin &skin,const RagdollLayout &layout,const RagdollLocks &locks,int joint);
void set_ragdoll_node_mode(const Skin &skin,const RagdollLayout &layout,RagdollLocks &locks,int joint,RagdollLock mode);
struct RagdollCollider {ir::Mesh mesh;ir::Transform world;};
struct RagdollInputs {
  std::shared_ptr<const Skin> skin;
  ir::Transform world;
  std::vector<JointPose> input,effective;
  std::vector<ir::Vec3> skin_source;
  std::vector<RagdollCollider> colliders;
  JointPoseResolver resolve_pose;
  bool allow_gpu_ground=true;
};
struct RagdollFrame {
  std::vector<JointPose> pose;
  double pin_error_m=0,pin_error_degrees=0;
  bool ground_checked=false,gpu_ground=false;
};
class RagdollSimulation {
  struct Impl;
  std::unique_ptr<Impl> impl_;
public:
  RagdollSimulation(RagdollInputs input,const RagdollSettings &settings,const PhysicsOptions &environment,const std::function<bool()> &cancel={});
  ~RagdollSimulation();
  void advance();
  RagdollFrame pose();
  RagdollFrame step();
};
}
