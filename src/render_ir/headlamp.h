#pragma once
#include "render_ir/options.h"

namespace dfv::ir {
// DAZ 的 General Render / Auto Headlamp 使用 0=Never、1=When No Scene Lights。
// 2 是查看器针对当前观察相机的强制开启选项。头灯不写入场景灯列表。
inline void ensure_headlamp_options(OptionNode &node,double fallback=1) {
  if(node.id.empty()||!option(node,"Environment Mode"))return;
  auto add=[&](const char *id,const char *label,double initial,double maximum,double step)->Option &{
    auto found=std::find_if(node.parameters.begin(),node.parameters.end(),[&](const auto &p){return p.id==id;});
    if(found==node.parameters.end()){
      Option p;p.id=id;p.value={initial};node.parameters.push_back(std::move(p));found=std::prev(node.parameters.end());
    }
    auto &p=*found;p.label=label;p.group="/Environment";p.minimum=0;p.maximum=maximum;p.step=step;
    p.supported=p.value.size()==1;p.visible=true;return p;
  };
  auto &mode=add("Auto Headlamp","相机头灯（Auto Headlamp）",fallback,2,1);
  mode.type="enum";mode.choices={"关闭","自动（无场景灯时）","始终开启"};
  add("DFV Headlamp Intensity","头灯强度",1,10,.1).type="float";
}

inline bool permits_headlamp(const OptionNode &node) {
  const double mode=number(node,"Environment Mode",-1);
  return !node.id.empty()&&(mode==0||mode==3);
}
inline float headlamp_gain(const RenderOptions &options,const std::vector<AreaLight> &lights) {
  const auto &node=options.environment;
  if(!permits_headlamp(node))return 0;
  const double mode=number(node,"Auto Headlamp",1);
  if(mode==0)return 0;
  if(mode!=2&&std::any_of(lights.begin(),lights.end(),[](const AreaLight &light){
    return std::max({light.power.x,light.power.y,light.power.z})>0;
  }))return 0;
  return float(std::max(0.,number(node,"DFV Headlamp Intensity",1)));
}

// 单独调头灯不必重建世界着色器、HDRI 采样表和导航材质贴图。
inline bool same_environment_except_headlamp(const RenderOptions &a,const RenderOptions &b) {
  const auto &x=a.environment,&y=b.environment;
  return a.environment_file==b.environment_file&&a.backdrop==b.backdrop&&x.id==y.id&&
    std::equal(x.parameters.begin(),x.parameters.end(),y.parameters.begin(),y.parameters.end(),
      [](const auto &p,const auto &q){
        return p.id==q.id&&(p.id=="Auto Headlamp"||p.id=="DFV Headlamp Intensity"||p.value==q.value);
      });
}

// 相机短边视场角和画幅共同决定光锥。中心保持均匀，边角柔和衰减。
struct HeadlampCone {float outer_cos,inv_width;};
inline HeadlampCone headlamp_cone(float half_width,float half_height) {
  const float r2=half_width*half_width+half_height*half_height;
  auto cosine=[&](float scale){return 1.f/std::sqrt(1.f+r2*scale*scale);};
  const float outer=cosine(1.35f);
  return {outer,1.f/std::max(1.e-7f,cosine(.45f)-outer)};
}
}
