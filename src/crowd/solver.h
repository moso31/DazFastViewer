#pragma once
#include "crowd/model.h"
#include "runtime/physics_settings.h"
#include <stop_token>
namespace dfv::crowd {
class Solver {
  struct Body {ir::Vec3 velocity,turn;float half,radius,scale;};
  struct Cell {int x,y,z;};
  std::vector<Body> bodies_;
  std::vector<Person> previous_;
  std::vector<int> heads_,next_;
  std::vector<Cell> cells_;
  std::vector<size_t> order_,ends_;
  ir::Vec3 up_,acceleration_;
  float floor_;
  bool ground_;
  std::optional<Placement> projection_;
  void contact(size_t i,size_t j);
  bool pairs(size_t begin,size_t end,std::stop_token);
public:
  Frame frame;
  size_t contacts=0;
  Solver(const Config &,const ir::Transform &,const runtime::PhysicsOptions &);
  bool step(std::stop_token stop={});
};
}
