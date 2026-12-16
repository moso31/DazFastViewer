#pragma once
#include "render_ir/scene.h"
#include <map>
#include <memory>
#include <nlohmann/json.hpp>

namespace dfv::crowd {
inline constexpr int max_people=1'000'000'000;
// 仅逐人碰撞和定格需要完整姿态数组。远景和按编号定位不受此限制。
inline constexpr int max_simulated=1'000'000;
inline constexpr double min_scale=.0001,max_scale=1.e6;
enum class MaskPreset {image,circle,rounded,noise,clusters};
struct Mask {
  std::string name;
  int width=0,height=0;
  std::vector<uint8_t> pixels;
  uint64_t weight=0;
  MaskPreset preset=MaskPreset::image;
  uint32_t variation=0;
};
std::shared_ptr<const Mask> make_mask(std::string name,int width,int height,std::vector<uint8_t> pixels,
    MaskPreset preset=MaskPreset::image,uint32_t variation=0);

struct Person {
  ir::Vec3 center,axis{0,0,1};
  bool operator==(const Person &) const=default;
};
struct Frame {
  uint32_t number=0;
  std::vector<Person> people;
};
struct Config {
  double width=20,depth=8,height=1.9,density=1.5;
  int limit=10000,seed=1234;
  bool project_ground=false,procedural=false;
  double frequency=6,threshold=.34,contrast=3.2,edge_fade=.15;
  int octaves=5;
  double radius=.19,gravity=1;
  double person_scale=1;
  // 内部使用从零开始的生成编号，只有单独指定的成员才占用条目。
  std::map<uint32_t,double> scale_overrides;
  double scale(uint32_t index)const{
    if(scale_overrides.empty())return person_scale;
    const auto it=scale_overrides.find(index);
    return it==scale_overrides.end()?person_scale:it->second;
  }
  int steps=60,draw_limit=50000;
  bool children=true,use_library=true;
  std::shared_ptr<const Mask> mask;
  std::shared_ptr<const Frame> settled;
  bool operator==(const Config &) const=default;
};
std::shared_ptr<const Mask> preset_mask(MaskPreset,const Config &,uint32_t variation=0);
std::shared_ptr<const Mask> noise_preview(const Config &);
double noise_density(const Config &,double u,double v);
using Groups=std::map<std::string,Config>;
struct Library;
using Libraries=std::map<std::string,std::shared_ptr<const Library>>;
void validate(const Config &);
bool same_distribution(const Config &,const Config &);
bool same_size(const Config &,const Config &);
void update_pose(const Config &previous,Config &next);
size_t count(const Config &);
uint32_t random_bits(uint32_t x);
struct Appearance {int model;float height;uint32_t style;};
Appearance appearance(const Config &,uint32_t index);
// 将局部脚点沿世界 Z 轴移到项目地面，身体保持世界竖直。
struct Placement {
  bool projected;
  ir::Transform world;
  float ground;
  ir::Vec3 vertical,axis{0,0,1};
  Placement(const Config &,const ir::Transform &world={},float ground_height=0);
  Person place(Person p,float height) const;
};
Frame generate(const Config &,const ir::Transform &world={},float ground_height=0);
nlohmann::json json(const Config &);
Config from_json(const nlohmann::json &);
}
