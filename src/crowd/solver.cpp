#include "crowd/solver.h"
#include "crowd/math.h"
#include <bit>
#include <limits>

namespace dfv::crowd {
Solver::Solver(const Config &c,const ir::Transform &world,const runtime::PhysicsOptions &env) {
  validate(c);
  frame=c.settled?*c.settled:generate(c,world,env.ground_height);
  if(c.project_ground)projection_.emplace(c,world,env.ground_height);
  const auto &w=world.value;
  const Vec3 up{w[8],w[9],w[10]};
  const float scale=std::sqrt(dot(up,up));
  if(!(scale>1.e-6f))throw std::runtime_error("人群缩放过小，无法模拟");
  up_=up*(1/scale);ground_=env.ground;floor_=(env.ground_height-w[11])/scale;
  const auto local=ir::inverse(world);
  acceleration_=(local.point({0,0,-float(c.gravity*env.gravity)})-local.point({}))*(1.f/(30*30));
  if(projection_)acceleration_={};
  const size_t n=frame.people.size();
  std::map<int,std::vector<size_t>> levels;
  bodies_.resize(n);previous_.resize(n);next_.resize(n);cells_.resize(n);
  for(size_t i=0;i<n;++i){
    auto &b=bodies_[i];
    const float height=appearance(c,uint32_t(i)).height;
    if(projection_&&c.settled)frame.people[i]=projection_->place(frame.people[i],height);
    b.scale=float(c.scale(uint32_t(i)));
    if(!c.scale_overrides.empty())levels[std::ilogb(b.scale)].push_back(i);
    b.radius=float(c.radius)*height/1.76f;
    b.half=.48f*height-b.radius;
  }
  // 尺寸相差很大时分别建网格，避免一个巨人让所有正常人物挤进同一格。
  if(levels.size()>1){
    order_.reserve(n);
    for(const auto &[level,indices]:levels){
      order_.insert(order_.end(),indices.begin(),indices.end());
      ends_.push_back(order_.size());
    }
  }else ends_.push_back(n);
}
namespace {
// 在胶囊轴线上分配接触位移，偏心碰撞同时产生转动。每人始终只有一个刚性轴。
void move(Person &p,Vec3 normal,float depth,float lever,float half,float scale){
  const Vec3 tangent=normal-p.axis*dot(normal,p.axis);
  const float torque=lever/(half*half+.02f*scale*scale);
  const float correction=depth/(1+torque*lever*dot(tangent,tangent));
  p.center=p.center+normal*correction;
  p.axis=unit_vector(p.axis+tangent*(torque*correction));
}
}
void Solver::contact(size_t i,size_t j) {
  auto &a=frame.people[i],&b=frame.people[j];
  const Vec3 v=a.center-b.center;
  const float ha=bodies_[i].half,hb=bodies_[j].half,r=bodies_[i].radius+bodies_[j].radius;
  if(std::abs(v.x)>r+ha*std::abs(a.axis.x)+hb*std::abs(b.axis.x)||
     std::abs(v.y)>r+ha*std::abs(a.axis.y)+hb*std::abs(b.axis.y)||
     std::abs(v.z)>r+ha*std::abs(a.axis.z)+hb*std::abs(b.axis.z))return;
  const float ab=dot(a.axis,b.axis),av=dot(a.axis,v),bv=dot(b.axis,v),denom=1-ab*ab;
  float s=std::clamp(denom>1e-5f?(ab*bv-av)/denom:-.5f*av,-ha,ha);
  float t=std::clamp(s*ab+bv,-hb,hb);
  s=std::clamp(t*ab-av,-ha,ha);
  const Vec3 delta=v+a.axis*s-b.axis*t;
  const float d2=dot(delta,delta);
  if(d2>=r*r)return;
  ++contacts;
  const float d=std::sqrt(d2);
  const float size=std::min(bodies_[i].scale,bodies_[j].scale);
  const Vec3 normal=d>1e-6f*size?delta*(1/d):unit_vector(cross(a.axis,b.axis),i%2?Vec3{1,0,0}:Vec3{0,1,0});
  const float correction=std::min(.45f*(r-d),.065f*size);
  move(a,normal,correction,s,ha,bodies_[i].scale);
  move(b,normal,-correction,t,hb,bodies_[j].scale);
}
bool Solver::pairs(size_t begin,size_t end,std::stop_token stop){
  const auto &people=frame.people;
  if(begin==end)return true;
  auto member=[&](size_t k){return order_.empty()?k:order_[k];};
  // 按当前最大轴向投影设置网格步长。直立时只搜索很窄的横向邻域。
  Vec3 extent{};
  for(size_t k=0;k<end;++k){
    const auto i=member(k);
    const auto a=people[i].axis;const auto &b=bodies_[i];
    extent.x=std::max(extent.x,b.radius+std::abs(a.x)*b.half);
    extent.y=std::max(extent.y,b.radius+std::abs(a.y)*b.half);
    extent.z=std::max(extent.z,b.radius+std::abs(a.z)*b.half);
  }
  const Vec3 inv{.5f/extent.x,.5f/extent.y,.5f/extent.z};
  const auto cell=[](float x){return int(std::floor(std::clamp(x,-1.e9f,1.e9f)));};
  Cell lo{1000000000,1000000000,1000000000},hi{-lo.x,-lo.y,-lo.z};
  for(size_t k=0;k<end;++k){
    const auto i=member(k);
    const auto p=people[i].center;
    const Cell c{cell(p.x*inv.x),cell(p.y*inv.y),cell(p.z*inv.z)};
    cells_[i]=c;
    if(k<begin)continue;
    lo={std::min(lo.x,c.x),std::min(lo.y,c.y),std::min(lo.z,c.z)};
    hi={std::max(hi.x,c.x),std::max(hi.y,c.y),std::max(hi.z,c.z)};
  }
  const size_t nx=hi.x-lo.x+3,ny=hi.y-lo.y+3,nz=hi.z-lo.z+3;
  const bool dense=double(nx)*ny*nz<8.*(end-begin)+4096;
  const size_t slots=dense?nx*ny*nz:std::bit_ceil((end-begin)*2);
  heads_.assign(slots,-1);
  // 稠密体积直接寻址，细长或稀疏体积用哈希，内存只随人数增长。
  auto key=[&](Cell c)->size_t{
    if(dense)return c.x-lo.x+1+nx*(c.y-lo.y+1+ny*(c.z-lo.z+1));
    return ((uint32_t(c.x)*73856093u)^(uint32_t(c.y)*19349663u)^(uint32_t(c.z)*83492791u))&(slots-1);
  };
  for(size_t k=begin;k<end;++k){
    const auto i=member(k);
    int &head=heads_[key(cells_[i])];next_[i]=head;head=int(i);
  }
  for(size_t k=0;k<end;++k){
    if((k&4095)==0&&stop.stop_requested())return false;
    const auto i=member(k);
    const Cell c=cells_[i];
    const bool smaller=k<begin;
    if(smaller&&(c.x<lo.x-1||c.x>hi.x+1||c.y<lo.y-1||c.y>hi.y+1||c.z<lo.z-1||c.z>hi.z+1))continue;
    // 同尺寸只查一侧的 13 个相邻格；较小的成员另查当前层的全部相邻格。
    for(int z=smaller?-1:0;z<=1;++z)for(int y=smaller||z?-1:0;y<=1;++y)for(int x=(smaller||y||z)?-1:0;x<=1;++x){
      const Cell q{c.x+x,c.y+y,c.z+z};
      if(smaller&&(q.x<lo.x||q.x>hi.x||q.y<lo.y||q.y>hi.y||q.z<lo.z||q.z>hi.z))continue;
      int attempts=0;
      for(int j=smaller||x||y||z?heads_[key(q)]:next_[i];j>=0&&attempts<48;j=next_[j],++attempts){
        if(!dense&&(cells_[j].x!=q.x||cells_[j].y!=q.y||cells_[j].z!=q.z))continue;
        contact(i,j);
      }
    }
  }
  return true;
}
bool Solver::step(std::stop_token stop){
  contacts=0;
  auto &people=frame.people;
  previous_=people;
  for(size_t i=0;i<people.size();++i){
    auto &p=people[i];auto &b=bodies_[i];
    p.center=p.center+limited(b.velocity+acceleration_,std::min(.26f*b.scale,b.radius*1.4f));
    p.axis=unit_vector(p.axis+b.turn);
  }
  size_t first=0;
  for(auto end:ends_){
    if(stop.stop_requested()||!pairs(first,end,stop))return false;
    first=end;
  }
  for(size_t i=0;i<people.size();++i){
    auto &p=people[i];auto &b=bodies_[i];
    if(projection_){
      // 只保留地面内的碰撞位移。强制投影也适用于关闭了重力地面的项目。
      const float height=(b.half+b.radius)/.48f;
      p.axis=projection_->axis;
      p=projection_->place(p,height);
      b.velocity=limited(p.center-previous_[i].center,.26f*b.scale)*.55f;
      continue;
    }
    const float alignment=dot(up_,p.axis);
    float gap=floor_+b.radius+b.half*std::abs(alignment)-dot(up_,p.center);
    const bool grounded=ground_&&gap>=0;
    if(grounded){
      move(p,up_,gap,alignment>0?-b.half:b.half,b.half,b.scale);
      gap=floor_+b.radius+b.half*std::abs(dot(up_,p.axis))-dot(up_,p.center);
      p.center=p.center+up_*std::max(0.f,gap);
    }
    b.velocity=limited(p.center-previous_[i].center,.26f*b.scale)*(grounded?.55f:.987f);
    if(grounded)b.velocity=b.velocity-up_*dot(b.velocity,up_);
    b.turn=limited(p.axis-previous_[i].axis,.14f)*(grounded?.76f:.945f);
  }
  ++frame.number;return true;
}
}
