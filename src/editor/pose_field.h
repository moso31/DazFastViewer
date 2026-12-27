#pragma once
#include "render_ir/scene.h"
#include <algorithm>
#include <cmath>
#include <span>

namespace dfv::editor::navigation {
// 把新姿势中的采样点映回当前 OptiX 快照。坐标为去掉实例平移的世界米，
// 仅传递逆向位移，细分顶点、UV、材质和遮挡仍由原来的光追场景提供。
struct PoseField {
  struct Sample {float x=0,y=0,z=0,w=0;};
  static constexpr int resolution=48;
  // 三个边界采样点，另留一个点覆盖浮点向上取整。
  static constexpr size_t side=resolution+4,max_bytes=side*side*side*sizeof(Sample);
  std::vector<Sample> cells;
  ir::Vec3 lower{};
  float step=0;
  int nx=0,ny=0,nz=0;
  bool build(const ir::Transform &world,std::span<const ir::Vec3> before,std::span<const ir::Vec3> after,
             std::span<const uint32_t> controls={}){
    if(after.empty()||(controls.empty()?before.size():controls.size())!=after.size())return false;
    auto linear=world;
    for(int j:{3,7,11})linear.value[j]=0;
    ir::Bounds bounds;
    for(auto p:after)bounds.add(linear.point(p));
    const auto a=bounds.minimum,b=bounds.maximum;
    step=std::max({b.x-a.x,b.y-a.y,b.z-a.z})/resolution;
    if(!(step>0)||!std::isfinite(step))return false;
    // 仅给控制点覆盖的区域分配网格。外围的衣物由相邻的运动延拓。
    lower={a.x-step,a.y-step,a.z-step};
    auto size=[&](float d){return int(std::ceil(d/step))+3;};
    nx=size(b.x-a.x);ny=size(b.y-a.y);nz=size(b.z-a.z);
    cells.assign(size_t(nx)*ny*nz,{});
    for(size_t i=0;i<after.size();++i){
      const auto src=controls.empty()?i:controls[i];
      if(src>=before.size())return false;
      const auto u=before[src],v=after[i],p=linear.point(v);
      const auto delta=linear.point({u.x-v.x,u.y-v.y,u.z-v.z});
      if(!std::isfinite(delta.x)||!std::isfinite(delta.y)||!std::isfinite(delta.z))return false;
      const float x=(p.x-lower.x)/step,y=(p.y-lower.y)/step,z=(p.z-lower.z)/step;
      if(!(x>=0&&x<nx-1&&y>=0&&y<ny-1&&z>=0&&z<nz-1))return false;
      const int ix=int(x),iy=int(y),iz=int(z);
      const float dx=x-ix,dy=y-iy,dz=z-iz;
      for(int k=0;k<8;++k){
        const float w=((k&1)?dx:1-dx)*((k&2)?dy:1-dy)*((k&4)?dz:1-dz);
        auto &c=cells[ix+(k&1)+nx*(iy+((k>>1)&1)+ny*(iz+(k>>2)))];
        c.x+=delta.x*w;c.y+=delta.y*w;c.z+=delta.z*w;c.w+=w;
      }
    }
    // 由近到远逐层填充空格，整层完成后才向下一层传播。未移动区域的零位移
    // 也是真实样本，不能把一只手的运动延伸到另一只手。
    std::vector<int> active;
    active.reserve(cells.size());
    auto finish=[&](int i){
      auto &v=cells[i];const float inv=1.f/v.w;
      v={v.x*inv,v.y*inv,v.z*inv,-1};
    };
    for(int i=0;i<int(cells.size());++i)if(cells[i].w>0){finish(i);active.push_back(i);}
    for(size_t start=0;start<active.size();){
      const size_t end=active.size();
      for(size_t k=start;k<end;++k){
        const int i=active[k],x=i%nx,y=(i/nx)%ny;
        const auto v=cells[i];
        auto spread=[&](int j){
          auto &c=cells[j];if(c.w<0)return;
          if(!c.w)active.push_back(j);
          c.x+=v.x;c.y+=v.y;c.z+=v.z;c.w+=1;
        };
        if(x)spread(i-1);
        if(x+1<nx)spread(i+1);
        if(y)spread(i-nx);
        if(y+1<ny)spread(i+nx);
        if(i>=nx*ny)spread(i-nx*ny);
        if(i+nx*ny<int(cells.size()))spread(i+nx*ny);
      }
      start=end;
      for(size_t k=end;k<active.size();++k)finish(active[k]);
    }
    return !active.empty();
  }
};
}
