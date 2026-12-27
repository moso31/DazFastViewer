#pragma once
#include "skin/micro_surface.h"

namespace dfv::skin {
void locate_breasts(std::array<BreastFrame,2> &frames,const ir::Mesh &mesh,std::span<const Vec3> reference);

// 宿主和附件各自以静止面定位。完整模式的乳晕和端面共用一个坐标系。
struct BreastSample {
  float height=0,coverage=0;
  ir::Vec2 complexion{};
};
class BreastPattern {
  struct Spot {
    float x,y,rx,ry,cosine,sine,depth;
    float distance2(float u,float v)const;
  };
  BreastFrame frame_;
  uint32_t seed_=0;
  float radius_=0,areola_=0,cosine_=1,sine_=0;
  float stretch_x_=1,stretch_y_=1,tip_bias_=0,shoulder_=1;
  float contour(float q)const;
  bool full_=false;
  std::array<Spot,16> glands_{},ducts_{};
  unsigned gland_count_=0;
  double count_=0;
  Spot duct(double i,const Profile &p)const;
public:
  BreastPattern(const BreastFrame &frame,const Profile &p,unsigned side);
  BreastSample sample(Vec3 point,float step,float compression,const Profile &p)const;
  float reach()const;
  // 静止面上一个包围球可能触及的轮廓位移和细节余量，均以毫米计。
  struct Extent {float crown=0,detail=0;};
  Extent extent(Vec3 point,float radius,const Profile &p)const;
  bool hd()const{return frame_.hd;}
};
}
