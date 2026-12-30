#pragma once
#include "bench/camera.h"
#include "render_ir/scene.h"
#include "runtime/pose_preview.h"
#include <memory>
#include <span>

namespace ccl {class Device;}
namespace dfv {class CyclesAdapter;class Telemetry;}
namespace dfv::runtime {struct AttachmentPreview;}
namespace dfv::editor::navigation {
struct Prepared;
struct Lighting;
struct RayMaterials;
struct Pose {
  uint32_t host;
  std::span<const uint32_t> members;
  const ir::Scene &scene;
  // 参数编辑已经更新了 scene。仅在手柄尚未提交时覆盖对应的控制点。
  runtime::PosePreview preview;
  std::span<const runtime::AttachmentPreview> attachments{};
};
class RayViewport {
  struct State;
  std::unique_ptr<State> state_;
public:
  RayViewport();
  ~RayViewport();
  void sync(ccl::Device &,const CyclesAdapter &,uint64_t epoch,Telemetry &,std::span<const uint32_t> actors,float strand_width);
  void release(bool context);
  bool unavailable()const;
  void disable();
  bool acquire(uint64_t min_epoch);
  size_t triangles()const;
  size_t micro()const;
  size_t pose_bytes()const;
  bool crowds()const;
  std::vector<size_t> usage()const;
  uint64_t revision()const;
  // CUDA 只写当前帧的屏幕空间命中记录。返回 GL_TEXTURE_BUFFER 的纹理名。
  std::shared_ptr<RayMaterials> materials(const Prepared &);
  unsigned trace(const CameraState &,int w,int h,const Lighting &,const RayMaterials &,float card_width);
  bool move(std::span<const uint32_t> instances,const ir::Transform &delta,
            std::span<const ir::Instance> placements={},const Pose *pose=nullptr);
  void reset_move();
};
}
