#pragma once
#include "render_ir/scene.h"
#include <map>

namespace dfv::runtime {
// 手柄临时结果按实例编号覆盖场景。刚性附件只需矩阵，无须再次上传几何。
struct PosePreview {
  std::map<uint32_t,std::vector<ir::Vec3>> points;
  std::map<uint32_t,ir::Transform> motion;
};
}
