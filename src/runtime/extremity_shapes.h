#pragma once
#include "runtime/morph.h"
#include "runtime/formula.h"

namespace dfv::runtime {
// 在基础网格上构造独立 Morph；以骨架局部坐标定位，左右镜像共享同一参数。
// 同一位移场同时修正关节中心和端点，保持后续姿势编辑的转轴位置。
void append_extremity_shapes(Target &target,FormulaGraph &graph,const ir::Mesh &mesh,const Skin &skin);
bool extremity_shape(const Morph &m);
}
