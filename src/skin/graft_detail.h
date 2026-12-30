#pragma once
#include "skin/micro_surface.h"
#include <cmath>

namespace dfv::skin {
// 以原始控制笼定位。顶点已变形或细分后，面组和原始焊接点仍可用。
GraftFrame locate_graft(const ir::Mesh &mesh,std::span<const Vec3> reference);
GraftArea graft_area(GraftKind kind,const ir::Mesh &mesh,const ir::Triangle &triangle,Zone zone);

// 三角形切平面上两个方向的线性伸缩。实例变换由 View 处理。
struct GraftPoint {
  float along=1,across=1,weight=1;
  // 大阴唇、包皮和阴蒂头的混合权重，余量属于小阴唇。负值表示使用基型定位。
  Vec3 layers{-1,0,0};
  float inner=0;
  float scale()const{return std::sqrt(along*across);}
};
Vec3 graft_layers(GraftArea area);
GraftPoint graft_stretch(Vec3 axis,Vec3 rest_u,Vec3 rest_v,Vec3 u,Vec3 v);
GraftPoint graft_midpoint(const GraftPoint &a,const GraftPoint &b);
struct GraftSample {
  float height=0;
  ir::Vec2 complexion{};
  float skin_weight=1;
};
class GraftPattern {
  GraftFrame frame_;
  uint32_t seed_=0;
  float margin_=0;
  struct Vessel {
    float centre,phase,drift,branch,extent,side,width;
  };
  std::array<Vessel,3> paths_{};
  float vessels(float u,float v,float step,float width)const;
public:
  GraftPattern(const GraftFrame &frame,const Profile &profile);
  explicit operator bool()const{return frame_.kind!=GraftKind::none;}
  float margin()const{return margin_;}
  GraftSample sample(Vec3 rest_mm,float step,const GraftPoint &point,const Profile &profile)const;
};
}
