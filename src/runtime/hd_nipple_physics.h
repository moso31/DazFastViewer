#pragma once
#include "runtime/hd_nipple_settings.h"
#include "runtime/ragdoll_settings.h"
#include "runtime/skeleton.h"
#include <optional>
#include <span>

namespace dfv::runtime {
// G8 单个顶点的组织参与度。再乘几何可动系数得到回弹与体积约束使用的综合权重。
double hd_graft_participation(double pectoral_fraction,double geometric_mobility);

// 所有控制顶点都对应一个粒子。拓扑和组织连接只在首次运行时建立。
class HdGraftTopology {
  friend class HdGraftSimulation;
  struct Link {uint32_t a,b;float strength;};
  struct SurfaceEdge {uint32_t vertex;float length;};
  struct SurfacePoint {
    std::vector<SurfaceEdge> edges;
    float x=0,z=0,area=0,weld_distance=0,front=0;
  };
  struct SkinField {std::vector<float> authored,participation,bend;};
  struct TissueSample {uint32_t vertex;std::array<uint32_t,8> nodes;std::array<float,8> weights;};
  struct Volume {
    std::vector<std::array<uint32_t,3>> faces;
    std::vector<uint32_t> vertices;
    std::vector<TissueSample> samples;
    size_t node_count=0;
  };
  std::vector<Link> links_;
  std::vector<std::array<uint32_t,3>> faces_;
  std::vector<Volume> volumes_;
  std::vector<float> mobility_;
  std::vector<uint32_t> surface_vertices_;
  std::vector<SurfacePoint> surface_;
  std::vector<float> left_fraction_;
  std::array<double,2> reference_area_{};
  SkinField skin_field(const Skin *skin) const;
public:
  explicit HdGraftTopology(const ir::Mesh &mesh);
};

class HdGraftSimulation {
  struct Link {uint32_t a,b;float length,share_a,share_b,stiffness,strain_support;};
  struct Neighbor {uint32_t vertex;float weight;};
  struct TissueNode {ir::Vec3 value;double inverse_mass=0;};
  struct VolumeState {double rest_volume=0;std::vector<TissueNode> nodes;};
  struct ChestSupport {uint32_t vertex;ir::Vec3 front;float strength;};
  std::shared_ptr<const HdGraftTopology> topology_;
  HdGraftShape base_;
  std::vector<ir::Vec3> rest_,position_,velocity_,previous_,gradient_;
  std::vector<ir::Transform> to_bind_;
  std::vector<float> participation_;
  std::vector<double> inverse_mass_,frequency_squared_,travel_squared_;
  std::vector<VolumeState> volume_state_;
  std::vector<Link> links_;
  std::vector<size_t> ring_start_;
  std::vector<Neighbor> ring_;
  std::vector<ChestSupport> chest_support_;
  double gravity_,damping_,shear_,inverse_relative_mass_;
  std::optional<double> ground_;
  int quiet_frames_=0;
  void build_bending_rings(double span,std::span<const float> transition);
  void preserve_curvature();
  void project_tissue(size_t component);
public:
  // posed 已经包含屏幕上的 displayed 形变。减去预览增量得到当前姿势的支撑形状，base 是已采用的形变。
  HdGraftSimulation(std::shared_ptr<const HdGraftTopology> topology,std::span<const ir::Vec3> posed,
    const Skin *skin,const std::vector<JointPose> &pose,ir::Transform world,
    const HdGraftShape &base,const HdGraftShape &displayed,double gravity,const HdNippleSettings &settings,
    std::optional<double> ground_height=std::nullopt,double body_mass_kg=reference_body_mass_kg);
  bool advance(); // 1/60 秒，返回是否已达到静止平衡。
  HdGraftShape shape() const;
};
}
