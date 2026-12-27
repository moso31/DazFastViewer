#pragma once
#include "runtime/skeleton.h"
#include "bench/camera.h"
#include <limits>
#include <span>

namespace dfv::runtime {
struct Target;
struct PickHit {int instance=-1,triangle=-1;float distance=std::numeric_limits<float>::max();};
struct PickingStats {uint64_t mesh_builds=0,instance_updates=0;};
class PickingScene {
  struct Face {ir::Vec3 a,b,c;int instance,triangle;};
  struct Branch {ir::Bounds bounds;int begin=0,end=0,left=-1,right=-1;};
  struct MeshTree {std::vector<Face> faces;std::vector<Branch> branches;size_t source_faces=0;};
  struct Instance {uint32_t mesh=0;std::array<double,9> inverse{};ir::Vec3 translation;ir::Bounds bounds;bool visible=false,pickable=true;};
  std::vector<MeshTree> meshes_;
  std::vector<Instance> instances_;
  std::vector<uint8_t> used_meshes_;
  PickingStats stats_;
  int build(MeshTree &mesh,int begin,int end);
  void mesh(const ir::Scene &scene,uint32_t index);
  void refit(const ir::Scene &scene,uint32_t index);
  void instance(const ir::Scene &scene,uint32_t index);
public:
  void update(const ir::Scene &scene,const std::vector<uint8_t> &pickable={});
  void set_pickable(const ir::Scene &scene,const std::vector<uint8_t> &pickable);
  void apply(const ir::Scene &scene,const ir::Delta &delta);
  void prepare_delta(const ir::Scene &scene,const ir::Delta &delta,const std::vector<uint8_t> &pickable);
  void swap_delta(PickingScene &prepared,const ir::Scene &scene,const ir::Delta &delta);
  const auto &stats() const {return stats_;}
  PickHit ray(ir::Vec3 origin,ir::Vec3 direction) const;
  PickHit screen(const CameraState &camera,int x,int y,int width,int height,ir::Vec3 *point=nullptr) const;
};
int hit_joint(const ir::Mesh &mesh,int triangle,const Skin &skin);
// 选择键保留 -1 给整个对象。局部面组没有独立实例，也不占用骨骼编号。
inline constexpr int left_areola=-2,right_areola=-3;
inline bool local_surface(int key){return key==left_areola||key==right_areola;}
struct JointRegions {
  std::vector<int> detail,body,parents;
  int head=-1;
  std::vector<int8_t> surfaces;
  int surface(int triangle)const{return size_t(triangle)<surfaces.size()?int(surfaces[triangle]):-1;}
  bool within(int joint,int ancestor) const;
  bool within_head(int joint) const;
};
JointRegions joint_regions(const ir::Mesh &mesh,const Skin &skin);
void local_surfaces(JointRegions &regions,const ir::Mesh &rest);
ir::Bounds joint_region_bounds(const ir::Mesh &mesh,const ir::Transform &world,const JointRegions &regions,int joint,const Skin *skin=nullptr);
std::vector<uint8_t> viewport_pick_mask(const ir::Scene &scene,const std::vector<Target> &targets);
// 场景树中实例使用独立选择键，不进入需要独立网格的 Morph 目录。
inline int instance_selection(uint32_t instance) {return -5-int(instance);}
struct InstanceGroups {
  std::vector<uint32_t> roots;
  std::vector<std::vector<uint32_t>> members;
  explicit InstanceGroups(const ir::Scene &scene);
  ir::Bounds bounds(const ir::Scene &scene,uint32_t instance) const;
};
struct HoverRegion {int instance=-1,joint=-1;};
HoverRegion hover_region(const PickHit &hit,int selected_instance,int selected_joint,const std::vector<JointRegions> &regions);
HoverRegion selection_region(const PickHit &hit,HoverRegion active,std::span<const HoverRegion> selections,const std::vector<JointRegions> &regions,bool toggle);
bool parameter_on_node(const std::string &owner,const std::string &group,const std::string &node);
}
