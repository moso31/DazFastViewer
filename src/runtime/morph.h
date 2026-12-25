#pragma once
#include "runtime/hd_nipple_settings.h"
#include "skin/profile.h"
#include "render_ir/scene.h"
#include "runtime/morph_data.h"
#include "runtime/rigid_follow.h"
#include "runtime/growth.h"
#include "runtime/favorites.h"
#include "runtime/physics_settings.h"
#include "runtime/ragdoll_settings.h"
#include "runtime/garment_deformation.h"
#include "runtime/mesh_push.h"
#include "runtime/skeleton.h"
#include <set>
#include <map>

namespace dfv::runtime {
struct Morph {
  std::string id,label,group,source,unsupported;
  // 参数目录包含控制器和子节点别名；发现能力与求值能力分开记录。
  std::string kind="sparse",owner,channel_id,alias_target,channel_name;
  std::string value_type="float",intrinsic_error;
  std::string limitation;
  bool evaluable=false,locked=false;
  bool scene_channel=false;
  int alias_morph=-1;
  size_t formula_count=0,missing_dependencies=0;
  // 部分商业资源用 -1 表示没有声明目标总数，不能转换成 size_t。
  int64_t source_vertex_count=0;
  size_t source_offset_count=0,repaired_references=0;
  std::string geometry_validation;
  float minimum=0,maximum=1,initial=0,step=.1f;
  bool clamped=false,visible=true,auto_follow=false;
  int foot_profile_scope=-1;
  std::vector<SparseOffset> offsets;
  std::shared_ptr<MorphPayload> payload;
  // Clone 的静止姿势模板与形体差值共同定义参考，不是用户当前姿势。
  std::map<std::string,JointPose> clone_pose;
  size_t offset_count() const {return payload?payload->count:offsets.size();}
  bool has_offsets() const {return foot_profile_scope>=0||offset_count()!=0;}
  OffsetView data() const {return payload?OffsetView(payload->ensure()):OffsetView(offsets);}
};
struct FootShapeProfiles;
struct Target {
  std::string id,label,parent;
  // Keep the authored node switch separate from inherited render visibility.
  std::optional<bool> initial_visible;
  bool initial_selectable=true;
  bool ancestors_visible=true; // Fixed visibility of non-editable bone ancestors.
  bool character=false;
  bool static_prop=false;
  // 待固定副本所属的根对象；为空表示未处于 Prop 姿势调整阶段。
  std::string prop_draft;
  // DUF 节点收藏：空键为对象本身，其他键为骨骼资产 ID；空集合也代表已保存的列表。
  std::string favorite_scope;
  std::map<std::string,std::set<std::string>> favorites;
  ObjectExtension native_extension;
  std::set<std::string> native_extension_channels;
  uint32_t instance=0;
  std::vector<Morph> morphs;
  std::shared_ptr<const FootShapeProfiles> foot_profiles;
  // 旧版曾串入本对象、实际绑定其他实例的纯几何 Morph；只兼容存档中的零值。
  std::set<std::string> excluded_scene_morphs;
  std::string conform_target;
  std::string preferred_base,auto_fit_base,content_type;
  ir::MeshSmoothing smoothing;
  std::vector<std::string> ancestors;
  ir::Transform edit_frame,translation_frame;
  ir::Vec3 base_rotation_degrees{};
  std::string rotation_order="XYZ";
  bool has_edit_frame=false;
  RigidFollow rigid_follow;
  bool attachment_bind_rest=false;
  std::vector<MeshPush> push_modifiers;
  bool dynamic_cloth=false;
};
struct TransformValues {
  ir::Vec3 translation_cm{},rotation_degrees{},scale{1,1,1};
  double general_scale=1;
  bool operator==(const TransformValues &) const = default;
};
struct GrowthMorphInput {
  float base=0,applied=0;
  bool operator==(const GrowthMorphInput &) const = default;
};
struct Properties {
  skin::Profile micro_skin;
  PhysicsObjectSettings physics;
  std::optional<FavoriteState> favorites;
  ObjectExtension extension;
  // 以配方中的局部 Morph 标签记住角色底形，往返编辑、复制和重开时都从同一底形求值。
  std::map<std::string,GrowthMorphInput> growth_morph_inputs;
  std::vector<float> morphs;TransformValues transform;bool visible=true,selectable=true;std::set<std::string> unlimited_morphs;
  double ground_alignment_ratio=0; // 每个对象独立的操作设置，修改比例本身不触发几何求值。
  double ground_alignment_offset_cm=0;
  bool ground_alignment_body_only=false;
  bool graft_enabled=true;
  bool local_shadow=false;
  float forefoot_uniformity=0;
  int follow_smoothing_iterations=96;
  int torso_correction_iterations=192;
  std::set<std::string> disabled_deformation_regions;
  RagdollSettings ragdoll;
  HdNippleSettings hd_nipples;
  HdGraftShape hd_graft_shape;
  bool operator==(const Properties &) const = default;
};
void validate_transform(const TransformValues &value);
ir::Transform make_transform(const TransformValues &value,const std::string &rotation_order="XYZ");
ir::Transform parameter_transform(const TransformValues &value,const Target &target,const ir::Transform &loaded_transform);
struct EvaluationStats {uint64_t morph_evaluations=0,offsets_visited=0,transform_evaluations=0;};
// 单工作线程拥有；Qt 只发送属性快照，不访问求值中的网格。
class MorphRuntime {
  ir::Scene &scene_;
  const std::vector<Target> &targets_;
  std::vector<Properties> values_;
  std::vector<std::vector<ir::Vec3>> bases_;
  std::map<size_t,std::vector<ir::Transform>> preposes_;
  std::vector<std::vector<ir::Vec3>> follow_offsets_;
  std::vector<std::unique_ptr<GarmentDeformation>> garment_deformation_;
  std::vector<std::vector<float>> followed_weights_;
  std::vector<std::vector<ir::Vec3>> garment_references_;
  std::vector<uint64_t> follow_revisions_;
  std::vector<ir::Transform> transforms_;
  std::vector<ir::Transform> attachments_;
  std::vector<ir::Transform> reference_frames_,attachment_frames_;
  std::vector<int> parents_;
  std::vector<std::vector<size_t>> visibility_children_;
  std::vector<std::set<size_t>> active_;
  std::vector<std::map<size_t,std::shared_ptr<const OffsetBuffer>>> foot_profile_offsets_;
  std::set<size_t> dirty_meshes_,dirty_transforms_;
  EvaluationStats stats_;
  ir::Transform local_transform(size_t target,const ir::Transform &frame={}) const;
  void dirty_transform(size_t target);
public:
  MorphRuntime(ir::Scene &scene,const std::vector<Target> &targets);
  MorphRuntime(const MorphRuntime &source,ir::Scene &scene);
  bool set_morph(size_t target,size_t morph,float value,bool enforce_limits=true);
  OffsetView morph_offsets(size_t target,size_t index);
  bool set_transform(size_t target,const TransformValues &value);
  void set_visible(size_t target,bool visible);
  void set_graft_enabled(size_t target,bool enabled);
  void bind_parent(size_t target,size_t parent);
  void set_attachment(size_t target,const ir::Transform &delta);
  void set_reference_frames(const std::vector<ir::Transform> &frames,const std::vector<ir::Transform> &attachment_frames);
  bool set_follow_offsets(size_t target,const std::vector<ir::Vec3> &offsets);
  bool set_hd_graft_shape(size_t target,const HdGraftShape &shape);
  void prepose(size_t target,const std::vector<ir::Transform> &transforms);
  void set_deformation_regions(size_t target,const std::set<std::string> &disabled,const std::vector<float> &followed);
  void set_forefoot_uniformity(size_t target,float strength);
  void constrain_follow_offsets(size_t target,std::vector<ir::Vec3> &offsets);
  void constrain_skinned(size_t target,std::vector<ir::Vec3> &positions) const;
  void constrain_collision(size_t target,const std::vector<ir::Vec3> &input,std::vector<ir::Vec3> &positions) const;
  uint64_t follow_revision(size_t target) const {return follow_revisions_.at(target);}
  uint64_t garment_revision(size_t target) const {return values_.at(target).disabled_deformation_regions.empty()&&values_.at(target).forefoot_uniformity==0?0:follow_revision(target);}
  const auto &base_positions(size_t target) const {return bases_.at(target);}
  ir::Delta evaluate(const std::vector<bool> &required={});
  // 先消去共同祖先，再求相对矩阵；共同刚性移动不会制造浮点差异。
  ir::Transform relative_transform(uint32_t source,uint32_t follower) const;
  const auto &values() const {return values_;}
  const auto &stats() const {return stats_;}
};
}
