#pragma once
#include "render_ir/scene.h"
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace dfv::liquid {
using ir::Vec3;
inline Vec3 operator+(Vec3 a,Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline Vec3 operator-(Vec3 a,Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline Vec3 operator*(Vec3 a,double k) { return {float(a.x*k),float(a.y*k),float(a.z*k)}; }
inline double dot(Vec3 a,Vec3 b) { return double(a.x)*b.x+double(a.y)*b.y+double(a.z)*b.z; }
inline Vec3 cross(Vec3 a,Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline double length(Vec3 p) { return std::sqrt(dot(p,p)); }
inline Vec3 unit(Vec3 p) { const double l=length(p); return l>0?p*(1/l):Vec3{}; }
inline bool finite(Vec3 p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
inline Vec3 vector(const ir::Transform &t,Vec3 p) {
  const auto &m=t.value;
  return {m[0]*p.x+m[1]*p.y+m[2]*p.z,m[4]*p.x+m[5]*p.y+m[6]*p.z,m[8]*p.x+m[9]*p.y+m[10]*p.z};
}
inline constexpr double pi=std::numbers::pi;
}
