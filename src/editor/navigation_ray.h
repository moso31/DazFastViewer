#pragma once
#include "bench/camera.h"
#include "render_ir/scene.h"
#include <memory>
#include <span>

namespace ccl {class Device;}
namespace dfv {class CyclesAdapter;class Telemetry;}
namespace dfv::editor::navigation {
struct Prepared;
struct Lighting;
struct RayMaterials;
struct Pose {
  uint32_t host;
  std::span<const uint32_t> members;
  std::span<const ir::Vec3> positions;
  std::span<const uint32_t> controls;
};
class RayViewport {
  struct State;
  std::unique_ptr<State> state_;
public:
  RayViewport();
  ~RayViewport();
  void sync(ccl::Device &,const CyclesAdapter &,uint64_t epoch,Telemetry &,std::span<const uint32_t> actors);
  void release(bool context);
  bool unavailable()const;
  void disable();
  bool acquire(uint64_t min_epoch);
  size_t triangles()const;
  size_t micro()const;
  bool crowds()const;
  std::vector<size_t> usage()const;
  uint64_t revision()const;
  // CUDA 只写当前帧的屏幕空间命中记录。返回 GL_TEXTURE_BUFFER 的纹理名。
  std::shared_ptr<RayMaterials> materials(const Prepared &);
  unsigned trace(const CameraState &,int w,int h,const Lighting &,const RayMaterials &);
  bool move(std::span<const uint32_t> instances,const ir::Transform &delta,
            std::span<const ir::Instance> placements={},const Pose *pose=nullptr);
  void reset_move();
};
}
