#pragma once
#include <algorithm>
#include <utility>

namespace dfv {
enum class Reconstruction {bilinear,bicubic};
inline constexpr float max_viewport_sharpen=20.f;
struct PreviewHair {
  float width=6.f;
  bool strand_cards=false;
  float card_width() const{return strand_cards?width:0.f;}
  bool operator==(const PreviewHair &) const=default;
};
struct ViewportQuality {
  int percent=100;
  Reconstruction reconstruction=Reconstruction::bicubic;
  float sharpen=0;
  PreviewHair hair;
  bool operator==(const ViewportQuality &) const=default;
};
inline std::pair<int,int> render_size(int width,int height,int percent,bool moving=false) {
  const double factor=std::clamp(percent,50,100)/100.;const int divisor=moving?4:1;
  return {std::max(1,int(width*factor+.5)/divisor),std::max(1,int(height*factor+.5)/divisor)};
}
}
