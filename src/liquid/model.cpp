#include "liquid/model.h"
#include "liquid/math.h"
#include "runtime/decimal_float.h"
#include <nlohmann/json.hpp>
#include <set>

namespace dfv::liquid {
namespace {
constexpr size_t particle_budget=2000000;
using J=nlohmann::json;
J components(Vec3 v) { return {runtime::decimal_float(v.x),runtime::decimal_float(v.y),runtime::decimal_float(v.z)}; }
Vec3 components(const J &j) {
  auto v=j.get<std::array<float,3>>();
  return {v[0],v[1],v[2]};
}
uint32_t source_seed(uint32_t seed,const std::string &id) {
  for(unsigned char c:id) seed=(seed^c)*16777619u;
  return seed;
}
double uniform(uint32_t &state) {
  state=1664525u*state+1013904223u;
  return (double(state)+.5)/4294967296.;
}
void check_capacity(double count,size_t current) {
  if(!std::isfinite(count)||count>double(particle_budget-current))
    throw std::runtime_error("液体粒子数超过单系统预算，请增大粒子间距或减小液量");
}
}

void validate(const System &s) {
  if(s.id.empty()||!finite(s.origin)||!std::isfinite(s.particle_spacing())||s.spacing<=0||!std::isfinite(s.density)||s.density<=0||
     !std::isfinite(s.turbulence_scale)||s.turbulence_scale<=0||s.frames<1)
    throw std::runtime_error("液体身份、粒子间距、密度、帧数或湍流尺度无效");
  for(double value:{s.viscosity,s.tension,s.adhesion,s.turbulence})
    if(!std::isfinite(value)||value<0) throw std::runtime_error("液体物性须为有限非负数");
  std::set<std::string> ids;
  for(const auto &v:s.sources) {
    if(v.id.empty()||!ids.insert(v.id).second||int(v.shape)<0||int(v.shape)>3||
       !finite(v.center)||!finite(v.size)||!finite(v.rotation)||!finite(v.velocity)||
       v.size.x<=0||v.size.y<=0||v.size.z<=0||!std::isfinite(v.speed)||v.speed<0||
       !std::isfinite(v.flow_ml_s)||v.flow_ml_s<0||!std::isfinite(v.spread_degrees)||
       v.spread_degrees<0||v.spread_degrees>=90) throw std::runtime_error("液体源参数或身份无效");
  }
  ids.clear();
  for(const auto &id:s.colliders)
    if(id.empty()||!ids.insert(id).second) throw std::runtime_error("液体碰撞对象引用无效");
}

J json(const System &s) {
  validate(s);
  J sources=J::array();
  for(const auto &v:s.sources) sources.push_back({
    {"id",v.id},{"shape",int(v.shape)},{"enabled",v.enabled},{"center",components(v.center)},
    {"rotation",components(v.rotation)},{"size",components(v.size)},{"velocity",components(v.velocity)},
    {"use_flow",v.use_flow},{"speed",v.speed},{"flow_ml_s",v.flow_ml_s},{"spread",v.spread_degrees}});
  return {{"version",1},{"id",s.id},{"origin",components(s.origin)},{"sources",sources},{"colliders",s.colliders},{"spacing",s.spacing},
          {"fast_preview",s.fast_preview},{"smooth_surface",s.smooth_surface},{"density",s.density},{"viscosity",s.viscosity},{"tension",s.tension},{"adhesion",s.adhesion},
          {"turbulence",s.turbulence},{"turbulence_scale",s.turbulence_scale},{"seed",s.seed},{"frames",s.frames}};
}
System from_json(const J &j) {
  if(j.at("version")!=1) throw std::runtime_error("未知液体数据版本");
  System s;
  j.at("id").get_to(s.id);
  s.origin=components(j.at("origin"));
  s.sources.clear();
  for(const auto &item:j.at("sources")) {
    Source v;
    v.id=item.at("id"); v.shape=Shape(item.at("shape").get<int>()); v.enabled=item.at("enabled");
    v.center=components(item.at("center")); v.rotation=components(item.at("rotation"));
    v.size=components(item.at("size")); v.velocity=components(item.at("velocity"));
    v.use_flow=item.at("use_flow"); v.speed=item.at("speed"); v.flow_ml_s=item.at("flow_ml_s");
    v.spread_degrees=item.at("spread"); s.sources.push_back(v);
  }
  j.at("colliders").get_to(s.colliders); s.spacing=j.at("spacing"); s.density=j.at("density");
  s.fast_preview=j.value("fast_preview",false);
  s.smooth_surface=j.value("smooth_surface",true);
  s.viscosity=j.at("viscosity"); s.tension=j.at("tension"); s.adhesion=j.at("adhesion");
  s.turbulence=j.at("turbulence"); s.turbulence_scale=j.at("turbulence_scale");
  s.seed=j.at("seed"); s.frames=j.at("frames");
  validate(s);
  return s;
}
ir::Transform source_frame(const Source &v,const ir::Transform &world) {
  const Vec3 r=v.rotation*(pi/180);
  const float x=std::cos(r.x),sx=std::sin(r.x),y=std::cos(r.y),sy=std::sin(r.y),z=std::cos(r.z),sz=std::sin(r.z);
  ir::Transform local{{z*y,z*sy*sx-sz*x,z*sy*x+sz*sx,v.center.x,
                       sz*y,sz*sy*sx+z*x,sz*sy*x-z*sx,v.center.y,-sy,y*sx,y*x,v.center.z}};
  return world*local;
}
Vec3 outlet_axis(const ir::Transform &frame){
  auto normal=unit(cross(vector(frame,{1,0,0}),vector(frame,{0,1,0})));
  return dot(normal,vector(frame,{0,0,-1}))>=0?normal:normal*(-1);
}
State initial_state(const System &s,const ir::Transform &world) {
  validate(s);
  State state; state.system_id=s.id;
  for(const auto &v:s.sources) {
    if(v.emitter()) {
      state.emitters[v.id].random=source_seed(s.seed,v.id);
      continue;
    }
    if(!v.enabled) continue;
    const auto t=source_frame(v,world);
    const Vec3 axes[]{vector(t,{v.size.x,0,0}),vector(t,{0,v.size.y,0}),vector(t,{0,0,v.size.z})};
    std::array<int,3> n{};
    double samples=1;
    for(int axis=0;axis<3;++axis) {
      const double cells=std::max(1.,std::ceil(length(axes[axis])/s.particle_spacing()));
      samples*=cells; check_capacity(samples,state.particles.size()); n[axis]=int(cells);
    }
    const size_t first=state.particles.size();
    for(int k=0;k<n[2];++k) for(int j=0;j<n[1];++j) for(int i=0;i<n[0];++i) {
      Vec3 p{float((i+.5)/n[0]-.5),float((j+.5)/n[1]-.5),float((k+.5)/n[2]-.5)};
      if(v.shape==Shape::sphere&&dot(p,p)>.25) continue;
      p={p.x*v.size.x,p.y*v.size.y,p.z*v.size.z};
      state.particles.push_back({t.point(p),vector(t,v.velocity),0});
    }
    const double filled=std::abs(dot(axes[0],cross(axes[1],axes[2])))*(v.shape==Shape::sphere?pi/6:1);
    if(filled<=0||state.particles.size()==first) throw std::runtime_error("液体初始体积为空");
    const double volume_per_particle=filled/double(state.particles.size()-first);
    for(size_t i=first;i<state.particles.size();++i) state.particles[i].volume=volume_per_particle;
  }
  return state;
}
void emit_particles(State &state,const System &s,const ir::Transform &world,double dt) {
  const double spacing=s.particle_spacing(),parcel=spacing*spacing*spacing;
  for(const auto &v:s.sources) {
    if(!v.enabled||!v.emitter()) continue;
    auto &out=state.emitters.at(v.id);
    const auto t=source_frame(v,world);
    const Vec3 a=vector(t,{v.size.x,0,0}),b=vector(t,{0,v.size.y,0});
    const Vec3 normal=outlet_axis(t),tangent=unit(a),bitangent=unit(cross(normal,tangent));
    const double area=length(cross(a,b))*(v.shape==Shape::disk?pi/4:1);
    if(!(area>0)) throw std::runtime_error("液体喷口截面积为零");
    const double flow=v.use_flow?v.flow_ml_s*1e-6:v.speed*area;
    const double desired=out.remainder+flow*dt;
    const double count=std::floor(desired/parcel);
    check_capacity(count,state.particles.size());
    out.remainder=desired-count*parcel;
    for(size_t i=0;i<size_t(count);++i) {
      double x=uniform(out.random)-.5,y=uniform(out.random)-.5;
      if(v.shape==Shape::disk) {
        const double angle=2*pi*(x+.5),radius=.5*std::sqrt(y+.5);
        x=radius*std::cos(angle); y=radius*std::sin(angle);
      }
      const double azimuth=2*pi*uniform(out.random);
      const double slope=std::tan(v.spread_degrees*pi/180)*std::sqrt(uniform(out.random));
      const auto velocity=(normal+(tangent*std::cos(azimuth)+bitangent*std::sin(azimuth))*slope)*(flow/area);
      state.particles.push_back({t.point({float(x*v.size.x),float(y*v.size.y),0}),velocity,parcel});
    }
    out.volume+=count*parcel;
  }
}
double volume(const State &state) {
  double total=0;
  for(const auto &p:state.particles) total+=p.volume;
  return total;
}
}
