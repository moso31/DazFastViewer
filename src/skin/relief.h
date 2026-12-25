#pragma once
#include "skin/micro_surface.h"
#include <cmath>

namespace dfv::skin {
inline Vec3 operator+(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec3 operator-(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Vec3 operator*(Vec3 a,float b){return {a.x*b,a.y*b,a.z*b};}
inline float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec3 cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline float length(Vec3 a){return std::sqrt(dot(a,a));}
inline Vec3 unit(Vec3 a){return a*(1/std::max(length(a),1e-20f));}
inline float smooth(float a,float b,float x){
  const float t=std::clamp((x-a)/(b-a),0.f,1.f);return t*t*(3-2*t);
}
inline uint32_t mix_bits(uint32_t v){
  v^=v>>16;v*=0x7feb352du;v^=v>>15;v*=0x846ca68bu;return v^(v>>16);
}
inline float random01(uint32_t v){return float(mix_bits(v)>>8)*(1.f/16777216);}

// 统一在基型毫米空间采样。d 是一个细分边长，低于采样精度的频段逐渐淡出。
struct Sample {
  Vec3 p,normal;
  float d,compression;
  std::span<const Vec3> nail_centres;
  const Profile &profile=defaults;
};
float height_mm(Zone zone,const Sample &s);
float mid_height_mm(Zone zone,const Sample &s);
float follicle_depth_mm(float radius,float distance);
}
