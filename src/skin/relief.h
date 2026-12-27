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

// 掌跖面与各指趾独立的正交坐标。关节从根部到末节排列，拇指、拇趾只用后两项。
struct PadChart {
  Vec3 origin,along,across,volar;
  struct Joint {float u=0,v=0,radius=0;};
  std::array<Joint,3> joints{};
  float scale=1;
  unsigned digit=0;
  // 掌面中由小指到食指的指根坐标，按掌宽归一化。面组不足时采用基型近似值。
  std::array<ir::Vec2,4> roots{{{30.5f,-30.5f},{38,-11.4f},{40,9.5f},{37.5f,30.5f}}};
  bool plantar=false;
  // 前足从拇趾到小趾的趾根投影。缺少足背或趾甲的局部试片使用近似值。
  std::array<ir::Vec2,5> toes{{{42,-32},{46,-11},{44,5},{35,19},{26,30}}};
  // 指根位于指蹼前方，指间褶向手腕侧略退。细分和采样使用相同的位置。
  float crease_centre(int i)const{
    if(plantar)return joints[i].u;
    const bool thumb=!joints[0].radius;
    const float offset=i==0?.72f:i==1?(thumb?.32f:-.19f):-.36f;
    return joints[i].u+offset*joints[i].radius;
  }
};
float palm_fold_distance(const PadChart &palm,Vec3 point);
float sole_fold_distance(const PadChart &sole,Vec3 point);
// 统一在基型毫米空间采样。d 是一个细分边长，低于采样精度的频段逐渐淡出。
struct Sample {
  Vec3 p,normal;
  float d,compression;
  std::span<const Vec3> nail_centres;
  const Profile &profile=defaults;
  const PadChart *pad=nullptr;
};
// 细分网格存低频相位场，Cycles 插值后才求波形。像素覆盖和几何覆盖分别滤波。
inline float ridge_period(Zone zone,const Profile &profile){
  const float mm=zone==Zone::toe?.473f:zone==Zone::finger?.426f:zone==Zone::sole?.54f:.49f;
  return mm*std::max(.2f,float(profile.ridge_spacing));
}
struct RidgeBump {
  float pixel_mm,middle;
  ir::Vec2 value{};
};
float height_mm(Zone zone,const Sample &s,RidgeBump *bump=nullptr);
void ridge_bump(Zone zone,const Sample &s,RidgeBump &bump);
float mid_height_mm(Zone zone,const Sample &s);
// 以未开孔的局部表面为零点。先求原始截面再分别缩放两侧，避免改变孔口的过零位置。
inline float pore_height_mm(float h,const Profile &p){
  return h*float(h<0?p.pore_depth:p.pore_rim);
}
float follicle_depth_mm(float radius,float distance);
}
