#include "editor/renderer.h"
#include "editor/geograft_materials.h"
#include "editor/group_transforms.h"
#include "editor/node_properties.h"
#include "water/document.h"
#include "water/lod_worker.h"
#include "crowd/lod_worker.h"
#include "cloud/document.h"
#include "editor/pose_drag.h"
#include "editor/powerpose_drag.h"
#include "editor/render_edit_queue.h"
#include "editor/deformation_refiner.h"
#include "editor/physics_present.h"
#include "editor/ragdoll_marker_draw.h"
#include "viewport/display.h"
#include "viewport/overlay.h"
#include "runtime/picking.h"
#include "skin/micro_surface.h"
#include "editor/navigation.h"
#include "bench/fixtures.h"
#include "device/device.h"
#include "scene/scene.h"
#include "scene/integrator.h"
#include "scene/pass.h"
#include "session/session.h"
#include "diagnostics/load_profile.h"
#include "diagnostics/event_profile.h"
#include <epoxy/wgl.h>
#include <cuew.h>
#include <fstream>
#include <bit>
#include "editor/viewport_stats.h"

namespace dfv::editor {
Renderer::Renderer(HWND host,int width,int height,const std::filesystem::path &output,SamplingSettings sampling):output_(output),sampling_(sampling),telemetry_(output,true) {
  requested_render_quality_=sampling;
  requested_skin_lod_=sampling.skin_lod;
  requested_cache_mb_=sampling.view_cache_mb;
  window_=std::make_unique<Window>(width,height,false,&telemetry_,0,host);
  window_->input_changed=[this]{edit_wake_.notify_one();};
  window_->micro_focus=[this]{
    std::lock_guard lock(mutex_);
    if(status_.micro_distance<=0||status_.camera.epoch!=window_->camera.epoch||
       status_.pointer_x!=window_->pointer_x||status_.pointer_y!=window_->pointer_y)return;
    const auto &p=status_.micro_point;
    window_->camera.level();window_->camera.target={p.x,p.y,p.z};window_->camera.distance=status_.micro_distance;window_->publish();
  };
  thread_=std::jthread([this](std::stop_token stop) {run(stop);});
}
Renderer::~Renderer() {stop();}
void Renderer::stop() {
  window_->input_changed={};window_->overlay_input={};
  thread_.request_stop();edit_wake_.notify_one();if(thread_.joinable())thread_.join();
}
void Renderer::swap_viewport(std::shared_ptr<const RagdollMarkerFrame> markers){
  // 按下和释放都读取已经交换到前台的命中区域，即使相机刚刚收到另一批鼠标输入。
  std::lock_guard lock(marker_mutex_);window_->swap();displayed_markers_=std::move(markers);
}
void Renderer::set_document(std::shared_ptr<const Document> document,const Snapshot &snapshot,bool frame_scene) {
  float ground_height;{std::lock_guard lock(mutex_);ground_height=physics_options_.ground_height;}
  if(frame_scene) {ir::Bounds bounds;for(const auto &target:document->catalog.targets) {const auto &i=document->loaded.scene.instances[target.instance];if(!i.visible)continue;
      if(auto group=snapshot.crowds.find(i.id);group!=snapshot.crowds.end()){
        const auto box=crowd::bounds(group->second,i.transform,ground_height);bounds.add(box.minimum);bounds.add(box.maximum);
      }else for(auto p:document->loaded.scene.meshes[i.mesh].positions) bounds.add(i.transform.point(p));}
    if(!document->cities.empty()){const GroupFrames frames(*document,snapshot.group_transforms);for(const auto &c:document->cities){const auto transform=frames.delta(c->id)*ir::Transform::translate({float(c->config.origin_x),float(c->config.origin_y),float(c->config.origin_z)});for(const auto &cell:c->cells)for(int k=0;k<8;++k)bounds.add(transform.point({k&1?cell.bounds.maximum.x:cell.bounds.minimum.x,k&2?cell.bounds.maximum.y:cell.bounds.minimum.y,k&4?cell.bounds.maximum.z:cell.bounds.minimum.z}));}}frame(bounds);}
  std::lock_guard lock(mutex_);
  if(snapshot_.generation!=snapshot.generation){liquid_frames_.clear();liquid_requests_.clear();ragdoll_requests_.clear();}
  document_=std::move(document);snapshot_=snapshot;
  if(sampling_.rebuild_probe) telemetry_.event("document_submitted");
}
void Renderer::resize(int width,int height) {
  if(width<1||height<1) return;
  SetWindowPos(window_->hwnd,nullptr,0,0,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
  std::lock_guard lock(mutex_);requested_width_=width;requested_height_=height;resize_preview_until_=now()+.15;
}
void Renderer::pointer(int x,int y,bool click,bool toggle) {
  if(!window_->automated_pointer) {POINT point{x,y};ClientToScreen(window_->hwnd,&point);SetCursorPos(point.x,point.y);}
  PostMessageW(window_->hwnd,WM_MOUSEMOVE,toggle?MK_CONTROL:0,MAKELPARAM(x,y));
  if(click) PostMessageW(window_->hwnd,WM_LBUTTONUP,toggle?MK_CONTROL:0,MAKELPARAM(x,y));
}
void Renderer::frame(const ir::Bounds &bounds,float yaw,float pitch_offset) {
  if(bounds.empty) return;const auto c=bounds.center();
  window_->camera.target={c.x,c.y,c.z};window_->camera.distance=std::max(bounds.extent()*1.6f,.35f);window_->camera.yaw=yaw;
  window_->camera.pitch=(bounds.maximum.z-bounds.minimum.z<bounds.extent()*.5f?.7f:.08f)+pitch_offset;
  window_->camera.roll=0;window_->publish();
}
void Renderer::focus(const ir::Bounds &bounds) {
  window_->camera.level();
  if(bounds.empty){window_->publish();return;}
  const auto c=bounds.center();window_->camera.target={c.x,c.y,c.z};
  const auto dx=bounds.maximum.x-bounds.minimum.x,dy=bounds.maximum.y-bounds.minimum.y,dz=bounds.maximum.z-bounds.minimum.z;
  window_->camera.distance=std::max(.025f,.55f*std::sqrt(dx*dx+dy*dy+dz*dz)/std::sin(.4f));window_->publish();
}
void Renderer::edit(const Snapshot &snapshot) {std::lock_guard lock(mutex_);if(document_ && snapshot.generation==document_->generation) {if(snapshot.cloud_overrides!=snapshot_.cloud_overrides)cloud_edit_until_=now()+.18;snapshot_=snapshot;edit_preview_until_=now()+.15;Frame f;f.id=snapshot.revision;telemetry_.event("edit_input",f);edit_wake_.notify_one();}}
void Renderer::interaction(bool active) {std::lock_guard lock(mutex_);if(active&&!edit_active_) interaction_revision_=snapshot_.revision+1;edit_active_=active;}
void Renderer::retry_resources() {std::lock_guard lock(mutex_);++retry_resources_;}
void Renderer::select(uint64_t generation,int target,int joint,std::vector<Selection> selections,bool ik_allowed,const std::string &group) {std::lock_guard lock(mutex_);selected_group_=group;selection_generation_=generation;selected_target_=target;selected_joint_=joint;selections_=std::move(selections);ik_allowed_=ik_allowed;++window_->pose_selection;}
RenderStatus Renderer::status() {std::lock_guard lock(mutex_);return status_;}
CameraState Renderer::input_camera() {return window_->mailbox.latest();}
std::future<ViewportCapture> Renderer::capture(uint64_t generation,uint64_t revision,CaptureLayer layer){
  std::lock_guard lock(mutex_);
  capture_=std::make_unique<CaptureRequest>(CaptureRequest{generation,revision,window_->mailbox.latest().epoch,layer,{}});
  edit_wake_.notify_one();
  return capture_->result.get_future();
}
void Renderer::cancel_capture(){std::lock_guard lock(mutex_);capture_.reset();}
std::future<liquid::Inputs> Renderer::liquid_inputs(uint64_t generation,uint64_t revision,const liquid::System &system) {
  std::lock_guard lock(mutex_);
  if(!status_.error.empty()||!document_||snapshot_.generation!=generation){
    std::promise<liquid::Inputs> failed;failed.set_exception(std::make_exception_ptr(std::runtime_error(status_.error.empty()?"液体场景已切换":status_.error)));return failed.get_future();
  }
  liquid_requests_.push_back({generation,revision,system,{}});
  return liquid_requests_.back().result.get_future();
}
void Renderer::liquid_frame(uint64_t generation,const std::string &id,std::shared_ptr<const ir::Mesh> mesh) {
  std::lock_guard lock(mutex_);
  if(document_&&snapshot_.generation==generation&&document_->liquids.contains(id))liquid_frames_[id]=std::move(mesh);
}
std::future<runtime::RagdollInputs> Renderer::ragdoll_inputs(uint64_t generation,uint64_t revision,size_t target,std::vector<uint32_t> obstacles) {
  std::lock_guard lock(mutex_);
  RagdollRequest request{generation,revision,target,std::move(obstacles),{}};
  auto result=request.result.get_future();
  if(!document_||snapshot_.generation!=generation||!status_.error.empty())
    request.result.set_exception(std::make_exception_ptr(std::runtime_error(status_.error.empty()?"布娃娃场景已切换":status_.error)));
  else {ragdoll_requests_.push_back(std::move(request));edit_wake_.notify_one();}
  return result;
}
std::future<water::Inputs> Renderer::water_inputs(uint64_t generation,uint64_t revision,const water::Water &w){
  std::lock_guard lock(mutex_);water_request_=std::make_unique<WaterRequest>();water_request_->generation=generation;water_request_->revision=revision;water_request_->water=w;return water_request_->result.get_future();
}
void Renderer::capture_frame(uint64_t generation,uint64_t revision,const CameraState &camera,CaptureLayer layer,int skin_pass){
  std::unique_ptr<CaptureRequest> request;
  const bool automatic=layer==CaptureLayer::shutdown_thumbnail;
  {
    std::lock_guard lock(mutex_);
    if(!capture_||capture_->layer!=layer||capture_->generation!=generation||capture_->revision!=revision)return;
    // 关闭期间松键或丢失焦点仍可能发布最后一次相机输入。等这个机位的画面，和场景一起保存。
    if(automatic&&camera.epoch!=window_->mailbox.latest().epoch)return;
    request=std::move(capture_);
  }
  try{
    if(!automatic&&camera.epoch!=request->camera_epoch)throw std::runtime_error("保存期间视口发生变化，请重新保存");
    const int w=window_->width,h=window_->height,n=std::min(w,h);if(n<=0)throw std::runtime_error("视口尺寸无效");
    ViewportCapture result;result.skin_pass=skin_pass;
    const bool square=automatic||layer==CaptureLayer::scene_thumbnail;
    result.width=square?n:w;result.height=square?n:h;
    result.rgba.resize(size_t(result.width)*result.height*4);
    result.view={camera.target.x,camera.target.y,camera.target.z,camera.distance,camera.yaw,camera.pitch};
    result.roll=camera.roll;
    GLint alignment=4,buffer=GL_BACK;glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);glGetIntegerv(GL_READ_BUFFER,&buffer);glPixelStorei(GL_PACK_ALIGNMENT,1);glReadBuffer(GL_BACK);
    glReadPixels((w-result.width)/2,(h-result.height)/2,result.width,result.height,GL_RGBA,GL_UNSIGNED_BYTE,result.rgba.data());glPixelStorei(GL_PACK_ALIGNMENT,alignment);glReadBuffer(buffer);
    if(glGetError()!=GL_NO_ERROR)throw std::runtime_error("视口图像读取失败");request->result.set_value(std::move(result));
  }catch(...){request->result.set_exception(std::current_exception());}
}
void Renderer::camera_view(const std::array<float,6> &v,float roll) {window_->camera.target={v[0],v[1],v[2]};window_->camera.distance=v[3];window_->camera.yaw=v[4];window_->camera.pitch=v[5];window_->camera.roll=roll;window_->publish();}
void Renderer::keyboard(int key,bool pressed) {if(!window_->automated_pointer)SetFocus(window_->hwnd);PostMessageW(window_->hwnd,pressed?WM_KEYDOWN:WM_KEYUP,WPARAM(key),0);}
void Renderer::orbit(float x,float y) {window_->camera.orbit(x,y);window_->publish();}
void Renderer::run(std::stop_token stop) {
  using namespace ccl;
  std::unique_ptr<Session> session;Display *display=nullptr;
  std::unique_ptr<CyclesAdapter> adapter;
  nlohmann::json sampling_report;
  ViewportStats statistics;
  Navigation navigation;
  struct DeviceSample {uint64_t epoch=0;size_t device=0,host=0;};
  std::mutex sample_mutex;
  DeviceSample traced;
  std::string last_progress;
  RagdollMarkerProjection pin_projection;RagdollMarkerDraw pin_draw;
  HoverOverlay overlay;runtime::PickingScene picking;std::vector<runtime::JointRegions> regions;std::vector<uint8_t> pickable;bool geometry_dirty=true;uint64_t clicks=0,pick_revision=0;
  std::vector<std::vector<uint32_t>> head_indices;
  std::vector<bool> pick_selectable;std::map<std::string,NodeProperties> pick_nodes;
  auto refresh_pickable=[&](const Document &d,const Snapshot &s,const ir::Scene &scene,bool force){
    std::vector<bool> selectable;selectable.reserve(s.values.size());for(const auto &p:s.values)selectable.push_back(p.selectable);
    if(!force&&selectable==pick_selectable&&s.node_properties==pick_nodes)return false;
    auto next=scene_pick_mask(d,s,scene);const bool changed=next!=pickable;
    pickable=std::move(next);pick_selectable=std::move(selectable);pick_nodes=s.node_properties;return changed;
  };
  std::optional<runtime::InstanceGroups> instance_groups;
  PhysicsService physics_service;
  std::future<std::shared_ptr<PreparedPhysics>> physics_prepare;
  std::future<bool> physics_commit;
  std::vector<std::future<void>> physics_retired;
  std::shared_ptr<PreparedPhysics> physics_prepared,physics_installing;
  std::shared_ptr<PhysicsResult> physics_pending;
  std::atomic<uint64_t> physics_ticket{0};uint64_t physics_prepare_ticket=0,physics_commit_ticket=0;
  Snapshot physics_input;runtime::PhysicsOptions physics_options;std::shared_ptr<const Document> physics_document;
  double physics_last_commit=-1e30;uint64_t physics_last_render_frame=0;
  double physics_due=0;bool physics_requested=false;uint64_t physics_request_serial=0;
  bool physics_display_wait=false;uint64_t physics_display_camera=0,physics_display_ticket=0;
  auto retire_physics=[&](std::shared_ptr<PreparedPhysics> value){if(value)physics_retired.push_back(std::async(std::launch::async,[this,value=std::move(value)]()mutable{release_physics_present(std::move(value),*window_);}));};
  auto cleanup=[&] {
    pin_projection.clear();{std::lock_guard lock(marker_mutex_);displayed_markers_.reset();}
    physics_display_wait=false;
    ++physics_ticket;physics_service.cancel();physics_service.retire(std::move(physics_pending));
    if(physics_commit.valid())try{physics_commit.get();}catch(...){}
    if(physics_prepare.valid())try{retire_physics(physics_prepare.get());}catch(...){}
    retire_physics(std::move(physics_prepared));retire_physics(std::move(physics_installing));
    for(auto &f:physics_retired)try{f.get();}catch(...){}physics_retired.clear();physics_document.reset();physics_requested=false;
    if(session) {
      {diagnostics::Scope scope("cancel");session->cancel(true);}
      const auto &integrator=*session->scene->integrator;const auto &background=session->scene->dscene.data.background;
      sampling_report={{"denoise",integrator.get_use_denoise()},{"max_samples",sampling_.samples},{"adaptive_sampling",integrator.get_use_adaptive_sampling()},
        {"adaptive_threshold",integrator.get_adaptive_threshold()},{"min_bounces",integrator.get_min_bounce()},{"transparent_min_bounces",integrator.get_transparent_min_bounce()},
        {"sampling_pattern",sampling_.blue_noise?"blue_noise_first":"tabulated_sobol"},{"background_mis",background.use_mis},{"background_map_resolution",{background.map_res_x,background.map_res_y}}};
      try {
        GLContext::Binding binding(window_->present_context);navigation.release();pin_draw.release();overlay.release();if(display) display->release_present_resources();
      } catch(const std::exception &e) {
        telemetry_.graphics("cleanup_failure",e.what());
        // 无法访问的 GL 对象留给旧共享组销毁，CPU 侧不能沿用旧编号。
        navigation.release(false);overlay=HoverOverlay{};pin_draw=RagdollMarkerDraw{};
      }
      sampling_report["update_interval_seconds"]=sampling_.update_interval_seconds;sampling_report["prune_hidden"]=sampling_.prune_hidden;sampling_report["texture_limit"]=sampling_.texture_limit;
      sampling_report["subsurface"]=sampling_.subsurface;sampling_report["bump_and_normal"]=sampling_.bump_and_normal;
      sampling_report["transparent_bounces"]=integrator.get_transparent_max_bounce();
      sampling_report["device_allocated_bytes"]=session->stats.mem_used;sampling_report["device_peak_bytes"]=session->stats.mem_peak;
      const auto *gpu=static_cast<GPUDevice *>(session->device.get());
      sampling_report["host_mapped_bytes"]=gpu->dfv_host_bytes();sampling_report["cuda_device_allocated_bytes"]=gpu->dfv_device_bytes();
      adapter.reset();
      {diagnostics::Scope scope("session_destroy");session.reset();}display=nullptr;
      std::lock_guard lock(sample_mutex);traced={};
    }
  };
  RenderStatus state;
  bool graphics_pending=false,graphics_recovering=false,graphics_blocked=false;
  unsigned graphics_attempts=0;
  uint64_t graphics_recoveries=0,render_restart=0,failed_generation=0;
  double next_graphics_attempt=0,graphics_stable_since=0;
  auto publish_state=[&] {
    state.physics_committing=physics_commit.valid();
    state.physics_prepared=bool(physics_prepared);
    state.graphics_recovering=graphics_recovering;state.graphics_blocked=graphics_blocked;
    state.graphics_attempts=graphics_attempts;state.graphics_recoveries=graphics_recoveries;
    std::lock_guard lock(mutex_);status_=state;
  };
  double next_state_report=0,previous_swap=0;
  PoseDrag pose_drag;uint64_t pose_serial=0,pose_commits=0,pose_previews=0;bool pose_paused=false;
  std::vector<uint32_t> pose_probe_pixels;
  PowerPoseDrag powerpose_drag;uint64_t powerpose_serial=0,powerpose_selection=0;
  GizmoDrag gizmo_drag;uint64_t gizmo_serial=0,gizmo_consumed=0,gizmo_selection=UINT64_MAX,gizmo_revision=UINT64_MAX;int gizmo_light=-1;bool gizmo_valid=false;std::string gizmo_group;std::vector<uint32_t> gizmo_group_members;
  std::vector<std::vector<ir::Vec3>> powerpose_reference;
  struct {bool active=false,powerpose=false;uint64_t generation=0,revision=0;bool gizmo=false,material=false;} pose_recovery;
  uint64_t sessions=0;
  bool blank_presented=false;
  auto timing=[&](const char *name,double begin,uint64_t revision=0) {Frame f;f.epoch=state.requested_epoch;f.id=revision;telemetry_.event(name,f,(now()-begin)*1000);};
  try {
    const auto devices=Device::available_devices();
    DeviceInfo device;
    for(const auto &candidate:devices) if(candidate.type==DEVICE_OPTIX) {device=candidate;break;}
    if(device.type!=DEVICE_OPTIX) throw std::runtime_error("找不到 OptiX 设备；请使用受支持的 NVIDIA 显卡并更新驱动到 R590 或更高版本（OptiX 9.1 要求）。编辑器不会降低画质或回退 CPU。");
    {
      // Match the render GPU to the actual viewport, including systems with multiple NVIDIA GPUs.
      GLContext::Binding binding(window_->render_context);
      int count=0;unsigned matched=0;
      if(!cuDeviceGetCount||!cuGLGetDevices||cuDeviceGetCount(&count)!=CUDA_SUCCESS||count<1)
        throw std::runtime_error("无法查询 NVIDIA 显示设备，请检查显卡驱动");
      std::vector<CUdevice> display_devices(size_t(count),0);
      const auto result=cuGLGetDevices(&matched,display_devices.data(),unsigned(count),CU_GL_DEVICE_LIST_ALL);
      bool found=false;
      if(result==CUDA_SUCCESS) for(const auto &candidate:devices) if(candidate.type==DEVICE_OPTIX) {
        if(std::find(display_devices.begin(),display_devices.begin()+matched,candidate.num)!=display_devices.begin()+matched) {device=candidate;found=true;break;}
      }
      if(!found) throw std::runtime_error("视口没有使用可互操作的 NVIDIA 显卡。请在 Windows 设置 → 系统 → 屏幕 → 显示卡中，将 DazFastViewer.exe 设为高性能 NVIDIA GPU，然后重新启动程序。");
    }
    // 使用与视口互操作的实际 OptiX 卡。只查询设备容量，不在 UI 线程创建 CUDA 上下文。
    size_t vram=0;
    if(!cuDeviceTotalMem||cuDeviceTotalMem(&vram,device.num)!=CUDA_SUCCESS)vram=0;
    MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
    const size_t ram=GlobalMemoryStatusEx(&memory)?memory.ullTotalPhys:0;
    view_cache_->configure(device.description,vram,runtime::cache_bytes(requested_cache_mb_.load()),ram);
    std::shared_ptr<const Document> current,group_source,group_document;GroupTransforms applied_groups;std::optional<GroupFrames> group_frames;std::vector<ir::AreaLight> source_lights;
    // The runtime holds references into the document it was constructed with.
    std::shared_ptr<const Document> runtime_document,runtime_source;GroupTransforms document_groups;
    std::optional<GroupFrames> runtime_frames;
    std::unique_ptr<ir::Scene> render_scene_ptr;
    std::shared_ptr<const Document> pending_document;
    std::unique_ptr<ir::Scene> pending_scene;
    cloud::Runtime cloud_runtime,cloud_physics_runtime;
    water::Runtime water_runtime;
    std::map<std::string,std::shared_ptr<const ir::Mesh>> displayed_liquids;
    water::LodWorker water_lod;uint64_t water_ticket=0,water_revision=0;
    bool freeze_water_lod=false;
    // 滚轮间隙可能已启动精细计算，下一次输入的低模不应排在它后面。每种任务最多一份。
    crowd::Runtime crowd_runtime;crowd::LodWorker crowd_lod,crowd_motion;uint64_t crowd_camera_epoch=0;
    CameraState crowd_view,crowd_motion_view,applied_view,shown_view;double crowd_preview_time=0;
    std::vector<HoverOverlay::CrowdVertex> crowd_supplement;
    float crowd_ground=0;bool crowd_dirty=false;
    city::Runtime city_runtime;uint64_t city_camera_epoch=0,water_camera_epoch=0;
    std::unique_ptr<runtime::DeformationRuntime> pending_runtime;
    std::unique_ptr<runtime::DeformationRuntime> runtime;
    // 结构变化的首次形变可包含整套服装碰撞；等待期间继续呈现现有画面。
    std::atomic<bool> cancel_prepare{false};
    runtime::PayloadProgress pending_resources;
    std::future<void> pending_prepare;uint64_t pending_revision=0;
    auto finish_prepare=[&]{cancel_prepare=true;if(pending_prepare.valid())try{pending_prepare.get();}catch(...){}cancel_prepare=false;};
    DeformationRefiner refiner;
    MaterialOverrides applied_materials;
    uint64_t refine_ticket=0,refine_revision=0,clay_revision=UINT64_MAX,move_revision=UINT64_MAX;
    uint64_t detail_revision=UINT64_MAX,detail_camera=0;
    int deform_target=-1;
    bool refine_pending=false,refine_enabled=false,refine_waiting_for_clay=false;
    std::vector<ir::Transform> refine_frames;
    runtime::CollisionStats refined_collision;
    uint64_t epoch=0,camera_epoch=0,applied_revision=0,attempted_revision=0,measured_evaluation=0,measured_skinning=0,measured_transform=0;
    uint64_t retried=0,failed_revision=UINT64_MAX;
    std::vector<std::vector<ir::Vec3>> previous_positions;
    std::vector<double> displacements;
    SessionParams params;params.device=device;params.samples=sampling_.samples;params.pixel_size=1;params.background=false;
    params.use_resolution_divider=false;params.use_auto_tile=false;params.threads=8;
    params.dfv_update_interval=sampling_.update_interval_seconds;
    BufferParams buffers;buffers.width=buffers.full_width=window_->width;buffers.height=buffers.full_height=window_->height;
    bool preview=false;
    double skin_idle_after=0,skin_start=0;
    uint64_t priority_epoch=0,priority_camera=0,skin_camera_epoch=0,retained_camera=0;
    uint64_t traced_camera=0,base_camera=0,skin_upload=0;
    bool base_visible=false,navigation_paused=false;
    NavigationSwitch navigation_switch;
    int saved_swap_interval=0;
    // 仅在呈现上下文绑定期间切换。三轴按下时就准备好第一张拖动画面。
    auto fast_swap=[&](bool active){
      if(active&&!saved_swap_interval&&epoxy_has_wgl_extension(window_->dc,"WGL_EXT_swap_control")){
        const int interval=wglGetSwapIntervalEXT();
        if(interval>0&&wglSwapIntervalEXT(0))saved_swap_interval=interval;
      }else if(!active&&saved_swap_interval){
        wglSwapIntervalEXT(saved_swap_interval);saved_swap_interval=0;
      }
    };
    uint64_t benchmark_saved=0,benchmark_settled=0;
    double priority_input=0;
    uint64_t skin_revision=0;
    skin::Profiles active_skin;
    auto skin_profiles=[](const Document &doc,const Snapshot &values){
      skin::Profiles result;
      for(size_t i=0;i<doc.catalog.targets.size();++i){
        const auto &p=values.values.at(i).micro_skin;
        if(p.enabled)result[doc.catalog.targets[i].instance]=p;
      }
      return result;
    };
    ViewportQuality quality;int applied_percent=0;
    float applied_strand_width=0;
    int camera_width=0,camera_height=0;
    auto set_quality=[&](bool moving) {
      preview=moving;params.samples=moving?2:sampling_.samples;
      const auto [width,height]=render_size(window_->width,window_->height,quality.percent,moving);
      buffers.width=buffers.full_width=width;buffers.height=buffers.full_height=height;applied_percent=quality.percent;
      applied_strand_width=quality.hair.width;
    };
    Snapshot desired;InstanceGrounds applied_instance_ground;bool edit_affects_render=false;
    RenderEditQueue queued;bool clay_wait=false,ragdoll_resume_pending=false,ragdoll_return_frame=false;uint64_t gpu_revision=0;
    std::vector<ir::SubdivisionSettings> queued_subdivision_before;
    auto reset_render_state=[&] {
      finish_prepare();
      refiner.cancel();refine_pending=false;refine_frames.clear();refined_collision={};
      runtime.reset();render_scene_ptr.reset();pending_runtime.reset();pending_scene.reset();pending_document.reset();
      runtime_document.reset();runtime_source.reset();runtime_frames.reset();
      current.reset();picking={};regions.clear();head_indices.clear();pickable.clear();instance_groups.reset();geometry_dirty=true;
      previous_positions.clear();displacements.clear();powerpose_reference.clear();
      pose_drag.active=powerpose_drag.active=gizmo_drag.active=false;pose_recovery={};pose_paused=false;gizmo_valid=false;
      queued.clear();clay_wait=ragdoll_resume_pending=ragdoll_return_frame=false;gpu_revision=0;
      traced_camera=base_camera=skin_upload=0;base_visible=navigation_paused=false;navigation_switch={};
      saved_swap_interval=0;
      queued_subdivision_before.clear();
      ++window_->pose_selection;pose_serial=window_->pose_pointer().serial;gizmo_selection=gizmo_revision=UINT64_MAX;
      state={};state.clicks=clicks;telemetry_.displayed_epoch=0;telemetry_.displayed_samples=0;
    };
    while(!stop.stop_requested()) {
      RagdollView ragdoll_view;
      std::shared_ptr<const Document> document;std::string selected_group;
      std::vector<Selection> selections;int width,height,selected_target,selected_joint;uint64_t selection_generation,retry;
      bool editing,ik_allowed,shutdown_capture;double preview_until,resize_until,cloud_edit_until;
      std::vector<runtime::PosePin> pose_pins;
      runtime::PowerPoseInput powerpose;
      runtime::PosePointer pointer;
      // 两处等待都持有 mutex_，用输入版本核对在绘制期间到达的新事件。
      auto new_pointer_input=[&]{
        return window_->pose_pointer().revision!=pointer.revision||powerpose_input_.event!=powerpose.event||
          powerpose_input_.serial!=powerpose.serial||powerpose_input_.cancelled!=powerpose.cancelled;
      };
      GizmoSettings gizmo_settings;
      uint64_t material_hover_generation;std::vector<std::pair<size_t,size_t>> material_hover;
      {std::lock_guard lock(mutex_);material_hover_generation=material_hover_generation_;material_hover=material_hover_;ragdoll_view=ragdoll_view_;}
      const bool ragdoll_clay=ragdoll_view.clay;
      {std::lock_guard lock(mutex_);document=document_;if(document&&(desired.generation!=snapshot_.generation||desired.revision!=snapshot_.revision)){desired=snapshot_;source_lights=desired.lights;}selected_group=selected_group_;width=requested_width_;height=requested_height_;selected_target=selected_target_;selected_joint=selected_joint_;selections=selections_;selection_generation=selection_generation_;retry=retry_resources_;editing=edit_active_&&snapshot_.revision>=interaction_revision_;preview_until=edit_preview_until_;resize_until=resize_preview_until_;pose_pins=pose_pins_;ik_allowed=ik_allowed_;}
      {std::lock_guard lock(mutex_);powerpose=powerpose_input_;gizmo_settings=gizmo_settings_;quality=quality_;}
      navigation.set_hair(quality.hair);
      {std::lock_guard lock(mutex_);cloud_edit_until=cloud_edit_until_;
        shutdown_capture=capture_&&capture_->layer==CaptureLayer::shutdown_thumbnail&&
          capture_->generation==desired.generation&&capture_->revision==desired.revision;}
      try {
        if(!document){group_source.reset();group_document.reset();group_frames.reset();applied_groups.clear();document_groups.clear();}
        if(document&&(document!=group_source||desired.group_transforms!=applied_groups)) {
          const auto begin=now();GroupFrames next(*document,desired.group_transforms);bool reused=false;
          if(!pending_prepare.valid()&&runtime&&session&&runtime_source==document&&runtime_frames){std::vector<ir::Transform> frames;for(const auto &id:next.hierarchy.targets){const auto a=next.delta(id),b=runtime_frames->delta(id);frames.push_back(a==b?ir::Transform{}:a*ir::inverse(b));}reused=runtime->reframe(frames);if(reused)refine_frames=std::move(frames);}
          if(!reused){group_document=transformed_groups(document,desired.group_transforms);document_groups=desired.group_transforms;}
          group_frames=std::move(next);group_source=document;applied_groups=desired.group_transforms;
          if(reused)timing("group_reframe",begin,desired.revision);
        }
        document=group_document;desired.lights=source_lights;if(group_frames)for(auto &light:desired.lights)light.transform=group_frames->delta(light.id)*light.transform;
      }catch(const std::exception &e){state.edit_error=e.what();publish_state();std::this_thread::sleep_for(std::chrono::milliseconds(10));continue;}
      runtime::PhysicsOptions wanted_physics;{std::lock_guard lock(mutex_);wanted_physics=physics_options_;}
      for(auto it=physics_retired.begin();it!=physics_retired.end();)if(physics_ready(*it)){try{it->get();}catch(...){}it=physics_retired.erase(it);}else ++it;
      // 场景切换期间提交线程仍拥有旧会话；保持相机反馈，直到可以安全回收。
      if(physics_commit.valid()&&!physics_ready(physics_commit)&&current!=document){
        ++physics_ticket;physics_service.cancel();GLContext::Binding b(window_->present_context);auto c=window_->mailbox.latest();overlay.draw_pose(c,window_->width,window_->height,navigation.paint(current->generation));swap_viewport();state.camera=c;publish_state();std::this_thread::sleep_for(std::chrono::milliseconds(8));continue;
      }
      if(current!=document&&physics_document){
        ++physics_ticket;physics_service.cancel();physics_service.retire(std::move(physics_pending));
        if(physics_commit.valid())try{physics_commit.get();}catch(...){}

        retire_physics(std::move(physics_prepared));retire_physics(std::move(physics_installing));
        physics_document.reset();
      }
      const bool retry_payloads=retry!=retried;
      if(width>0&&height>0&&(width!=window_->width||height!=window_->height)) {
        window_->width=width;window_->height=height;
      }
      if(!document) {std::this_thread::sleep_for(std::chrono::milliseconds(10));continue;}
      const auto restart=render_restarts_.load();
      if(restart!=render_restart||(graphics_blocked&&document->generation!=failed_generation)) {
        render_restart=restart;graphics_attempts=0;graphics_blocked=false;graphics_pending=true;graphics_recovering=true;
        next_graphics_attempt=0;state.error.clear();telemetry_.graphics("restart_requested","重新启动当前场景的渲染");
      }
      if(graphics_blocked) {std::this_thread::sleep_for(std::chrono::milliseconds(10));continue;}
      if(graphics_pending&&now()<next_graphics_attempt) {std::this_thread::sleep_for(std::chrono::milliseconds(10));continue;}
      try {
      if(graphics_pending) {
        if(graphics_attempts>=2) {
          graphics_pending=graphics_recovering=false;graphics_blocked=true;failed_generation=document->generation;
          state.error="自动恢复渲染失败，已停止重试。可保存场景，然后使用“视图 → 重启渲染”。最后错误："+state.error;
          telemetry_.graphics("recovery_exhausted",state.error);publish_state();continue;
        }
        ++graphics_attempts;graphics_recovering=true;publish_state();
        telemetry_.graphics("recovery_begin","attempt="+std::to_string(graphics_attempts)+" generation="+std::to_string(document->generation));
        cleanup();reset_render_state();window_->recreate_contexts();graphics_pending=false;
        graphics_stable_since=0;last_progress.clear();
      }
      window_->check_graphics();
      if(session&&ragdoll_clay!=state.ragdoll_clay){
        ragdoll_resume_pending=!ragdoll_clay&&queued.pending;
        ragdoll_return_frame=!ragdoll_clay;
        if(ragdoll_resume_pending)clay_wait=true;
        session->set_pause(ragdoll_clay||ragdoll_resume_pending||pose_paused||state.ragdoll_render_paused);
        state.ragdoll_clay=ragdoll_clay;state.ragdoll_clay_revision=state.ragdoll_refined_revision=0;
        telemetry_.event(ragdoll_clay?"ragdoll_clay_begin":"ragdoll_clay_end");
      }
      RenderQuality render_quality;skin::LodSettings skin_lod;
      {std::lock_guard lock(mutex_);render_quality=requested_render_quality_;skin_lod=requested_skin_lod_;}
      if(render_quality!=static_cast<const RenderQuality &>(sampling_)) {
        // 先停止旧 GPU 会话并销毁 ImageManager/设备，再创建新纹理。
        // 保留 Document、编辑快照、相机和 CPU 运行时缓存，避免重新读取 DUF。
        telemetry_.event("render_quality_release_begin");cleanup();
        static_cast<RenderQuality &>(sampling_)=render_quality;state.error.clear();
        telemetry_.event("render_quality_release_end");
      }
      if(current==document&&!state.error.empty()) {
        if(desired.revision==failed_revision) {std::this_thread::sleep_for(std::chrono::milliseconds(10));continue;}
        // 导入等级过高等可恢复错误：允许用户降低等级后重新准备场景。
        state.error.clear();
      }
      if((!runtime||!session)&&document_groups!=applied_groups){group_document=transformed_groups(group_source,applied_groups);document=group_document;document_groups=applied_groups;}
      if(current!=document||!session||pending_prepare.valid()) {
        diagnostics::EventProfile profile(sampling_.rebuild_probe,[&](const char *name,double ms){telemetry_.event(name,{},ms);});
        auto preparing=[&]{
          if(!pending_prepare.valid()||pending_prepare.wait_for(std::chrono::seconds(0))==std::future_status::ready)return false;
          if(display){GLContext::Binding binding(window_->present_context);glViewport(0,0,window_->width,window_->height);glClear(GL_COLOR_BUFFER_BIT);
            if(ragdoll_clay&&current)overlay.draw_pose(window_->mailbox.latest(),window_->width,window_->height,navigation.paint(current->generation));else display->draw({});swap_viewport();}
          publish_state();std::this_thread::sleep_for(std::chrono::milliseconds(8));return true;
        };
        if(preparing())continue;
        if(pending_prepare.valid())pending_prepare.get();
        if(pending_document!=document||!pending_runtime) {
          diagnostics::Scope scope("document_prepare");
          pending_runtime.reset();pending_scene=std::make_unique<ir::Scene>(document->loaded.scene);pending_document=document;
          pending_revision=0;
          pending_resources={};
        }
        if(!pending_resources.error.empty()){
          state.pending_payloads=0;state.resource_error=pending_resources.error;
          if(retried==retry&&pending_revision==desired.revision){publish_state();std::this_thread::sleep_for(std::chrono::milliseconds(10));continue;}
          pending_revision=UINT64_MAX;
        }
        if(!pending_runtime||pending_revision!=desired.revision){
          pending_revision=desired.revision;const auto snapshot=desired;retried=retry;
          const auto initial_camera=window_->mailbox.latest();
          pending_scene->camera=render_camera(initial_camera,window_->width,window_->height);
          pending_prepare=std::async(std::launch::async,[&,document,snapshot,retry_payloads,initial_camera,wanted_physics]{
#ifdef DFV_RENDER_INTERACTION_TEST
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
#endif
            diagnostics::EventProfile profile(sampling_.rebuild_probe,[&](const char *name,double ms){telemetry_.event(name,{},ms);});
            if(!pending_runtime){diagnostics::Scope construction("runtime_construct");pending_runtime=std::make_unique<runtime::DeformationRuntime>(*pending_scene,document->catalog.targets,document->skeletons.skins,document->formulas.graphs,runtime.get());}
            for(;;){if(stop.stop_requested()||cancel_prepare)return;pending_resources=pending_runtime->prepare(snapshot.values,snapshot.poses,retry_payloads);if(!pending_resources.error.empty())return;if(!pending_resources.pending)break;std::this_thread::sleep_for(std::chrono::milliseconds(10));}
            diagnostics::Scope scope("initial_evaluate");pending_runtime->evaluate(scene_properties(*document,snapshot),snapshot.poses,snapshot.abdomen_compression);
            crowd_runtime={};crowd_ground=wanted_physics.ground_height;
            crowd_runtime.cache_pool(view_cache_);
            crowd_runtime.update(document->crowds,snapshot.crowds,*pending_scene,true,nullptr,crowd_ground);
            crowd_camera_epoch=initial_camera.epoch;crowd_view=initial_camera;crowd_preview_time=0;
          });continue;
        }
        state.pending_payloads=0;state.resource_error.clear();
        apply_instance_node_visibility(*document,desired,*pending_scene);apply_local_shadow_groups(*document,desired,*pending_scene);
        pending_scene->lights=group_lights(*group_source,*pending_scene,group_frames->hierarchy,desired.lights,pending_runtime->effective_poses(),&*group_frames);pending_scene->options=desired.options;apply_subdivision_levels(*pending_scene,desired.subdivision_levels);
        apply_material_overrides(*pending_scene,document->loaded.scene,desired.material_overrides);
        if(!desired.instance_ground.empty()||!group_frames->hierarchy.groups.empty()){const auto bases=group_instance_bases(*group_source,*pending_scene,group_frames->hierarchy,pending_runtime->effective_poses(),&*group_frames);apply_instance_ground(*pending_scene,document->loaded.scene,desired.instance_ground,nullptr,&bases);}
        applied_instance_ground=desired.instance_ground;
        const auto camera=window_->mailbox.latest();
        crowd_dirty=!document->crowds.empty()&&(pending_scene->camera.width!=window_->width||pending_scene->camera.height!=window_->height||
            crowd_runtime.changed(desired.crowds,*pending_scene,{}));
        pending_scene->camera=render_camera(camera,window_->width,window_->height);
        city_runtime.bind(document->cities,*pending_scene);city_runtime.apply(*pending_scene,desired.city_views);state.city=city_runtime.stats;city_camera_epoch=camera.epoch;
        {const auto eye=camera.eye();water_runtime.clear();water::materials(water::effective(*document,desired),*pending_scene);water_runtime.adapt(water::effective(*document,desired),*pending_scene,{eye.x,eye.y,eye.z});water_camera_epoch=camera.epoch;}
        cloud_runtime.apply(*document,cloud::effective(*document,desired),*pending_scene);
        cloud_physics_runtime.clear();
        water_lod.cancel();water_ticket=0;water_revision=desired.revision;
        camera_epoch=camera.epoch;camera_width=window_->width;camera_height=window_->height;
        applied_view=shown_view=camera;crowd_motion_view=crowd_view;crowd_supplement.clear();
        set_quality(camera.navigating||now()<camera.preview_until);
        const bool defer_scene_sync=session&&ragdoll_clay;
        active_skin=skin_profiles(*document,desired);skin_revision=desired.revision;window_->micro_skin=!active_skin.empty();
        if(!session) {
        SceneParams scene_params;scene_params.background=false;scene_params.bvh_type=BVH_TYPE_DYNAMIC;
        scene_params.use_texture_cache=false;scene_params.auto_texture_cache=false;
        scene_params.texture_limit=sampling_.texture_limit;
        {diagnostics::Scope scope("session_create");session=std::make_unique<Session>(params,scene_params);}
        ++sessions;telemetry_.event("session_created");
        auto &scene=*session->scene;
        if(sampling_.rebuild_probe) scene.enable_update_stats();
        auto *pass=scene.create_node<Pass>();pass->set_name(ustring("combined"));pass->set_type(PASS_COMBINED);
        scene.integrator->set_seed(1337);scene.integrator->set_max_bounce(8);scene.integrator->set_max_diffuse_bounce(4);
        scene.integrator->set_max_glossy_bounce(4);scene.integrator->set_max_transmission_bounce(8);scene.integrator->set_transparent_max_bounce(sampling_.transparent_bounces);
        scene.integrator->set_use_denoise(false);
        scene.integrator->set_use_adaptive_sampling(sampling_.adaptive_threshold>0);scene.integrator->set_adaptive_min_samples(32);scene.integrator->set_adaptive_threshold(sampling_.adaptive_threshold);
        scene.integrator->set_sampling_pattern(sampling_.blue_noise?SAMPLING_PATTERN_BLUE_NOISE_FIRST:SAMPLING_PATTERN_TABULATED_SOBOL);
        scene.integrator->set_min_bounce(sampling_.min_bounces);scene.integrator->set_transparent_min_bounce(sampling_.transparent_min_bounces);
        session->dfv_event=[&](const char *name,uint64_t epoch,double ms) {
#ifdef DFV_RENDER_INTERACTION_TEST
          // 仅 GPU 回归程序延长首帧场景锁，验证此时白模输入仍可推进。
          if(std::string_view(name)=="scene_data_dirty")std::this_thread::sleep_for(std::chrono::milliseconds(500));
#endif
          Frame frame;frame.epoch=epoch;frame.samples=session->dfv_render_samples.load();telemetry_.event(name,frame,ms);
          if(std::string_view(name)=="scene_sync"&&adapter&&!session->progress.get_cancel()&&!session->progress.get_error())
            navigation.sync(*session->device,*adapter,epoch,telemetry_);
          if(std::string_view(name)=="path_trace") {
            const auto *gpu=static_cast<GPUDevice *>(session->device.get());
            std::lock_guard lock(sample_mutex);traced={epoch,gpu->dfv_device_bytes(),gpu->dfv_host_bytes()};
          }
        };
          const auto begin=now();adapter=std::make_unique<CyclesAdapter>(*session->scene,false,sampling_.prune_hidden,sampling_);
          adapter->skin_cache_pool(view_cache_);
          adapter->defer_skin(true);adapter->skin_lod(sampling_.skin_lod);
          navigation.actors(document->skeletons.skins);
          adapter->skin_reference(document->loaded.scene,active_skin);adapter->load(*pending_scene);timing("adapter_load",begin);
          auto driver=std::make_unique<Display>(*window_,telemetry_,session->dfv_render_epoch,session->dfv_render_samples,false);
          display=driver.get();display->set_options(desired.options);session->set_display_driver(std::move(driver));
          session->set_pause(ragdoll_clay);session->dfv_requested_epoch=++epoch;session->reset(params,buffers);session->start();
        } else if(!defer_scene_sync) {
          const auto begin=now();thread_scoped_lock lock(session->scene->mutex);
          navigation.actors(document->skeletons.skins);
          adapter->skin_reference(document->loaded.scene,active_skin);
          const bool changed=adapter->synchronize(*pending_scene);timing("scene_incremental_sync",begin,desired.revision);display->set_options(desired.options);
          if(changed) {session->dfv_requested_epoch=++epoch;session->reset(params,buffers);}
        }
        // 新场景成功准备后才释放旧运行时及其文档；显示驱动继续保留有效帧。
        runtime.reset();render_scene_ptr=std::move(pending_scene);runtime=std::move(pending_runtime);current=document;pending_document.reset();
        refiner.cancel();refine_pending=false;refine_frames.clear();refined_collision=runtime->collision_stats();
        refine_enabled=refined_collision.evaluations||refined_collision.cache_hits||!runtime->attachment_previews().empty();
        if(refine_enabled){const auto begin=now();refiner.seed(document,*render_scene_ptr,*runtime);timing("refiner_seed",begin,desired.revision);runtime->defer_collision();runtime->defer_attachments();}
        clay_revision=move_revision=detail_revision=UINT64_MAX;deform_target=-1;
        runtime_document=document;runtime_source=group_source;runtime_frames=group_frames;
        regions.clear();regions.resize(render_scene_ptr->instances.size());refresh_pickable(*current,desired,*render_scene_ptr,true);pick_revision=desired.revision;applied_materials=desired.material_overrides;
        head_indices.assign(regions.size(),{});
        for(const auto &skin:current->skeletons.skins){
          const auto &mesh=render_scene_ptr->meshes.at(render_scene_ptr->instances.at(skin.instance).mesh);
          auto &region=regions.at(skin.instance);region=runtime::joint_regions(mesh,skin);
          head_indices[skin.instance]=region_vertices(mesh,region.body,region.head);
        }
        const auto &rest_scene=current->loaded.scene;
        for(const auto &target:current->catalog.targets){
          const auto &instance=rest_scene.instances.at(target.instance);
          if(instance.shell_source<0)runtime::local_surfaces(regions.at(target.instance),rest_scene.meshes.at(instance.mesh));
        }
        geometry_dirty=true;edit_affects_render=false;previous_positions.clear();displayed_liquids.clear();
        navigation_switch={};base_visible=navigation_paused=false;traced_camera=base_camera=skin_upload=0;
        applied_revision=attempted_revision=desired.revision;
        gpu_revision=defer_scene_sync?0:applied_revision;queued.clear();if(defer_scene_sync)queued.merge({},true);
        clay_wait=defer_scene_sync;ragdoll_resume_pending=false;pose_recovery={};
        queued_subdivision_before.clear();
        if(!defer_scene_sync){Frame f;f.epoch=epoch;f.id=applied_revision;f.width=buffers.width;f.height=buffers.height;telemetry_.event("edit_reset",f);}
        state={};state.crowds=crowd_runtime.report;state.city=city_runtime.stats;state.clicks=clicks;state.generation=current->generation;state.applied_revision=applied_revision;measured_evaluation=measured_skinning=measured_transform=UINT64_MAX;
        for(size_t t=0;t<current->catalog.targets.size();++t)if(hd_nipple_graft(*current,t))state.hd_graft_surfaces.try_emplace(t);
        state.ragdoll_clay=ragdoll_clay;session->set_pause(ragdoll_clay);
      }
      auto &render_scene=*render_scene_ptr;
      if(physics_document!=current||!same_physics_input(physics_input,desired)||physics_options!=wanted_physics){
        ++physics_ticket;physics_service.retire(std::move(physics_pending));physics_input=desired;physics_document=current;physics_options=wanted_physics;physics_due=now();physics_requested=false;state.physics_error.clear();
        if(physics_prepared)retire_physics(std::move(physics_prepared));

      }
      if(physics_ready(physics_prepare)){
        try{auto p=physics_prepare.get();if(physics_prepare_ticket==physics_ticket.load())physics_prepared=std::move(p);else retire_physics(std::move(p));}catch(const std::exception &e){state.physics_error=e.what();}
      }
      if(physics_ready(physics_commit)){
        try{
          const bool committed=physics_commit.get();
          if(physics_commit_ticket==physics_ticket.load()&&physics_document==current){
            auto &p=*physics_installing;auto &r=*p.result;
            deform_target=-1;detail_revision=move_revision=UINT64_MAX;
            navigation.invalidate();
            for(const auto &e:r.delta.meshes)render_scene.meshes[e.index].positions.swap(r.scene->meshes[e.index].positions);
            for(const auto &e:r.delta.instances)render_scene.instances[e.index].transform=e.transform;
            for(const auto &e:r.delta.materials)render_scene.materials[e.index]=e.value;
            cloud_runtime.clear();
            overlay.swap_delta(p.overlay,render_scene,r.delta);picking.swap_delta(p.picking,render_scene,r.delta);
            for(size_t k=0;k<p.targets.size();++k){auto i=p.targets[k];state.bounds[i]=p.bounds[k];state.head_bounds[i]=p.head_bounds[k];displacements[i]=p.displacements[k];}
            if(state.mesh_hashes.size()!=render_scene.meshes.size())state.mesh_hashes.resize(render_scene.meshes.size());for(auto [i,h]:p.hashes)state.mesh_hashes[i]=h;
            physics_service.acknowledge(p.result);
            state.physics=r.stats;state.physics_error=r.stats.warning;++state.physics_applied;retire_physics(std::move(physics_installing));gizmo_revision=UINT64_MAX;
            state.max_displacement=displacements.empty()?0:*std::max_element(displacements.begin(),displacements.end());
          }else{if(committed&&physics_installing)physics_service.acknowledge(physics_installing->result);retire_physics(std::move(physics_installing));}
        }catch(const std::exception &e){state.physics_error=e.what();retire_physics(std::move(physics_installing));}
      }
      if(!physics_requested&&now()>=physics_due&&!editing){
        const bool active=std::any_of(desired.values.begin(),desired.values.end(),[](const auto &v){return v.physics.enabled;});
        physics_request_serial=physics_service.request(active&&document_groups!=applied_groups?transformed_groups(group_source,applied_groups):current,desired,physics_options);physics_requested=true;
      }

      if(physics_requested&&!physics_pending&&!physics_prepared&&!physics_prepare.valid()&&!physics_commit.valid()){
        physics_service.request_frame();
        if(auto r=physics_service.take()){
          if(r->serial!=physics_request_serial){physics_service.retire(std::move(r));}
          else if(!r->error.empty())state.physics_error=r->error;
          else {state.physics=r->stats;state.physics_error=r->stats.warning;if(r->scene&&(!r->delta.meshes.empty()||!r->delta.instances.empty())){cloud_physics_runtime.apply(*current,cloud::effective(*current,desired),*r->scene,&r->delta);physics_pending=std::move(r);}}
          physics_service.retire(std::move(r));
        }
      }
      if(physics_pending&&!physics_prepared&&!physics_prepare.valid()&&!physics_commit.valid()){
        physics_prepare_ticket=physics_ticket;auto r=std::exchange(physics_pending,{});
        physics_prepare=std::async(std::launch::async,[this,r=std::move(r),current,regions,pickable,attachments=runtime->attachment_previews()]{return prepare_physics_present(r,current,*window_,regions,pickable,attachments);});
      }
      state.physics_busy=physics_service.busy()||physics_prepare.valid()||physics_commit.valid()||bool(physics_prepared);
      auto proxy_excluded=[&](int selected) {
        std::vector<uint32_t> result;if(selected==-4&&!gizmo_group.empty())return gizmo_group_members;if(selected<0||size_t(selected)>=current->catalog.targets.size())return result;
        const auto &targets=current->catalog.targets;auto node=[](const auto &t){return "#"+t.id.substr(0,t.id.rfind('/'));};std::set<std::string> family{node(targets[selected])};
        bool changed=true;while(changed){const auto before=family.size();for(const auto &t:targets)if(family.contains(t.parent)||family.contains(t.conform_target)||family.contains(t.rigid_follow.target)||std::any_of(t.ancestors.begin(),t.ancestors.end(),[&](const auto &p){return family.contains(p);}))family.insert(node(t));changed=family.size()!=before;}
        for(const auto &t:targets)if(family.contains(node(t)))result.push_back(t.instance);
        bool shells=true;while(shells){shells=false;for(size_t i=0;i<render_scene.instances.size();++i){const auto source=render_scene.instances[i].shell_source;if(source>=0&&std::find(result.begin(),result.end(),uint32_t(source))!=result.end()&&std::find(result.begin(),result.end(),uint32_t(i))==result.end()){result.push_back(uint32_t(i));shells=true;}}}return result;
      };
      if(pose_recovery.active&&pose_recovery.generation!=current->generation) pose_recovery.active=false;
      auto finish_pose=[&]{
        if(!pose_recovery.active||desired.revision<=pose_recovery.revision||applied_revision!=desired.revision)return;
        // 只保留本次松手实际画出的材质帧。新的实例矩阵会使导航快照失效，
        // 但不会改变已经完成的同机位画面。跨过一次编辑时则必须重画。
        move_revision=pose_recovery.material&&applied_revision==pose_recovery.revision+1?applied_revision:UINT64_MAX;
        const bool deformed=pose_recovery.gizmo?gizmo_drag.joint>=0:!pose_recovery.powerpose||!powerpose_drag.bound.figure;
        if(deformed&&move_revision==applied_revision&&navigation.move_micro()){
          detail_revision=applied_revision;detail_camera=pose_recovery.gizmo?gizmo_drag.camera.epoch:
            pose_recovery.powerpose?powerpose_drag.camera.epoch:pose_drag.camera().epoch;
        }
        pose_recovery.active=false;
      };
      finish_pose();
      pointer=window_->pose_pointer();
      const auto input_camera=window_->mailbox.latest();
      auto wait_pose=[&]{
        std::unique_lock lock(mutex_);
        edit_wake_.wait_for(lock,std::chrono::milliseconds(16),[&]{
          return new_pointer_input()||snapshot_.revision!=desired.revision||
            snapshot_.generation!=desired.generation||window_->mailbox.latest().epoch!=input_camera.epoch;
        });
      };
      auto draw_deformation=[&](const CameraState &view,int target,const std::vector<uint32_t> &ids,
                                const ir::Mesh &proxy,const ir::Transform &world,std::span<const uint32_t> controls,
                                size_t skin,const std::vector<runtime::JointPose> &solved){
        const auto host=current->catalog.targets.at(target).instance;
        if(navigation.deform(view,window_->width,window_->height,*display,current->generation,
                             {host,ids,render_scene,runtime->preview_pose(skin,solved,controls,proxy.positions),
                              runtime->attachment_previews()})){
          ++state.pose_material_presentations;state.pose_micro=navigation.move_micro();
          return true;
        }
        ++state.pose_fallback_presentations;
        telemetry_.event("pose_material_proxy",{uint64_t(host),view.epoch});
        overlay.draw_pose(view,window_->width,window_->height,navigation.paint(current->generation),proxy,world,ids,int(host));
        return false;
      };
      auto draw_ik_body=[&]{
        const auto &view=pose_drag.camera();
        const bool ok=draw_deformation(view,pose_drag.target,proxy_excluded(pose_drag.target),
                                       pose_drag.proxy,pose_drag.world(),pose_drag.controls,pose_drag.skin,pose_drag.solved());
        if(sampling_.interaction_probe&&pose_drag.active&&ok){
          // 只在自动验证时读取两个没有骨架、目标点和文字的画面，排除只移动控件的假阳性。
          if(!state.pose_dragging){pose_probe_pixels.clear();state.pose_changed_pixels=state.pose_color_pixels=0;}
          if(pose_probe_pixels.empty()||!state.pose_changed_pixels){
            const int w=window_->width,h=window_->height;
            std::vector<uint32_t> pixels(size_t(w)*h);
            glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            if(pose_probe_pixels.size()==pixels.size()){
              state.pose_color_pixels=0;
              for(size_t i=0;i<pixels.size();++i){
                const int r=pixels[i]&255,g=(pixels[i]>>8)&255,b=(pixels[i]>>16)&255;
                if(std::max({r,g,b})-std::min({r,g,b})>24)++state.pose_color_pixels;
                if(pixels[i]!=pose_probe_pixels[i])++state.pose_changed_pixels;
              }
            }else pose_probe_pixels=std::move(pixels);
          }
        }
        overlay.draw_handles(view,window_->width,window_->height,pose_drag.bones,pose_drag.marker());
        return ok;
      };
      auto draw_gizmo_body=[&]{
        const auto ids=proxy_excluded(gizmo_drag.target);
        if(gizmo_drag.joint>=0?draw_deformation(gizmo_drag.camera,gizmo_drag.target,ids,gizmo_drag.proxy,gizmo_drag.world,gizmo_drag.controls,gizmo_drag.skin,gizmo_drag.solved()):
            navigation.drag(gizmo_drag.camera,window_->width,window_->height,*display,
              current->generation,render_scene,ids,gizmo_drag.motion())){
          ++state.gizmo_material_presentations;state.gizmo_micro=navigation.move_micro();return true;
        }
        ++state.gizmo_clay_presentations;
        if(gizmo_drag.joint<0)overlay.draw_pose(gizmo_drag.camera,window_->width,window_->height,
          navigation.paint(current->generation),gizmo_drag.proxy,gizmo_drag.world,ids);
        return false;
      };
      auto draw_powerpose_body=[&](ir::Vec3 goal){
        const auto ids=proxy_excluded(powerpose_drag.press.target);
        const auto &view=powerpose_drag.camera;
        if(powerpose_drag.bound.figure){
          if(navigation.drag(view,window_->width,window_->height,*display,current->generation,render_scene,ids,powerpose_drag.motion()))return true;
          overlay.draw_pose(view,window_->width,window_->height,navigation.paint(current->generation),powerpose_drag.proxy,powerpose_drag.world,ids);
          return false;
        }
        const bool ok=draw_deformation(view,powerpose_drag.press.target,ids,powerpose_drag.proxy,powerpose_drag.world,powerpose_drag.controls,powerpose_drag.press.skin,powerpose_drag.solved());
        overlay.draw_handles(view,window_->width,window_->height,powerpose_drag.bones,goal);
        return ok;
      };
      const float gizmo_dpi=GetDpiForWindow(window_->hwnd)/96.f;
      auto swap_pose=[&]{
        state.statistics_visible=show_statistics_.load();
        state.width=window_->width;state.height=window_->height;
        statistics.update(state,view_cache_->snapshot(false).summary,device.num,now(),gizmo_dpi,false);
        fast_swap(true);swap_viewport();
      };
      if(gizmo_consumed&&pointer.serial==gizmo_consumed) clicks=window_->clicks.load();
      if(gizmo_drag.active&&(current!=document||gizmo_drag.generation!=current->generation||gizmo_drag.revision!=desired.revision||pointer.cancelled||
        pointer.selection!=window_->pose_selection||pointer.serial!=gizmo_drag.press.serial||input_camera.epoch!=gizmo_drag.camera.epoch||
        width!=gizmo_drag.width||height!=gizmo_drag.height||gizmo_settings!=gizmo_drag.settings||powerpose.held)) {
        gizmo_drag.active=false;gizmo_valid=false;state.pose_dragging=false;gizmo_revision=UINT64_MAX;
      }
      if(!gizmo_drag.active&&!pose_recovery.active&&(gizmo_selection!=window_->pose_selection||gizmo_revision!=applied_revision||gizmo_drag.generation!=current->generation)) {
        gizmo_selection=window_->pose_selection;gizmo_revision=applied_revision;gizmo_valid=false;gizmo_light=-1;gizmo_group.clear();gizmo_group_members.clear();
        if(gizmo_settings.tool!=GizmoTool::select&&current==document&&desired.revision==applied_revision&&selection_generation==current->generation&&(selections.size()==1||!selected_group.empty())) {
          if(selected_target>=0&&size_t(selected_target)<current->catalog.targets.size()) {
            const auto &target=current->catalog.targets[selected_target];const auto &instance=render_scene.instances[target.instance];
            if(instance.visible) {
              const auto frame=group_target_frame(*group_source,size_t(selected_target),*group_frames);const auto loaded=group_frames->delta(group_frames->hierarchy.targets[selected_target])*group_source->loaded.scene.instances[target.instance].transform;
              gizmo_drag.object(frame,desired.values[selected_target].transform,loaded,instance.transform);gizmo_valid=selected_joint==-1;
              if(selected_joint>=0) for(size_t s=0;s<current->skeletons.skins.size();++s) {const auto &skin=current->skeletons.skins[s];if(skin.instance==target.instance&&size_t(selected_joint)<skin.joints.size()) {gizmo_drag.bone(skin,selected_joint,desired.poses[s],runtime->effective_poses()[s],instance.transform);gizmo_drag.skin=int(s);gizmo_valid=true;break;}}
              gizmo_drag.target=selected_target;
            }
          } else if(selected_target==-4&&!selected_group.empty()&&group_node(*group_source,selected_group)) {
            const auto &node=*group_node(*group_source,selected_group);const auto found=desired.group_transforms.find(selected_group);const auto value=found==desired.group_transforms.end()?runtime::TransformValues{}:found->second;
            gizmo_drag.object(group_frame(node),value,node.world,group_world(*group_source,render_scene,selected_group,runtime->effective_poses(),&*group_frames));gizmo_drag.target=-4;gizmo_group=selected_group;gizmo_group_members=group_instances(*current,selected_group);gizmo_valid=true;
          } else if(!selections.empty()&&selections.front()[2]>=0&&size_t(selections.front()[2])<desired.lights.size()) {
            gizmo_light=selections.front()[2];runtime::Target frame;const auto &matrix=render_scene.lights[gizmo_light].transform;
            frame.has_edit_frame=true;frame.edit_frame=matrix;gizmo_drag.object(frame,{},matrix,matrix);gizmo_drag.target=-1;gizmo_valid=true;
          }
        }
        gizmo_drag.generation=current->generation;gizmo_drag.revision=applied_revision;
      }
      state.gizmo_available=gizmo_valid&&gizmo_settings.tool!=GizmoTool::select;
      auto drag_highlight=[&](const GizmoShape &shape){
        const int handle=gizmo_drag.handle;
        if(handle>=first_rotation_arc&&shape.hit(float(window_->pointer_x),float(window_->pointer_y),8*gizmo_dpi)!=handle)return -1;
        return handle;
      };
      if(gizmo_valid&&!gizmo_drag.active&&!pose_recovery.active) gizmo_drag.layout(input_camera,window_->width,window_->height,gizmo_settings,gizmo_dpi);
      if(pointer.serial!=gizmo_serial&&!pose_recovery.active&&desired.revision==applied_revision) {
        gizmo_serial=pointer.serial;
        if(gizmo_valid&&gizmo_settings.tool!=GizmoTool::select&&!pose_drag.active&&!powerpose_drag.active&&!pose_recovery.active&&
          pointer.held&&!pointer.cancelled&&pointer.selection==window_->pose_selection&&current==document&&desired.revision==applied_revision&&!input_camera.navigating) {
          ir::Mesh light_proxy;const ir::Mesh *mesh=&light_proxy;const std::vector<ir::Vec3> *source=nullptr;
          if(gizmo_drag.target>=0) {const auto &instance=render_scene.instances[current->catalog.targets[gizmo_drag.target].instance];mesh=&render_scene.meshes[instance.mesh];if(gizmo_drag.joint>=0) source=&runtime->skin_source(gizmo_drag.skin);}
          if(gizmo_drag.target>=0&&gizmo_drag.joint<0){light_proxy=group_proxy(render_scene,proxy_excluded(gizmo_drag.target),gizmo_drag.world);mesh=&light_proxy;}
          if(!gizmo_group.empty()){light_proxy=group_proxy(render_scene,gizmo_group_members,gizmo_drag.world);mesh=&light_proxy;}
          if(gizmo_drag.begin(pointer,input_camera,window_->width,window_->height,gizmo_settings,gizmo_dpi,*mesh,source)){
            gizmo_consumed=pointer.serial;
            telemetry_.event(gizmo_drag.joint<0?"gizmo_object_begin":"gizmo_joint_begin",
              {uint64_t(gizmo_drag.target+1),input_camera.epoch,gizmo_drag.joint+1});
          }
        }
      }
      if(gizmo_drag.active) {
        const auto begin=now();const bool updated=gizmo_drag.update(pointer);state.pose_gizmo=true;state.pose_powerpose=false;
        if(updated) {state.pose_solve_ms=(now()-begin)*1000;state.pose_previews=++pose_previews;telemetry_.event("gizmo_proxy_update",{},state.pose_solve_ms);}
        if(!pointer.held) {
          if(gizmo_drag.moved&&gizmo_drag.changed()&&!pointer.cancelled) {
            state.pose_commit=++pose_commits;state.pose_generation=gizmo_drag.generation;state.pose_revision=gizmo_drag.revision;state.pose_skin=gizmo_drag.skin;
            state.pose_joint=gizmo_drag.joint;state.pose_target=gizmo_drag.target;state.pose_light=gizmo_light;state.pose_group=gizmo_group;state.pose_figure=gizmo_drag.joint<0;
            state.pose_transform=gizmo_drag.transform;state.pose_input=gizmo_drag.poses;state.pose_error=state.pose_angle_error=0;
            if(gizmo_light>=0){const auto &id=source_lights.at(size_t(gizmo_light)).id;state.gizmo_light_transform=ir::inverse(group_member_parent_delta(*group_source,render_scene,group_frames->hierarchy,id,runtime->effective_poses(),&*group_frames)*group_frames->delta(id))*gizmo_drag.world;}
            if(sampling_.interaction_probe&&!gizmo_group.empty())std::ofstream(output_/("group-commit-"+std::to_string(pose_commits)+".json"))<<nlohmann::json{{"group",gizmo_group},{"world",gizmo_drag.world.value},{"pivot",{gizmo_drag.pivot().x,gizmo_drag.pivot().y,gizmo_drag.pivot().z}},{"translation_cm",{gizmo_drag.transform.translation_cm.x,gizmo_drag.transform.translation_cm.y,gizmo_drag.transform.translation_cm.z}},{"press",{gizmo_drag.press.start_x,gizmo_drag.press.start_y}},{"release",{pointer.x,pointer.y}}}.dump(2);
            pose_recovery={true,false,gizmo_drag.generation,gizmo_drag.revision,true};clay_wait=true;telemetry_.event("gizmo_commit");
          }
          gizmo_drag.active=false;state.pose_dragging=false;gizmo_revision=UINT64_MAX;
        } else if(gizmo_drag.moved) {
          if(!updated&&state.pose_dragging){wait_pose();continue;}
          move_revision=detail_revision=UINT64_MAX;
          if(!pose_paused) {session->set_pause(true);pose_paused=true;}
          GLContext::Binding binding(window_->present_context);glViewport(0,0,window_->width,window_->height);
          draw_gizmo_body();
          const auto shape=gizmo_shape(gizmo_drag.camera,window_->width,window_->height,gizmo_drag.pivot(),gizmo_drag.orientation(),gizmo_settings,gizmo_dpi,gizmo_drag.enabled,gizmo_drag.arcs_enabled);
          overlay.draw_gizmo(shape,window_->width,window_->height,drag_highlight(shape),gizmo_dpi);state.gizmo_shape=shape;state.gizmo_pointer=pointer;
          swap_pose();binding.release();window_->check_graphics();state.pose_dragging=true;
          if(updated) {state.pose_latency_ms=(now()-pointer.input_seconds)*1000;telemetry_.event("gizmo_proxy_present",{},state.pose_latency_ms);}
          publish_state();wait_pose();continue;
        }
      }
      if(powerpose_drag.active&&(powerpose_drag.press.generation!=current->generation||powerpose_drag.press.revision!=desired.revision||
        powerpose.cancelled||powerpose.serial!=powerpose_drag.press.serial||powerpose_selection!=window_->pose_selection||
        input_camera.epoch!=powerpose_drag.camera.epoch||window_->width!=powerpose_drag.width||window_->height!=powerpose_drag.height)) {
        powerpose_drag.active=false;state.pose_dragging=false;
      }
      if(powerpose.serial!=powerpose_serial&&(powerpose.moved||powerpose.cancelled)&&
         (powerpose.cancelled||powerpose.generation!=current->generation||powerpose.revision!=desired.revision||desired.revision==applied_revision)) {
        powerpose_serial=powerpose.serial;
        if(!gizmo_drag.active&&!pose_drag.active&&!powerpose.cancelled&&current==document&&powerpose.generation==current->generation&&
          powerpose.revision==desired.revision&&desired.revision==applied_revision&&powerpose.skin>=0&&powerpose.target>=0&&
          size_t(powerpose.skin)<current->skeletons.skins.size()&&size_t(powerpose.target)<current->catalog.targets.size()&&
          selection_generation==current->generation&&selected_target==powerpose.target&&!selections.empty()&&
          std::all_of(selections.begin(),selections.end(),[&](const auto &s){return s[0]==powerpose.target;})) {
          const auto &skin=current->skeletons.skins[powerpose.skin];const auto &target=current->catalog.targets[powerpose.target];
          if(skin.id==powerpose.instance&&skin.instance==target.instance) if(const auto *point=runtime::find_powerpose_point(powerpose.point)) {
            const auto &instance=render_scene.instances[skin.instance];const auto &mesh=render_scene.meshes[instance.mesh];
            const auto frame=group_target_frame(*group_source,size_t(powerpose.target),*group_frames);const auto loaded=group_frames->delta(group_frames->hierarchy.targets[powerpose.target])*group_source->loaded.scene.instances[skin.instance].transform;
            powerpose_drag.begin(skin,mesh,runtime->skin_source(powerpose.skin),desired.poses[powerpose.skin],runtime->effective_poses()[powerpose.skin],instance.transform,
              desired.values[powerpose.target].transform,runtime::bind_powerpose(skin,*point),powerpose,input_camera,window_->width,window_->height,runtime::pin_goals(pose_pins,powerpose.skin,instance.transform),&frame,loaded);
            if(powerpose_drag.active&&powerpose_drag.bound.figure)powerpose_drag.proxy=group_proxy(render_scene,proxy_excluded(powerpose.target),powerpose_drag.world);
            powerpose_selection=window_->pose_selection;
            if(sampling_.interaction_probe&&powerpose_drag.active) {powerpose_reference.clear();for(const auto &m:render_scene.meshes) powerpose_reference.push_back(m.positions);state.pose_restore_max_error=0;}
          }
        }
      }
      if(powerpose_drag.active) {
        state.pose_gizmo=false;
        const auto &skin=current->skeletons.skins[powerpose.skin];const auto begin=now();const bool updated=powerpose_drag.update(skin,powerpose);
        if(updated) {state.pose_solve_ms=(now()-begin)*1000;state.pose_error=powerpose_drag.result.error;state.pose_angle_error=powerpose_drag.result.angle_error_degrees;state.pose_previews=++pose_previews;telemetry_.event("powerpose_proxy_update",{},state.pose_solve_ms);}
        if(!powerpose.held) {
          if(powerpose_drag.moved&&powerpose_drag.changed()&&!powerpose.cancelled) {
            auto poses=desired.poses;state.pose_input=powerpose_drag.commit(skin,[&](const auto &input){poses[powerpose.skin]=input;return runtime->resolve_poses(desired.values,poses)[powerpose.skin];});
            state.pose_commit=++pose_commits;state.pose_generation=powerpose.generation;state.pose_revision=powerpose.revision;state.pose_skin=powerpose.skin;state.pose_joint=powerpose_drag.bound.joints.empty()?-1:powerpose_drag.bound.joints.front();
            state.pose_gizmo=false;state.pose_powerpose=true;state.pose_figure=powerpose_drag.bound.figure;state.pose_target=powerpose.target;state.pose_transform=powerpose_drag.transform;
            state.pose_error=powerpose_drag.result.error;state.pose_angle_error=powerpose_drag.result.angle_error_degrees;
            pose_recovery={true,true,powerpose.generation,powerpose.revision};clay_wait=true;telemetry_.event("powerpose_commit");
          }
          powerpose_drag.active=false;state.pose_dragging=false;
        } else if(powerpose_drag.moved) {
          if(!updated&&state.pose_dragging){wait_pose();continue;}
          move_revision=detail_revision=UINT64_MAX;
          if(!pose_paused) {session->set_pause(true);pose_paused=true;telemetry_.event("powerpose_preview_begin");}
          GLContext::Binding binding(window_->present_context);glViewport(0,0,window_->width,window_->height);
          const auto goal=powerpose_drag.bones.empty()?powerpose_drag.world.point({}):powerpose_drag.bones.front().second;
          draw_powerpose_body(goal);
          swap_pose();binding.release();window_->check_graphics();state.pose_dragging=true;state.pose_powerpose=true;state.pose_skin=powerpose.skin;
          if(updated) {state.pose_latency_ms=(now()-powerpose.input_seconds)*1000;telemetry_.event("powerpose_proxy_present",{},state.pose_latency_ms);}
          publish_state();wait_pose();continue;
        }
      }
      if(pose_drag.active&&(pose_drag.generation!=current->generation||pose_drag.revision!=desired.revision||pointer.cancelled||pointer.selection!=window_->pose_selection||pointer.serial!=pose_drag.press.serial||input_camera.epoch!=pose_drag.camera().epoch||window_->width!=state.width||window_->height!=state.height)) {
        pose_drag.active=false;state.pose_dragging=false;clicks=window_->clicks.load();
      }
      if(pointer.serial!=pose_serial&&!pose_recovery.active&&desired.revision==applied_revision) {
        pose_serial=pointer.serial;
        // 只使用按下时已经存在的单选身份；首次选中、Ctrl 多选和过期场景不能启动 IK。
        if(!gizmo_drag.active&&gizmo_consumed!=pointer.serial&&!powerpose_drag.active&&!pose_recovery.active&&ik_allowed&&pointer.held&&!pointer.cancelled&&!geometry_dirty&&current==document&&desired.revision==applied_revision&&
           selection_generation==current->generation&&pointer.selection==window_->pose_selection&&
           (clay_wait||(detail_revision==applied_revision&&input_camera.epoch==detail_camera)||
             (telemetry_.displayed_epoch.load()>=epoch&&!preview))&&selections.size()==1) {
          ir::Vec3 picked_point;
          const auto hit=picking.screen(input_camera,pointer.start_x,pointer.start_y,window_->width,window_->height,&picked_point);
          int hit_target=-1;for(size_t t=0;t<current->catalog.targets.size();++t) if(int(current->catalog.targets[t].instance)==hit.instance) hit_target=int(t);
          int skin_index=-1;for(size_t s=0;s<current->skeletons.skins.size();++s) if(int(current->skeletons.skins[s].instance)==hit.instance) skin_index=int(s);
          bool host=false;if(hit_target>=0) try {host=attachment_host(*current,size_t(hit_target))==size_t(hit_target);} catch(const std::exception &) {}
          if(runtime::ik_selection_allowed(selections.size(),selections.front()[0],hit_target,pointer.modified,skin_index>=0&&host)) {
            const auto &skin=current->skeletons.skins[size_t(skin_index)];const auto &instance=render_scene.instances[skin.instance];const auto &mesh=render_scene.meshes[instance.mesh];
            const auto region=runtime::hover_region(hit,int(skin.instance),selections.front()[1],regions);
            const int joint=region.joint>=0?region.joint:runtime::hit_joint(mesh,hit.triangle,skin);
            auto pins=runtime::pin_goals(pose_pins,skin_index,instance.transform);
            if(joint>=0) {pose_drag.begin(skin,mesh,runtime->skin_source(size_t(skin_index)),desired.poses[size_t(skin_index)],runtime->effective_poses()[size_t(skin_index)],instance.transform,joint,pointer,input_camera,window_->width,window_->height,std::move(pins),&picked_point);
              telemetry_.event(!pose_drag.active?"ik_rejected":pose_drag.surface_anchor?"ik_surface_anchor":"ik_joint_anchor",
                               {uint64_t(skin.instance),input_camera.epoch,joint});
              pose_drag.generation=current->generation;pose_drag.revision=desired.revision;pose_drag.skin=skin_index;pose_drag.target=hit_target;
            }
          }
        }
      }
      if(pose_drag.active) {
        state.pose_gizmo=false;state.pose_powerpose=false;
        const auto begin=now();const bool updated=pose_drag.update(pointer);
        if(updated) {state.pose_solve_ms=(now()-begin)*1000;state.pose_error=pose_drag.result.error;state.pose_angle_error=pose_drag.result.angle_error_degrees;state.pose_previews=++pose_previews;telemetry_.event("ik_proxy_update",{},state.pose_solve_ms);}
        if(!pointer.held) {
          if(pose_drag.moved&&!pointer.cancelled) {
            const auto finalize_begin=now();auto pose_inputs=desired.poses;
            state.pose_input=pose_drag.commit(current->skeletons.skins.at(pose_drag.skin),[&](const auto &input){pose_inputs.at(pose_drag.skin)=input;return runtime->resolve_poses(desired.values,pose_inputs).at(pose_drag.skin);});
            timing("ik_constraint_finalize",finalize_begin,pose_drag.revision);state.pose_error=pose_drag.result.error;state.pose_angle_error=pose_drag.result.angle_error_degrees;
            state.pose_commit=++pose_commits;state.pose_generation=pose_drag.generation;state.pose_revision=pose_drag.revision;state.pose_skin=pose_drag.skin;state.pose_joint=pose_drag.joint;
            state.pose_gizmo=false;state.pose_powerpose=false;state.pose_figure=false;state.pose_target=pose_drag.target;
            clicks=window_->clicks.load();telemetry_.event("ik_commit");
            pose_recovery={true,false,pose_drag.generation,pose_drag.revision};clay_wait=true;
          }
          pose_drag.active=false;state.pose_dragging=false;
        } else if(pose_drag.moved) {
          if(!updated&&state.pose_dragging){wait_pose();continue;}
          move_revision=detail_revision=UINT64_MAX;
          if(!pose_paused) {session->set_pause(true);pose_paused=true;telemetry_.event("ik_preview_begin");}
          GLContext::Binding binding(window_->present_context);glViewport(0,0,window_->width,window_->height);
          draw_ik_body();
          swap_pose();binding.release();window_->check_graphics();state.pose_dragging=true;state.pose_joint=pose_drag.joint;state.pose_skin=pose_drag.skin;
          if(updated) {state.pose_latency_ms=(now()-pointer.input_seconds)*1000;telemetry_.event("ik_proxy_present",{},state.pose_latency_ms);}
          publish_state();wait_pose();continue;
        }
      }
      if(pose_paused) {session->set_pause(ragdoll_clay||ragdoll_resume_pending||state.ragdoll_render_paused);pose_paused=false;telemetry_.event("ik_preview_end");}
      if(session->progress.get_error()) throw std::runtime_error(session->progress.get_error_message());
      std::string progress,detail;session->progress.get_status(progress,detail);
      progress+=" | "+detail;
      if(progress!=last_progress) {telemetry_.progress(progress);last_progress=progress;}
      if(display->failed()) throw GraphicsError(display->error());
      auto camera=window_->mailbox.latest();
      double section_start=sampling_.navigation_benchmark?now():0;
      auto navigation_timing=[&](const char *section){
        if(!sampling_.navigation_benchmark)return;
        const auto end=now();
        if(end-section_start>=.002){
          Frame f;f.epoch=camera.epoch;telemetry_.event(section,f,1000*(end-section_start));
        }
        section_start=end;
      };
      const bool size_changed=camera_width!=window_->width||camera_height!=window_->height;
      const bool edit_pending=desired.generation==current->generation&&desired.revision!=attempted_revision;
      // 移动时只提交相机。即使很小的人群网格也会让 Cycles 重新同步大型地图。
      // 后台算出的临时补点由呈现线程直接画在对应的相机帧上。
      // 降低容量立即回收历史记录。已挂载的额外几何超限时，在下一次停稳后卸下。
      if(const double mb=requested_cache_mb_.load();!physics_commit.valid()&&sampling_.view_cache_mb!=mb){
        sampling_.view_cache_mb=mb;
        adapter->skin_cache_limit(runtime::cache_bytes(mb));
      }
      bool crowd_ready=false,crowd_wait=false,crowd_preview=false;
      if(edit_pending||size_changed||crowd_dirty)crowd_supplement.clear();
      if(crowd_ground!=wanted_physics.ground_height){
        crowd_ground=wanted_physics.ground_height;
        if(std::any_of(desired.crowds.begin(),desired.crowds.end(),[](const auto &v){return v.second.project_ground;}))crowd_dirty=true;
      }
      if(!current->crowds.empty()&&(crowd_dirty||crowd_camera_epoch!=camera.epoch)&&!edit_pending&&
         !size_changed&&desired.revision==applied_revision){
        const double t=now();
        crowd_preview=!crowd_dirty&&(camera.navigating||t<camera.preview_until)&&t-crowd_preview_time>=.08&&
            crowd::LodWorker::moved(crowd_motion_view,camera);
        const bool settled=camera_epoch==camera.epoch&&!camera.navigating&&t-camera.input_seconds>=.05;
        if(crowd_preview||settled){
          auto &worker=crowd_preview?crowd_motion:crowd_lod;
          crowd_ready=worker.prepare({current->generation,applied_revision,camera.epoch,camera_width,camera_height,crowd_ground,crowd_preview},
              camera,crowd_view,current->crowds,desired.crowds,crowd_runtime,render_scene,pickable);
          if(crowd_preview&&crowd_ready){
            auto result=crowd_motion.take();
            crowd_motion_view=result->view;crowd_preview_time=t;crowd_ready=false;
            if(!result->error.empty())state.edit_error=result->error;
            else{
              crowd_supplement=std::move(result->supplement);
              state.crowd_preview_epoch=result->view.epoch;
              state.crowds=crowd_runtime.report;
              for(auto &item:result->items)state.crowds[item.id]=std::move(item.stats);
              Frame f;f.id=crowd_supplement.size()/3;f.epoch=result->view.epoch;
              telemetry_.event("crowd_preview",f,result->ms);
            }
          }
          // 滚轮间隔可先做完整计算，等输入确实停下且版本匹配才提交几何。
          crowd_wait=!crowd_preview&&(!crowd_ready||(!crowd_dirty&&t-camera.input_seconds<.25));
        }
        else if(!camera.navigating)crowd_wait=true;
      }
      // 已有近处网格时，停稳并看到导航帧后即可用新相机渲染完整分辨率。
      const bool retained=!physics_commit.valid()&&camera_epoch==camera.epoch&&!camera.navigating&&
        skin_lod.priority&&adapter->nearby_skin();
      const bool resume=retained&&now()-camera.input_seconds>=.05&&(!preview||telemetry_.displayed_epoch.load()>=epoch);
      // 只有机位在变时才允许合并。场景编辑、几何细化和分辨率变更必须按原顺序提交。
      const auto input_time=now();
      // 曲线半径需要重新发布预览几何，贴片模式只更新显示着色器。
      const bool view_changed=quality.percent!=applied_percent||
        (quality.hair.width!=applied_strand_width&&adapter->stats().curves!=0);
      const bool can_combine=navigation.ready()&&!physics_commit.valid()&&!queued.pending&&
        !edit_pending&&!editing&&!size_changed&&!view_changed&&input_time>=resize_until&&
        !clay_wait&&!ragdoll_clay&&!pose_recovery.active&&!refine_pending&&
        applied_revision==desired.revision&&gpu_revision==applied_revision;
      // 有人群批次时，首条输入也直接用实时几何。提交光追小图会同步等上一次采样取消。
      const bool combine_camera=can_combine&&camera.epoch!=camera_epoch&&
        navigation_switch.coalesce(camera,input_time,navigation.has_crowds()||navigation.ray_traced());
      const bool settled=can_combine&&navigation_switch.settled(camera,input_time);
      const bool pressed=camera.navigating&&camera.epoch==traced_camera&&!preview;
      const bool navigation_preview=(camera.needs_preview(camera_epoch,input_time)&&!resume&&!settled&&!pressed)||
        size_changed||input_time<resize_until||crowd_wait||crowd_preview;
      bool wanted_preview=navigation_preview||(!clay_wait&&!pose_recovery.active&&((edit_affects_render&&(editing||now()<preview_until))||
        (edit_pending&&!state.pending_payloads&&state.resource_error.empty())));
      if(clay_wait)wanted_preview=false;
      const bool quality_changed=!ragdoll_clay&&(wanted_preview!=preview||view_changed);
      ir::Delta delta;bool new_render_edit=false,subdivision_edit=false,material_layout_edit=false,refinement_finished=false;
      const bool crowd_pending=crowd_ready&&!navigation_preview;
      std::unique_ptr<crowd::LodWorker::Result> crowd_result;
      ir::Delta crowd_delta;
      const bool city_pending=!current->cities.empty()&&!navigation_preview&&city_camera_epoch!=camera.epoch;
      const auto current_waters=water::effective(*current,desired);
      const bool automatic_water=std::any_of(current_waters.begin(),current_waters.end(),[](const auto &w){return !w->config.manual_lod;});
      const bool water_pending=!freeze_water_lod&&!current_waters.empty()&&!navigation_preview&&
        (water_revision!=desired.revision||(automatic_water&&water_camera_epoch!=camera.epoch));
      std::vector<ir::SubdivisionSettings> previous_subdivision;
      // 进入预览时允许取消尚未出图的完整渲染；预览之间仍等待出图，防止连续输入饿死渲染。
      if(!combine_camera&&(quality_changed || size_changed || camera.epoch!=camera_epoch || edit_pending || city_pending || crowd_pending || water_pending) &&
         (ragdoll_clay||edit_pending||clay_wait||view_changed||(wanted_preview&&!preview)||(settled&&camera.epoch!=camera_epoch)||((telemetry_.displayed_epoch.load()>=epoch||
           (pose_recovery.active&&display->drawn_frame().epoch>=epoch))&&session->ready_to_reset()))) {
        if(desired.generation==current->generation && desired.revision!=attempted_revision && now()>=cloud_edit_until) {
          try {
            const auto prepare_begin=now();
            auto values=scene_properties(*current,desired,group_frames->hierarchy);
            const auto resources=runtime->prepare(values,desired.poses,retry_payloads);
            timing("edit_prepare",prepare_begin,desired.revision);
            retried=retry;
            state.pending_payloads=resources.pending;state.resource_error=resources.error;
            if(!resources.pending&&resources.error.empty()) {
            attempted_revision=desired.revision;const auto evaluate_begin=now();
            for(const auto &mesh:render_scene.meshes) previous_subdivision.push_back(mesh.subdivision);
            subdivision_edit=apply_subdivision_levels(render_scene,desired.subdivision_levels);
            diagnostics::LoadProfile profile;diagnostics::active=&profile;
            try {delta=runtime->evaluate(values,desired.poses,desired.abdomen_compression);apply_instance_node_visibility(*current,desired,render_scene,group_frames->hierarchy,&delta);apply_local_shadow_groups(*current,desired,render_scene,&delta);} catch(...) {diagnostics::active=nullptr;throw;}
            diagnostics::active=nullptr;timing("edit_evaluate",evaluate_begin,desired.revision);
            if(refine_enabled&&(refine_pending||runtime->needs_refinement(delta))) {
              refine_ticket=refiner.request(runtime_document,desired,refine_frames,&delta,editing,std::move(values),true);
              refine_revision=desired.revision;refine_pending=refine_waiting_for_clay=true;
            }
            for(const auto &[name,value]:profile.timings) {Frame f;f.id=desired.revision;telemetry_.event(name.c_str(),f,value.seconds*1000);}
            if(!previous_positions.empty()) {
              std::erase_if(delta.meshes,[&](const auto &edit) {const auto &old=previous_positions.at(edit.index);return old.size()==edit.positions.size()&&std::equal(old.begin(),old.end(),edit.positions.begin(),[](auto a,auto b){return a.x==b.x&&a.y==b.y&&a.z==b.z;});});previous_positions.clear();
            }
            auto lights=group_lights(*group_source,render_scene,group_frames->hierarchy,desired.lights,runtime->effective_poses(),&*group_frames);
            for(size_t l=0;l<lights.size();++l) {
              const auto &a=lights[l],&b=render_scene.lights[l];
              if(a.transform.value!=b.transform.value||a.power.x!=b.power.x||a.power.y!=b.power.y||a.power.z!=b.power.z||a.width!=b.width||a.height!=b.height) delta.lights.push_back({uint32_t(l),a});
            }
            render_scene.lights=std::move(lights);
            if(render_scene.options!=desired.options) {
              if(render_scene.options.environment!=desired.options.environment||render_scene.options.environment_file!=desired.options.environment_file||render_scene.options.backdrop!=desired.options.backdrop) delta.options=desired.options;
              render_scene.options=desired.options;display->set_options(desired.options);
            }
            if(desired.material_overrides!=applied_materials){
              material_layout_edit=apply_material_overrides(render_scene,current->loaded.scene,desired.material_overrides,&delta);
              applied_materials=desired.material_overrides;
            }
            water::materials(water::effective(*current,desired),render_scene,&delta);
            if(desired.instance_ground!=applied_instance_ground||!group_frames->hierarchy.groups.empty()){const auto bases=group_instance_bases(*group_source,render_scene,group_frames->hierarchy,runtime->effective_poses(),&*group_frames);apply_instance_ground(render_scene,current->loaded.scene,desired.instance_ground,&delta,&bases);applied_instance_ground=desired.instance_ground;}
            cloud_runtime.apply(*current,cloud::effective(*current,desired),render_scene,&delta);
            const bool scene_changed=!delta.local_shadows.empty()||material_layout_edit||!delta.materials.empty()||
              subdivision_edit||delta.options||!delta.meshes.empty()||!delta.instances.empty()||!delta.visibility.empty()||
              !delta.lights.empty()||!delta.grafts.empty()||!delta.masks.empty();
            new_render_edit=refine_pending||scene_changed;
            // 滑杆来回移动时中间的输入可能被合并。若最终网格和材质都没变，
            // 保留相同机位的预览，并以新版本确认首帧，避免精修线程一直等待。
            const bool same_preview=!scene_changed&&!pose_recovery.active&&!ragdoll_clay&&
              !physics_display_wait&&!size_changed&&camera.epoch==applied_view.epoch&&
              (move_revision==applied_revision||detail_revision==applied_revision);
            if(same_preview){
              if(move_revision==applied_revision)move_revision=desired.revision;
              if(detail_revision==applied_revision)detail_revision=desired.revision;
              telemetry_.event("edit_material_unchanged",{desired.revision,camera.epoch});
            }
            // FK、形态滑杆和撤销也可能只改变同一角色的控制点。多角色、显隐、
            // 拓扑或材质一起变化时，旧快照不足以描述新场景，改画当前编辑网格。
            if(!same_preview)deform_target=-1;
            if(!same_preview&&!material_layout_edit&&!subdivision_edit&&!delta.options&&
               delta.materials.empty()&&delta.visibility.empty()&&delta.grafts.empty()&&delta.masks.empty()&&delta.lights.empty()){
              if(pose_recovery.active&&!state.pose_figure&&desired.revision==pose_recovery.revision+1)
                deform_target=state.pose_target;
              else if(!delta.meshes.empty())for(size_t t=0;t<current->catalog.targets.size();++t){
                const auto &target=current->catalog.targets[t];
                const auto &object=render_scene.instances[target.instance];
                if(!object.visible||!target.conform_target.empty()||
                    std::none_of(delta.meshes.begin(),delta.meshes.end(),[&](auto &m){return m.index==object.mesh;})||
                    (!target.character&&!skin::figure(render_scene.meshes[object.mesh])))continue;
                if(deform_target>=0){deform_target=-1;break;}
                deform_target=int(t);
              }
            }
            edit_affects_render=new_render_edit;applied_revision=desired.revision;if(!new_render_edit&&!queued.pending)gpu_revision=applied_revision;state.edit_error.clear();}
          }
          catch(const std::exception &e) {
            for(size_t m=0;m<previous_subdivision.size();++m) render_scene.meshes[m].subdivision=previous_subdivision[m];
            subdivision_edit=false;attempted_revision=desired.revision;state.edit_error=e.what();
          }
        }
        if(camera.epoch!=camera_epoch||size_changed) {delta.camera=render_camera(camera,window_->width,window_->height);render_scene.camera=*delta.camera;applied_view=camera;camera_epoch=camera.epoch;camera_width=window_->width;camera_height=window_->height;}
        if(size_changed&&!current->crowds.empty())crowd_dirty=true;
        if(!current->crowds.empty()&&edit_pending&&applied_revision==desired.revision){
          if(crowd_runtime.changed(desired.crowds,render_scene,delta))crowd_dirty=true;
        }else if(crowd_pending){
          const auto begin=now();
          crowd_result=crowd_lod.take();
          crowd_motion_view=crowd_view=crowd_result->view;
          crowd_camera_epoch=camera.epoch;crowd_dirty=false;
          if(!crowd_result->error.empty())state.edit_error=crowd_result->error;
          else {
            if(!crowd_result->items.empty())telemetry_.event("crowd_lod",{},crowd_result->ms);
            for(auto &item:crowd_result->items){
              crowd_runtime.remember(item.id,item.config,item.world,item.library,crowd_result->key.ground_height,
                                     crowd_result->geometry.camera,item.request);
              if(!crowd_runtime.install(item.id,render_scene.meshes[item.mesh],crowd_result->geometry.meshes[item.mesh],
                  std::move(item.stats),item.ranges))continue;
              queued.dynamic_mesh(item.mesh);
              crowd_delta.meshes.push_back({item.mesh,{}});
            }
            state.crowds=crowd_runtime.report;
            if(!crowd_delta.meshes.empty()){
              new_render_edit=true;
              timing("crowd_install",begin,applied_revision);
            }
          }
        }
        if(!current->cities.empty()&&(edit_pending||(!navigation_preview&&(city_pending||size_changed)))){const auto count=delta.visibility.size();material_layout_edit=city_runtime.apply(render_scene,desired.city_views,&delta)||material_layout_edit;state.city=city_runtime.stats;city_camera_epoch=camera.epoch;new_render_edit=new_render_edit||material_layout_edit||count!=delta.visibility.size();}
        if(!freeze_water_lod&&!current->waters.empty()&&!navigation_preview&&applied_revision==desired.revision&&(water_pending||edit_pending)){
          const auto eye=camera.eye();std::vector<water::LodWorker::Input> inputs;
          for(const auto &w:water::effective(*current,desired))for(const auto &i:render_scene.instances)if(i.visible&&i.id==w->id+"/surface")inputs.push_back({w,i.mesh,ir::inverse(i.transform).point({eye.x,eye.y,eye.z})});
          water_ticket=water_lod.request(std::move(inputs));water_revision=applied_revision;water_camera_epoch=camera.epoch;
        }
        // 色调等仅影响显示的编辑保留累计采样；真实场景修改才启动编辑预览。
        // 相机触发的水体 LOD／城市显隐更新仍属于导航，等待期间保留光追预览。
        // 实例变换和单角色形变优先使用已有的细分材质预览。
        const bool camera_only_update=!edit_pending&&!editing&&!pose_recovery.active&&desired.revision==gpu_revision&&!clay_wait;
        wanted_preview=navigation_preview||(!clay_wait&&!pose_recovery.active&&edit_affects_render&&(editing||now()<preview_until||(!camera_only_update&&new_render_edit)));
        if(!camera_only_update&&(refine_pending||!delta.meshes.empty()||!delta.instances.empty()||!delta.visibility.empty()||!delta.grafts.empty()||!delta.masks.empty()))clay_wait=true;
        if(clay_wait)wanted_preview=false;
        if(subdivision_edit&&queued_subdivision_before.empty())queued_subdivision_before=previous_subdivision;
        if(quality_changed||new_render_edit||delta.camera)queued.merge(delta,subdivision_edit||material_layout_edit);
        state.applied_revision=applied_revision;
      }
      if(auto result=water_lod.take();result&&result->ticket==water_ticket&&water_revision==desired.revision&&(!automatic_water||water_camera_epoch==camera.epoch)){
        if(!result->error.empty())state.edit_error=result->error;
        else {ir::Delta water_delta;for(const auto &[index,mesh]:result->meshes){auto &old=render_scene.meshes.at(index);
          if(old.positions==mesh->positions&&old.triangles==mesh->triangles&&old.water_foam==mesh->water_foam)continue;
          old=*mesh;water_delta.meshes.push_back({index,old.positions});queued.dynamic_mesh(index);
        }if(!water_delta.meshes.empty()){queued.merge(water_delta);for(auto &edit:water_delta.meshes){std::erase_if(delta.meshes,[&](const auto &v){return v.index==edit.index;});delta.meshes.push_back(std::move(edit));}}
        Frame frame;frame.id=water_revision;telemetry_.event("water_lod",frame,result->seconds*1000);}
      }
      if(!current->liquids.empty()&&!physics_commit.valid()) {
        decltype(displayed_liquids) latest;
        {std::lock_guard lock(mutex_);if(snapshot_.generation==current->generation)latest=liquid_frames_;}
        for(const auto &[id,mesh]:latest) {
          if(displayed_liquids[id]==mesh)continue;
          const auto it=std::find_if(render_scene.instances.begin(),render_scene.instances.end(),[&](const auto &v){return v.id==id+"/surface";});
          if(it==render_scene.instances.end())continue;
          render_scene.meshes[it->mesh]=*mesh;displayed_liquids[id]=mesh;
          std::erase_if(delta.meshes,[&](const auto &v){return v.index==it->mesh;});
          delta.meshes.push_back({it->mesh,mesh->positions});geometry_dirty=true;
          queued.merge(delta,true);
        }
      }
      // Apply only the current snapshot's complete deformation. Preview remains
      // editable while the independent CPU worker resolves clothing collisions.
      // 前台求值已接受手势。先交接预览，再决定是否允许正式提交清空队列。
      // 这样松手帧尚未绘制时也能用最新实例矩阵补画，后台精修同样先等首帧。
      finish_pose();
      const bool first_clay_pending=clay_wait&&!pose_recovery.active&&!physics_display_wait&&clay_revision!=applied_revision;
      if(refine_pending&&refine_waiting_for_clay&&!first_clay_pending){refiner.clay_presented(refine_ticket);refine_waiting_for_clay=false;}
      if(refine_pending&&refine_revision==desired.revision&&!first_clay_pending)if(auto result=refiner.take();result&&result->ticket==refine_ticket) {
        if(!result->error.empty()){state.edit_error=result->error;refine_pending=false;queued.clear();}
        else {
          for(auto &edit:result->geometry.meshes) {
            auto &mesh=render_scene.meshes.at(edit.index);
            // 顶点精修不能修改拓扑。期间若有独立批次替换网格，保留新网格，
            // 避免污染前台场景后又把无效 Delta 提交给 Cycles。
            if(mesh.dynamic_palette||mesh.positions.size()!=edit.positions.size()){
              telemetry_.event("refine_stale_mesh",{edit.index,refine_revision});
              continue;
            }
            if(mesh.positions==edit.positions)continue;
            mesh.positions=edit.positions;
            auto found=std::find_if(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==edit.index;});
            if(found==delta.meshes.end())delta.meshes.push_back(std::move(edit));else *found=std::move(edit);
          }
          for(const auto &edit:result->geometry.instances)if(render_scene.instances.at(edit.index).transform!=edit.transform) {
            render_scene.instances[edit.index].transform=edit.transform;
            auto found=std::find_if(delta.instances.begin(),delta.instances.end(),[&](const auto &e){return e.index==edit.index;});
            if(found==delta.instances.end())delta.instances.push_back(edit);else *found=edit;
          }
          if(!desired.instance_ground.empty()||!group_frames->hierarchy.groups.empty()) {
            const auto bases=group_instance_bases(*group_source,render_scene,group_frames->hierarchy,runtime->effective_poses(),&*group_frames);
            apply_instance_ground(render_scene,current->loaded.scene,desired.instance_ground,&delta,&bases);
          }
          cloud_runtime.apply(*current,cloud::effective(*current,desired),render_scene,&delta);
          refined_collision=result->collision;refine_pending=false;refinement_finished=true;gizmo_revision=UINT64_MAX;queued.merge(delta);clay_wait=true;
          Frame f;f.id=refine_revision;telemetry_.event("edit_refine",f,result->seconds*1000);
          for(const auto &[name,value]:result->profile.timings)telemetry_.event(("refine/"+name).c_str(),f,value.seconds*1000);
        }
      }
      // 平移期间暂停旧位置的采样。连续单步调参也用已有的编辑预览窗口合并提交，
      // 只推迟正式渲染，每次输入仍在本轮绘制最新变换。
      const bool combine_transform=clay_wait&&!ragdoll_clay&&!pose_recovery.active&&queued.pending&&
        !queued.synchronize&&queued.dynamic_meshes.empty()&&(editing||now()<preview_until)&&
        navigation.can_place(current->generation,queued.delta);
      // 拖动期间只更新预览。松手后尝试提交，锁繁忙时保留最新 Delta，下一轮继续处理输入。
      auto submit_geometry=[&]{
        if(ragdoll_clay||refine_pending||physics_commit.valid()||!queued.pending||(clay_wait&&editing)||combine_transform)return;
        if(queued.delta.camera&&!clay_wait&&
           camera_epoch!=window_->mailbox.latest().epoch)return;
        {std::lock_guard lock(mutex_);if(document_!=group_source||snapshot_.generation!=desired.generation||snapshot_.revision!=applied_revision||now()<cloud_edit_until_)return;}
        thread_scoped_lock lock(session->scene->mutex,std::try_to_lock);
        if(lock.owns_lock()) {
          const auto begin=now();if(!queued.synchronize&&!queued.dynamic_meshes.empty()){
            if(!adapter->update_dynamic_meshes(render_scene,queued.dynamic_meshes))queued.synchronize=true;
            else {
              const auto submitted=[&](const auto &e){return std::find(queued.dynamic_meshes.begin(),queued.dynamic_meshes.end(),e.index)!=queued.dynamic_meshes.end();};
              std::erase_if(queued.delta.meshes,submitted);
              std::erase_if(queued.delta.masks,submitted);
            }
            const bool water=std::any_of(queued.dynamic_meshes.begin(),queued.dynamic_meshes.end(),[&](auto m){return !render_scene.meshes[m].dynamic_palette;});
            timing(water?"water_adapter":"crowd_adapter",begin,applied_revision);
          }
          if(queued.synchronize){
            navigation.actors(current->skeletons.skins);
            try{adapter->synchronize(render_scene);}catch(const std::exception &e){for(size_t m=0;m<queued_subdivision_before.size();++m)render_scene.meshes[m].subdivision=queued_subdivision_before[m];state.edit_error=e.what();adapter->apply(queued.delta);}
            ir::Delta camera_only;camera_only.camera=queued.delta.camera;adapter->apply(camera_only);
          }else adapter->apply(queued.delta,navigation_preview,camera.distance);
          timing("adapter_apply",begin,applied_revision);
          // 已有实时画面时直接恢复正常分辨率，跳过不会显示的光追小图。
          const bool first_view=queued.delta.camera&&skin_lod.priority&&!active_skin.empty()&&!edit_pending&&
            !navigation_switch.settled(camera,now());
          set_quality(!clay_wait&&(wanted_preview||first_view));session->dfv_requested_epoch=++epoch;session->reset(params,buffers);gpu_revision=applied_revision;queued.clear();
          queued_subdivision_before.clear();
          Frame f;f.epoch=epoch;f.id=gpu_revision;f.width=buffers.width;f.height=buffers.height;telemetry_.event("edit_reset",f);
        }
      };
      if(!first_clay_pending)submit_geometry();
      // 续拖时不让上个视角继续累积大图。停止输入后先提交最终相机，再唤醒光追。
      const bool pause_navigation=(combine_camera&&!preview)||combine_transform;
      if(pause_navigation!=navigation_paused){
        navigation_paused=pause_navigation;
        session->set_pause(navigation_paused||ragdoll_clay||ragdoll_resume_pending||state.ragdoll_render_paused);
        // 新机位或已排队的实例变换一定会重置采样。旧机位正在执行的路径也可以
        // 提前退出，不在呈现线程同步等待整次采样。可取消的操作仍只暂停。
        if(navigation_paused&&(combine_transform||navigation.ray_traced())&&session->dfv_interrupt_obsolete())
          telemetry_.event("navigation_interrupt",{applied_revision,epoch});
      }
      navigation_timing("navigation_submit_cpu");
      // 物理提交期间适配器由提交线程独占。只消费最新成功应用的角色参数。
      if(!physics_commit.valid()&&sampling_.skin_lod!=skin_lod){
        adapter->skin_lod(skin_lod);sampling_.skin_lod=skin_lod;
        skin_start=0;telemetry_.event("micro_lod");
      }
      if(!physics_commit.valid()&&skin_revision!=applied_revision&&applied_revision==desired.revision){
        auto profiles=skin_profiles(*current,desired);
        if(profiles!=active_skin){
          active_skin=std::move(profiles);window_->micro_skin=!active_skin.empty();
          adapter->skin_options(active_skin,current->loaded.scene);
          skin_idle_after=now()+.12;skin_start=0;telemetry_.event("micro_settings");
        }
        skin_revision=applied_revision;
      }
      // 停稳后与首帧渲染并行准备几何。挂载仍等完整分辨率首帧呈现，
      // 移动时立即取消旧任务，细分和采样不会持有 Cycles 场景锁。
      const auto &waiting=queued.delta;
      const bool prefetch=skin_lod.priority&&!active_skin.empty()&&queued.pending&&waiting.camera&&
        !queued.synchronize&&queued.dynamic_meshes.empty()&&!waiting.options&&waiting.materials.empty()&&
        waiting.meshes.empty()&&waiting.instances.empty()&&waiting.visibility.empty()&&waiting.grafts.empty()&&
        waiting.masks.empty()&&waiting.local_shadows.empty()&&waiting.lights.empty();
      if(!physics_commit.valid()&&(adapter->skin_pending()||prefetch)){
        if(skin_camera_epoch!=camera.epoch){
          skin_camera_epoch=camera.epoch;skin_start=0;priority_epoch=priority_camera=0;
        }
        const bool settling=skin_lod.priority&&!camera.navigating&&camera_epoch==camera.epoch&&
          now()<camera.preview_until&&!size_changed&&now()>=resize_until&&!crowd_wait&&!crowd_preview;
        const bool input=(navigation_preview&&!settling)||edit_pending||editing||pose_drag.active||powerpose_drag.active||
          gizmo_drag.active||camera.epoch!=window_->mailbox.latest().epoch;
        if(input){
          adapter->cancel_skin();skin_start=0;priority_epoch=priority_camera=0;
        }else if(!ragdoll_clay&&(!clay_wait||detail_revision==applied_revision)&&!refine_pending&&!pose_recovery.active&&(!preview||settling||prefetch)&&
                 (!queued.pending||prefetch)&&
                 camera_epoch==camera.epoch&&applied_revision==desired.revision&&
                 now()>=std::max(skin_idle_after,camera.input_seconds+(prefetch?.065:skin_lod.priority?.015:.19))){
          if(!skin_start){skin_start=now();telemetry_.event("micro_prepare");}
          if(adapter->prepare_skin(prefetch?&*waiting.camera:nullptr)&&!prefetch&&!preview&&(telemetry_.displayed_epoch.load()>=epoch||
             (adapter->cached_skin_ready()&&session->ready_to_reset()))){
            thread_scoped_lock lock(session->scene->mutex,std::try_to_lock);
            if(lock.owns_lock()){
              bool stale=window_->mailbox.latest().epoch!=camera.epoch;
              {std::lock_guard guard(mutex_);stale|=document_!=group_source||snapshot_.revision!=applied_revision||
                requested_render_quality_!=static_cast<const RenderQuality &>(sampling_)||requested_skin_lod_!=sampling_.skin_lod;}
              if(stale)adapter->cancel_skin();
              else{
                const bool intermediate=adapter->skin_preview_ready();
                timing(intermediate?"micro_preview_ready":"micro_ready",skin_start,applied_revision);
                state.skin_build_ms=1000*(now()-skin_start);state.skin_commit_ms=0;
                const auto begin=now();
                if(adapter->commit_skin()){
                  session->dfv_requested_epoch=++epoch;session->reset(params,buffers);
                  skin_upload=epoch;
                  timing(intermediate?"micro_preview_commit":"micro_commit",begin,applied_revision);
                  priority_epoch=intermediate?epoch:0;priority_camera=intermediate?camera.epoch:0;
                  priority_input=camera.input_seconds;
                  state.skin_commit_ms=1000*(now()-begin);
                }
              }
            }
          }
        }
      }
      state.skin_pending=physics_commit.valid()||adapter->skin_pending();
      navigation_timing("navigation_skin_cpu");
      if(!state.skin_pending)skin_start=0;
      RenderProbe probe;{std::lock_guard lock(mutex_);probe=probe_;}
      if(!refine_pending) {
        std::deque<RagdollRequest> actors;
        {std::lock_guard lock(mutex_);while(!ragdoll_requests_.empty()){
          const auto &front=ragdoll_requests_.front();
          if(front.generation==current->generation&&front.revision>applied_revision)break;
          actors.push_back(std::move(ragdoll_requests_.front()));ragdoll_requests_.pop_front();
        }}
        for(auto &request:actors)try{
          if(request.generation!=current->generation||request.revision!=applied_revision)throw std::runtime_error("布娃娃输入场景已改变");
          runtime::RagdollInputs in;const auto s=current->formulas.graphs.at(request.target).skin;
          in.skin=std::shared_ptr<const runtime::Skin>(current,&current->skeletons.skins.at(s));
          in.input=runtime->input_poses().at(s);in.effective=runtime->effective_poses().at(s);
          in.resolve_pose=runtime->actor_pose_resolver(request.target);
          in.skin_source=runtime->skin_source(s);in.world=render_scene.instances.at(in.skin->instance).transform;
          for(auto i:request.obstacles){const auto &obj=render_scene.instances.at(i);if(!obj.visible)continue;
            const auto &mesh=render_scene.meshes.at(obj.mesh);runtime::RagdollCollider collider;collider.world=obj.transform;
            collider.mesh.positions=mesh.positions;for(const auto &tri:mesh.triangles)if(mesh.draws(tri))collider.mesh.triangles.push_back(tri);
            if(!collider.mesh.triangles.empty())in.colliders.push_back(std::move(collider));
          }
          request.result.set_value(std::move(in));
        }catch(...){request.result.set_exception(std::current_exception());}
        std::deque<LiquidRequest> ready;
        {std::lock_guard lock(mutex_);while(!liquid_requests_.empty()){
          auto &front=liquid_requests_.front();
          if(front.generation==current->generation&&front.revision>applied_revision)break;
          ready.push_back(std::move(front));liquid_requests_.pop_front();
        }}
        for(auto &request:ready)try{
          if(request.generation!=current->generation||request.revision!=applied_revision)throw std::runtime_error("场景已改变，请重新启动液体模拟");
          request.result.set_value(liquid::inputs(render_scene,request.system));
        }catch(...){request.result.set_exception(std::current_exception());}
      }
      // 退出编辑时先呈现一张光追画面，再为仍在后台运行的批量解算暂停渲染。
      const bool hold_ragdoll=!shutdown_capture&&ragdoll_hold_generation_.load()==current->generation&&!ragdoll_return_frame&&
        !refine_pending&&(ragdoll_clay||!queued.pending)&&!physics_commit.valid()&&!pose_recovery.active&&desired.revision==applied_revision;
      if(hold_ragdoll!=state.ragdoll_render_paused){
        session->set_pause(ragdoll_clay||ragdoll_resume_pending||hold_ragdoll);state.ragdoll_render_paused=hold_ragdoll;
        if(hold_ragdoll)++state.ragdoll_holds;
        telemetry_.event(hold_ragdoll?"ragdoll_render_pause":"ragdoll_render_resume");
      }
      if(hold_ragdoll&&!ragdoll_clay){
        publish_state();
        std::unique_lock lock(mutex_);
        while(!stop.stop_requested()&&ragdoll_requests_.empty()&&(!capture_||capture_->layer!=CaptureLayer::shutdown_thumbnail)&&snapshot_.revision==desired.revision&&
              snapshot_.generation==current->generation&&ragdoll_hold_generation_.load()==current->generation&&!ragdoll_view_.clay)
          edit_wake_.wait_for(lock,std::chrono::milliseconds(50));
        continue;
      }
      std::unique_ptr<WaterRequest> water_request;
      {std::lock_guard lock(mutex_);if(water_request_&&(water_request_->generation!=current->generation||water_request_->revision<=applied_revision))water_request=std::move(water_request_);}
      if(water_request){try{
        if(water_request->generation!=current->generation||water_request->revision!=applied_revision)throw std::runtime_error("海岸线输入已改变，请重算");
        const auto begin=now();water_request->result.set_value(water::inputs(*current,render_scene,water_request->water));timing("water_inputs",begin,applied_revision);
      }catch(...){water_request->result.set_exception(std::current_exception());}}
      if(!ragdoll_clay&&!ragdoll_resume_pending&&!physics_commit.valid()&&probe.serial!=state.probe_serial&&session->ready_to_reset()) {
        freeze_water_lod=probe.freeze_water_lod;water_lod.cancel();water_ticket=0;water_camera_epoch=0;
        ir::Delta experiment;
        for(uint32_t i=0;i<render_scene.materials.size();++i) {
          auto material=render_scene.materials[i];
          if(probe.matte_water&&material.water){material.water.reset();material.transmission=0;material.roughness=1;material.specular=0;}
          if(probe.disable_sss) {material.subsurface=0;if(!material.thin_walled) material.translucency_texture=-1;}
          if(probe.disable_bump) {material.bump_texture=-1;material.normal_texture=-1;}
          experiment.materials.push_back({i,material});
        }
        for(uint32_t i=0;i<render_scene.instances.size();++i) {
          const auto &instance=render_scene.instances[i];
          experiment.visibility.push_back({i,instance.visible&&std::find(probe.hidden.begin(),probe.hidden.end(),instance.id)==probe.hidden.end()});
        }
        {thread_scoped_lock lock(session->scene->mutex);adapter->apply(experiment);
          session->scene->integrator->set_transparent_max_bounce(probe.transparent_bounces);
          session->scene->integrator->tag_update(session->scene.get(),Integrator::UPDATE_ALL);
          session->dfv_requested_epoch=++epoch;session->reset(params,buffers);}
        state.probe_serial=probe.serial;Frame f;f.id=probe.serial;f.epoch=epoch;telemetry_.event("render_probe",f);
      }
      if(!ragdoll_clay&&!physics_commit.valid()&&physics_prepared&&now()-physics_last_commit>=1.0/physics_options.refresh_hz&&display->drawn_frame().id!=physics_last_render_frame&&!queued.pending&&!editing&&!navigation_preview&&!pose_recovery.active&&!pose_drag.active&&!powerpose_drag.active&&!gizmo_drag.active&&!clay_wait&&desired.revision==applied_revision){
        physics_last_commit=now();physics_last_render_frame=display->drawn_frame().id;
        physics_installing=std::move(physics_prepared);physics_commit_ticket=physics_ticket;const auto ticket=physics_commit_ticket;const auto requested=++epoch;
        auto *engine=session.get();auto *bridge=adapter.get();auto result=physics_installing->result;auto settings=params;auto dimensions=buffers;
        physics_commit=std::async(std::launch::async,[engine,bridge,result,settings,dimensions,requested,ticket,&physics_ticket]{
          SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);thread_scoped_lock lock(engine->scene->mutex);
#ifdef DFV_PHYSICS_TEST
          // 延长持锁的提交阶段，验收相机及新编辑仍能立即响应。
          std::this_thread::sleep_for(std::chrono::milliseconds(600));
#endif
          const bool committed=ticket==physics_ticket.load();if(committed)bridge->apply(result->delta);
          // 即使取消也完成已预留的显示代次，避免同几何场景切换永远等待旧帧。
          engine->dfv_requested_epoch=requested;engine->reset(settings,dimensions);return committed;
        });
        physics_display_wait=true;physics_display_camera=camera.epoch;physics_display_ticket=ticket;
        clay_wait=true;state.physics_busy=true;publish_state();continue;
      }
      GLContext::Binding binding(window_->present_context);
      display->set_reconstruction(quality.reconstruction);
      display->set_sharpen(quality.sharpen);
      // 人群 LOD 在下方才并入 delta。单独记录普通几何变化，避免每次停稳都卸载整套导航资源。
      const bool scene_geometry_dirty=geometry_dirty||!delta.meshes.empty()||!delta.instances.empty()||!delta.visibility.empty()||!delta.masks.empty();
      const bool placement_only=!geometry_dirty&&!delta.instances.empty()&&delta.meshes.empty()&&
        delta.visibility.empty()&&delta.masks.empty()&&delta.materials.empty()&&delta.grafts.empty()&&
        delta.lights.empty()&&!delta.options&&!subdivision_edit&&!material_layout_edit;
      const bool bounds_dirty=scene_geometry_dirty||!crowd_delta.meshes.empty();
      for(auto &[target,points]:state.hd_graft_surfaces){
        const auto m=render_scene.instances.at(current->catalog.targets[target].instance).mesh;
        if(!points||geometry_dirty||std::any_of(delta.meshes.begin(),delta.meshes.end(),[m](const auto &edit){return edit.index==m;}))
          points=std::make_shared<const std::vector<ir::Vec3>>(render_scene.meshes[m].positions);
      }
      bool picking_changed=false;if(pick_revision!=desired.revision){picking_changed=refresh_pickable(*current,desired,render_scene,false);pick_revision=desired.revision;}
      if(!crowd_delta.meshes.empty()&&!geometry_dirty){
        overlay.swap_delta(crowd_result->overlay,render_scene,crowd_delta);
        picking.swap_delta(crowd_result->picking,render_scene,crowd_delta);
        // 旧高亮缓冲只能在呈现上下文中释放。
        crowd_result->overlay.release();
      }
      if(geometry_dirty) {instance_groups.emplace(render_scene);auto begin=now();overlay.update(render_scene,regions,&runtime->attachment_previews());timing("overlay_update",begin,applied_revision);begin=now();picking.update(render_scene,pickable);timing("picking_update",begin,applied_revision);geometry_dirty=false;}
      else if(bounds_dirty) {auto begin=now();overlay.apply(render_scene,regions,delta);timing("overlay_update",begin,applied_revision);begin=now();picking.apply(render_scene,delta);timing("picking_update",begin,applied_revision);}
      delta.meshes.insert(delta.meshes.end(),crowd_delta.meshes.begin(),crowd_delta.meshes.end());
      if(picking_changed)picking.set_pickable(render_scene,pickable);
      if(bounds_dirty||refinement_finished)overlay.follow_attachments(render_scene,runtime->attachment_previews(),refine_pending);
      if(sampling_.interaction_probe&&bounds_dirty) {
        const bool all=state.mesh_hashes.size()!=render_scene.meshes.size();state.mesh_hashes.resize(render_scene.meshes.size());
        for(size_t m=0;m<render_scene.meshes.size();++m) if(all||std::any_of(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==m;})) {
          uint64_t hash=14695981039346656037ull;for(auto p:render_scene.meshes[m].positions) for(float v:{p.x,p.y,p.z}) {hash^=std::bit_cast<uint32_t>(v);hash*=1099511628211ull;}state.mesh_hashes[m]=hash;
        }
        state.instance_transforms.clear();for(const auto &instance:render_scene.instances) state.instance_transforms.push_back(instance.transform.value);
        if(!powerpose_reference.empty()) {
          double maximum=0;
          if(powerpose_reference.size()!=render_scene.meshes.size()) maximum=std::numeric_limits<double>::infinity();
          else for(size_t m=0;m<powerpose_reference.size();++m) {const auto &before=powerpose_reference[m],&after=render_scene.meshes[m].positions;
            if(before.size()!=after.size()) {maximum=std::numeric_limits<double>::infinity();break;}
            for(size_t v=0;v<before.size();++v) {const double x=double(before[v].x)-after[v].x,y=double(before[v].y)-after[v].y,z=double(before[v].z)-after[v].z;maximum=std::max(maximum,x*x+y*y+z*z);}
          }
          state.pose_restore_max_error=std::sqrt(maximum);
        }
      }
      glViewport(0,0,window_->width,window_->height);glClearColor(.035f,.04f,.05f,1);glClear(GL_COLOR_BUFFER_BIT);
      // 实时画面已接管并且相机还在变化时，无需在其下方放大上一张光追小图。
      navigation_timing("navigation_prepare_cpu");
      const bool defer_display=combine_camera&&camera.epoch!=camera_epoch&&navigation.ready()&&!physics_commit.valid()&&
        !bounds_dirty&&!refinement_finished&&!edit_pending&&!editing&&!refine_pending&&!pose_recovery.active;
      if(!ragdoll_clay&&!defer_display){
        if(!physics_commit.valid()&&!(clay_wait&&queued.pending&&!physics_display_wait))session->draw();
        else display->draw({}); // 只访问三缓冲显示邮箱，不等待 Cycles 的场景锁。
      }
      const auto beauty=display->drawn_frame();
      navigation_timing("navigation_cycles_cpu");
      // 动态网格和物理提交可在同一编辑版本内变化。禁止复用旧姿势、旧遮罩或旧灯光。
      if(scene_geometry_dirty||refinement_finished||subdivision_edit||material_layout_edit||!delta.grafts.empty()||
         !delta.materials.empty()||!delta.lights.empty()||delta.options)
        navigation.invalidate(placement_only,deform_target>=0&&!ragdoll_clay&&!physics_commit.valid()&&!physics_display_wait?
          current->catalog.targets[deform_target].instance:UINT32_MAX);
      else if(!crowd_delta.meshes.empty())navigation.crowds_changed();
      const bool base_safe=!physics_commit.valid()&&!ragdoll_clay&&!first_clay_pending&&
        !pose_recovery.active&&!editing&&!edit_pending&&!refine_pending&&applied_revision==desired.revision&&
        applied_revision==gpu_revision&&!size_changed;
      // 人群同步期间也可能有新输入。光追仍认 applied_view，实时画面按临近绘制时的机位出图。
      if(base_safe&&!clay_wait&&(navigation.has_crowds()||navigation.ray_traced()))camera=window_->mailbox.latest();
      state.crowds_pending=!current->crowds.empty()&&(crowd_dirty||crowd_camera_epoch!=camera.epoch);
      // 新姿势的基础帧可以推进后台同步，但不能盖住刚刚松手的细分预览。
      // 一旦机位、尺寸或编辑版本改变，立刻解除保留并响应新输入。
      if(detail_revision!=applied_revision||camera.epoch!=detail_camera||size_changed||ragdoll_clay||
         active_skin.empty()||physics_commit.valid()||pose_recovery.active||
         (!clay_wait&&beauty.id&&beauty.epoch>=epoch&&(!state.skin_pending||adapter->stats().micro_current_triangles)))
        detail_revision=UINT64_MAX;
      const bool keep_detail=detail_revision==applied_revision;
      // 光追接管前保持松手时的同机位预览。后台材质上传或换批不能覆盖这张图。
      if(base_safe&&!keep_detail&&!(clay_wait&&move_revision==applied_revision&&camera.epoch==traced_camera))
        navigation.update(current->generation,applied_revision,epoch,render_scene,*adapter,
        !queued.pending&&!camera.navigating&&now()>=preview_until&&camera.epoch==camera_epoch&&!state.crowds_pending,
        telemetry_,window_->prepare_context);
      // 会话启动期间的延迟重置可能给旧尺寸的小图标上新代次。只有尺寸也吻合才能交接和校准。
      const bool current_frame=beauty.id&&beauty.epoch==epoch&&beauty.width==buffers.width&&beauty.height==buffers.height&&
        !queued.pending&&camera.epoch==applied_view.epoch;
      const bool blocked=skin_upload&&skin_upload==epoch&&beauty.epoch<epoch;
      const bool moving=camera.navigating||now()<camera.preview_until||camera.epoch!=traced_camera;
      const bool can_preview=base_safe&&!keep_detail&&navigation.ready()&&(!clay_wait||moving);
      if(!can_preview)navigation_switch={};
      // 正常尺寸的光追帧也可能早于新机位的人群。保持实时绘制，避免先切到旧批次再跳变。
      const bool handoff=current_frame&&(!navigation_switch.active||(!preview&&!state.crowds_pending));
      const bool need_preview=can_preview&&navigation_switch.update(camera,now(),handoff||traced_camera==camera.epoch,
        ((navigation.has_crowds()||navigation.ray_traced())&&camera.epoch!=camera_epoch)||blocked||(!active_skin.empty()&&adapter->stats().micro_current_triangles>=1000000&&
            std::abs(camera.distance-shown_view.distance)>.2f*shown_view.distance));
      base_visible=need_preview&&navigation.draw(camera,window_->width,window_->height,*display,
        sampling_.navigation_benchmark&&base_camera!=camera.epoch?&telemetry_:nullptr);
      if(defer_display&&!base_visible)display->draw({});
      // 首轮细分同步时，仍可用同一机位、同一份基础网格的光追帧完成预热。
      // 提前创建互操作缓冲，避免在首次转动时才为整个视口分配并注册。
      const bool base_reference=blocked&&beauty.id&&camera.epoch==traced_camera&&navigation.matches(beauty.epoch)&&
        beauty.width==buffers.width&&beauty.height==buffers.height;
      if(!base_visible&&can_preview&&(current_frame||base_reference)&&!preview&&!clay_wait&&!camera.navigating&&now()>=camera.preview_until)
        navigation.reference(camera,window_->width,window_->height,*display);
      state.navigation_visible=base_visible;
      state.navigation_triangles=base_safe?navigation.triangles():0;
      state.navigation_anchored=base_safe&&navigation.anchored();
      navigation_timing("navigation_draw_cpu");
      if(base_visible&&sampling_.navigation_probe&&base_camera!=camera.epoch)
        navigation.save(output_/("navigation-"+std::to_string(camera.epoch)+".png"),window_->width,window_->height,
                        window_->prepare_context,telemetry_);
      if(base_visible&&sampling_.navigation_benchmark&&benchmark_end_==camera.epoch&&
         base_camera==camera.epoch&&benchmark_saved!=camera.epoch){
        benchmark_saved=camera.epoch;
        navigation.save(output_/("realtime-"+std::to_string(camera.epoch)+".png"),window_->width,window_->height,
                        window_->prepare_context,telemetry_);
      }
      if(base_visible&&sampling_.navigation_benchmark&&benchmark_end_==camera.epoch&&
         navigation.rim_samples()==NavigationRim::limit&&benchmark_settled!=camera.epoch){
        benchmark_settled=camera.epoch;
        navigation.save(output_/("settled-"+std::to_string(camera.epoch)+".png"),window_->width,window_->height,
                        window_->prepare_context,telemetry_);
      }
      if(beauty.id&&beauty.epoch>=epoch&&!queued.pending){
        shown_view=applied_view;
        if(!state.crowds_pending){crowd_supplement.clear();state.crowd_preview_epoch=0;}
      }
      if(!crowd_supplement.empty()&&!ragdoll_clay&&!clay_wait&&!pose_recovery.active){
        // 未覆盖的区域用后台补出的世界空间人物补齐，投影必须跟随当前显示的底图。
        if(base_visible&&state.crowds_pending)
          overlay.draw_crowd(camera,window_->width,window_->height,window_->width,window_->height,
                             crowd_motion_view.epoch,crowd_supplement);
        else if(!base_visible&&beauty.id)
          overlay.draw_crowd(shown_view,window_->width,window_->height,beauty.width,beauty.height,
                             crowd_motion_view.epoch,crowd_supplement);
      }
      // 自动存档只需当前机位的有效底图。实时视图和已显示的光追预览均可用，
      // 不必等微观细分和人群全部完成。读回放在场景补绘后、选区和手柄之前。
      if(shutdown_capture&&base_safe&&!keep_detail&&!clay_wait&&(base_visible||current_frame))
        capture_frame(current->generation,applied_revision,camera,CaptureLayer::shutdown_thumbnail);
      if(base_visible&&window_->automated_pointer)
        capture_frame(current->generation,applied_revision,camera,CaptureLayer::crowd_preview);
      if(!base_visible&&!keep_detail&&!ragdoll_clay&&beauty.id&&beauty.epoch>=epoch&&camera.epoch==camera_epoch&&!queued.pending&&!editing&&!pose_recovery.active&&!clay_wait&&applied_revision==desired.revision){
        if(!preview&&!state.crowds_pending&&!physics_commit.valid()&&priority_camera==camera.epoch&&state.skin_pending)
          capture_frame(current->generation,applied_revision,camera,CaptureLayer::skin_priority,adapter->stats().micro_pass);
        if(!preview&&!state.crowds_pending&&!state.skin_pending)capture_frame(current->generation,applied_revision,camera);
        else if(preview&&window_->automated_pointer)capture_frame(current->generation,applied_revision,camera,CaptureLayer::crowd_preview);
        // 在实际交接的这一帧读回。界面定时器轮询到样本数时，首帧通常已被替换。
        // 同一光追帧重复交换不计，微观细分尚未结束时显示的第一帧也要记录。
        auto &frames=state.navigation_frames;
        if(sampling_.navigation_benchmark&&benchmark_end_==camera.epoch&&!preview&&current_frame&&
           frames.size()<3&&(frames.empty()||frames.back().id!=beauty.id)){
          const auto suffix=frames.empty()?std::string{}:"-"+std::to_string(frames.size()+1);
          navigation.save(output_/("cycles-"+std::to_string(camera.epoch)+suffix+".png"),
                          window_->width,window_->height,window_->prepare_context,telemetry_);
          frames.push_back(beauty);
        }
      }
      if(!physics_commit.valid()&&clay_wait&&!editing&&!pose_recovery.active&&!queued.pending&&gpu_revision==desired.revision&&beauty.epoch>=epoch){std::lock_guard lock(mutex_);if(snapshot_.revision==desired.revision&&snapshot_.generation==desired.generation&&!edit_active_)clay_wait=false;}
      state.pose_restoring=pose_recovery.active||(!ragdoll_clay&&clay_wait)||keep_detail;
      if(keep_detail&&!clay_wait){
        if(navigation.hold_move(camera,window_->width,window_->height,*display)){
          ++state.pose_detail_waits;
          telemetry_.event("pose_micro_wait",{navigation.move_micro(),applied_revision});
        }else detail_revision=UINT64_MAX;
      }
      if(!clay_wait)move_revision=UINT64_MAX;
      if(!clay_wait||camera.epoch!=physics_display_camera||physics_ticket.load()!=physics_display_ticket||editing)physics_display_wait=false;
      // 仅物理更新时保留上一张完整画面，避免持续模拟造成白模闪烁；操作相机立即使用交互预览。
      bool first_clay_drawn=false,material_move=false;
      if(!base_visible&&!pose_recovery.active&&(ragdoll_clay||(clay_wait&&!(physics_display_wait&&beauty.id)))){
        material_move=!ragdoll_clay&&move_revision==applied_revision&&
                      navigation.hold_move(camera,window_->width,window_->height,*display);
        if(!material_move&&!ragdoll_clay&&queued.pending&&!queued.synchronize&&queued.dynamic_meshes.empty())
          material_move=navigation.place(camera,window_->width,window_->height,*display,current->generation,render_scene,queued.delta);
        if(!material_move&&!ragdoll_clay&&deform_target>=0&&queued.dynamic_meshes.empty()&&!physics_commit.valid()){
          const auto host=current->catalog.targets[deform_target].instance;
          const auto ids=proxy_excluded(deform_target);
          material_move=navigation.deform(camera,window_->width,window_->height,*display,current->generation,
                                          {host,ids,render_scene,{},runtime->attachment_previews()});
          if(material_move&&navigation.move_micro()){detail_revision=applied_revision;detail_camera=camera.epoch;}
        }
        first_clay_drawn=clay_revision!=applied_revision;
        if(material_move){
          move_revision=applied_revision;
          state.transform_revision=applied_revision;
          state.transform_triangles=navigation.move_triangles();
          state.transform_micro=navigation.move_micro();
#ifdef DFV_RENDER_INTERACTION_TEST
          capture_frame(current->generation,applied_revision,camera,CaptureLayer::crowd_preview);
#endif
        }else{
          overlay.draw_pose(camera,window_->width,window_->height,navigation.paint(current->generation));
          ++state.clay_presentations;
          if(!ragdoll_clay||first_clay_drawn){Frame f;f.id=applied_revision;telemetry_.event("edit_clay_present",f);}
        }
        if(ragdoll_clay&&!refine_pending&&camera.epoch==camera_epoch&&applied_revision==desired.revision)
          capture_frame(current->generation,applied_revision,camera,shutdown_capture?CaptureLayer::shutdown_thumbnail:CaptureLayer::scene_thumbnail);
      }
      // 松手后的等待使用本次手势的预览和输入版本，不能借用另一种工具的旧状态。
      if(pose_recovery.active) {
        if(pose_recovery.gizmo) {
          pose_recovery.material=draw_gizmo_body();
          const auto shape=gizmo_shape(gizmo_drag.camera,window_->width,window_->height,gizmo_drag.pivot(),gizmo_drag.orientation(),gizmo_drag.settings,gizmo_dpi,gizmo_drag.enabled,gizmo_drag.arcs_enabled);
          overlay.draw_gizmo(shape,window_->width,window_->height,drag_highlight(shape),gizmo_dpi);
        } else if(pose_recovery.powerpose) {
          const auto goal=powerpose_drag.bones.empty()?powerpose_drag.world.point({}):powerpose_drag.bones.front().second;
          pose_recovery.material=draw_powerpose_body(goal);
        } else pose_recovery.material=draw_ik_body();
      }
      state.camera=camera;state.pointer_x=window_->pointer_x;state.pointer_y=window_->pointer_y;
      auto hover=picking.screen(camera,state.pointer_x,state.pointer_y,window_->width,window_->height,&state.micro_point);
      state.micro_distance=0;
      if(!active_skin.empty()&&hover.instance>=0&&hover.triangle>=0&&active_skin.contains(runtime::graft_root(render_scene,uint32_t(hover.instance)))){
        const auto &instance=render_scene.instances.at(hover.instance);
        const auto &mesh=render_scene.meshes.at(instance.mesh);
        const auto &face=mesh.triangles.at(hover.triangle);
        if(instance.shell_source<0&&(skin::figure(mesh)||instance.graft_source>=0)&&skin::region(mesh,face.material_slot,face.polygon_group)!=skin::Zone::none)
          state.micro_distance=std::max(.00015f,.012f*float(std::cbrt(std::abs(ir::linear_determinant(instance.transform)))));
      }
      bool editable=hover.instance>=0&&render_scene.instances.at(size_t(hover.instance)).prototype>=0;for(const auto &target:current->catalog.targets) if(int(target.instance)==hover.instance) editable=true;
      if(!editable) hover={};
      state.hovered_detail_joint=hover.instance>=0&&hover.triangle>=0&&size_t(hover.triangle)<regions[size_t(hover.instance)].detail.size()?regions[size_t(hover.instance)].detail[size_t(hover.triangle)]:-1;
      const bool selection_dirty=state.selection_generation!=selection_generation||state.selected_target!=selected_target||state.selected_joint!=selected_joint||state.selections!=selections;
      state.selection_generation=selection_generation;state.selected_target=selection_generation==current->generation?selected_target:-1;
      state.selected_joint=state.selected_target>=0?selected_joint:-1;state.selections=selection_generation==current->generation?selections:std::vector<Selection>{};
      const int instance_key=state.selected_target>=0&&size_t(state.selected_target)<current->catalog.targets.size()?int(current->catalog.targets[size_t(state.selected_target)].instance):state.selected_target<=-5?-5-state.selected_target:-1;
      const int selected_instance=instance_key>=0&&size_t(instance_key)<render_scene.instances.size()?instance_key:-1;
      state.focus_requests=window_->focus_requests;
      state.ground_requests=window_->ground_requests;
      if(bounds_dirty||selection_dirty||(crowd_dirty&&edit_pending)) {state.selection_bounds={};
      for(const auto &selection:state.selections) {
        if(selection[2]>=0&&size_t(selection[2])<render_scene.lights.size()) {
          const auto &m=render_scene.lights[size_t(selection[2])].transform;
          for(int x:{-1,1}) for(int y:{-1,1}) for(int z:{-1,1}) state.selection_bounds.add(m.point({x*.1f,y*.1f,z*.1f}));continue;
        }
        const int key=selection[0];const int selected_joint=selection[1];
        const int selected_instance=key>=0&&size_t(key)<current->catalog.targets.size()?int(current->catalog.targets[size_t(key)].instance):key<=-5?-5-key:-1;
        if(selected_instance<0||size_t(selected_instance)>=render_scene.instances.size()) continue;
        ir::Bounds member_bounds;
      {
        const auto &instance=render_scene.instances.at(size_t(selected_instance));const auto &mesh=render_scene.meshes.at(instance.mesh);
        // 近距离只生成视野内的分块，整群取景仍需使用完整的布置范围。
        if(auto it=desired.crowds.find(instance.id);it!=desired.crowds.end()&&!it->second.settled)
          member_bounds=crowd::bounds(it->second,instance.transform,crowd_ground);
        else if(selected_joint==-1) member_bounds=instance_groups->bounds(render_scene,uint32_t(selected_instance));
        else {
          const auto &r=regions.at(size_t(selected_instance));
          const runtime::Skin *skin=nullptr;for(const auto &s:current->skeletons.skins) if(s.instance==uint32_t(selected_instance)) {skin=&s;break;}
          member_bounds=runtime::joint_region_bounds(mesh,instance.transform,r,selected_joint,skin);
        }
        if(member_bounds.empty&&selected_joint>=0) for(size_t s=0;s<current->skeletons.skins.size();++s) {
          const auto &skin=current->skeletons.skins[s];if(skin.instance!=uint32_t(selected_instance)||size_t(selected_joint)>=skin.joints.size()) continue;
          const auto &pose=runtime->effective_poses()[s];const auto &j=skin.joints[size_t(selected_joint)];const auto &p=pose[size_t(selected_joint)];const auto matrices=runtime::joint_transforms(skin,pose);
          auto center=matrices[size_t(selected_joint)].point({(j.center_cm.x+p.center_offset_cm.x)*.01f,-(j.center_cm.z+p.center_offset_cm.z)*.01f,(j.center_cm.y+p.center_offset_cm.y)*.01f});center=instance.transform.point(center);
          member_bounds.add({center.x-.01f,center.y-.01f,center.z-.01f});member_bounds.add({center.x+.01f,center.y+.01f,center.z+.01f});break;
        }
      }
      if(!member_bounds.empty) {state.selection_bounds.add(member_bounds.minimum);state.selection_bounds.add(member_bounds.maximum);}
      }
      }
      std::vector<runtime::HoverRegion> selected_regions;
      for(const auto &selection:state.selections) {
        const int target=selection[0];
        if(selection[2]<0&&target>=0&&size_t(target)<current->catalog.targets.size())
          selected_regions.push_back({int(current->catalog.targets[size_t(target)].instance),selection[1]});
      }
      const runtime::HoverRegion active_region{selected_instance,state.selected_joint};
      state.hover_toggle=window_->pointer_toggle;
      auto region=runtime::selection_region(hover,active_region,selected_regions,regions,state.hover_toggle);
      if(region.instance>=0&&render_scene.instances[size_t(region.instance)].prototype>=0) region={int(instance_groups->roots[size_t(region.instance)]),-1};
      state.hovered=region.instance;state.hovered_joint=region.joint;state.hovered_triangles=overlay.triangle_count(region.instance,region.joint);
      const auto *members=region.instance>=0&&region.joint==-1?&instance_groups->members[size_t(region.instance)]:nullptr;
      if(members) {state.hovered_triangles=0;for(auto i:*members) state.hovered_triangles+=overlay.triangle_count(int(i));}
      // 实时画面直接使用本次机位，不必等待同一机位的离线帧。
      const bool presented=base_visible||((ragdoll_clay||clay_wait||telemetry_.displayed_epoch.load()>=epoch)&&camera.epoch==camera_epoch);
      if(material_hover_generation!=current->generation)material_hover.clear();state.material_hover_primitives=0;for(auto [i,slot]:material_hover)state.material_hover_primitives+=overlay.surface_count(i,slot);
      if(presented&&!pose_recovery.active) overlay.draw(camera,window_->width,window_->height,region.instance,region.joint,members,material_hover.empty()?nullptr:&material_hover);
      state.gizmo_shape={};
      if(presented&&selected_instance>=0&&size_t(selected_instance)<render_scene.instances.size()){
        const auto &instance=render_scene.instances[selected_instance];
        if(auto it=desired.crowds.find(instance.id);instance.visible&&it!=desired.crowds.end()){
          const auto &c=it->second;
          GizmoShape box;std::array<ir::Vec2,8> corners;std::array<bool,8> visible;
          for(int i=0;i<(c.project_ground?4:8);++i){
            auto point=instance.transform.point({float(c.width*(i&1?.5:-.5)),float(c.depth*(i&2?.5:-.5)),i&4?float(c.height):0.f});
            if(c.project_ground)point.z=crowd_ground;
            visible[i]=viewport_project(camera,window_->width,window_->height,point,corners[i]);
            for(int bit:{1,2,4})if((i&bit)&&visible[i]&&visible[i-bit])box.lines.push_back({corners[i-bit],corners[i],2});
          }
          overlay.draw_gizmo(box,window_->width,window_->height,-1,gizmo_dpi);
        }
        if(auto *s=liquid::find(*current,desired,instance.id))overlay.draw_gizmo(liquid_emitters(*s,instance.transform,camera,window_->width,window_->height),window_->width,window_->height,-1,gizmo_dpi);
      }
      if(gizmo_valid&&!pose_recovery.active&&!pose_drag.active&&!powerpose_drag.active&&gizmo_revision==applied_revision&&desired.revision==applied_revision) {
        state.gizmo_shape=gizmo_drag.shape;overlay.draw_gizmo(gizmo_drag.shape,window_->width,window_->height,gizmo_drag.shape.hit(float(window_->pointer_x),float(window_->pointer_y),8*gizmo_dpi),gizmo_dpi);
      }
      if(presented&&!pose_drag.active&&window_->clicks.load()!=clicks) {
        clicks=window_->clicks.load();const auto hit=picking.screen(camera,window_->click_x,window_->click_y,window_->width,window_->height);
        state.clicks=clicks;state.hit_target=-1;state.hit_joint=-1;state.hit_person=-1;state.hit_toggle=window_->click_toggle;
        if(hit.instance>=0&&render_scene.instances.at(size_t(hit.instance)).prototype>=0) state.hit_target=runtime::instance_selection(instance_groups->roots[size_t(hit.instance)]);
        for(size_t t=0;t<current->catalog.targets.size();++t) if(int(current->catalog.targets[t].instance)==hit.instance) {
          const auto selected=runtime::selection_region(hit,active_region,selected_regions,regions,state.hit_toggle);
          if(selected.instance>=0) {
            state.hit_target=int(t);state.hit_joint=selected.joint;
            state.hit_person=crowd_runtime.person_at(current->catalog.targets[t].id,hit.triangle);
          }
        }
      }
      state.width=window_->width;state.height=window_->height;
      if(bounds_dirty||state.visible.size()!=render_scene.instances.size()){
        state.visible.clear();for(const auto &instance:render_scene.instances)state.visible.push_back(instance.visible);
      }
      std::shared_ptr<const RagdollMarkerFrame> markers;
      if(ragdoll_view.pin_target==selected_target&&ragdoll_view.pin_generation==current->generation&&!pose_recovery.active&&selection_generation==current->generation&&
         selections.size()==1&&selected_joint==-1&&selected_instance>=0&&state.visible[selected_instance]&&
         selected_target>=0&&size_t(selected_target)<desired.values.size()&&desired.values[selected_target].ragdoll.enabled){
        const int s=current->formulas.graphs[selected_target].skin;
        if(s>=0){
          const auto &skin=current->skeletons.skins.at(s);
          markers=pin_projection.project(std::shared_ptr<const runtime::Skin>(current,&skin),current->generation,selected_target,applied_revision,
            desired.values[selected_target].ragdoll,runtime->effective_poses().at(s),render_scene.instances.at(skin.instance).transform,
            camera,state.width,state.height,gizmo_dpi);
          pin_draw.draw(window_->dc,*markers);
          capture_frame(current->generation,applied_revision,camera,CaptureLayer::ragdoll_pins);
        }
      }
      if(!markers)pin_projection.clear();
      if(!physics_commit.valid())state.adapter=adapter->stats();
      if(priority_camera!=camera.epoch)state.adapter.micro_pass=0;
      const auto cache=view_cache_->snapshot(false).summary;
      DeviceSample sample;
      {std::lock_guard lock(sample_mutex);sample=traced;}
      state.gpu_device_bytes=sample.device;state.gpu_host_bytes=sample.host;
      state.statistics_visible=show_statistics_.load();
      // 呈现可能落后于路径追踪。仅在同一轮同步完成后把历史网格与设备读数配对。
      const bool matching=!base_visible&&beauty.id&&beauty.epoch==epoch&&sample.epoch==epoch&&sample.device&&
                          !queued.pending&&!physics_commit.valid()&&!ragdoll_clay&&!clay_wait&&!pose_recovery.active;
      if(matching&&state.statistics_visible){
        if(state.memory_epoch!=epoch){
          if(!state.adapter.micro_history_bytes){
            state.history_device_bytes=0;state.memory_epoch=epoch;
          }else{
            thread_scoped_lock lock(session->scene->mutex,std::try_to_lock);
            if(lock.owns_lock()){
              state.history_device_bytes=adapter->skin_history_device_bytes();state.memory_epoch=epoch;
            }
          }
        }
        if(state.memory_epoch==epoch)state.frame_device_bytes=sample.device-std::min(sample.device,state.history_device_bytes);
      }
      statistics.update(state,cache,device.num,now(),gizmo_dpi,matching&&state.memory_epoch==epoch);
      if(state.statistics_visible&&matching&&state.memory_epoch==epoch&&!state.skin_pending)
        capture_frame(current->generation,applied_revision,camera,CaptureLayer::viewport_stats);
      if(const auto code=glGetError();code!=GL_NO_ERROR) throw GraphicsError("OpenGL 呈现失败; gl="+std::to_string(code));
      // 切回光追后，短暂续拖窗口内也不要让上一机位的交换等待垂直同步。
      // 空闲由下方可被相机输入唤醒的等待限速，窗口结束后恢复原交换间隔。
      const bool resume_window=navigation.ray_traced()&&now()<navigation_switch.retry_after;
      // 切换显隐使共享快照失效后，下一笔 FK 仍需立即显示。编辑网格和材质预览
      // 使用相同的交换策略，避免在旧一帧的垂直同步上多等一次。
      const bool edit_swap=clay_wait&&!ragdoll_clay&&(editing||first_clay_drawn);
      fast_swap(base_visible||material_move||edit_swap||navigation_switch.waiting>0||resume_window||
                gizmo_drag.active||pose_drag.active||powerpose_drag.active);
      navigation_timing("navigation_overlay_cpu");
      swap_viewport(std::move(markers));
      const double swap_end=now();
      navigation_timing("navigation_swap_cpu");
      if(base_visible&&base_camera!=camera.epoch){
        base_camera=camera.epoch;
        ++state.last_preview_frame;state.present_time=swap_end;
        Frame frame;frame.id=navigation.triangles();frame.epoch=camera.epoch;frame.width=window_->width;frame.height=window_->height;
        telemetry_.event("navigation_present",frame,1000*(swap_end-camera.input_seconds));
        if(navigation.ray_traced()){
          auto hit=frame;hit.id=navigation.micro();
          telemetry_.event("optix_present",hit,1000*(swap_end-camera.input_seconds));
        }
        if(!active_skin.empty()&&!navigation.micro())
          telemetry_.event("micro_base_present",frame,1000*(swap_end-camera.input_seconds));
      }
      if(!base_visible&&traced_camera!=camera.epoch&&camera.input_seconds>0&&
         current_frame&&
         !ragdoll_clay&&!clay_wait&&!pose_recovery.active){
        traced_camera=camera.epoch;
        auto frame=beauty;frame.epoch=camera.epoch;
        telemetry_.event("cycles_camera_present",frame,1000*(swap_end-camera.input_seconds));
        if(!active_skin.empty())telemetry_.event("micro_camera_present",frame,1000*(swap_end-camera.input_seconds));
      }
      if(retained&&retained_camera!=camera.epoch&&priority_camera!=camera.epoch&&camera.input_seconds>0&&
         matching&&!preview&&!physics_commit.valid()&&adapter->nearby_skin()&&state.skin_pending){
        retained_camera=camera.epoch;
        timing("micro_input_to_retained_preview",camera.input_seconds,applied_revision);
      }
      if(priority_epoch&&priority_epoch==epoch&&priority_camera==camera.epoch&&beauty.id&&beauty.epoch==epoch&&
         !preview&&!ragdoll_clay&&!queued.pending&&!editing&&!pose_recovery.active&&!clay_wait&&applied_revision==desired.revision){
        timing("micro_preview_present",skin_start,applied_revision);
        if(priority_input>0){
          timing("micro_input_to_preview",priority_input,applied_revision);
          if(state.adapter.micro_hairs)timing("micro_input_to_hair_preview",priority_input,applied_revision);
          if(state.adapter.micro_cuticles){
            auto frame=beauty;frame.epoch=camera.epoch;frame.id=state.adapter.micro_cuticles;
            telemetry_.event("micro_input_to_cuticle_preview",frame,1000*(swap_end-priority_input));
          }
        }
        priority_epoch=0;
      }
      if(previous_swap&&(window_->automated_pointer||swap_end-previous_swap>.050))timing("viewport_gap",previous_swap,applied_revision);
      previous_swap=swap_end;
      // 白模已经呈现当前骨骼姿势；下一动画帧可立即推进，穿戴物的精细形变在后台合并。
      if(ragdoll_clay&&!pose_recovery.active&&camera.epoch==camera_epoch){
        state.ragdoll_clay_revision=applied_revision;
        if(!refine_pending)state.ragdoll_refined_revision=applied_revision;
      }
      if(first_clay_drawn){
        clay_revision=applied_revision;Frame f;f.id=applied_revision;
        telemetry_.event(material_move?"first_edit_material_swap":"first_edit_clay_swap",f);
        if(material_move)telemetry_.event("edit_material_micro",{state.transform_micro,applied_revision});
      }
      if(first_clay_drawn&&refine_waiting_for_clay){refiner.clay_presented(refine_ticket);refine_waiting_for_clay=false;}
      if(!ragdoll_clay&&!pose_recovery.active&&!clay_wait) display->after_swap();binding.release();window_->check_graphics();
      if(first_clay_drawn&&first_clay_pending)submit_geometry();
      if(ragdoll_resume_pending&&!queued.pending&&!refine_pending){
        ragdoll_resume_pending=false;session->set_pause(pose_paused||state.ragdoll_render_paused);
      }
      const auto shown=display->drawn_frame();
      if(shown.id&&shown.epoch>=epoch) {
        if(graphics_recovering) {
          graphics_recovering=false;++graphics_recoveries;state.error.clear();
          telemetry_.graphics("recovery_succeeded","session="+std::to_string(sessions)+" epoch="+std::to_string(epoch));
        }
        if(!graphics_stable_since) graphics_stable_since=now();
        // 短时间反复故障累计到同一预算；稳定显示 30 秒后再开放自动恢复。
        if(now()-graphics_stable_since>=30) graphics_attempts=0;
      }
      if(sampling_.rebuild_probe&&(shown.id==0)!=blank_presented) {blank_presented=shown.id==0;telemetry_.event(blank_presented?"blank_present_begin":"blank_present_end");}
      // 显示中的实时帧与下方 Cycles 缓冲区可以属于不同机位。
      // 交互状态报告用户看见的画面，光追同步仍只认 Cycles 自己的版本号。
      if(!base_visible)state.present_time=telemetry_.last_present_time;
      state.sessions=sessions;state.preview=preview||base_visible;state.quality=quality;
      state.render_width=base_visible?state.width:shown.width;state.render_height=base_visible?state.height:shown.height;
      const auto preview_size=render_size(window_->width.load(),window_->height.load(),quality.percent,true);
      if(!base_visible&&shown.id&&state.frames!=telemetry_.submitted.load()&&
         shown.width==preview_size.first&&shown.height==preview_size.second)++state.last_preview_frame;
      if(!state.crowds_pending&&!ragdoll_clay&&!queued.pending&&!clay_wait&&telemetry_.displayed_epoch.load()>=epoch){
        state.presented_revision=applied_revision;
        if(shown.id&&shown.epoch>=epoch)ragdoll_return_frame=false;
      }
      state.requested_epoch=epoch;state.presented_epoch=telemetry_.displayed_epoch.load();
      state.sampling=sampling_;
      state.frames=telemetry_.submitted.load();state.samples=base_visible?0:telemetry_.displayed_samples.load();state.evaluation=runtime->morph_stats();
      state.crowd_cache=cache.crowd;state.adapter.skin_cache=cache.skin;
      if(now()>=next_state_report) {
        next_state_report=now()+2;
        const auto &c=state.camera;
        const nlohmann::json report={{"seconds",now()},{"generation",state.generation},{"sessions",sessions},
          {"requested_epoch",epoch},{"presented_epoch",state.presented_epoch},{"samples",state.samples},{"preview",state.preview},{"realtime",base_visible},
          {"graphics_recoveries",graphics_recoveries},{"graphics_attempts",graphics_attempts},{"graphics_recovering",graphics_recovering},
          {"render_size",{state.render_width,state.render_height}},{"viewport_size",{state.width,state.height}},
          {"camera",{c.target.x,c.target.y,c.target.z,c.distance,c.yaw,c.pitch}},
          {"gpu_device_bytes",state.gpu_device_bytes},{"gpu_host_bytes",state.gpu_host_bytes},
          {"frame_device_bytes",state.frame_device_bytes},{"history_device_bytes",state.history_device_bytes},{"memory_epoch",state.memory_epoch},
          {"micro_range_min",state.adapter.micro_range_min},{"micro_range_max",state.adapter.micro_range_max},
          {"micro_current_triangles",state.adapter.micro_current_triangles},{"micro_budget_limited",state.adapter.micro_budget_limited},
          {"statistics_visible",state.statistics_visible},{"gpu_utilization",state.gpu_utilization},{"card_used_bytes",state.card_used_bytes},{"card_total_bytes",state.card_total_bytes},
          {"cache_device",cache.device},{"cache_vram_bytes",cache.vram},{"cache_limit_bytes",cache.limit()},
          {"cache_host_bytes",cache.bytes()},{"cache_history_vertices",state.adapter.micro_history_vertices},{"cache_device_estimate_bytes",state.adapter.micro_history_bytes},{"micro_ridge_bytes",state.adapter.micro_ridge_bytes},{"skin_cache_entries",cache.skin.entries},
          {"skin_cache_hits",cache.skin.hits},{"skin_cache_evictions",cache.skin.evictions},{"skin_cache_active",cache.skin.active},
          {"triangles",state.adapter.triangles},{"curves",state.adapter.curves},
          {"sampling",{{"adaptive_threshold",sampling_.adaptive_threshold},{"samples",sampling_.samples},{"prune_hidden",sampling_.prune_hidden},
            {"texture_limit",sampling_.texture_limit},{"subsurface",sampling_.subsurface},{"bump_and_normal",sampling_.bump_and_normal},{"transparent_bounces",sampling_.transparent_bounces},
            {"micro_skin",window_->micro_skin.load()},{"micro_pending",state.skin_pending},{"micro_triangles",state.adapter.micro_triangles},{"micro_hairs",state.adapter.micro_hairs},
            {"update_interval_seconds",sampling_.update_interval_seconds},{"denoise",false}}}};
        telemetry_.report(report.dump(2));
      }
      state.skinning=runtime->skin_stats();state.formulas=runtime->formula_stats();state.effective=runtime->effective();state.conform=runtime->conform_stats();state.collision=refined_collision;state.graft_seams=runtime->graft_seams();
      state.effective_poses=runtime->effective_poses();state.input_poses=runtime->input_poses();state.skin_world.clear();for(const auto &skin:current->skeletons.skins) state.skin_world.push_back(render_scene.instances[skin.instance].transform);
      state.target_world.clear();for(const auto &target:current->catalog.targets)state.target_world.push_back(render_scene.instances[target.instance].transform);
      if(bounds_dirty||state.instance_bounds->visible.size()!=render_scene.instances.size()) {
        const bool all=state.instance_bounds->visible.size()!=render_scene.instances.size();
        auto next=std::make_shared<RenderStatus::InstanceBounds>();
        if(all){
          next->visible.resize(render_scene.instances.size());next->geometry.resize(render_scene.instances.size());
        }else *next=*state.instance_bounds;
        for(uint32_t i=0;i<render_scene.instances.size();++i){const auto &instance=render_scene.instances[i];
          if(!all&&std::none_of(delta.instances.begin(),delta.instances.end(),[&](const auto &e){return e.index==i;})&&std::none_of(delta.visibility.begin(),delta.visibility.end(),[&](const auto &e){return e.index==i;})&&std::none_of(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==instance.mesh;}))continue;
          auto &bounds=next->geometry[i];bounds=world_vertex_bounds(render_scene.meshes[instance.mesh].positions,instance.transform);next->visible[i]=instance.visible?bounds:ir::Bounds{};
        }
        state.instance_bounds=std::move(next);
        state.group_worlds.clear();for(const auto &id:group_frames->hierarchy.groups)state.group_worlds[id]=group_world(*group_source,render_scene,id,runtime->effective_poses(),&*group_frames);
      }
      if(selected_target>=0&&size_t(selected_target)<desired.values.size()&&selection_generation==current->generation&&desired.values[size_t(selected_target)].extension.kind==runtime::ExtensionKind::density){
        if(state.weight_target!=selected_target||state.weight_generation!=current->generation||bounds_dirty){const auto &instance=render_scene.instances.at(current->catalog.targets.at(size_t(selected_target)).instance);state.weight_positions=std::make_shared<const std::vector<ir::Vec3>>(render_scene.meshes.at(instance.mesh).positions);}
        state.weight_target=selected_target;state.weight_generation=current->generation;
      }else{state.weight_positions.reset();state.weight_target=-1;}
      state.effective_roots.assign(current->catalog.targets.size(),{});
      for(size_t t=0;t<current->catalog.targets.size();++t) for(size_t s=0;s<current->skeletons.skins.size();++s)
        if(current->catalog.targets[t].instance==current->skeletons.skins[s].instance&&!runtime->effective_poses()[s].empty()) state.effective_roots[t]=runtime->effective_poses()[s][0];
      if(state.evaluation.morph_evaluations!=measured_evaluation||state.skinning.evaluations!=measured_skinning||state.evaluation.transform_evaluations!=measured_transform||!delta.meshes.empty()) {
        const auto diagnostic_begin=now();
        const bool all=measured_evaluation==UINT64_MAX||state.bounds.size()!=current->catalog.targets.size();
        measured_evaluation=state.evaluation.morph_evaluations;measured_skinning=state.skinning.evaluations;measured_transform=state.evaluation.transform_evaluations;
        state.bounds.resize(current->catalog.targets.size());state.head_bounds.resize(current->catalog.targets.size());displacements.resize(current->catalog.targets.size());
        for(size_t t=0;t<current->catalog.targets.size();++t) {const auto &target=current->catalog.targets[t];
        const auto mesh=render_scene.instances[target.instance].mesh;
        const bool mesh_changed=all||std::any_of(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==mesh;});
        if(!mesh_changed&&!std::any_of(delta.instances.begin(),delta.instances.end(),[&](const auto &e){return e.index==target.instance;})) continue;
        const auto &base=current->loaded.scene.meshes[mesh].positions;const auto &positions=render_scene.meshes[mesh].positions;
        auto bounds=state.instance_bounds->geometry.at(target.instance);state.bounds[t]=bounds;
        const auto &head=head_indices[target.instance];
        state.head_bounds[t]=head.size()==positions.size()?bounds:world_vertex_bounds(positions,render_scene.instances[target.instance].transform,std::span<const uint32_t>(head));
        if(mesh_changed)displacements[t]=vertex_displacement(base,positions,!water::find(current->waters,target.id)&&!current->liquids.contains(render_scene.instances[target.instance].instance_node)&&!current->crowds.contains(target.id)).value_or(0);
        }
        state.max_displacement=displacements.empty()?0:*std::max_element(displacements.begin(),displacements.end());
        timing("diagnostic_bounds",diagnostic_begin,applied_revision);
      }
      publish_state();
      } catch(const std::exception &e) {
        const std::string error=e.what();
        const bool graphics=dynamic_cast<const GraphicsError *>(&e)||window_->present_context.failed()||window_->render_context.failed()||(display&&display->failed());
        telemetry_.graphics(graphics?"render_graphics_failure":"render_failure",error);
        cleanup();reset_render_state();
        current=document;failed_revision=desired.revision;state={};state.generation=document->generation;state.clicks=clicks;state.error=error;
        if(graphics) {graphics_pending=graphics_recovering=true;graphics_stable_since=0;next_graphics_attempt=now()+.25;}
        else graphics_recovering=false;
        publish_state();
      }
      std::unique_lock lock(mutex_);
      // 拖动时由新机位和松手消息立即唤醒。空闲重绘不必抢在下一条鼠标消息前交换旧帧。
      const bool dragging=base_visible&&state.camera.navigating;
      const bool idle_resume=!base_visible&&navigation.ray_traced()&&now()<navigation_switch.retry_after;
      const int delay=navigation_switch.waiting&&!base_visible?1:(dragging||idle_resume)?16:8;
      edit_wake_.wait_for(lock,std::chrono::milliseconds(delay),[&]{
        const auto latest=window_->mailbox.latest();
        return snapshot_.revision!=desired.revision||snapshot_.generation!=desired.generation||
          ragdoll_view_!=ragdoll_view||latest.epoch!=state.camera.epoch||(dragging&&!latest.navigating)||
          new_pointer_input();
      });
    }
    cleanup();
  } catch(const std::exception &e) {
    telemetry_.graphics("render_thread_failure",e.what());
    state.error=e.what();try {cleanup();} catch(...) {}
    graphics_recovering=false;publish_state();
    std::lock_guard lock(mutex_);for(auto &request:liquid_requests_)request.result.set_exception(std::make_exception_ptr(std::runtime_error(state.error)));liquid_requests_.clear();
    for(auto &request:ragdoll_requests_)request.result.set_exception(std::make_exception_ptr(std::runtime_error(state.error)));ragdoll_requests_.clear();
  }
  const auto cache_device=view_cache_->snapshot(false).summary;
  nlohmann::json report={{"generation",state.generation},{"applied_revision",state.applied_revision},{"presented_revision",state.presented_revision},
    {"mesh_creations",state.adapter.meshes},{"instances",state.adapter.instances},{"unique_triangles",state.adapter.unique_triangles},{"instanced_triangles",state.adapter.triangles},{"curves",state.adapter.curves},{"geometry_updates",state.adapter.geometry_updates},{"instance_updates",state.adapter.instance_updates},
    {"camera_updates",state.adapter.camera_updates},{"morph_evaluations",state.evaluation.morph_evaluations},{"offsets_visited",state.evaluation.offsets_visited},
    {"micro_skin",window_->micro_skin.load()},{"micro_triangles",state.adapter.micro_triangles},{"micro_hairs",state.adapter.micro_hairs},
    {"micro_cuticle_steps",state.adapter.micro_cuticles},
    {"view_cache_mb",sampling_.view_cache_mb},{"micro_cache_bytes",state.adapter.skin_cache.bytes},
    {"frame_device_bytes",state.frame_device_bytes},{"history_device_bytes",state.history_device_bytes},{"memory_epoch",state.memory_epoch},
    {"gpu_device_bytes",state.gpu_device_bytes},{"gpu_host_bytes",state.gpu_host_bytes},{"statistics_visible",state.statistics_visible},
    {"gpu_utilization",state.gpu_utilization},{"card_used_bytes",state.card_used_bytes},{"card_total_bytes",state.card_total_bytes},
    {"micro_build_ms",state.skin_build_ms},{"micro_commit_ms",state.skin_commit_ms},
    {"micro_setup_ms",state.adapter.micro_setup_ms},{"micro_split_ms",state.adapter.micro_split_ms},
    {"micro_sample_ms",state.adapter.micro_sample_ms},{"micro_finish_ms",state.adapter.micro_finish_ms},
    {"micro_mesh_ms",state.adapter.micro_mesh_ms},{"micro_retries",state.adapter.micro_retries},
    {"micro_range_min",state.adapter.micro_range_min},{"micro_range_max",state.adapter.micro_range_max},
    {"micro_current_triangles",state.adapter.micro_current_triangles},{"micro_budget_limited",state.adapter.micro_budget_limited},
    {"cache_device",cache_device.device},{"cache_vram_bytes",cache_device.vram},{"cache_history_vertices",state.adapter.micro_history_vertices},{"cache_device_estimate_bytes",state.adapter.micro_history_bytes},{"micro_ridge_bytes",state.adapter.micro_ridge_bytes},
    {"micro_cache_entries",state.adapter.skin_cache.entries},{"micro_cache_active",state.adapter.skin_cache.active},
    {"micro_cache_evictions",state.adapter.skin_cache.evictions},{"micro_cache_shared_bytes",state.adapter.skin_cache.shared},
    {"micro_cache_limit",state.adapter.skin_cache.limit},{"micro_cache_hits",state.adapter.skin_cache.hits},
    {"micro_progress_points",state.adapter.micro_progress_points},{"micro_reused_samples",state.adapter.micro_reused},{"crowd_cache_bytes",state.crowd_cache.bytes},
    {"crowd_cache_limit",state.crowd_cache.limit},{"crowd_cache_hits",state.crowd_cache.hits},
    {"skin_evaluations",state.skinning.evaluations},{"skin_vertices",state.skinning.vertices},
    {"conform_bound_vertices",state.conform.bindings},{"conform_authored_morphs",state.conform.authored_morphs},{"conform_evaluations",state.conform.evaluations},
    {"collision_evaluations",state.collision.evaluations},{"collision_corrected_vertices",state.collision.corrected_vertices},{"collision_cache_hits",state.collision.cache_hits},
    {"topology_updates",state.adapter.topology_updates},{"scene_updates",state.adapter.scene_updates},
    {"formula_evaluations",state.formulas.expressions},{"formula_channels",state.formulas.channels},{"edit_error",state.edit_error},
    {"max_displacement_m",state.max_displacement},{"frames",state.frames},{"interop_readback_bytes",telemetry_.readback_bytes.load()},
    {"requested_epoch",state.requested_epoch},{"presented_epoch",state.presented_epoch},{"error",state.error},{"visible_fps","NOT_MEASURED"},
    {"navigation_preview",{{"width_divisor",4},{"height_divisor",4},{"samples",2},{"idle_seconds",.15},
      {"realtime_scale",1},{"realtime_after_ms",1000*NavigationSwitch::grace},{"settle_ms",1000*NavigationSwitch::settle},
      {"realtime_triangles",state.navigation_triangles}}}};
  report["sessions"]=sessions;report["sampling"]=sampling_report;
  report["graphics_recoveries"]=graphics_recoveries;report["graphics_attempts"]=graphics_attempts;report["graphics_blocked"]=graphics_blocked;
  std::ofstream(output_/"editor-render.json")<<report.dump(2);
}
}
