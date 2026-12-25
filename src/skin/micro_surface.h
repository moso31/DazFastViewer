#pragma once
#include "render_ir/scene.h"
#include "skin/profile.h"
#include <span>
#include <stop_token>

namespace dfv::skin {
using ir::Vec3;
// 面区来自原始几何，换肤、材质重命名和 UV 切换均不改变分区。
enum class Zone : uint8_t {
  none,body,abdomen,limb,palm,finger,sole,toe,fingernail,toenail,chest,areola,genital,count
};
bool figure(const ir::Mesh &mesh);
Zone region(const ir::Mesh &mesh,uint32_t slot,uint32_t group);

struct Face {
  std::array<uint32_t,3> vertices;
  std::array<ir::Vec2,3> uv;
  uint32_t slot;
  Zone zone;
  bool smooth;
};
struct Surface {
  std::vector<Vec3> rest,positions;
  std::vector<Face> faces;
  void append(const ir::Mesh &mesh,std::span<const ir::Triangle> triangles,
              std::span<const uint32_t> vertices={},uint32_t offset=0);
};
struct Detail {
  std::vector<Vec3> positions;
  std::vector<Face> faces;
  Vec3 origin{};
  std::vector<Vec3> normals;
  // 真实贴图置换的方向来自变形后的基面。毛干不使用皮肤贴图。
  std::vector<Vec3> base_normals;
  size_t hairs=0,cuticle_steps=0;
  float reuse_mm=.005f;
};
struct Settings {
  Profile profile;
  uint32_t hair_slot=0;
  bool need_base_normals=false;
  bool local_origin=false;
};
bool near_surface(std::span<const Vec3> positions,const ir::Transform &placement,const ir::Camera &camera);
// 空结果沿用原网格。只为当前镜头生成渲染几何，编辑控制笼保持不变。
Detail refine(const Surface &surface,const ir::Transform &placement,const ir::Camera &camera,Settings settings,
              std::stop_token stop={});
}
