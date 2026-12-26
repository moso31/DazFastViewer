#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace dfv::skin {
// 本机偏好独立于角色 Profile。距离以画面短边在基型上覆盖的毫米数计。
struct LodLevel {
  int grid;
  double samples,min_step_um;
  int budget,mid_grid,mid_budget;
  double blend_start=76,blend_end=156,fade_start=285,fade_end=448;
  bool operator==(const LodLevel &) const=default;
};

struct LodSettings {
  double multiplier=1;
  bool priority=true,progress=true;
  int tiles=8,first_budget=64000,passes=2;
  std::array<LodLevel,4> levels{{
    {388,1,1.5,235000,160,28000},
    {620,1.25,1.1,510000,228,54000},
    {960,1.72,.78,1100000,340,105000},
    {1450,2.6,.55,2150000,462,180000}
  }};
  bool operator==(const LodSettings &) const=default;
  const LodLevel &level(double index)const{return levels[size_t(std::round(std::clamp(index,0.,3.)))];}
  bool same_level(const LodSettings &other,double index)const{
    return multiplier==other.multiplier&&level(index)==other.level(index);
  }

  void validate()const{
    if(tiles<2||tiles>128||first_budget<1||passes<1||passes>3)
      throw std::invalid_argument("近处优先需要每边 2 至 128 个分区、正的中点上限和 1 至 3 轮预览");
    const auto positive=[](double x){return x>0&&x<=std::numeric_limits<float>::max()&&float(x)>0;};
    if(!positive(multiplier))throw std::invalid_argument("微观皮肤全局距离倍率必须为正数");
    for(size_t i=0;i<levels.size();++i){
      const auto &q=levels[i];
      auto fail=[i](const char *reason){throw std::invalid_argument("微观皮肤 LOD "+std::to_string(i)+" "+reason);};
      // 在实际计算精度下也要留出平滑插值区间。
      if(!positive(q.blend_start)||!positive(q.fade_end)||
         !(float(q.blend_start)<float(q.blend_end)&&float(q.blend_end)<=float(q.fade_start)&&float(q.fade_start)<float(q.fade_end)))
        fail("请按顺序设置距离，满足 0 < 过渡开始 < 进入中景 ≤ 淡出开始 < 完全淡出");
      if(q.grid<=0||q.mid_grid<=0||!positive(q.samples)||!positive(q.min_step_um/1000.))
        fail("网格密度、采样密度和最小步长必须为正数");
      if(q.budget<=0||q.mid_budget<=0)fail("新增中点上限必须为正整数");
    }
  }
};
inline constexpr LodSettings default_lod{};
}
