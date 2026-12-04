#pragma once
#include "liquid/model.h"

namespace dfv::liquid {
struct MaterialPreset {
  const char *name;
  double density, viscosity, tension, adhesion;

  void apply(System &s) const {
    s.density=density;
    s.viscosity=viscosity;
    s.tension=tension;
    s.adhesion=adhesion;
  }
  bool matches(const System &s) const {
    return s.density==density && s.viscosity==viscosity && s.tension==tension && s.adhesion==adhesion;
  }
};

// 常见液体的近似模拟起点。列依次为 kg/m³、Pa·s、N/m 和求解器的接触附着强度。
// 挂滴液沿用前臂高黏度对照场景。湍流由场景决定。
inline constexpr MaterialPreset material_presets[]={
  {"清水",             1000, .001,   .072,  0},
  {"海水",             1025, .00108, .074,  0},
  {"乙醇",              789, .0012,  .022,  0},
  {"全脂牛奶",         1030, .002,   .050,  .3},
  {"菜籽油",            920, .065,   .033,  1},
  {"橄榄油",            915, .080,   .033,  1.5},
  {"硅油（100 cSt）",   964, .0964,  .0209, .5},
  {"挂滴液",           1000, .20,    .040,  4},
  {"甘油",             1261, 1.42,   .0634, 3},
  {"洗发液",           1030, 2.5,    .030,  3},
  {"玉米糖浆",         1380, 3,      .076,  4},
  {"蜂蜜",             1420, 8,      .065,  5},
};
}
