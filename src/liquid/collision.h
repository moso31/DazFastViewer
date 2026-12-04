#pragma once
#include "liquid/math.h"

namespace dfv::liquid {
class Boundaries {
  struct Face {Vec3 a,b,c,normal; ir::Bounds bounds;};
  struct Node {ir::Bounds bounds;size_t first=0,last=0,left=0,right=0;};
  struct Contact {Vec3 point,normal;double distance;};
  std::vector<Face> faces_;
  std::vector<Node> nodes_;
  size_t split(size_t first,size_t last);
  Contact nearest(size_t node,Vec3 p,Contact current) const;
  bool intersect(size_t node,Vec3 p,Vec3 displacement,double &fraction,Vec3 &normal) const;
public:
  bool ground=true;
  double height=0,gravity=9.81;
  void add(const ir::Mesh &mesh,const ir::Transform &world);
  void build();
  bool has_mesh() const {return !nodes_.empty();}
  bool blocked(Vec3 a,Vec3 b) const;
  std::optional<Vec3> first_surface(Vec3 a,Vec3 b) const;
  std::optional<double> signed_distance(Vec3 p,double range) const;
  void contact(Vec3 previous,Vec3 &p,Vec3 &velocity,double radius,double adhesion,double seconds) const;
};
}
