#pragma once
#include "render_ir/scene.h"
#include "runtime/subdivision.h"
#include "runtime/graft_surface.h"
#include "runtime/view_cache.h"
#include "viewport/render_quality.h"
#include "skin/profile.h"
#include "skin/lod.h"
#include <cstddef>
#include <future>
#include <vector>
#include <map>

namespace ccl {class Scene;class Shader;class Mesh;class Hair;class Object;class Light;class BackgroundLight;}
namespace dfv {
namespace editor::navigation {class RayViewport;}
struct AdapterStats {size_t meshes=0,instances=0,materials=0,textures=0,unique_triangles=0,triangles=0,camera_updates=0,material_updates=0,geometry_updates=0,instance_updates=0,curves=0,topology_updates=0,scene_updates=0,origin_updates=0;
  size_t micro_triangles=0,micro_hairs=0,micro_cuticles=0,micro_ridge_bytes=0;
  size_t micro_current_triangles=0,micro_progress_points=0;
  double micro_range_min=0,micro_range_max=0;
  bool micro_budget_limited=false;
  int micro_pass=0;
  double micro_setup_ms=0,micro_split_ms=0,micro_sample_ms=0,micro_finish_ms=0,micro_mesh_ms=0;
  int micro_retries=0;
  runtime::CacheUsage skin_cache;
  size_t micro_reused=0,micro_history_vertices=0,micro_history_bytes=0;
};
class CyclesAdapter {
  friend class editor::navigation::RayViewport;
  ccl::Scene &scene_;
  std::vector<ccl::Shader *> shaders_;
  std::vector<uint8_t> skin_materials_;
  std::vector<ir::Texture> textures_;
  std::vector<float> bump_distances_;
  std::vector<float> emission_strengths_;
  std::vector<std::vector<ccl::Mesh *>> meshes_;
  struct HairBinding {ccl::Hair *hair;std::vector<uint32_t> vertices;};
  std::vector<std::vector<HairBinding>> hairs_;
  std::vector<size_t> vertex_counts_;
  std::vector<runtime::Subdivision> subdivisions_;
  struct GraftBinding {int group=-1;size_t part=0;};
  std::vector<runtime::GraftSurface> grafts_;
  std::vector<GraftBinding> graft_bindings_;
  struct GraftRender {
    std::string id,geometry_key;
    size_t group=0;
    std::vector<int> parts;
    std::vector<ccl::Shader *> shaders;
    std::vector<bool> visible;
    ccl::Mesh *mesh=nullptr;
    ccl::Object *object=nullptr;
  };
  std::vector<GraftRender> graft_renders_;
  std::map<std::string,std::vector<ir::Vec3>> skin_reference_;
  skin::Profiles skin_profiles_;
  skin::LodSettings skin_lod_;
  struct SkinView {
    ccl::Object *object,*holder;
    ccl::Mesh *base,*detail;
    ir::Transform placement,generated_placement;
    ir::Vec3 anchor;
    float reuse_mm,preview_mm;
    size_t history_vertices=0,history_faces=0,history_float2=0;
  };
  std::vector<SkinView> skin_views_;
  bool all_skin_views_=false;
  std::optional<ir::Camera> skin_camera_;
  struct SkinBatch;
  runtime::ViewCache<SkinBatch> skin_cache_;
  struct SkinWork;
  std::shared_ptr<SkinWork> skin_work_;
  std::future<void> skin_release_;
  struct SkinBase;
  std::shared_ptr<SkinBase> skin_base_;
  bool deferred_skin_=false,priority_skin_=false,skin_dirty_=false;
  ccl::Shader *vellus_shader_=nullptr;
  ccl::Shader *filament_shader_=nullptr;
  bool clear_skin(bool invalidate=true);
  void invalidate_skin_cache(const char *reason="几何、材质或可见性变化");
  bool within_skin_view(const ir::Camera &camera,bool preview)const;
  void update_skin(bool camera_only=false,bool moved=false);
  bool final_render_=false;
  bool prune_hidden_=false;
  RenderQuality render_quality_;
  std::vector<std::vector<ccl::Object *>> objects_;
  std::vector<ccl::Object *> light_objects_;
  std::vector<ccl::Light *> lights_;
  ccl::BackgroundLight *background_light_=nullptr;
  AdapterStats stats_;
  ir::RenderOptions options_;
  ir::Vec3 environment_;
  // Render near the camera; retain authored world coordinates in source_.
  ir::Vec3 render_origin_;
  bool camera_navigation_=false;
  bool set_render_origin(const ir::Camera &camera);
  void rebase(const ir::Camera &camera,float navigation_radius=0);
  std::vector<ir::Vec3> light_power_;
  void environment(const ir::RenderOptions &options);
  void update_headlamp();
  bool loaded_=false;
  struct VolumeSettings {bool ray_marching;int steps,bounces;};
  std::optional<VolumeSettings> volume_settings_;
  void cloud_quality(const ir::Scene &);
  ir::Scene source_;
  std::vector<ir::Material> canonical_materials_;
  std::vector<ccl::Shader *> retired_shaders_;
  std::vector<int> texture_map_;
  void material(ccl::Shader &shader,const ir::Material &value,float texel_distance=0,float emission_strength=0,uint8_t skin_flags=0);
public:
  explicit CyclesAdapter(ccl::Scene &scene,bool final_render=false,bool prune_hidden=false,RenderQuality quality={}):scene_(scene),final_render_(final_render),prune_hidden_(prune_hidden),render_quality_(quality) {}
  void load(const ir::Scene &scene);
  void skin_reference(const ir::Scene &rest,skin::Profiles profiles);
  // 编辑器只在镜头停稳后启动后台求值。只有提交需要持有 Cycles 场景锁。
  void defer_skin(bool previews=false){deferred_skin_=true;priority_skin_=previews;}
  bool skin_preview_ready() const;
  bool nearby_skin(const ir::Camera *pending=nullptr)const;
  void skin_cache_pool(const std::shared_ptr<runtime::ViewCachePool> &pool){skin_cache_.bind(pool,"皮肤",false);}
  bool cached_skin_ready()const;
  void skin_cache_limit(size_t value);
  void skin_lod(const skin::LodSettings &value);
  bool skin_options(skin::Profiles profiles,const ir::Scene &rest);
  bool skin_enabled()const{return !skin_profiles_.empty();}
  // 导航只借用不可变细分模板和已求值的焊接曲面，不访问正在同步的 Cycles 节点。
  const runtime::Subdivision &subdivision(size_t mesh)const{return subdivisions_.at(mesh);}
  const runtime::GraftSurface *graft_surface(size_t instance,size_t &part)const{
    const auto &binding=graft_bindings_.at(instance);
    if(binding.group<0)return nullptr;
    part=binding.part;return &grafts_.at(binding.group);
  }
  void cancel_skin();
  bool skin_pending() const {return skin_dirty_||bool(skin_work_);}
  bool prepare_skin(const ir::Camera *pending=nullptr);
  bool commit_skin();
  // 稳定 ID 匹配资源，保留未变化的节点、纹理与设备状态；调用者持有 Scene 锁。
  bool synchronize(const ir::Scene &scene);
  // 只替换水面和人群的动态网格，保留其余场景的几何与材质缓存。
  bool update_dynamic_meshes(const ir::Scene &,const std::vector<uint32_t> &indices);
  // 调用者持有 Cycles Scene 锁；只同步 Delta 中声明的对象。
  void apply(const ir::Delta &delta,bool navigating=false,float navigation_distance=0);
  const AdapterStats &stats() const {return stats_;}
  // 在场景锁内、设备完成当前视图同步之后读取。只计算随当前网格上传的历史部分。
  size_t skin_history_device_bytes() const;
};
}
