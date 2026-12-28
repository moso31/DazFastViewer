#pragma once
#include "runtime/formula.h"
#include "runtime/morph.h"
#include "runtime/skeleton.h"
#include "runtime/pose_edit.h"
#include "runtime/pose_preview.h"
#include "runtime/conform.h"
#include "runtime/abdomen.h"
#include "runtime/visibility.h"
#include <memory>

namespace dfv::runtime {
struct PayloadProgress {size_t pending=0;std::string error;};
// 仅测量形变后的基础控制网格；不包含渲染阶段细分、法线或置换造成的接缝。
struct GraftSeam {uint32_t follower=0,source=0;size_t pairs=0;double max_gap_m=0;};
class DeformationRuntime {
  const std::vector<Target> &targets_;
  const std::vector<Skin> &skins_;
  const std::vector<FormulaGraph> &graphs_;
  MorphRuntime morph_;
  SkinningRuntime skin_;
  ConformRuntime conform_;
  std::map<size_t,AbdomenCorrection> abdomens_;
  void post_skin(ir::Delta &delta,const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,const std::vector<bool> &required);
  CollisionRuntime collision_;
  std::unique_ptr<CollisionRuntime> garment_collision_;
  std::vector<bool> garment_collision_active_;
  struct PushCache {std::vector<ir::Vec3> input,output;bool initialized=false;};
  std::map<uint32_t,PushCache> push_before_,push_after_;
  std::vector<std::unique_ptr<FormulaRuntime>> formulas_;
  std::vector<std::vector<uint32_t>> baby_scale_formulas_,male_scale_formulas_;
  std::vector<Properties> previous_;
  std::vector<std::vector<JointPose>> previous_poses_;
  std::vector<std::vector<float>> effective_;
  std::vector<std::vector<JointPose>> effective_poses_;
  std::vector<std::vector<JointPose>> poses_before_rigidity_;
  std::vector<std::vector<float>> previous_followed_;
  bool formula_cache_current_=false;
  std::vector<bool> pending_local_formulas_;
  struct PreparedShape {
    std::vector<Properties> values;
    std::vector<std::vector<JointPose>> poses,resolved;
    std::vector<std::vector<float>> weights,followed;
    bool ready=false;
    bool matches(const std::vector<Properties> &v,const std::vector<std::vector<JointPose>> &p) const {return values==v&&poses==p;}
  };
  std::optional<PreparedShape> prepared_shape_;
  struct Attachment {size_t target,skin,joint;ir::Transform figure,inverse_bind;};
  std::vector<Attachment> attachments_;
  struct SurfaceAttachment {size_t target,source;ir::Transform frame;std::vector<ir::Vec3> reference;int skin=-1;};
  std::vector<SurfaceAttachment> surface_attachments_;
  struct Graft {uint32_t follower,source;ir::Transform relative;bool initialized=false;};
  std::vector<Graft> grafts_;
  struct GenitaliaBinding {size_t host;GenitaliaJoints joints;};
  std::map<size_t,GenitaliaBinding> genitalia_;
  struct GraftMask {uint32_t follower,source;bool switchable;};
  std::vector<GraftMask> graft_masks_;
  std::vector<std::set<uint32_t>> mask_bases_;
  std::map<uint32_t,bool> graft_visibility_;
  ir::Scene &scene_;
  std::vector<std::shared_ptr<const OffsetBuffer>> payload_leases_;
  bool evaluated_=false;
  bool collision_enabled_=true;
  GeometryDependencies geometry_dependencies_;
  std::vector<bool> required_instances_;
  std::vector<AttachmentPreview> preview_candidates_;
  bool defer_attachments_=false,attachment_changed_=false;
  std::vector<bool> foreground_required() const;
  ir::Delta collide(ir::Delta delta);
  ir::Delta push(ir::Delta delta,bool post_smooth);
  void update_garment_collision(const std::vector<Properties> &values);
  void cross_fit_collision_reference(CollisionRuntime &collision);
  bool same_shape(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses) const;
  bool same_body_inputs(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses) const;
  ir::Delta follow_surfaces(ir::Delta delta,const std::vector<std::vector<JointPose>> &resolved);
  ir::Delta weld_grafts(ir::Delta delta);
  void bind_graft_masks();
  ir::Delta activate_grafts(const std::vector<Properties> &values,ir::Delta delta);
  void feed(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,std::vector<std::vector<float>> &weights,std::vector<std::vector<JointPose>> &resolved,std::vector<std::vector<float>> *followed=nullptr,bool allow_local=false);
public:
  DeformationRuntime(ir::Scene &scene,const std::vector<Target> &targets,const std::vector<Skin> &skins,const std::vector<FormulaGraph> &graphs,const DeformationRuntime *reuse=nullptr,ConformPreparation preparation=ConformPreparation::full);
  // 调用方同时复制当前 Scene；共享不可变资产，独立复制所有可变求值缓存。
  DeformationRuntime(const DeformationRuntime &source,ir::Scene &scene);
  ir::Delta evaluate(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,bool abdomen_compression=true);
  // One-way preview policy. A separate runtime supplies the fully corrected result;
  // its collision caches must never be fed our uncorrected preview geometry.
  void defer_collision() {collision_enabled_=false;}
  const auto &attachment_previews() const {return preview_candidates_;}
  void defer_attachments() {defer_attachments_=true;}
  bool needs_refinement(const ir::Delta &delta) const;
  PayloadProgress prepare(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,bool retry=false);
  // Reuse shape caches when only Group reference frames changed. False requires a
  // new bind because a Fit To source and follower no longer share their rest frame.
  bool reframe(const std::vector<ir::Transform> &frames);
  // 仅求公式与骨架，供 IK 提交校准；不载入差值、不蒙皮、不执行碰撞。
  std::vector<std::vector<JointPose>> resolve_poses(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses);
  // 单独复制角色的 ERC 求值缓存，可在后台使用。调用方持有源文档的骨架与公式图。
  JointPoseResolver actor_pose_resolver(size_t target) const;
  const auto &morph_stats() const {return morph_.stats();}
  const auto &skin_stats() const {return skin_.stats();}
  FormulaStats formula_stats() const;
  const auto &conform_stats() const {return conform_.stats();}
  CollisionStats collision_stats() const {auto s=collision_.stats();if(garment_collision_){const auto &g=garment_collision_->stats();s.evaluations+=g.evaluations;s.corrected_vertices+=g.corrected_vertices;s.cache_hits+=g.cache_hits;}return s;}
  const auto &conform_links() const {return conform_.links();}
  const auto &effective() const {return effective_;}
  const auto &effective_poses() const {return effective_poses_;}
  const auto &input_poses() const {return previous_poses_;}
  const auto &skin_source(size_t skin) const {return skin_.source(skin);}
  // 只更新拖动涉及的控制网格，不修改正式求值、碰撞或蒙皮缓存。
  PosePreview preview_pose(size_t host,const std::vector<JointPose> &solved,
    std::span<const uint32_t> controls,std::span<const ir::Vec3> points) const;
  std::vector<GraftSeam> graft_seams() const;
  const auto &formula_values(size_t target) const {return formulas_.at(target)->values();}
};
// Alias 与原参数共享编辑值；渲染后的 ERC 结果另行显示，不写回用户输入。
void set_parameter(const Target &target,Properties &values,size_t index,float value);
void sync_aliases(const Target &target,Properties &values);
}
