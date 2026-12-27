#pragma once
#include "render_ir/scene.h"
#include "bench/camera.h"
#include "viewport/preview_paint.h"
#include "runtime/picking.h"
#include "editor/gizmo.h"
#include <epoxy/gl.h>
#include <map>
#include <memory>
#include <set>
#include <span>

namespace dfv {
namespace runtime {struct AttachmentPreview;}
// Beauty 显示之后的几何覆盖阶段；只使用呈现 context，不修改 Cycles 材质和采样状态。
class HoverOverlay {
public:
  struct CrowdVertex {ir::Vec3 position;std::array<uint8_t,4> color;};
private:
  struct Geometry;
  struct CrowdLayer;
  std::shared_ptr<CrowdLayer> crowd_layer_;
  void draw_crowd_depth(const CameraState &camera,int width,int height,std::span<const CrowdVertex> vertices)const;
  std::vector<std::shared_ptr<Geometry>> geometry_;
  std::set<uint32_t> sampled_instances_;
  const ir::Scene *scene_=nullptr;
  struct FollowFrame {std::vector<ir::Vec3> reference;ir::Transform offset;};
  std::map<uint32_t,FollowFrame> follow_frames_;
  std::vector<ir::Transform> transforms_;
  std::vector<bool> visible_;
  std::vector<std::string> identities_;
  std::vector<std::optional<uint64_t>> geometry_keys_;
  uint64_t geometry_builds_=0;
  void draw_instance(size_t instance,bool clay,int part=-1) const;
  void projection(const CameraState &camera,int width,int height,const ir::Mesh *proxy=nullptr,const ir::Transform *world=nullptr) const;
  void rebuild(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,size_t i);
public:
  void draw_crowd(const CameraState &camera,int width,int height,int render_width,int render_height,
                  uint64_t source_epoch,std::span<const CrowdVertex> vertices);
  uint64_t geometry_builds()const{return geometry_builds_;}
  void draw_gizmo(const editor::GizmoShape &shape,int width,int height,int active=-1,float dpi=1);
  void update(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const std::vector<runtime::AttachmentPreview> *attachments=nullptr);
  void apply(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const ir::Delta &delta);
  void follow_attachments(const ir::Scene &scene,const std::vector<runtime::AttachmentPreview> &attachments,bool pending);
  // 构建高亮和白模索引，无需 OpenGL 上下文。
  void prepare_indices(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const ir::Delta &delta);
  void prepare_delta(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const ir::Delta &delta,const std::vector<runtime::AttachmentPreview> *attachments=nullptr);
  void swap_delta(HoverOverlay &prepared,const ir::Scene &scene,const ir::Delta &delta);
  void draw(const CameraState &camera,int width,int height,int hovered,int joint=-1,const std::vector<uint32_t> *members=nullptr,const std::vector<std::pair<size_t,size_t>> *surfaces=nullptr);
  size_t surface_count(size_t instance,size_t slot) const;
  size_t triangle_count(int hovered,int joint=-1) const;
  void release();
  void draw_handles(const CameraState &camera,int width,int height,
    const std::vector<std::pair<ir::Vec3,ir::Vec3>> &bones,ir::Vec3 goal);
  void draw_pose(const CameraState &camera,int width,int height,PreviewPaint paint,
    const ir::Mesh &proxy={},const ir::Transform &world={},const std::vector<uint32_t> &excluded={},int actor=-1);
};
}
