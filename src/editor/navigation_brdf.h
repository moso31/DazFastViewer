#pragma once
#include "render_ir/scene.h"
#include <cmath>

namespace dfv::editor::navigation {
// 实时材质只保留一个高光波瓣。按 Cycles 的 IOR 和 Specular IOR Level
// 换算正视反射率。双高光的权重用于混合反射率，金属底色留给像素着色。
struct Specular {
  float roughness,f0;
};
inline Specular specular(const ir::Material &m){
  if(m.water)return {.14f,.02f};
  const float r=(m.ior-1)/(m.ior+1);
  const auto tint=m.specular_color;
  const float luminance=.2126f*tint.x+.7152f*tint.y+.0722f*tint.z;
  const float base=m.weighted_glossy?m.specular:2*r*r*m.specular*(1-m.translucency);
  const float f0=std::lerp(base*luminance,2*r*r*m.dual_specular,m.dual_weight);
  float rough=m.roughness_from_glossiness?1-m.roughness:m.roughness;
  const float dual=std::lerp(m.dual_roughness2,m.dual_roughness1,m.dual_ratio);
  if(dual>0)rough=std::lerp(rough,dual,m.dual_weight);
  // 普通网格上未解析的皮肤凹凸也会展宽高光，不能按光滑镜面处理。
  if(m.bump_texture>=0||m.normal_texture>=0)
    rough=std::sqrt(rough*rough+.12f*m.subsurface*(1-m.metallic));
  return {std::clamp(rough,.09f,1.f),std::clamp(f0,0.f,1.f)};
}

// 预积分 GGX 的方向反射率。两个系数分别乘正视、掠射反射率。
// 每个进程只在后台生成一次，运行时每像素一次双线性查表。
struct EnvironmentBrdf {
  static constexpr int side=64;
  std::array<ir::Vec2,side*side> values{};
  EnvironmentBrdf(){
    constexpr int samples=256;
    for(int y=0;y<side;++y){
      const float rough=(y+.5f)/side,a=rough*rough,a2=a*a;
      for(int i=0;i<samples;++i){
        // 按 GGX 法线分布采样半程向量。各向同性允许视线固定在 xz 平面。
        const float u=(i+.5f)/samples;
        const float nh=std::sqrt((1-u)/(1-u+a2*u));
        constexpr float golden_angle=2.39996323f;
        const float hx=std::sqrt(std::max(0.f,1-nh*nh))*std::cos(i*golden_angle);
        for(int x=0;x<side;++x){
          const float nv=(x+.5f)/side;
          const float vh=nv*nh+std::sqrt(1-nv*nv)*hx;
          const float nl=2*vh*nh-nv;
          if(nl<=0)continue;
          // 与直接光相同的 Smith 可见性，抵消采样密度并计入半程向量的雅可比。
          const float weight=2*vh*nl/(nh*(nl*std::sqrt(nv*nv*(1-a2)+a2)+nv*std::sqrt(nl*nl*(1-a2)+a2)));
          const float t=std::max(0.f,1-vh),f=t*t*t*t*t;
          auto &v=values[y*side+x];v.x+=(1-f)*weight/samples;v.y+=f*weight/samples;
        }
      }
    }
  }
};
}
