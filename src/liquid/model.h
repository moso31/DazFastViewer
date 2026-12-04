#pragma once
#include "render_ir/scene.h"
#include <map>
#include <nlohmann/json.hpp>

namespace dfv::liquid {
enum class Shape { sphere, box, disk, rectangle };
struct Source {
  std::string id="initial";
  Shape shape=Shape::sphere;
  bool enabled=true, use_flow=false;
  ir::Vec3 center{}, rotation{}, size{.1f,.1f,.1f}, velocity{};
  double speed=.5, flow_ml_s=50, spread_degrees=0;
  bool emitter() const {return shape==Shape::disk || shape==Shape::rectangle;}
  bool operator==(const Source &) const=default;
};
struct System {
  std::string id;
  ir::Vec3 origin{0,0,.25f};
  std::vector<Source> sources{Source{}};
  std::vector<std::string> colliders;
  double spacing=.005, density=1000, viscosity=.001, tension=.072, adhesion=0;
  double turbulence=0, turbulence_scale=.03;
  uint32_t seed=1;
  int frames=20;
  bool fast_preview=false;
  bool smooth_surface=true;
  double particle_spacing() const {return fast_preview?2*spacing:spacing;}
  bool operator==(const System &) const=default;
};
using Systems=std::map<std::string,System>;
struct Particle {
  ir::Vec3 position, velocity;
  double volume=0;
  bool operator==(const Particle &) const=default;
};
struct Emission {
  double remainder=0, volume=0;
  uint32_t random=0;
  bool operator==(const Emission &) const=default;
};
struct State {
  std::string system_id;
  uint64_t frame=0;
  std::vector<Particle> particles;
  std::map<std::string,Emission> emitters;
};
inline constexpr double fps=60;
void validate(const System &system);
nlohmann::json json(const System &system);
System from_json(const nlohmann::json &value);
ir::Transform source_frame(const Source &source,const ir::Transform &world);
ir::Vec3 outlet_axis(const ir::Transform &frame);
State initial_state(const System &system,const ir::Transform &world={});
void emit_particles(State &state,const System &system,const ir::Transform &world,double seconds);
double volume(const State &state);
}
