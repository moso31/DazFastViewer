#include "crowd/layout.h"
#include "crowd/math.h"
#include <algorithm>
#include <stdexcept>

namespace dfv::crowd {
namespace {
double uniform(uint32_t key){return (random_bits(key)+.5)/4294967296.;}
}

Layout::Layout(const Config &c):seed_(uint32_t(c.seed)){
  validate(c);
  const auto n=uint32_t(count(c));
  const auto layers=c.project_ground?1u:std::max(1u,std::min(n,uint32_t(c.height/1.87)));
  int w=1,h=1;
  if(n&&(c.procedural||(c.mask&&c.mask->weight!=255*c.mask->pixels.size()))){
    // 积分图只在工作线程构建，随分布复用。2048² × 255 仍可用 32 位无符号数。
    if(c.procedural){
      w=h=std::clamp(int(std::min(1024.,std::ldexp(c.frequency,c.octaves+1))),256,1024);
    }else{w=c.mask->width;h=c.mask->height;}
    stride_=w+1;
    integral_.resize(size_t(stride_)*(h+1));
    for(int j=0;j<h;++j){
      uint32_t sum=0;
      for(int i=0;i<w;++i){
        const uint32_t key=uint32_t(j*w+i)*2;
        sum+=c.procedural?uint32_t(std::round(255*noise_density(c,(i+uniform(key))/w,(j+uniform(key+1))/h)))
                         :c.mask->pixels[j*w+i];
        const int k=j*stride_+i+1;
        integral_[k+stride_]=integral_[k]+sum;
      }
    }
    if(!integral_.back()){
      // 极窄的噪声峰可能只命中分层积分样点，仍严格使用这些非零区域。
      auto fallback=c;fallback.procedural=false;fallback.mask=noise_preview(c);
      *this=Layout(fallback);return;
    }
  }
  root_={0.,double(w),0.,double(h),0,layers,0,n};
  dx_=c.width/w;dy_=c.depth/h;dz_=layers==1?0.:c.height/layers;
}

uint32_t Layout::weight(const Cell &a)const{
  const int x=int(a.x0),y=int(a.y0)*stride_,r=int(std::ceil(a.x1)),b=int(std::ceil(a.y1))*stride_;
  return integral_[b+r]-integral_[b+x]-integral_[y+r]+integral_[y+x];
}

std::pair<Layout::Cell,Layout::Cell> Layout::split(const Cell &a)const{
  Cell left=a,right=a;
  const double w=a.x1-a.x0,h=a.y1-a.y0;
  // 当只剩下一人时仍在有亮度的像素内取样，不允许跨入透明通道。
  const double x=a.size==1&&w<=1?0:w*dx_,y=a.size==1&&h<=1?0:h*dy_;
  const double z=a.size>1&&a.z1-a.z0>1?(a.z1-a.z0)*dz_:0;
  double fraction=.5;
  if(z>std::max(x,y)){
    const auto half=(a.z1-a.z0)/2;
    left.z1=right.z0=a.z0+half;
    fraction=double(half)/(a.z1-a.z0);
  }else if(x>=y){
    left.x1=right.x0=a.x0+(w>1?std::floor(w*.5):w*.5);
    if(w>1)fraction=double(weight(left))/weight(a);
  }else{
    left.y1=right.y0=a.y0+(h>1?std::floor(h*.5):h*.5);
    if(h>1)fraction=double(weight(left))/weight(a);
  }
  const uint32_t key=seed_^random_bits(a.first)^random_bits(a.size+uint32_t(a.x0)*131u+uint32_t(a.y0)*8191u+a.z0)
                    ^random_bits(uint32_t(a.x1)+uint32_t(a.y1)*4099u);
  const double exact=fraction*a.size;
  left.size=uint32_t(exact)+(uniform(key)<exact-std::floor(exact));
  right.first+=left.size;right.size-=left.size;
  return {left,right};
}

Person Layout::locate(const Config &c,const Placement &placement,Cell a,uint32_t i)const{
  while(a.size>1||a.x1-a.x0>1||a.y1-a.y0>1){
    const auto [left,right]=split(a);
    a=i<right.first?left:right;
  }
  const auto key=seed_*1664525u+i*7;
  const double x=std::lerp(a.x0,a.x1,.12+.76*uniform(key+1))*dx_-c.width*.5;
  const double y=c.depth*.5-std::lerp(a.y0,a.y1,.12+.76*uniform(key+2))*dy_;
  const auto layer=a.z0+random_bits(key+3)%(a.z1-a.z0);
  const double bottom=layer*dz_+uniform(key+4)*std::max(0.,dz_-1.87);
  const float height=appearance(c,i).height;
  return placement.place({{float(x),float(y),float(bottom+.5*height)}},height);
}

Person Layout::person(const Config &c,const Placement &placement,uint32_t index)const{
  if(index>=root_.size)throw std::out_of_range("人群编号越界");
  return locate(c,placement,root_,index);
}

std::vector<Layout::Sample> Layout::visible(const Config &c,const Placement &placement,
                                           const ir::Camera &camera,size_t budget)const{
  struct Node {
    Cell cell;
    double priority;
    bool operator<(const Node &b)const{
      return priority!=b.priority?priority<b.priority:cell.first>b.cell.first;
    }
  };
  std::vector<Node> heap;
  std::vector<Sample> samples;
  if(!root_.size||!budget)return samples;
  heap.reserve(std::min<size_t>(budget,root_.size));
  samples.reserve(std::min<size_t>(budget,root_.size));
  // 先投影整个块的包围盒，只有相交的块才会取出成员。优先细化视点附近的大块。
  auto plane=placement.world;
  if(placement.projected){
    plane.value[8]=plane.value[9]=plane.value[10]=0;plane.value[11]=placement.ground;
  }
  const auto view=ir::inverse(camera.transform)*plane;
  const auto &m=view.value;
  const auto &world=placement.world.value;
  const float scale=std::max({std::hypot(world[0],world[4],world[8]),std::hypot(world[1],world[5],world[9]),
                              std::hypot(world[2],world[6],world[10])});
  const float pad=2.1f*scale*float(c.person_scale);
  const float tan_half=std::tan(camera.fov*.5f)/std::min(camera.width,camera.height);
  auto enqueue=[&](const Cell &a){
    if(!a.size)return;
    const auto p=view.point({float((a.x0+a.x1)*.5*dx_-c.width*.5),float(c.depth*.5-(a.y0+a.y1)*.5*dy_),
                             float((a.z0+a.z1)*.5*dz_)});
    const float x=float((a.x1-a.x0)*.5*dx_),y=float((a.y1-a.y0)*.5*dy_),z=float((a.z1-a.z0)*.5*dz_);
    const auto radius=[&](int k){return std::abs(m[k])*x+std::abs(m[k+1])*y+std::abs(m[k+2])*z;};
    const float far=p.z+radius(8)+pad;
    double weight=1;
    if(root_.size>budget){
      const float u=std::abs(p.x)-radius(0)-pad,v=std::abs(p.y)-radius(4)-pad;
      const float w=camera.width*tan_half*far,h=camera.height*tan_half*far;
      if(far<=0||u>preview_extent*w||v>preview_extent*h)return;
      // 分块边长随分箱面积的平方根调整。只在一侧的块比角落保留更多细节。
      const auto resolution=[](float d,float extent){
        if(d<=detail_extent*extent)return 1.f;
        return d<=near_extent*extent?1/std::sqrt(near_stride):1/std::sqrt(outer_stride);
      };
      weight=resolution(u,w)*resolution(v,h);
    }
    const double depth=std::max(double(pad)*.25,double(p.z-radius(8)));
    // 等深度的整排块若同时一分为二，颗粒大小会沿等深线突变。
    // 用块的固定编号错开细分位置，相机静止时不会逐帧重掷。
    const double stagger=.78+.44*uniform(a.first^random_bits(a.size)^seed_);
    const double priority=a.size==1?0.:weight*stagger*std::max({x,y,z})/depth;
    heap.push_back({a,priority});std::push_heap(heap.begin(),heap.end());
  };
  enqueue(root_);
  // 即使只看到狭长切片、或大部分遮罩全黑，遍历工作量也有独立上界。
  for(size_t i=0;!heap.empty()&&heap.size()<budget&&heap.front().priority>0&&i<4*budget+128;++i){
    const auto [left,right]=split(heap.front().cell);
    std::pop_heap(heap.begin(),heap.end());heap.pop_back();
    enqueue(left);enqueue(right);
  }
  // 分块已完成，后面只按屏幕位置合并，不再按优先级弹出数十万次。
  // 只有能逐人绘制的小群需要保留编号顺序，避免微小视角变化打乱面表。
  if(root_.size<=budget)std::sort(heap.begin(),heap.end(),[](const Node &a,const Node &b){return a.cell.first<b.cell.first;});
  for(const auto &node:heap){
    const auto &a=node.cell;
    auto index=a.first+random_bits(a.first^seed_)%a.size;
    auto population=a.size;
    if(!c.scale_overrides.empty()){
      for(auto it=c.scale_overrides.lower_bound(a.first);it!=c.scale_overrides.end()&&it->first<a.first+a.size;++it)
        --population;
      if(!population)continue;
      while(c.scale_overrides.contains(index))index=a.first+(index-a.first+1)%a.size;
    }
    samples.push_back({index,population,locate(c,placement,a,index)});
  }
  // 单独放大的成员可能跨过本来在视锥外的块，必须按其真实尺寸再次裁剪。
  for(const auto &[i,s]:c.scale_overrides)if(i<root_.size)
    samples.push_back({i,1,person(c,placement,i)});
  return samples;
}
}
