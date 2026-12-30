#pragma once
#include "render_ir/scene.h"
#include "skin/profile.h"
#include "skin/lod.h"
#include <functional>
#include <memory>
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

enum class GraftKind : uint8_t { none,g8_male,g8_female,golden_palace };
enum class GraftArea : uint8_t { none,male,automatic,majora,minora,hood,glans,vagina,pelvis };
struct GraftFrame {
  GraftKind kind=GraftKind::none;
  Vec3 origin{},across{},along{};
  // 正侧游离缘控制点，局部坐标依次为纵向、横向和深度（毫米）。
  std::array<Vec3,9> rim{};
};
struct Face {
  std::array<uint32_t,3> vertices;
  std::array<ir::Vec2,3> uv;
  uint32_t slot;
  Zone zone;
  bool smooth;
  uint8_t finger_segment=0; // 基面组的指节编号，1 靠掌根，3 靠指尖
  GraftArea graft_area=GraftArea::none;
  bool graft_detail()const{return graft_area!=GraftArea::none;}
};
// 由基型的控制点建立，坐标用毫米。局部着色和位移共用，换肤或换 UV 时不变。
struct BreastFrame {
  Vec3 origin{},across{},up{};
  bool hd=false;
  explicit operator bool()const{return across!=Vec3{};}
};
struct Surface {
  std::vector<Vec3> rest,positions;
  std::vector<Face> faces;
  std::array<BreastFrame,2> breasts{};
  GraftFrame graft{};
  void append(const ir::Mesh &mesh,std::span<const ir::Triangle> triangles,
              std::span<const uint32_t> vertices={},uint32_t offset=0,std::span<const Vec3> reference={});
};
// 仅供同一个只读的角色快照连续换镜头。由串行的几何工作线程持有。
struct Basis;
struct PreparedSurface {
  Surface surface;
  std::shared_ptr<const Basis> basis;
  bool fits(size_t limit)const;
};
struct SampleTable;
struct Detail {
  std::vector<Vec3> positions;
  std::vector<Face> faces;
  Vec3 origin{};
  std::vector<Vec3> normals;
  // 真实贴图置换的方向来自变形后的基面。毛干不使用皮肤贴图。
  std::vector<Vec3> base_normals;
  // 仅在中景指腹可分辨时存在。未取模的相位（弧度）与对象空间凹凸振幅（米）。
  std::vector<ir::Vec2> ridge;
  // 相对原皮肤的色素变化和粗糙度增量。没有命中局部时不分配。
  std::vector<ir::Vec2> complexion;
  size_t hairs=0,cuticle_steps=0,filaments=0;
  float reuse_mm=.005f,preview_mm=0;
  std::shared_ptr<const SampleTable> samples;
  size_t reused=0,progress_points=0;
  bool budget_limited=false;
  double setup_ms=0,split_ms=0,sample_ms=0,finish_ms=0;
  int retries=0;
  size_t bytes()const;
};
struct Settings {
  Profile profile;
  uint32_t hair_slot=0;
  bool need_base_normals=false;
  bool local_origin=false;
  bool retain_samples=false;
  std::shared_ptr<const SampleTable> previous;
  size_t cache_limit=SIZE_MAX;
  LodSettings lod;
  // 只在异步视口求值时提供。中间网格不写入最终视图的缓存。
  std::function<void(Detail &&,int)> preview;
  PreparedSurface *prepared=nullptr;
  bool keep_first=false;
};
// 当前机位下，角色的世界变换在画面平面上的最大伸缩率。
double projected_scale(const ir::Transform &placement,const ir::Camera &camera);
bool near_surface(std::span<const Vec3> positions,const ir::Transform &placement,const ir::Camera &camera,
                  const Profile &profile=defaults,const LodSettings &lod=default_lod);
// 多角色时先处理投影步长较小的可见皮肤。
float priority_step(std::span<const Vec3> positions,const ir::Transform &placement,const ir::Camera &camera,
                    const Profile &profile,const LodSettings &lod);
// 空结果沿用原网格。只为当前镜头生成渲染几何，编辑控制笼保持不变。
Detail refine(const Surface &surface,const ir::Transform &placement,const ir::Camera &camera,Settings settings,
              std::stop_token stop={});
// 生成用于导航的单一水密网格。历史页仍按各自的机位独立缓存，不把合并结果再存入 LRU。
Detail compose(std::span<const Face> base,const ir::Transform &placement,const ir::Camera &camera,
               const Detail &current,std::span<const Detail *const> history,std::stop_token stop={});
}
