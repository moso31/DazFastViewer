#pragma once
#include "skin/lod.h"
#include <nlohmann/json.hpp>

namespace dfv::skin {
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LodLevel,grid,samples,min_step_um,budget,mid_grid,mid_budget,blend_start,blend_end,fade_start,fade_end)
inline void to_json(nlohmann::json &j,const LodSettings &v){
  v.validate();
  j={{"multiplier",v.multiplier},{"levels",v.levels},{"priority",v.priority},{"progress",v.progress},
     {"tiles",v.tiles},{"first_budget",v.first_budget},{"passes",v.passes}};
}
inline void from_json(const nlohmann::json &j,LodSettings &v){
  LodSettings next;
  next.multiplier=j.value("multiplier",1.);
  next.priority=j.value("priority",next.priority);
  next.progress=j.value("progress",next.progress);
  for(const char *key:{"tiles","first_budget","passes"})if(j.contains(key)){
    const auto &n=j.at(key);
    if(!n.is_number_integer()||n.get<double>()<1||n.get<double>()>std::numeric_limits<int>::max())
      throw std::invalid_argument("近处预览分区数、中点上限和轮数必须为正整数");
  }
  next.tiles=j.value("tiles",next.tiles);
  next.first_budget=j.value("first_budget",next.first_budget);
  next.passes=j.value("passes",next.passes);
  if(j.contains("levels")){
    const auto &a=j.at("levels");
    if(!a.is_array()||a.size()>next.levels.size())throw std::invalid_argument("微观皮肤 LOD 应按 0 至 3 顺序设置");
    for(size_t i=0;i<a.size();++i){
      // 允许旧版设置和诊断文件只覆盖部分参数，其余使用对应档位的默认值。
      nlohmann::json row=next.levels[i];row.update(a[i]);
      for(const char *key:{"grid","mid_grid","budget","mid_budget"}){
        const auto &n=row.at(key);
        if(!n.is_number_integer()||n.get<double>()<1||n.get<double>()>std::numeric_limits<int>::max())
          throw std::invalid_argument("微观皮肤 LOD 网格密度和预算必须为正整数");
      }
      row.get_to(next.levels[i]);
    }
  }
  next.validate();v=next;
}
}
