#pragma once
#include "editor/document.h"
#include "editor/physics_service.h"
#include "runtime/ragdoll.h"
#include "editor/selection.h"
#include "runtime/powerpose.h"
#include "editor/gizmo.h"
#include "editor/ragdoll_markers.h"
#include "cycles/adapter.h"
#include "viewport/window.h"
#include "viewport/quality.h"
#include "bench/telemetry.h"
#include "city/runtime.h"
#include "crowd/render.h"
#include "water/document.h"
#include "liquid/document.h"
#include <deque>
#include <memory>
#include <thread>
#include <future>
#include <condition_variable>
#include <atomic>

namespace dfv::editor {
enum class CaptureLayer {scene_thumbnail,shutdown_thumbnail,ragdoll_pins,crowd_preview,viewport_stats,skin_priority};
struct ViewportCapture {int width=0,height=0;std::vector<unsigned char> rgba;std::array<float,6> view{};float roll=0;int skin_pass=0;};
// 采样参数和可重建的视口画质；诊断可覆盖，降噪始终关闭。
struct SamplingSettings : RenderQuality {
  double view_cache_mb=runtime::default_view_cache_mb;
  skin::LodSettings skin_lod;
  int samples=4096,min_bounces=0,transparent_min_bounces=0;
  float adaptive_threshold=.01f;
  bool blue_noise=true;
  bool interaction_probe=false;
  bool navigation_probe=false;
  bool navigation_benchmark=false;
  bool rebuild_probe=false;
  double update_interval_seconds=.125;
  bool prune_hidden=true;
  bool quality_override=false;
};
// 仅供 --render-profile 的受控消融实验，始终从原场景恢复后应用。
struct RenderProbe {
  uint64_t serial=0;
  bool disable_sss=false,disable_bump=false;
  bool freeze_water_lod=false,matte_water=false;
  int transparent_bounces=32;
  std::vector<std::string> hidden;
};
struct RenderStatus {
  size_t navigation_triangles=0;
  bool navigation_visible=false,navigation_anchored=false;
  std::vector<Frame> navigation_frames;
  bool ragdoll_render_paused=false,ragdoll_clay=false;
  uint64_t ragdoll_holds=0,ragdoll_clay_revision=0,ragdoll_refined_revision=0;
  uint64_t clay_presentations=0;
  uint64_t gizmo_clay_presentations=0,gizmo_material_presentations=0;
  uint64_t pose_material_presentations=0,pose_fallback_presentations=0,pose_micro=0,pose_detail_waits=0;
  uint64_t pose_color_pixels=0,pose_changed_pixels=0;
  size_t gizmo_micro=0;
  uint64_t transform_revision=0;
  size_t transform_triangles=0,transform_micro=0;
  city::Stats city;
  crowd::Report crowds;
  runtime::CacheUsage crowd_cache;
  bool crowds_pending=false;
  bool skin_pending=false;
  uint64_t crowd_preview_epoch=0;
  bool physics_busy=false,physics_committing=false,physics_prepared=false;
  uint64_t physics_applied=0;
  runtime::PhysicsStats physics;
  std::string physics_error;
  bool graphics_recovering=false,graphics_blocked=false;
  unsigned graphics_attempts=0;
  uint64_t graphics_recoveries=0;
  SamplingSettings sampling;
  uint64_t probe_serial=0;
  size_t gpu_device_bytes=0,gpu_host_bytes=0;
  size_t frame_device_bytes=0,history_device_bytes=0;
  uint64_t memory_epoch=0;
  double skin_build_ms=0,skin_commit_ms=0;
  bool statistics_visible=false;
  int gpu_utilization=-1;
  size_t card_used_bytes=0,card_total_bytes=0;
  bool pose_gizmo=false,gizmo_available=false;
  int pose_light=-1;
  GizmoShape gizmo_shape;
  runtime::PosePointer gizmo_pointer;
  ir::Transform gizmo_light_transform;
  uint64_t pose_commit=0,pose_revision=0,pose_generation=0,pose_previews=0;
  int pose_skin=-1,pose_joint=-1;
  bool pose_dragging=false,pose_restoring=false;
  bool pose_powerpose=false,pose_figure=false;
  int pose_target=-1;
  std::string pose_group;
  runtime::TransformValues pose_transform;
  double pose_solve_ms=0,pose_error=0,pose_latency_ms=0,pose_angle_error=0;
  double pose_restore_max_error=0; // 仅 interaction_probe 的逐顶点恢复诊断。
  std::vector<runtime::JointPose> pose_input;
  std::vector<std::vector<runtime::JointPose>> effective_poses;
  std::vector<std::vector<runtime::JointPose>> input_poses;
  std::vector<ir::Transform> skin_world;
  std::vector<ir::Transform> target_world;
  int weight_target=-1;
  uint64_t weight_generation=0;
  std::shared_ptr<const std::vector<ir::Vec3>> weight_positions;
  uint64_t generation=0,applied_revision=0,presented_revision=0,frames=0;
  uint64_t requested_epoch=0,presented_epoch=0;
  AdapterStats adapter;
  runtime::EvaluationStats evaluation;
  runtime::SkinStats skinning;
  runtime::FormulaStats formulas;
  runtime::ConformStats conform;
  runtime::CollisionStats collision;
  std::vector<std::vector<float>> effective;
  std::vector<runtime::JointPose> effective_roots;
  std::vector<ir::Bounds> bounds;
  // 数万份散布实例的两组包围盒只在场景改变时发布。界面和历史状态可同时读取旧版。
  struct InstanceBounds {
    std::vector<ir::Bounds> visible,geometry; // 水体和云的候选排序也需要隐藏实例的几何范围。
  };
  std::shared_ptr<const InstanceBounds> instance_bounds=std::make_shared<InstanceBounds>();
  std::map<std::string,ir::Transform> group_worlds;
  std::vector<ir::Bounds> head_bounds;
  std::vector<bool> visible;
  uint64_t clicks=0,focus_requests=0,ground_requests=0;
  ir::Vec3 micro_point;
  float micro_distance=0;
  ir::Bounds selection_bounds;
  int hit_person=-1;
  int hit_target=-1,hit_joint=-1,hovered=-1,hovered_joint=-1,width=0,height=0;
  size_t hovered_triangles=0;
  size_t material_hover_primitives=0;
  uint64_t selection_generation=0;
  int selected_target=-1,selected_joint=-1;
  std::vector<Selection> selections;
  bool hit_toggle=false,hover_toggle=false;
  CameraState camera;
  int pointer_x=-1,pointer_y=-1,hovered_detail_joint=-1;
  double max_displacement=0;
  int samples=0;
  bool preview=false;
  ViewportQuality quality;
  int render_width=0,render_height=0;
  uint64_t last_preview_frame=0; // 交互画面序号，光追小图与实时新机位共用，重复交换不计。
  double present_time=0;
  uint64_t sessions=0;
  std::vector<uint64_t> mesh_hashes;
  std::map<size_t,std::shared_ptr<const std::vector<ir::Vec3>>> hd_graft_surfaces;
  std::vector<runtime::GraftSeam> graft_seams;
  std::vector<std::array<float,12>> instance_transforms;
  std::string error;
  std::string edit_error;
  size_t pending_payloads=0;
  std::string resource_error;
};
class Renderer {
  std::filesystem::path output_;
  SamplingSettings sampling_;
  ViewportQuality quality_;
  RenderProbe probe_;
  Telemetry telemetry_;
  std::unique_ptr<Window> window_;
  std::mutex mutex_;
  std::condition_variable edit_wake_;
  struct CaptureRequest {uint64_t generation,revision,camera_epoch;CaptureLayer layer;std::promise<ViewportCapture> result;};
  std::unique_ptr<CaptureRequest> capture_;
  struct WaterRequest {uint64_t generation,revision;water::Water water;std::promise<water::Inputs> result;};
  std::unique_ptr<WaterRequest> water_request_;
  struct LiquidRequest {uint64_t generation,revision;liquid::System system;std::promise<liquid::Inputs> result;};
  std::deque<LiquidRequest> liquid_requests_;
  struct RagdollRequest {uint64_t generation,revision;size_t target;std::vector<uint32_t> obstacles;std::promise<runtime::RagdollInputs> result;};
  std::deque<RagdollRequest> ragdoll_requests_;
  std::map<std::string,std::shared_ptr<const ir::Mesh>> liquid_frames_;
  void capture_frame(uint64_t generation,uint64_t revision,const CameraState &camera,CaptureLayer layer=CaptureLayer::scene_thumbnail,int skin_pass=0);
  RenderQuality requested_render_quality_;
  skin::LodSettings requested_skin_lod_;
  std::atomic<double> requested_cache_mb_{runtime::default_view_cache_mb};
  std::atomic_bool show_statistics_{false};
  std::shared_ptr<runtime::ViewCachePool> view_cache_=std::make_shared<runtime::ViewCachePool>();
  runtime::PhysicsOptions physics_options_;
  std::shared_ptr<const Document> document_;
  Snapshot snapshot_;
  RenderStatus status_;
  std::jthread thread_;
  int requested_width_=0,requested_height_=0;
  uint64_t selection_generation_=0;
  uint64_t material_hover_generation_=0;
  std::vector<std::pair<size_t,size_t>> material_hover_;
  uint64_t retry_resources_=0;
  std::atomic<uint64_t> render_restarts_{0};
  std::atomic<uint64_t> ragdoll_hold_generation_{0};
  RagdollView ragdoll_view_;
  std::mutex marker_mutex_;
  std::shared_ptr<const RagdollMarkerFrame> displayed_markers_;
  void swap_viewport(std::shared_ptr<const RagdollMarkerFrame> markers={});
  bool edit_active_=false;
  std::vector<runtime::PosePin> pose_pins_;
  runtime::PowerPoseInput powerpose_input_;
  GizmoSettings gizmo_settings_;
  uint64_t interaction_revision_=0;
  std::atomic<uint64_t> benchmark_end_{0};
  double edit_preview_until_=0,resize_preview_until_=0,cloud_edit_until_=0;
  int selected_target_=-1,selected_joint_=-1;
  std::string selected_group_;
  std::vector<Selection> selections_;
  bool ik_allowed_=false;
  void run(std::stop_token stop);
public:
  Renderer(HWND host,int width,int height,const std::filesystem::path &output,SamplingSettings sampling={});
  ~Renderer();
  void stop();
  void set_document(std::shared_ptr<const Document> document,const Snapshot &snapshot,bool frame_scene=true);
  void resize(int width,int height);
  void quality(ViewportQuality value) {std::lock_guard lock(mutex_);value.percent=std::clamp(value.percent,50,100);value.sharpen=value.sharpen>=0?std::min(value.sharpen,max_viewport_sharpen):0.f;quality_=value;}
  void render_quality(RenderQuality value) {std::lock_guard lock(mutex_);requested_render_quality_=value;}
  void skin_lod(const skin::LodSettings &value){std::lock_guard lock(mutex_);requested_skin_lod_=value;}
  void cache_mb(double value){requested_cache_mb_=value;}
  void statistics(bool enabled){show_statistics_=enabled;}
  runtime::CacheSnapshot cache_snapshot(bool details=true){
    auto result=view_cache_->snapshot(details);
    std::lock_guard lock(mutex_);
    result.summary.device_bytes=status_.gpu_device_bytes;
    result.summary.mapped_bytes=status_.gpu_host_bytes;
    result.summary.history_vertices=status_.adapter.micro_history_vertices;
    result.summary.history_device_estimate=status_.adapter.micro_history_bytes;
    return result;
  }
  void physics_options(runtime::PhysicsOptions value) {runtime::validate_physics(value);std::lock_guard lock(mutex_);physics_options_=value;}
  void render_probe(RenderProbe value) {std::lock_guard lock(mutex_);probe_=std::move(value);}
  void pointer(int x,int y,bool click=false,bool toggle=false);
  void automated_pointer() {window_->automated_pointer=true;}
  void end_navigation_benchmark(){benchmark_end_=window_->mailbox.latest().epoch;}
  void select(uint64_t generation,int target,int joint=-1,std::vector<Selection> selections={},bool ik_allowed=false,const std::string &group={});
  void hover_materials(uint64_t generation,const std::vector<MaterialSurface> &surfaces){std::lock_guard lock(mutex_);material_hover_generation_=generation;material_hover_.clear();for(auto s:surfaces)material_hover_.emplace_back(s.instance,s.slot);}
  void camera_view(const std::array<float,6> &view,float roll=0);
  void fly_speed(float value){window_->fly_speed=value;}
  void edit(const Snapshot &snapshot);
  void interaction(bool active);
  void powerpose(runtime::PowerPoseInput input) {
    {std::lock_guard lock(mutex_);powerpose_input_=std::move(input);}
    edit_wake_.notify_one();
  }
  void gizmo(GizmoSettings settings) {std::lock_guard lock(mutex_);gizmo_settings_=settings;++window_->pose_selection;}
  void pose_pins(std::vector<runtime::PosePin> pins) {std::lock_guard lock(mutex_);pose_pins_=std::move(pins);++window_->pose_selection;}
  void retry_resources();
  void history_requests(std::function<void(bool)> callback) {window_->history_requested=std::move(callback);}
  void delete_requests(std::function<void()> callback) {window_->delete_requested=std::move(callback);}
  void save_requests(std::function<void()> callback) {window_->save_requested=std::move(callback);}
  void cancel_edit() {window_->cancel_edit();std::lock_guard lock(mutex_);powerpose_input_.cancelled=true;edit_active_=false;}
  void restart_render() {++render_restarts_;}
  void ragdoll_hold(uint64_t generation) {if(ragdoll_hold_generation_.exchange(generation)!=generation)edit_wake_.notify_one();}
  void ragdoll_view(RagdollView view) {
    std::lock_guard lock(mutex_);if(ragdoll_view_==view)return;
    ragdoll_view_=view;edit_wake_.notify_one();
  }
  std::shared_ptr<const RagdollMarkerFrame> displayed_markers() {std::lock_guard lock(marker_mutex_);return displayed_markers_;}
  void overlay_input(std::function<bool(HWND,UINT,WPARAM,LPARAM)> handler){window_->overlay_input=std::move(handler);}
#ifdef DFV_GL_RECOVERY_TEST
  void inject_graphics_failure(bool upload,GLContext::Fault fault) {(upload?window_->render_context:window_->present_context).inject(fault);}
#endif
  RenderStatus status();
  CameraState input_camera();
  std::future<ViewportCapture> capture(uint64_t generation,uint64_t revision,CaptureLayer layer=CaptureLayer::scene_thumbnail);
  void cancel_capture();
  std::future<water::Inputs> water_inputs(uint64_t generation,uint64_t revision,const water::Water &);
  std::future<liquid::Inputs> liquid_inputs(uint64_t generation,uint64_t revision,const liquid::System &);
  std::future<runtime::RagdollInputs> ragdoll_inputs(uint64_t generation,uint64_t revision,size_t target,std::vector<uint32_t> obstacles);
  void liquid_frame(uint64_t generation,const std::string &id,std::shared_ptr<const ir::Mesh> mesh);
  void orbit(float x,float y);
  void keyboard(int key,bool pressed);
  void frame(const ir::Bounds &bounds,float yaw=.3f,float pitch_offset=0);
  void focus(const ir::Bounds &bounds);
  void trace(const char *event,double duration_ms=0) {telemetry_.event(event,{},duration_ms);}
};
}
