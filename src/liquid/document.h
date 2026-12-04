#pragma once
#include "liquid/solver.h"
namespace dfv::editor {struct Document;struct Snapshot;}
namespace dfv::liquid {
const System *find(const editor::Document &,const editor::Snapshot &,const std::string &id);
std::vector<std::pair<std::string,std::string>> collision_candidates(const editor::Document &,const editor::Snapshot &);
void install(editor::Document &,const System &,bool record=true);
struct CollisionMesh {ir::Mesh mesh; ir::Transform world;};
struct Inputs {
  ir::Transform world;
  std::vector<CollisionMesh> obstacles;
};
Inputs inputs(const ir::Scene &,const System &);
Boundaries boundaries(const Inputs &,bool ground,double height,double gravity);
}
