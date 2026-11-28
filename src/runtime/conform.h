#pragma once
#include "runtime/formula.h"
#include "runtime/morph.h"
#include "runtime/skeleton.h"
#include "runtime/subdivision.h"
#include <functional>
#include <map>
#include <memory>

namespace dfv::runtime {
struct SurfaceBinding {
  std::array<uint32_t,3> vertices{};ir::Vec3 barycentric;
  ir::Vec3 edge1,edge2,normal,offset_coordinates;
  float distance=0;
  uint32_t polygon=0;
  size_t triangle=SIZE_MAX;
};
// 返回三角面最近点的重心坐标，包含退化面和边界线段。
ir::Vec3 closest_barycentric(ir::Vec3 point,ir::Vec3 a,ir::Vec3 b,ir::Vec3 c);
struct ConformLink {
  uint64_t geometry_key=0;
  size_t follower=0,source=0;
  int follower_skin=-1,source_skin=-1;
  bool cross_base=false;
  bool retarget_skeleton=false;
  std::string reference_shape;
  std::vector<ir::Transform> prepose;
  // 目标基础网格减去服装基型的参考形体，始终在蒙皮前求值。
  std::vector<ir::Vec3> base_offsets;
  std::vector<uint8_t> torso_envelope;
  std::vector<int> joints,morph_sources;
  std::vector<size_t> projected_morphs;
  std::vector<SurfaceBinding> surface;
  std::vector<std::vector<uint32_t>> neighbors;
  ir::Transform source_to_follower;
};
struct ConformStats {uint64_t bindings=0,authored_morphs=0,projected_vertices=0,evaluations=0;};
struct AttachmentPreview {
  uint32_t follower=0,source=0;
  std::vector<uint32_t> anchors;
};
// 仅由 DSON conform_target 绑定实例；parent 本身不代表 Fit To。
// 绑定固定在静止网格上，传递的是蒙皮前位移，避免累积和二次蒙皮。
// validation 保留绑定合法性校验，不生成仅供 project 使用的逐顶点缓存。
enum class ConformPreparation { full, validation };
class ConformRuntime {
  const std::vector<Target> &targets_;
  ConformPreparation preparation_;
  std::vector<ConformLink> links_;
  std::vector<int> link_for_target_;
  std::vector<size_t> order_,vertex_counts_;
  std::vector<std::vector<float>> previous_weights_;
  std::vector<std::pair<int,int>> previous_iterations_;
  std::vector<size_t> settings_owner_;
  std::vector<std::vector<ir::Vec3>> offsets_;
  std::vector<uint64_t> revisions_,source_revisions_;
  std::vector<uint64_t> follow_revisions_;
  struct ProjectionInput {std::vector<uint32_t> vertices;std::vector<ir::Vec3> offsets;};
  std::vector<ProjectionInput> projection_inputs_;
  struct SurfaceFrames {std::vector<ir::Vec3> reference;std::vector<std::vector<uint32_t>> neighborhoods;};
  std::map<std::pair<size_t,std::string>,SurfaceFrames> surface_frames_;
  struct BoneRigidity {
    struct Sample {
      std::array<uint32_t,3> vertices;
      ir::Vec3 barycentric;
      ir::Vec3 interpolate(const std::vector<ir::Vec3> &offsets) const;
    };
    struct ReferenceSurface {std::vector<Sample> mask,joints;};
    ir::BoneRigidityGroup group;
    int skin=-1;
    std::vector<size_t> joints;
    std::vector<ir::Vec3> joint_offsets;
    std::shared_ptr<const ReferenceSurface> surface;
    void bind_hair_surface(const ir::Mesh &mesh,const Skin &skeleton);
    void project(const std::vector<ir::Vec3> &projected,std::vector<ir::Vec3> &offsets);
  };
  std::vector<std::vector<BoneRigidity>> bone_rigidity_;
  ConformStats stats_;
public:
  ConformRuntime(const ir::Scene &scene,const std::vector<Target> &targets,const std::vector<Skin> &skins,const std::vector<FormulaGraph> &graphs,const ConformRuntime *reuse=nullptr,ConformPreparation preparation=ConformPreparation::full);
  const ConformLink *link(size_t target) const;
  const auto &order() const {return order_;}
  const auto &links() const {return links_;}
  const auto &stats() const {return stats_;}
  void project(const std::vector<std::vector<float>> &weights,MorphRuntime &morph,const std::vector<Properties> &values,const std::vector<bool> &required);
  void rigidity_pose(std::vector<std::vector<JointPose>> &poses) const;
};
// 保留穿戴物的局部编辑与额外骨骼，跟随骨骼使用角色最终 ERC 姿势。
std::vector<JointPose> conform_pose(const ConformLink &link,const std::vector<Skin> &skins,const std::vector<std::vector<JointPose>> &resolved,const std::vector<JointPose> &input);
struct CollisionStats {uint64_t evaluations=0,corrected_vertices=0,cache_hits=0;};
// 每次从未碰撞的蒙皮输出求值，不将上次修正反馈到 Morph 或蒙皮。
class CollisionRuntime {
  struct Binding {
    uint32_t follower=0,source=0;
    ir::MeshSmoothing settings;
    std::vector<uint32_t> grafts;
    std::vector<ir::Vec3> input;
    std::vector<ir::Vec3> reference_source,reference_follower;
    std::vector<float> reference_radii;
    ir::Transform reference_relative;
    std::vector<std::vector<uint32_t>> neighbors;
    ir::Transform relative;
    std::vector<ir::Transform> graft_relatives;
    bool initialized=false;
    bool cross_base=false;
    bool required_when_hidden=false;
    struct Layer {std::array<uint32_t,3> vertices;ir::Vec3 barycentric;SurfaceBinding inner;};
    std::vector<Layer> layers;
    bool preserve_layers=false,layers_ready=false;
    Subdivision source_subdivision,follower_subdivision;
    uint64_t cache_key=0;
    uint64_t constraint_revision=0;
    double reference_edges=0;
    std::vector<ir::Vec3> output;
  };
  ir::Scene &scene_;
  std::vector<Binding> bindings_;
  CollisionStats stats_;
  std::function<ir::Transform(uint32_t,uint32_t)> relative_;
  std::function<void(uint32_t,const std::vector<ir::Vec3> &,std::vector<ir::Vec3> &)> constrain_;
  std::function<uint64_t(uint32_t)> constraint_revision_;
public:
  CollisionRuntime(ir::Scene &scene,const std::vector<Target> &targets,std::function<ir::Transform(uint32_t,uint32_t)> relative={},
      std::function<void(uint32_t,const std::vector<ir::Vec3> &,std::vector<ir::Vec3> &)> constrain={},std::function<uint64_t(uint32_t)> revision={});
  ir::Delta evaluate(ir::Delta delta,bool parallel=true,const std::vector<bool> &required={});
  bool affected(const ir::Delta &delta,const std::vector<bool> &required={}) const;
  void reuse(const CollisionRuntime &previous);
  CollisionRuntime(const CollisionRuntime &s,ir::Scene &scene,std::function<ir::Transform(uint32_t,uint32_t)> relative,
    std::function<void(uint32_t,const std::vector<ir::Vec3> &,std::vector<ir::Vec3> &)> constrain,std::function<uint64_t(uint32_t)> revision)
    :scene_(scene),bindings_(s.bindings_),stats_(s.stats_),relative_(std::move(relative)),constrain_(std::move(constrain)),constraint_revision_(std::move(revision)) {}
  void reference_positions(uint32_t source,const std::vector<ir::Vec3> &positions);
  void reference_surface(uint32_t follower,const std::vector<ir::Vec3> &positions);
  const auto &stats() const {return stats_;}
};
}
