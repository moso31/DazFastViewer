#pragma once
#include "render_ir/scene.h"
#include <memory>
#include <string>

namespace dfv::runtime {
struct WeightCalibration {double kg=0,kg_per_liter=0;std::string branch;};
WeightCalibration calibrate_weight(double liters,double height_cm);
struct PartWeight {
  std::string label;
  double liters=0,kg=0;
  size_t triangles=0,boundary_edges=0,nonmanifold_edges=0;
  size_t polygons=0,cap_triangles=0,cap_winding_conflicts=0;
};
struct WeightFace {std::array<uint32_t,3> vertices;uint32_t polygon=0,group=0;};
struct WeightPartMesh {
  std::vector<uint32_t> faces;
  std::vector<std::array<uint32_t,2>> boundary;
  std::vector<std::array<ir::Vec3,3>> caps;
};
// 与体积求和使用相同的三角剖分、面组筛选和封口方向，避免可视化另算一套范围。
struct WeightInspection {
  std::vector<ir::Vec3> positions;
  std::vector<WeightFace> faces;
  std::vector<std::string> groups;
  std::vector<WeightPartMesh> parts;
};
struct WeightResult {
  double height_cm=0,liters=0,kg=0,coefficient=0;
  std::string branch;
  size_t boundary_edges=0,nonmanifold_edges=0;
  std::vector<PartWeight> parts;
  std::vector<std::string> notes;
  std::vector<std::string> missing_morphs;
  std::string object_label;
  std::shared_ptr<const WeightInspection> inspection;
};
// 拓扑只预处理一次，后续复用三角形、面组与封口连通分量。
class WeightTopology {
  struct Data;
  std::shared_ptr<const Data> data_;
public:
  explicit WeightTopology(const ir::Mesh &mesh);
  WeightResult measure(const std::vector<ir::Vec3> &positions,const ir::Transform &world,bool character,double density=1000,bool inspect=false) const;
};
}
