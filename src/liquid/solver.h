#pragma once
#include "liquid/model.h"
#include "liquid/collision.h"
#include "liquid/lattice.h"
#include <functional>
#include <unordered_map>

namespace dfv::liquid {
// 在同一批次内复用固定碰撞网格。调用方持有边界，改变姿态、地面或粒距时新建求解器。
class Solver {
  const Boundaries &boundaries_;
  double h_;
  std::unordered_map<Cell,std::array<bool,3>,CellHash> walls_;
  std::array<bool,3> walls(Cell cell);
public:
  Solver(const Boundaries &boundaries,double particle_spacing):boundaries_(boundaries),h_(2*particle_spacing){}
  void advance(State &state,const System &system,const ir::Transform &world,const std::function<bool()> &cancel={});
};
// 单帧调用也可独立使用。取消时由调用方丢弃未完成的帧。
void advance(State &state,const System &system,const ir::Transform &world,const Boundaries &boundaries,
             const std::function<bool()> &cancel={});
ir::Mesh surface(const State &state,double spacing,const ir::Transform &world_to_mesh={},bool smooth_connections=true);
}
