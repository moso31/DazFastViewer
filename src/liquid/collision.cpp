#include "liquid/collision.h"
#include "liquid/lattice.h"

namespace dfv::liquid {
namespace {
double distance_squared(const ir::Bounds &b,Vec3 p) {
  const Vec3 q{std::clamp(p.x,b.minimum.x,b.maximum.x),std::clamp(p.y,b.minimum.y,b.maximum.y),std::clamp(p.z,b.minimum.z,b.maximum.z)};
  return dot(p-q,p-q);
}
bool segment_overlaps(const ir::Bounds &b,Vec3 origin,Vec3 step,double last) {
  double first=0;
  for(int i=0;i<3;++i) {
    const double lo=component(b.minimum,i),hi=component(b.maximum,i),p=component(origin,i),d=component(step,i);
    if(std::abs(d)<1e-15) {if(p<lo||p>hi)return false;continue;}
    double t0=(lo-p)/d,t1=(hi-p)/d;
    if(t0>t1) std::swap(t0,t1);
    first=std::max(first,t0); last=std::min(last,t1);
    if(first>last) return false;
  }
  return true;
}
Vec3 closest(Vec3 p,Vec3 a,Vec3 b,Vec3 c) {
  const Vec3 ab=b-a,ac=c-a,ap=p-a;
  const double d1=dot(ab,ap),d2=dot(ac,ap);
  if(d1<=0&&d2<=0)return a;
  const Vec3 bp=p-b;
  const double d3=dot(ab,bp),d4=dot(ac,bp);
  if(d3>=0&&d4<=d3)return b;
  const double vc=d1*d4-d3*d2;
  if(vc<=0&&d1>=0&&d3<=0)return a+ab*(d1/(d1-d3));
  const Vec3 cp=p-c;
  const double d5=dot(ab,cp),d6=dot(ac,cp);
  if(d6>=0&&d5<=d6)return c;
  const double vb=d5*d2-d1*d6;
  if(vb<=0&&d2>=0&&d6<=0)return a+ac*(d2/(d2-d6));
  const double va=d3*d6-d5*d4;
  if(va<=0&&d4>=d3&&d5>=d6)return b+(c-b)*((d4-d3)/(d4-d3+d5-d6));
  return a+ab*(vb/(va+vb+vc))+ac*(vc/(va+vb+vc));
}
}
void Boundaries::add(const ir::Mesh &mesh,const ir::Transform &world) {
  for(const auto &tri:mesh.triangles) {
    if(!mesh.draws(tri)) continue;
    Face f{};
    f.a=world.point(mesh.positions.at(tri.vertices[0]));
    f.b=world.point(mesh.positions.at(tri.vertices[1]));
    f.c=world.point(mesh.positions.at(tri.vertices[2]));
    auto n=cross(f.b-f.a,f.c-f.a);
    if(dot(n,n)<1e-24) continue;
    f.normal=unit(n); f.bounds.add(f.a); f.bounds.add(f.b); f.bounds.add(f.c);
    faces_.push_back(f);
  }
}
size_t Boundaries::split(size_t first,size_t last) {
  Node node; node.first=first; node.last=last;
  for(size_t i=first;i<last;++i){node.bounds.add(faces_[i].bounds.minimum);node.bounds.add(faces_[i].bounds.maximum);}
  const size_t id=nodes_.size(); nodes_.push_back(node);
  if(last-first>8) {
    const Vec3 d=node.bounds.maximum-node.bounds.minimum;
    int axis=d.y>d.x?1:0; if(d.z>component(d,axis))axis=2;
    const size_t middle=first+(last-first)/2;
    std::nth_element(faces_.begin()+first,faces_.begin()+middle,faces_.begin()+last,[axis](const Face &a,const Face &b){
      return component(a.bounds.center(),axis)<component(b.bounds.center(),axis);
    });
    nodes_[id].left=split(first,middle); nodes_[id].right=split(middle,last);
  }
  return id;
}
void Boundaries::build() {
  nodes_.clear();
  if(!faces_.empty())split(0,faces_.size());
}
Boundaries::Contact Boundaries::nearest(size_t index,Vec3 p,Contact hit) const {
  const auto &node=nodes_[index];
  if(distance_squared(node.bounds,p)>hit.distance) return hit;
  if(node.left) return nearest(node.right,p,nearest(node.left,p,hit));
  for(size_t i=node.first;i<node.last;++i) {
    const auto &f=faces_[i];
    if(distance_squared(f.bounds,p)>hit.distance)continue;
    const Vec3 q=closest(p,f.a,f.b,f.c);
    const double d=dot(p-q,p-q);
    if(d<hit.distance) hit={q,f.normal,d};
  }
  return hit;
}
bool Boundaries::intersect(size_t index,Vec3 p,Vec3 d,double &fraction,Vec3 &normal) const {
  const auto &node=nodes_[index];
  if(!segment_overlaps(node.bounds,p,d,fraction))return false;
  if(node.left) {
    const bool left=intersect(node.left,p,d,fraction,normal);
    return intersect(node.right,p,d,fraction,normal)||left;
  }
  bool found=false;
  for(size_t i=node.first;i<node.last;++i) {
    const auto &f=faces_[i]; const Vec3 ab=f.b-f.a,ac=f.c-f.a,h=cross(d,ac);
    const double det=dot(ab,h);
    if(std::abs(det)<1e-18)continue;
    const Vec3 s=p-f.a,q=cross(s,ab); const double u=dot(s,h)/det,v=dot(d,q)/det,t=dot(ac,q)/det;
    if(u<0||v<0||u+v>1||t<0||t>fraction)continue;
    fraction=t; normal=dot(f.normal,d)>0?f.normal*(-1):f.normal; found=true;
  }
  return found;
}
bool Boundaries::blocked(Vec3 a,Vec3 b) const {
  if(ground&&std::min(a.z,b.z)<height) return true;
  double fraction=1; Vec3 normal{};
  return !nodes_.empty()&&intersect(0,a,b-a,fraction,normal);
}
std::optional<Vec3> Boundaries::first_surface(Vec3 a,Vec3 b) const {
  double fraction=1;Vec3 normal{};const Vec3 travel=b-a;
  if(nodes_.empty()||!intersect(0,a,travel,fraction,normal))return {};
  return a+travel*fraction;
}
std::optional<double> Boundaries::signed_distance(Vec3 p,double range) const {
  if(nodes_.empty())return {};
  const auto hit=nearest(0,p,{{},{},range*range});
  if(hit.distance>=range*range)return {};
  return std::copysign(std::sqrt(hit.distance),dot(p-hit.point,hit.normal));
}
void Boundaries::contact(Vec3 previous,Vec3 &p,Vec3 &velocity,double radius,double adhesion,double dt) const {
  auto apply=[&](Vec3 normal,double distance) {
    if(distance>radius*(1+(adhesion>0)))return;
    const double speed=dot(velocity,normal);
    const Vec3 tangent=velocity-normal*speed;
    if(distance<radius)p=p+normal*(radius-distance);
    const double separating=std::max(0.,speed-adhesion*dt);
    velocity=tangent*std::exp(-adhesion*dt)+normal*separating;
    if(distance>radius)p=p-normal*std::min(distance-radius,adhesion*dt*dt);
  };
  if(!nodes_.empty()) {
    Vec3 n{}; double fraction=1; const Vec3 travel=p-previous;
    if(intersect(0,previous,travel,fraction,n)) {
      const Vec3 remainder=travel*(1-fraction);
      p=previous+travel*fraction+remainder-n*dot(remainder,n)+n*radius;
      apply(n,radius);
    }
    const double range=radius*(adhesion>0?2:1);
    const auto hit=nearest(0,p,{{},{},range*range});
    if(hit.distance<range*range) {
      const double d=std::sqrt(hit.distance);
      const auto outward=d>1e-9?(p-hit.point)*(1/d):(dot(hit.normal,previous-hit.point)<0?hit.normal*(-1):hit.normal);
      apply(outward,d);
    }
  }
  if(ground)apply({0,0,1},double(p.z)-height);
}
}
