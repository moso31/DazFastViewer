#include "skin/relief.h"
#include "skin/breast.h"
#include "skin/graft_detail.h"
#include "skin/vertex_pages.h"
#include <atomic>
#include <chrono>
#include <future>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <cctype>
#include <numbers>
#include <queue>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace dfv::skin {
namespace {
std::string lower(std::string s){
  for(char &c:s)c=char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool contains(const std::string &s,std::initializer_list<const char *> words){
  for(auto w:words)if(s.find(w)!=std::string::npos)return true;
  return false;
}
}
bool figure(const ir::Mesh &mesh){
  if(mesh.graft_target_vertices||mesh.dynamic_palette||!mesh.curves.empty())return false;
  auto has=[&](const char *slot){return std::find(mesh.material_slots.begin(),mesh.material_slots.end(),slot)!=mesh.material_slots.end();};
  return has("Arms")&&has("Legs")&&(has("Body")||has("Torso"))&&has("Fingernails")&&has("Toenails");
}
Zone region(const ir::Mesh &mesh,uint32_t slot,uint32_t group){
  if(slot>=mesh.material_slots.size())return Zone::none;
  const auto m=lower(mesh.material_slots[slot]);
  const auto g=group<mesh.polygon_groups.size()?lower(mesh.polygon_groups[group]):std::string{};
  // 明确的部位名优先于 “Skin” 等通用后缀。独立槽和共用躯干材质的面组都可分区。
  if(contains(m,{"inner","rectum","vagina","mucosa","urethra","moisture","cavity","hair","shell"}))return Zone::none;
  if(contains(m,{"areola","nipple"}))return Zone::areola;
  if(contains(m,{"breast","chest"}))return Zone::chest;
  if(contains(m,{"genital","labia","pubic","shaft","scrot","glans","penis","foreskin"}))return Zone::genital;
  if(mesh.graft_target_vertices||m=="torso"||m=="body"){
    if(contains(g,{"areola","nipple"}))return Zone::areola;
    if(contains(g,{"breast","pectoral","chest"}))return Zone::chest;
    if(contains(g,{"genital","labia","pubic","scrot","glans","penis","foreskin"}))return Zone::genital;
  }
  if(mesh.graft_target_vertices){
    if(contains(m,{"torso","body","skin","arms","legs"}))return Zone::body;
    return Zone::none;
  }
  if(m=="fingernails")return Zone::fingernail;
  if(m=="toenails")return Zone::toenail;
  if(m=="arms"||m=="legs"){
    // G8 的 Thumb1 是第一掌骨上的大鱼际，真正的两节拇指从 Thumb2 开始。
    if(contains(g,{"hand","carpal"})||g.ends_with("thumb1"))return Zone::palm;
    if(contains(g,{"thumb","index","mid","ring","pinky","finger"}))return Zone::finger;
    if(contains(g,{"toe"}))return Zone::toe;
    if(contains(g,{"foot","metatarsal"}))return Zone::sole;
    return Zone::limb;
  }
  if(m=="torso"||m=="body"){
    if(contains(g,{"abdomen"}))return Zone::abdomen;
    return Zone::body;
  }
  if(m=="face"||m=="head"||m=="ears")return Zone::body;
  return Zone::none;
}
void Surface::append(const ir::Mesh &mesh,std::span<const ir::Triangle> triangles,std::span<const uint32_t> vertices,uint32_t offset,std::span<const Vec3> reference){
  const auto ref=reference.empty()?std::span<const Vec3>(mesh.positions):reference;
  locate_breasts(breasts,mesh,ref);
  const auto frame=locate_graft(mesh,ref);
  // 同一宿主上的胸部、外生殖附件各自定位。多重冲突时不覆盖先前的坐标系。
  const bool supported=frame.kind!=GraftKind::none&&graft.kind==GraftKind::none;
  if(supported)graft=frame;
  std::map<std::pair<uint32_t,uint32_t>,Zone> zones;
  for(const auto &t:triangles){
    if(!mesh.draws(t))continue;
    auto [it,inserted]=zones.try_emplace({t.material_slot,t.polygon_group});
    if(inserted)it->second=region(mesh,t.material_slot,t.polygon_group);
    // 同一个面组内可能有贴合的两层，按源面区分，不能按材质缓存。
    const auto area=supported?graft_area(frame.kind,mesh,t,it->second):GraftArea::none;
    const auto zone=area==GraftArea::none?it->second:Zone::genital;
    Face f{t.vertices,t.uv,t.material_slot+offset,zone,mesh.smooth||zone!=Zone::none};
    f.graft_area=area;
    if(f.zone==Zone::finger){
      const auto &name=mesh.polygon_groups[t.polygon_group];
      if(!name.empty()&&name.back()>='1'&&name.back()<='3')f.finger_segment=uint8_t(name.back()-'0');
    }
    if(!vertices.empty())for(auto &v:f.vertices)v=vertices[v];
    faces.push_back(f);
  }
}

size_t Detail::bytes()const{
  size_t n=(positions.capacity()+normals.capacity()+base_normals.capacity())*sizeof(Vec3)+faces.capacity()*sizeof(Face);
  n+=(ridge.capacity()+complexion.capacity())*sizeof(ir::Vec2);
  if(samples)n+=samples->bytes();
  return n;
}
namespace {
double view_scale(const ir::Transform &placement,const ir::Camera &camera,ir::Transform *normal){
  const auto &a=placement.value,&c=camera.transform.value;
  const double scale=std::cbrt(std::abs(ir::linear_determinant(placement)));
  if(!(scale>0))return 0;
  // 等比缩放（含镜像）时三个奇异值相等。沿用原值，避免相机矩阵的舍入误差改变分档。
  double squares=0;
  for(int i:{0,4,8})for(int j=0;j<3;++j)squares+=double(a[i+j])*a[i+j];
  if(squares<=3*scale*scale*(1+1.e-12)){
    if(normal)*normal=placement;
    return scale;
  }
  if(normal){
    *normal=ir::inverse(placement);
    auto &n=normal->value;
    std::swap(n[1],n[4]);std::swap(n[2],n[8]);std::swap(n[6],n[9]);
  }
  // 把世界变换投影到相机的右轴和上轴，求 2×3 矩阵的最大奇异值。
  // 只沿视线拉伸时，距离仍由各点的实际深度决定。
  double xx=0,xy=0,yy=0;
  for(int j=0;j<3;++j){
    const double x=double(c[0])*a[j]+double(c[4])*a[j+4]+double(c[8])*a[j+8];
    const double y=double(c[1])*a[j]+double(c[5])*a[j+4]+double(c[9])*a[j+8];
    xx+=x*x;xy+=x*y;yy+=y*y;
  }
  return std::sqrt(.5*(xx+yy+std::hypot(xx-yy,2*xy)));
}
// 以画面短边覆盖的基型毫米数分档，长焦和放大实例在相同构图下采用同一档。
struct View {
  const ir::Transform &placement;
  ir::Transform normal_matrix;
  const ir::Camera &camera;
  const LodLevel &quality;
  float blend_start,blend_end,fade_start,fade_end,min_step;
  float scale,hx,hy,pitch,span_per_mm,mid_pitch;
  double range;
  View(const ir::Transform &xf,const ir::Camera &c,const Profile &profile,const LodSettings &lod):placement(xf),camera(c),
    quality(lod.level(profile.lod)),blend_start(float(quality.blend_start)),blend_end(float(quality.blend_end)),
    fade_start(float(quality.fade_start)),fade_end(float(quality.fade_end)),min_step(float(quality.min_step_um/1000.)),
    range(detail_range(profile)*lod.multiplier){
    scale=float(view_scale(xf,c,&normal_matrix));
    const int short_side=std::min(c.width,c.height);
    const float pixel=std::tan(.5f*c.fov)/short_side;
    hx=pixel*c.width;hy=pixel*c.height;
    pitch=2*std::max(pixel/float(quality.samples),std::max(hx,hy)/quality.grid);
    span_per_mm=2*std::min(hx,hy);
    mid_pitch=std::max({pitch,3*pixel,span_per_mm/quality.mid_grid});
  }
  // 先用双精度抵消大世界坐标和实例缩放，后续距离均按局部毫米计算。
  Vec3 project(Vec3 p)const{
    const auto &a=placement.value,&c=camera.transform.value;
    auto component=[&](int i){
      return double(a[i])*p.x+double(a[i+1])*p.y+double(a[i+2])*p.z+(double(a[i+3])-c[i+3]);
    };
    const double x=component(0),y=component(4),z=component(8);
    auto axis=[&](int i){return float((x*c[i]+y*c[i+4]+z*c[i+8])*1000/scale);};
    return {axis(0),axis(1),axis(2)};
  }
  Vec3 direction(Vec3 p,const ir::Transform &matrix)const{
    const auto &a=matrix.value,&c=camera.transform.value;
    auto component=[&](int i){return a[i]*p.x+a[i+1]*p.y+a[i+2]*p.z;};
    const float x=component(0),y=component(4),z=component(8);
    auto axis=[&](int i){return (x*c[i]+y*c[i+4]+z*c[i+8])*1000/scale;};
    return {axis(0),axis(1),axis(2)};
  }
  Vec3 direction(Vec3 p)const{return direction(p,placement);}
  Vec3 normal_direction(Vec3 p)const{return direction(p,normal_matrix);}
  float span(float z)const{return z*span_per_mm;}
  // 只调节网格、频段和淡出的尺度。视锥与像素过滤仍使用真实投影。
  // 拉远时先保留近景末端的步长，不再加密已足够细的极近景。
  float detail_span(float z)const{
    const float actual=span(z);
    const float scaled=float(actual/range);
    return range<=1?scaled:std::min(actual,std::max(blend_start,scaled));
  }
  float middle(float z)const{return smooth(blend_start,blend_end,detail_span(z));}
  bool sees(Vec3 p,float r,float margin=0)const{
    return p.z+r+margin>0&&detail_span(p.z-r)<fade_end&&std::abs(p.x)<(p.z+r)*hx+r+margin&&std::abs(p.y)<(p.z+r)*hy+r+margin;
  }
  // 只有三点都在同一裁剪面外才排除。大三角形可能横跨整个画面。
  unsigned outside(Vec3 p,float margin=0)const{
    const float r=.25f+std::max(0.f,p.z)*.05f+margin;
    return (p.x>p.z*hx+r)|((p.x< -p.z*hx-r)<<1)|((p.y>p.z*hy+r)<<2)|
           ((p.y< -p.z*hy-r)<<3)|((p.z<-.2f-margin)<<4)|((detail_span(p.z)>=fade_end)<<5);
  }
  float step(Vec3 p)const{
    if(range>=1&&span(p.z)<=blend_start)return std::max(min_step,p.z*pitch);
    const float width=detail_span(p.z);
    const float depth=width==span(p.z)?p.z:width/span_per_mm;
    return std::max(min_step,depth*std::lerp(pitch,mid_pitch,smooth(blend_start,blend_end,width)));
  }
  float back_scale(Vec3 p,Vec3 normal)const{
    const float mix=middle(p.z);
    if(mix==0)return 1;
    const float facing=dot(unit(normal_direction(normal)),unit(p));
    return 1+2.5f*mix*smooth(.04f,.46f,facing);
  }
  float fade(Vec3 p,float margin=0)const{
    const float side=std::max(std::abs(p.x)-hx*p.z,std::abs(p.y)-hy*p.z)-margin;
    const auto depth=std::max(0.f,p.z);
    return (1-smooth(fade_start,fade_end,detail_span(p.z)))*(1-smooth(.02f+.026f*depth,.12f+depth*.05f,side));
  }
};

// 一个细分三角形的顶点最多继承原三角形的三个纹心。只在分界处额外存权重。
struct ChartMix {
  std::array<uint32_t,3> ids{};
  std::array<float,3> weights{};
  void add(uint32_t id,float w){
    if(!id||w<=0)return;
    for(int j=0;j<3;++j)if(!ids[j]||ids[j]==id){ids[j]=id;weights[j]+=w;return;}
  }
};
struct Vertex {
  Vec3 rest,normal,deformed,view;
  std::array<float,size_t(Zone::count)> weight{};
  float compression=0,height=0;
  uint32_t previous=UINT32_MAX,chart=0,graft=0;
};
// 高度沿变形后的法线施加。基面在画外时，置换后的点仍可能落在屏幕内。
// 只给可能碰到局部结构的基面留余量，沿二分树传递，避免为每个新顶点分配数据。
struct LocalRelief {
  const View &view;
  const Profile &profile;
  BreastPattern patterns[2];
  GraftPattern graft;
  // 仅附件面分配伸缩数据，0 表示无附件。此表不上传到渲染器。
  std::vector<GraftPoint> points;
  size_t base_points=0;
  LocalRelief(const Surface &s,const View &v,const Profile &p):view(v),profile(p),
    patterns{{s.breasts[0],p,0},{s.breasts[1],p,1}},graft(s.graft,p){}
  uint32_t add(GraftPoint p){
    points.push_back(p);
    return uint32_t(points.size());
  }
  uint32_t midpoint(uint32_t a,uint32_t b){
    constexpr GraftPoint empty{1,1,0};
    return add(graft_midpoint(a?points[a-1]:empty,b?points[b-1]:empty));
  }
  float graft_margin(const Vertex &v)const{
    if(!v.graft)return 0;
    const auto &m=points[v.graft-1];
    return graft.point_margin(m)*plane_scale*std::max(m.along,m.across);
  }
  // 粗层按完整的位移范围保留候选面。进入微米级细分前，用已知的褶峰位置
  // 再筛一次，避免在特写时把整圈画外内壁都切到几微米，从而耗尽预算。
  bool wall_visible(const Vertex &a,const Vertex &b,const Vertex &c,Vec3 centre,float size,float margin)const{
    if(!a.graft||!b.graft||!c.graft)return true;
    const auto &m=points[a.graft-1],&n=points[b.graft-1],&o=points[c.graft-1];
    if(std::min({m.inner,n.inner,o.inner})<.95f)return true;
    const auto normal=unit(a.deformed+b.deformed+c.deformed);
    const auto rest=(a.rest+b.rest+c.rest)*(1.f/3);
    const auto point=graft_midpoint(graft_midpoint(m,n),o);
    const auto sample=graft.sample(rest,.05f*point.scale(),point,profile);
    const auto shift=view.direction(normal*(.001f*float(profile.strength)*sample.height));
    // 余量随斜率、细纹振幅和实例伸缩增加。极端参数沿用完整的保守范围。
    const auto width=std::max(.001,std::min(std::abs(profile.wall_cm_width),std::abs(profile.wall_mm_width)));
    const auto fine=(std::abs(profile.wall_micro_height_um)+std::abs(profile.wall_grain_height_um))*.001;
    const float pad=float((4*size/std::min(1.,width)+2*fine+.06)*std::max(1.f,margin/5));
    return pad>=margin||view.sees(centre+shift,.75f*size+.04f+.032f*std::max(0.f,centre.z),pad);
  }
  float weight(const Vertex &v)const{
    return v.weight[size_t(patterns[v.rest.x<0].hd()?Zone::areola:Zone::chest)];
  }
  float margin(Vec3 point,float radius)const{
    const auto e=patterns[point.x<0].extent(point,radius,profile);
    // 平面函数 ±x-hx*z、±y-hy*z 的变化量。非等比缩放也要包括向深度方向的位移。
    return (std::abs(e.crown)+e.detail)*plane_scale;
  }
  float face(Zone zone,const Vertex &a,const Vertex &b,const Vertex &c,bool normals_ready=true)const{
    if(graft&&(a.graft||b.graft||c.graft))
      return std::max({graft_margin(a),graft_margin(b),graft_margin(c)});
    if(zone!=Zone::chest&&zone!=Zone::areola)return 0;
    const auto p=(a.rest+b.rest+c.rest)*(1.f/3);
    const float radius=std::sqrt(std::max({dot(a.rest-p,a.rest-p),dot(b.rest-p,b.rest-p),dot(c.rest-p,c.rest-p)}));
    const auto e=patterns[p.x<0].extent(p,radius,profile);
    if(!normals_ready||!e.crown)return (std::abs(e.crown)+e.detail)*plane_scale;
    // 法线在三角形内插值后再归一化。用公共方向上的最小投影给长度取下界。
    // 正对镜头的凸起通常只会扩大投影，不应在四周再细分一圈等高的画外网格。
    const auto axis=unit(a.deformed+b.deformed+c.deformed);
    const float lower=std::min({dot(a.deformed,axis),dot(b.deformed,axis),dot(c.deformed,axis)});
    if(lower<.1f)return (std::abs(e.crown)+e.detail)*plane_scale;
    auto sweep=[&](Vec3 n){
      const auto d=view.direction(n)*.001f;
      auto plane=[&](float k){return std::max(0.f,k*e.crown)+std::abs(k)*e.detail;};
      return std::max({plane(view.hx*d.z+d.x),plane(view.hx*d.z-d.x),
                       plane(view.hy*d.z+d.y),plane(view.hy*d.z-d.y),plane(d.z)});
    };
    return std::max({sweep(a.deformed),sweep(b.deformed),sweep(c.deformed)})/lower;
  }
  float plane_scale=[&]{
    const auto a=view.direction({.001f,0,0}),b=view.direction({0,.001f,0}),c=view.direction({0,0,.001f});
    const Vec3 x{a.x,b.x,c.x},y{a.y,b.y,c.y},z{a.z,b.z,c.z};
    return std::max({length(x+z*view.hx),length(x-z*view.hx),length(y+z*view.hy),length(y-z*view.hy),length(z)});
  }();
};
struct PadCharts {
  std::vector<PadChart> digits;
  std::array<PadChart,2> palms,soles;
  struct Landmarks {
    Vec3 dorsal;
    std::array<std::vector<Vec3>,3> rings;
    std::vector<Vec3> toe,web;
  };
  // G8 的 Toe 面组还包括前脚掌，且五根趾之间没有独立的节环。趾甲沿连通边
  // 传播后的分界止于趾蹼。在基型足底平面测量趾蹼、趾宽和趾轴，姿势不参与拟合。
  void fit_feet(std::span<const Vec3> centres,const std::vector<Landmarks> &marks,std::vector<Vertex> &vertices){
    for(int side=0;side<2;++side){
      const float sign=side?-1.f:1.f;
      std::vector<size_t> ids;
      for(size_t i=0;i<centres.size();++i)
        if(centres[i].x*sign>=0&&!marks[i].toe.empty())ids.push_back(i);
      if(ids.empty())continue;
      auto &sole=soles[side];
      Vec3 seam{},heel{};
      size_t count=0,rear=0;
      float back=-1e6f;
      for(const auto &v:vertices)if(v.rest.x*sign>=0&&v.weight[size_t(Zone::sole)]){
        back=std::max(back,v.rest.y);
        if(v.weight[size_t(Zone::toe)]){seam=seam+v.rest;++count;}
      }
      for(const auto &v:vertices)if(v.rest.x*sign>=0&&v.weight[size_t(Zone::sole)]&&v.rest.y>back-20){
        heel=heel+v.rest;++rear;
      }
      Vec3 forward{.283f*sign,-.959f,0};
      if(count>=3&&rear){
        seam=seam*(1.f/count);heel=heel*(1.f/rear);
        Vec3 axis=seam-heel;axis.z=0;
        if(length(axis)>50){
          forward=unit(axis);
          sole.origin=seam;sole.along=forward;sole.volar={0,0,-1};sole.plantar=true;
          sole.across={-sign*forward.y,sign*forward.x,0};
          sole.scale=std::clamp(148.f/length(axis),.5f,2.f);
        }
      }
      const Vec3 lateral{-sign*forward.y,sign*forward.x,0};
      auto across=[&](size_t i){return dot(centres[i],lateral);};
      std::sort(ids.begin(),ids.end(),[&](size_t a,size_t b){return across(a)<across(b);});
      for(size_t k=0;k<ids.size();++k){
        const size_t id=ids[k];
        const auto &mark=marks[id];
        const auto c=centres[id];
        // 最近几个分界点的中值比单个斜边顶点更稳定。分趾根部缺失时按足长估计。
        constexpr float typical[]={32,26,22,19,18};
        const float nominal=typical[std::min(k,size_t(4))]/sole.scale;
        std::vector<float> lengths;
        for(auto p:mark.web)lengths.push_back(dot(c-p,forward));
        std::sort(lengths.begin(),lengths.end());
        const float reach=lengths.empty()?nominal:
          std::clamp(lengths[std::min(size_t(1),lengths.size()-1)],.78f*nominal,1.18f*nominal);
        float lo=1e6f,hi=-1e6f;
        for(auto p:mark.toe){
          const float t=dot(c-p,forward)/reach;
          if(t<.42f||t>1)continue;
          const float v=dot(p-c,lateral);
          lo=std::min(lo,v);hi=std::max(hi,v);
        }
        const bool broad=k==0;
        const float radius=(broad?13.f:8.f)/sole.scale;
        const float width=std::clamp((hi-lo)*.5f,.77f*radius,1.16f*radius);
        const float slope=lo<hi?std::clamp(-.5f*(lo+hi)/(.72f*reach),-.26f,.26f):0;
        auto &toe=digits[id];
        toe.origin=c;toe.along=unit(forward+lateral*slope);toe.plantar=true;toe.digit=unsigned(k+1);
        // 趾甲稍向侧方旋转时允许趾腹随之转动，避免把甲尖的坡度投到足底。
        const float roll=.42f*dot(unit(mark.dorsal),lateral);
        toe.across=unit(lateral-forward*slope-Vec3{0,0,roll});
        toe.volar=cross(toe.along,toe.across)*(-sign);
        const float span=reach/dot(forward,toe.along);
        if(!broad)toe.joints[0]={-span,0,width};
        toe.joints[1]={-span*(broad?1.f:.64f),0,width};
        toe.joints[2]={-span*(broad?.55f:.32f),0,width*.96f};
        if(k<5&&ids.size()==5&&sole.along!=Vec3{}){
          const auto root=(c-toe.along*span-sole.origin)*sole.scale;
          sole.toes[k]={dot(root,forward),dot(root,lateral)};
        }
      }
      if(sole.along==Vec3{})continue;
      std::sort(sole.toes.begin(),sole.toes.end(),[](auto a,auto b){return a.y<b.y;});
      // 只让趾腹拥有趾纹。把趾蹼后面的 Toe 顶点连续交回同一套前掌纹流。
      for(auto &v:vertices)if(v.rest.x*sign>=0&&v.chart&&v.weight[size_t(Zone::toe)]){
        const auto &toe=digits[v.chart-1];
        if(!toe.plantar)continue;
        const float base=toe.joints[toe.joints[0].radius?0:1].u;
        const float t=smooth(-7.f,-.45f,(dot(v.rest-toe.origin,toe.along)-base)*sole.scale);
        auto &w=v.weight[size_t(Zone::toe)];
        v.weight[size_t(Zone::sole)]+=w*(1-t);w*=t;
      }
    }
  }
  void fit(std::span<const Vec3> centres,const std::vector<Landmarks> &marks){
    digits.resize(centres.size());
    for(int side=0;side<2;++side){
      const float sign=side?-1.f:1.f;
      Vec3 radial{},ulnar{},direction{};
      std::array<Vec3,4> roots{};
      int count=0;
      for(size_t i=0;i<marks.size();++i){
        const auto &rings=marks[i].rings;
        if(centres[i].x*sign<0||rings[1].size()<3||rings[2].size()<3)continue;
        // 两道指节环决定指轴。用甲面确定绕轴的朝向，尤其是向掌内旋转的拇指。
        std::array<Vec3,3> joint{};
        for(int j=0;j<3;++j)if(!rings[j].empty()){
          for(auto p:rings[j])joint[j]=joint[j]+p;
          joint[j]=joint[j]*(1.f/rings[j].size());
        }
        const auto along=unit(joint[2]-joint[1]);
        const auto across=unit(cross(along,marks[i].dorsal))*sign;
        if(length(across)<.99f)continue;
        auto &chart=digits[i];
        chart={centres[i],along,across,cross(along,across)*sign};
        for(int j=0;j<3;++j)if(rings[j].size()>=3){
          const auto delta=joint[j]-chart.origin;
          float radius=0;
          for(auto p:rings[j])radius=std::max(radius,std::abs(dot(p-joint[j],across)));
          chart.joints[j]={dot(delta,along),dot(delta,across),radius};
        }
        if(!chart.joints[0].radius)continue;
        if(count<4)roots[count]=joint[0];
        if(!count||joint[0].y<radial.y)radial=joint[0];
        if(!count||joint[0].y>ulnar.y)ulnar=joint[0];
        direction=direction+along;
        ++count;
      }
      // 按基型从拇指到小指的顺序编号，随机布局不依赖甲板岛或三角面的遍历顺序。
      for(auto &f:digits)if(f.along!=Vec3{}&&f.origin.x*sign>=0){
        f.digit=1;
        for(const auto &other:digits)
          if(other.along!=Vec3{}&&other.origin.x*sign>=0&&other.origin.y<f.origin.y)++f.digit;
      }
      // 以食指、小指根部之间的跨度标定掌宽。左右手和不同体型各自定位。
      if(count!=4)continue;
      const auto along=unit(direction),volar=unit(cross(along,radial-ulnar))*sign;
      const auto across=cross(volar,along)*sign;
      const float width=dot(radial-ulnar,across);
      if(width<1)continue;
      auto &palm=palms[side];
      palm.scale=61.f/width;
      palm.origin=(radial+ulnar)*.5f-along*(34.f/palm.scale);
      palm.along=along;palm.across=across;palm.volar=volar;
      for(int j=0;j<4;++j){
        const auto offset=(roots[j]-palm.origin)*palm.scale;
        palm.roots[j]={dot(offset,along),dot(offset,across)};
      }
      std::sort(palm.roots.begin(),palm.roots.end(),[](auto a,auto b){return a.y<b.y;});
    }
  }
};
// 沿皮肤的连通边从甲板向指趾根部传播，避免隔空选中相邻的指甲或趾甲。
std::vector<Vec3> nails(const Surface &s,std::vector<Vertex> &vertices,PadCharts &pads){
  std::unordered_map<uint32_t,uint32_t> parent;
  auto root=[&](uint32_t i){while(parent.at(i)!=i)i=parent.at(i);return i;};
  for(const auto &f:s.faces)if(f.zone==Zone::fingernail||f.zone==Zone::toenail){
    for(auto v:f.vertices)parent.try_emplace(v,v);
    for(auto v:f.vertices)parent[root(v)]=root(f.vertices[0]);
  }
  std::map<uint32_t,std::pair<Vec3,unsigned>> islands;
  for(auto [v,_]:parent){auto &[centre,n]=islands[root(v)];centre=centre+s.rest[v];++n;}
  if(islands.empty())return {};
  std::vector<Vec3> result;
  std::map<uint32_t,uint32_t> ids;
  for(auto &[key,data]:islands){
    result.push_back(data.first*(1000.f/data.second));
    ids[key]=uint32_t(result.size());
  }
  struct Node {
    std::vector<uint32_t> neighbours;
    float distance=std::numeric_limits<float>::max();
    unsigned segments=0;
  };
  std::unordered_map<uint32_t,Node> graph;
  for(const auto &f:s.faces)if(f.zone==Zone::finger||f.zone==Zone::toe){
    for(int j=0;j<3;++j){
      const auto a=f.vertices[j],b=f.vertices[(j+1)%3];
      graph[a].neighbours.push_back(b);graph[b].neighbours.push_back(a);
      if(f.finger_segment)graph[a].segments|=1u<<f.finger_segment;
    }
  }
  using Step=std::pair<float,uint32_t>;
  std::priority_queue<Step,std::vector<Step>,std::greater<Step>> queue;
  for(const auto &[v,_]:parent){
    vertices[v].chart=ids.at(root(v));
    if(auto it=graph.find(v);it!=graph.end()){it->second.distance=0;queue.emplace(0.f,v);}
  }
  while(!queue.empty()){
    const auto [d,i]=queue.top();queue.pop();
    const auto &node=graph.at(i);
    if(d>node.distance)continue;
    for(auto j:node.neighbours){
      const float next=d+length(vertices[i].rest-vertices[j].rest);
      auto &distance=graph.at(j).distance;
      if(next>=distance)continue;
      distance=next;vertices[j].chart=vertices[i].chart;queue.emplace(next,j);
    }
  }
  // 个别附件的甲板与皮面不共边。只在基面顶点选择后备纹心，细分点仍继承混合权重。
  for(const auto &[i,_]:graph)if(!vertices[i].chart){
    float best=std::numeric_limits<float>::max();
    for(size_t j=0;j<result.size();++j){
      const auto offset=vertices[i].rest-result[j];
      const float d=dot(offset,offset);
      if(d<best){best=d;vertices[i].chart=uint32_t(j+1);}
    }
  }
  // 每个共边顶点只计一次。指根与掌面的分界环在 Thumb2，其余四指在第 1 节。
  std::vector<PadCharts::Landmarks> marks(result.size());
  for(const auto &[i,_]:parent){
    auto &dorsal=marks[vertices[i].chart-1].dorsal;
    dorsal=dorsal+vertices[i].normal;
  }
  for(const auto &[i,node]:graph){
    const auto &v=vertices[i];
    if(v.weight[size_t(Zone::toe)]){
      auto &mark=marks[v.chart-1];
      mark.toe.push_back(v.rest);
      if(std::any_of(node.neighbours.begin(),node.neighbours.end(),[&](auto j){return vertices[j].chart!=v.chart;}))
        mark.web.push_back(v.rest);
      continue;
    }
    if(!node.segments)continue;
    auto &rings=marks[v.chart-1].rings;
    for(int j=0;j<3;++j){
      const bool previous=(node.segments&(1u<<j))||v.weight[size_t(Zone::palm)]>0;
      if(previous&&(node.segments&(2u<<j)))rings[j].push_back(v.rest);
    }
  }
  pads.fit(result,marks);
  pads.fit_feet(result,marks,vertices);
  return result;
}
struct Root {
  Vec3 rest,position,normal,direction,axis;
  float radius,diameter,length;
  uint32_t seed;
  bool hair;
};
using Key=std::array<int,3>;
struct Hash {
  size_t operator()(const Key &k)const{return uint32_t(k[0])*73856093u^uint32_t(k[1])*19349663u^uint32_t(k[2])*83492791u;}
};
struct Follicles {
  std::vector<Root> roots;
  std::unordered_multimap<Key,size_t,Hash> nearby;
  // 孔口放大时同步放大空间桶，避免单个毛囊占用的桶数随宽度立方增长。
  float bins_per_mm=4;
  Key bin(Vec3 p)const{
    return {int(std::floor(p.x*bins_per_mm)),int(std::floor(p.y*bins_per_mm)),int(std::floor(p.z*bins_per_mm))};
  }
  void add(const Root &root){
    const float r=root.radius*3.5f;const Vec3 span{r,r,r};
    const auto lo=bin(root.rest-span),hi=bin(root.rest+span);
    for(int x=lo[0];x<=hi[0];++x)for(int y=lo[1];y<=hi[1];++y)for(int z=lo[2];z<=hi[2];++z)
      nearby.emplace(Key{x,y,z},roots.size());
    roots.push_back(root);
  }
  float pits(Vec3 p,float d,const Profile &profile)const{
    if(d>.18f||nearby.empty()||profile.pore_depth==0)return 0;
    const auto [first,end]=nearby.equal_range(bin(p));float h=0;
    for(auto it=first;it!=end;++it){
      const auto &f=roots[it->second];
      const Vec3 v=p-f.rest;const float l=length(v);
      if(l>3.5f*f.radius||f.radius<.0001f)continue;
      const float a=dot(v,f.axis)/std::max(l,.0001f);
      const float w=float(profile.pore_warp);
      const float shape=1+w*(.12f*(a*a-.45f)+.038f*std::sin(a*12+f.radius*41));
      // 狭窄孔口向外渐变成浅漏斗，周边细纹朝开口收束。
      const float ring=smooth(.6f,1.12f,l/f.radius)*(1-smooth(1.12f,3.4f,l/f.radius));
      const float section=follicle_depth_mm(f.radius,l*std::abs(shape))-
        .055f*w*f.radius*ring*std::pow(.5f+.5f*std::cos(21*a+f.radius*75),3.f);
      h+=pore_height_mm(section,profile);
    }
    return h*(1-smooth(.024f,.18f,d));
  }
};

// 先确定整根毛干的层距，再生成可见的搭接面。沿轴累计并归一化，
// 所以调随机度不会改变总长度、片数或根部位置。每圈可有数个错位的鳞片尖。
constexpr int rim_size=32;
struct Rim {
  std::array<float,rim_size> arc{},lift{},overlap{};
};
std::vector<Rim> cuticles(int count,uint32_t seed,const Profile &p,int sides){
  const float jitter=float(p.scale_jitter);
  const float warp=float(p.scale_warp);
  std::vector<float> s(count+1);
  // 归一化前减去最大指数，极大的随机度也不会产生 inf / inf。
  float peak=-std::numeric_limits<float>::infinity();
  for(int i=1;i<=count;++i){
    s[i]=.82f*jitter*(2*random01(seed+137u*i)-1);
    peak=std::max(peak,s[i]);
  }
  for(int i=1;i<=count;++i)s[i]=s[i-1]+std::exp2(s[i]-peak);
  for(float &v:s)v/=s.back();
  std::vector<Rim> rims(count+1);
  rims.back().arc.fill(1);
  for(int i=1;i<count;++i){
    const auto key=mix_bits(seed+113u*i);
    const float theta=2*std::numbers::pi_v<float>*random01(key),lean=6.28f*random01(key+1);
    const float gap=std::min(s[i]-s[i-1],s[i+1]-s[i]);
    const int plates=3+int(3*random01(key+2));
    auto &rim=rims[i];
    for(int j=0;j<sides;++j){
      const float a=2*std::numbers::pi_v<float>*j/sides;
      const float skew=std::sin(a+lean),wobble=std::sin(2*a-theta);
      const float phase=plates*a+theta+.87f*skew+.32f*wobble;
      const float scallop=2*std::abs(std::sin(.5f*phase))-1;
      // 相邻边沿的偏移均小于各自较短层距的一半，最强扭曲下仍有正的片距。
      const float shift=.21f*skew+.115f*wobble+.145f*scallop+.035f*std::cos(7*a+lean);
      rim.arc[j]=s[i]+gap*.45f*std::tanh(3*warp*shift);
      rim.lift[j]=std::max(0.f,1+warp*(.39f*scallop+.16f*wobble+.24f*(random01(key+3)-.5f)));
      // 搭接不能穿过下一片的起点（层距的 55%）。
      rim.overlap[j]=std::clamp(.27f+warp*(.14f*scallop+.08f*skew),0.f,.55f);
    }
  }
  return rims;
}

constexpr float hair_range_mm=44.f;
// Houdini 参考模型由相互搭接的锥台组成。极近处每圈 32 个采样点，
// 采用回折的内唇封住翘边。远处仅保留渐细的弯曲毛干。
void strand(Detail &out,const Root &root,Vec3 base,const View &view,uint32_t slot,const Profile &p,int pass){
  // 按未置换的毛囊位置筛选候选，避免单独调整凹陷深度使画幅边缘的毛发增减。
  const auto eye=view.project(root.position);
  if(!view.sees(eye,root.length+.2f)||eye.z>hair_range_mm||root.length<.01f||root.diameter<.0005f)return;
  const Vec3 n=unit(root.normal),along=unit(root.direction-n*dot(n,root.direction)),side=unit(cross(n,along));
  if(length(side)<.9f)return;
  const float tilt=.28f+.45f*random01(root.seed+8),curl=(random01(root.seed+9)-.5f)*.42f;
  const float bend=float(p.hair_curl);
  auto curve=[&](float t){return along*t+n*(tilt*t+bend*.24f*t*(1-t))+side*(bend*curl*t*t*(1.6f-.6f*t));};
  // 长度按弯曲后的中轴计量，调整弯曲不会顺带拉长毛干。
  std::array<float,13> distances{};
  for(int i=1;i<=12;++i)distances[i]=distances[i-1]+length(curve(i/12.f)-curve((i-1)/12.f));
  const float arc=distances.back();
  auto point=[&](float t){return base+curve(t)*(root.length*.001f/arc);};
  // 只给穿过近景视锥的毛干添加鳞片。根部在画外时也按实际毛干距离判断。
  const float period=(.005f+.0024f*random01(root.seed+10))*std::max(.18f,float(p.scale_spacing));
  // 预览沿用相同的环数和各片的种子。先显示能分辨层距的粗毛，第二轮覆盖较细的毛。
  const float pixels=float(std::min(view.camera.width,view.camera.height));
  auto visible_scale=[&](Vec3 sample){
    if(view.step(sample)>=.005f)return false;
    if(!pass)return true;
    const auto pixel=view.span(std::max(sample.z,.001f))/pixels;
    return period>=pixel*(pass==1?1.f:.65f)&&root.diameter>=pixel*(pass==1?4.f:2.f);
  };
  bool scales=false;
  if(p.scale_lip>0&&out.cuticle_steps<4000){
    for(int i=0;i<=12;++i){
      const auto sample=view.project(point(i/12.f)+out.origin);
      if(visible_scale(sample)&&view.sees(sample,root.length*.09f+root.diameter)){scales=true;break;}
    }
  }
  // 预览沿用毛根、弧长、卷曲和渐细轮廓，只降低截面与轴向分段。
  // 显微特写下保留足够的轴向采样，避免短弦明显偏离最终毛干。
  int sides=eye.z<10?12:6,segments=16;
  if(scales){
    sides=!pass?rim_size:pass==1?8:16;
    segments=std::clamp(int(std::ceil(root.length/period)),12,890);
  }else if(pass&&eye.z>=2.f){
    sides=std::min(sides,4+2*pass);segments=2+4*pass;
  }
  const float lip=.09f*std::max(0.f,float(p.scale_lip));
  const float shaft=std::max(.001f,1-lip);
  const auto rims=scales?cuticles(segments,root.seed,p,sides):std::vector<Rim>{};
  auto parameter=[&](float s){
    if(s<=0||s>=1)return s;
    const float d=s*arc;
    const int i=int(std::lower_bound(distances.begin()+1,distances.end(),d)-distances.begin());
    return (i-1+(d-distances[i-1])/(distances[i]-distances[i-1]))/12;
  };
  struct Section {float arc,lift;};
  uint32_t previous=0;bool first=true;
  auto ring=[&](auto section,bool bevel=false){
    const uint32_t start=uint32_t(out.positions.size());
    for(int j=0;j<sides;++j){
      const auto [s,raise]=section(j);
      const float t=parameter(s),q=std::clamp(s,0.f,1.f);
      const Vec3 tangent=unit(along+n*(tilt+bend*.24f*(1-2*t))+side*(bend*curl*t*(3.2f-1.8f*t)));
      const Vec3 up=unit(cross(tangent,side)),right=cross(up,tangent);
      const float radius=(root.diameter*.5f)*(shaft+lip*raise)*(1-.64f*q-.345f*q*q*q);
      const float angle=2*std::numbers::pi_v<float>*j/sides;
      out.positions.push_back(point(t)+(right*std::cos(angle)+up*std::sin(angle))*(radius*.001f));
    }
    if(!first)for(int j=0;j<sides;++j){
      const uint32_t k=(j+1)%sides;
      out.faces.push_back({{previous+j,previous+k,start+j},{},slot,Zone::none,!bevel});
      out.faces.push_back({{previous+k,start+k,start+j},{},slot,Zone::none,!bevel});
    }
    first=false;previous=start;
  };
  ring([](int){return Section{-.09f,0};});
  ring([](int){return Section{0,0};});
  for(int i=1;i<=segments;++i){
    if(scales&&i<segments){
      const auto &a=rims[i-1],&b=rims[i],&c=rims[i+1];
      const auto centre=view.project(point(parameter(b.arc[0]))+out.origin);
      if(view.sees(centre,root.diameter+4*period)&&visible_scale(centre)){
        // 每个角度按到下一片的实际距离搭接。翘起的外唇折回内侧，下一片从其下方长出。
        ring([&](int j){return Section{std::lerp(a.arc[j],b.arc[j],.55f),.32f*a.lift[j]};});
        ring([&](int j){return Section{std::lerp(b.arc[j],c.arc[j],b.overlap[j]),b.lift[j]};});
        ring([&](int j){return Section{std::lerp(b.arc[j],c.arc[j],.82f*b.overlap[j]),.62f*b.lift[j]};},true);
        ring([&](int j){return Section{b.arc[j],0};},true);
        ++out.cuticle_steps;continue;
      }
    }
    ring([&](int j){return Section{scales?rims[i].arc[j]:float(i)/segments,.5f};});
  }
  for(int j=1;j+1<sides;++j)out.faces.push_back({{previous,previous+j,previous+j+1},{},slot,Zone::none,true});
  ++out.hairs;
}
// 边总是挂到编号较大的端点。每个新增顶点自身就是一条二分边的记录，
// 大多数顶点只需检查几条相邻边，避免逐边分配、哈希和销毁数百万个节点。
using EdgeLink=SampleTable::Edge;
std::array<Face,2> divide(Face f,int side,uint32_t m){
  const int end=(side+1)%3;const auto a=f.uv[side],b=f.uv[end];
  Face g=f;f.vertices[end]=g.vertices[side]=m;
  f.uv[end]=g.uv[side]={(a.x+b.x)*.5f,(a.y+b.y)*.5f};
  return {f,g};
}
void stitch(Detail &out,const std::vector<EdgeLink> &edges,std::stop_token stop){
  // 只改写存在悬挂顶点的少数叶片。追加的另一半也会在同一轮被检查。
  for(size_t i=0;i<out.faces.size();++i){
    if((i&4095)==0&&stop.stop_requested())return;
    for(int j=0;j<3;){
      const auto &f=out.faces[i];
      if(const auto m=SampleTable::find(edges,f.vertices[j],f.vertices[(j+1)%3])){
        const auto children=divide(f,j,m);
        out.faces[i]=children[0];out.faces.push_back(children[1]);j=0;
      }else ++j;
    }
  }
}
#include "skin/focus.inl"
#include "skin/split_probe.inl"
#include "skin/progress.inl"
#include "skin/wall_filaments.inl"
}
struct Basis {
  std::vector<Vertex> vertices;
  std::vector<Vec3> centres;
  PadCharts pads;
  std::vector<GraftPoint> graft;
};
bool PreparedSurface::fits(size_t limit)const{
  const size_t bytes=(surface.positions.capacity()+surface.rest.capacity())*sizeof(Vec3)+
    surface.faces.capacity()*sizeof(Face)+surface.positions.size()*(sizeof(Vertex)+
      (surface.graft.kind==GraftKind::none?0:sizeof(GraftPoint)));
  return bytes<=std::min<size_t>(limit/8,192000000);
}
namespace {
struct Builder {
  const Surface &s;const View &view;Settings settings;std::stop_token stop;
  LocalRelief relief{s,view,settings.profile};
  std::vector<Vertex> vertices;
  std::vector<Vec3> centres;
  PadCharts pads;
  std::vector<ChartMix> blends;
  uint32_t blend_charts(uint32_t a,uint32_t b){
    if(a==b||!b)return a;
    if(!a)return b;
    ChartMix result;
    for(auto id:{a,b}){
      if(id<=centres.size())result.add(id,.5f);
      else{
        const auto &mix=blends[id-centres.size()-1];
        for(int j=0;j<3;++j)result.add(mix.ids[j],mix.weights[j]*.5f);
      }
    }
    blends.push_back(result);
    return uint32_t(centres.size()+blends.size());
  }
  std::vector<EdgeLink> edges;
  std::vector<uint32_t> cuts;
  Follicles follicles;
  bool near_limb=false;
  Detail out;
  Focus focus;
  int pass=0,last_pass=0;
  size_t last_points=0;
  float spacing=1;
  size_t budget=0;
  float nearest=std::numeric_limits<float>::infinity();
  float pore_margin()const{
    return std::max({2.f,2.f*float(settings.profile.hair_length),.196f*float(settings.profile.pore_width)});
  }
  bool visible_pores(Vec3 a,Vec3 b,Vec3 c)const{
    if(view.span(std::min({a.z,b.z,c.z}))>=view.blend_end)return false;
    const auto mid=(a+b+c)*(1.f/3);
    return view.sees(mid,pore_margin()+std::max({length(a-mid),length(b-mid),length(c-mid)}));
  }
  // 只在基面上计算一次。分别量取到管口、外围保护边及中央 Pelvis 分区边缘的距离。
  // 使用静止曲面的边长，接触的两片薄壁不会因空间距离很小而互相借用权重。
  void wall_distances(){
    auto &points=relief.points;
    if(s.graft.kind!=GraftKind::golden_palace||
       std::none_of(points.begin(),points.end(),[](const auto &p){return p.inner>0&&p.inner<1;}))return;
    using Entry=std::pair<float,uint32_t>;
    std::vector<std::vector<Entry>> links(points.size());
    const float unreachable=std::numeric_limits<float>::infinity();
    std::vector<float> mouth(points.size(),unreachable),border(points.size(),unreachable),pelvis(points.size(),unreachable);
    std::vector<float> clearance(points.size(),unreachable);
    for(const auto &f:s.faces){
      if(stop.stop_requested())return;
      if(!f.graft_detail())continue;
      const auto [ia,ib,ic]=f.vertices;
      const auto normal=cross((s.positions[ib]-s.positions[ia])*1000,(s.positions[ic]-s.positions[ia])*1000);
      const float area=length(normal);
      const auto face_normal=unit(normal);
      for(int j=0;j<3;++j){
        const auto &a=vertices[f.vertices[j]],&b=vertices[f.vertices[(j+1)%3]];
        const auto u=a.graft-1,v=b.graft-1;
        const float length_mm=length(a.rest-b.rest);
        links[u].emplace_back(length_mm,v);links[v].emplace_back(length_mm,u);
        if(points[u].inner>0&&points[u].inner<1)mouth[u]=0;
        if(points[u].weight!=std::accumulate(a.weight.begin(),a.weight.end(),0.f))border[u]=0;
        if(f.graft_area!=GraftArea::pelvis||border[u]==0)pelvis[u]=0;
        // 顶点法线偏离面法线时，法向置换会在三角面内产生切向移动。
        // 对每个角按其对边上的高留出余量，三个角的相对移动之和也小于 1。
        const float tilt=length(cross(unit(a.deformed),face_normal));
        const float opposite=1000*length(s.positions[f.vertices[(j+1)%3]]-s.positions[f.vertices[(j+2)%3]]);
        if(area>0&&opposite*tilt>0)clearance[u]=std::min(clearance[u],.22f*area/(opposite*tilt));
      }
    }
    auto propagate=[&](std::vector<float> &distance,float slope=1.f){
      std::priority_queue<Entry,std::vector<Entry>,std::greater<Entry>> queue;
      for(uint32_t i=0;i<distance.size();++i)if(std::isfinite(distance[i])&&
          std::any_of(links[i].begin(),links[i].end(),[&](const Entry &e){return distance[i]+slope*e.first<distance[e.second];}))
        queue.emplace(distance[i],i);
      while(!queue.empty()&&!stop.stop_requested()){
        const auto [path,i]=queue.top();queue.pop();
        if(path>distance[i])continue;
        for(auto [edge,j]:links[i])if(path+slope*edge<distance[j]){
          distance[j]=path+slope*edge;
          queue.emplace(distance[j],j);
        }
      }
    };
    propagate(mouth);propagate(border);propagate(pelvis);
    // 从最窄的角向外逐渐放宽上限，防止孤立地压低一个顶点形成新的尖谷。
    propagate(clearance,.32f);
    for(size_t i=0;i<points.size();++i){
      if(!std::isfinite(mouth[i]))continue;
      auto &p=points[i];
      p.inner=p.inner==1?std::min(1.f,.1f*mouth[i]):-.1f*mouth[i];
      p.edge_mm=std::isfinite(border[i])?border[i]:1000.f;
      if(std::isfinite(pelvis[i]))p.pelvis_mm=pelvis[i];
      if(mouth[i]<14)p.inverse_clearance=(1-smooth(10,14,mouth[i]))/std::max(1.e-6f,clearance[i]);
      // 开口形变会把很窄的基面拉长数十倍。管口附近让法向振幅随拉伸缓慢饱和，
      // 在细分之前处理，避免极端伸缩值沿着二分边扩散。远处保持原有比例。
      const float scale=p.scale();
      if(scale>1&&mouth[i]<10){
        const float extra=scale-1;
        const float limited=1+extra/(1+2*extra);
        const float ratio=std::lerp(limited/scale,1.f,smooth(6,10,mouth[i]));
        p.along*=ratio;p.across*=ratio;
      }
    }
  }
  void normals(){
    const auto *base=settings.prepared?settings.prepared->basis.get():nullptr;
    if(base){
      vertices=base->vertices;centres=base->centres;pads=base->pads;
      relief.points=base->graft;relief.base_points=relief.points.size();
    }else vertices.resize(s.positions.size());
    for(size_t i=0;i<vertices.size();++i){
      if((i&4095)==0&&stop.stop_requested())return;
      auto &v=vertices[i];v.view=view.project(s.positions[i]);
      if(!base)v.rest=s.rest[i]*1000;
      v.previous=settings.previous?uint32_t(i):UINT32_MAX;
    }
    for(const auto &f:s.faces){
      if(stop.stop_requested())return;
      const auto [a,b,c]=f.vertices;
      if(!base&&f.graft_detail()){
        auto m=graft_stretch(s.graft.along,s.rest[b]-s.rest[a],s.rest[c]-s.rest[a],
                             s.positions[b]-s.positions[a],s.positions[c]-s.positions[a]);
        m.layers=graft_layers(f.graft_area);
        m.inner=f.graft_area==GraftArea::vagina?1.f:0.f;
        for(auto i:f.vertices){
          auto &id=vertices[i].graft;
          if(!id)id=relief.add(m);
          else{
            auto &p=relief.points[id-1];
            // 在线均值也用于首轮可见性估计，避免用累计值放大视锥余量。
            ++p.weight;
            p.along+=(m.along-p.along)/p.weight;
            p.across+=(m.across-p.across)/p.weight;
            p.layers=p.layers+(m.layers-p.layers)*(1/p.weight);
            p.inner+=(m.inner-p.inner)*(1/p.weight);
          }
        }
      }
      if(f.zone!=Zone::none){
        const auto x=vertices[a].view,y=vertices[b].view,z=vertices[c].view;
        const auto depth=std::min({x.z,y.z,z.z});
        if(!near_limb&&f.zone==Zone::limb&&depth<=hair_range_mm&&visible_pores(x,y,z))near_limb=true;
        if(depth<nearest){
          const float pad=relief.face(f.zone,vertices[a],vertices[b],vertices[c],false);
          if(!(view.outside(x,pad)&view.outside(y,pad)&view.outside(z,pad)))nearest=depth;
        }
      }
      if(base)continue;
      const auto rest=cross(vertices[b].rest-vertices[a].rest,vertices[c].rest-vertices[a].rest);
      const auto normal=cross(s.positions[b]-s.positions[a],s.positions[c]-s.positions[a]);
      const float compression=1-smooth(.54f,.975f,length(normal)*1e6f/std::max(length(rest),1.e-9f));
      const auto rn=unit(rest),dn=unit(normal);
      for(auto i:f.vertices){
        auto &v=vertices[i];v.normal=v.normal+rn;v.deformed=v.deformed+dn;
        v.weight[size_t(f.zone)]+=1;v.compression+=compression;
      }
    }
    if(base)return;
    wall_distances();
    for(auto &v:vertices){
      v.normal=unit(v.normal);v.deformed=unit(v.deformed);
      const auto total=std::max(1.f,std::accumulate(v.weight.begin(),v.weight.end(),0.f));
      if(v.graft){
        auto &p=relief.points[v.graft-1];
        // 焊接边、共用内层的边上严格为零。二分时只从外侧向边缘插值。
        if(p.weight!=total)v.graft=0;
        else p.weight=1;
      }
      // 附件与保护面共用的顶点也会经过基础纹理、曲边细分和邻点平滑。
      // 在基面上固定整条边，后续任意次数二分仍为纯保护点，外侧按距离过渡。
      if(v.weight[size_t(Zone::none)]&&v.weight[size_t(Zone::genital)]){
        v.weight.fill(0);v.weight[size_t(Zone::none)]=1;
      }else for(float &w:v.weight)w/=total;
      v.compression/=total;
    }
    relief.base_points=relief.points.size();
  }
  void pores(const Face &f){
    const float density=f.zone==Zone::limb?.50f:f.zone==Zone::abdomen?.115f:
                        f.zone==Zone::body||f.zone==Zone::chest?.21f:0;
    const auto &profile=settings.profile;
    if(!density||profile.pore_density<=0)return;
    const auto [i,j,k]=f.vertices;const auto &a=vertices[i],&b=vertices[j],&c=vertices[k];
    if(!visible_pores(a.view,b.view,c.view))return;
    const float margin=pore_margin();
    const uint32_t key=mix_bits(i^mix_bits(j)^mix_bits(k+3)^mix_bits(uint32_t(std::abs(profile.seed))));
    const float expected=.5f*length(cross(b.rest-a.rest,c.rest-a.rest))*density*float(profile.pore_density);
    const int count=int(std::min(4096.f,expected+random01(key)));
    for(int n=0;n<count;++n){
      const auto seed=mix_bits(key+11*n+1);const float u=std::sqrt(random01(seed)),v=random01(seed+1);
      auto blend=[&](Vec3 x,Vec3 y,Vec3 z){return x+((y-x)*(1-v)+(z-x)*v)*u;};
      const auto eye=blend(a.view,b.view,c.view);
      if(view.span(eye.z)>=view.blend_end||!view.sees(eye,margin))continue;
      const auto direction=s.positions[j]-s.positions[i],other=s.positions[k]-s.positions[i];
      const auto tangent=unit(direction)*(.22f+.6f*random01(seed+4))+unit(other)*(.22f+.6f*random01(seed+5));
      follicles.add({blend(a.rest,b.rest,c.rest),blend(s.positions[i],s.positions[j],s.positions[k]),
        unit(blend(a.deformed,b.deformed,c.deformed)),tangent,unit(b.rest-a.rest),
        (.033f+.023f*random01(seed+2))*float(profile.pore_width),
        (.012f+.014f*random01(seed+3))*float(profile.hair_diameter),
        (.55f+1.14f*random01(seed+6))*float(profile.hair_length),seed,
        profile.hair&&f.zone==Zone::limb&&random01(seed+7)<float(.85*profile.hair_density)});
    }
  }
  uint32_t find_midpoint(uint32_t a,uint32_t b)const{
    return SampleTable::find(edges,a,b);
  }
  // 整手或整足入镜时，在屈褶附近缩短采样步长。离开褶线逐渐恢复原网格，
  // 仍受同一视图总预算限制，避免几道相近的短褶被一个三角形跨过。
  float pad_step(const Vertex &v)const{
    if(view.range>=1&&view.span(v.view.z)<=view.blend_start)return 1;
    const bool digit=(v.weight[size_t(Zone::finger)]||v.weight[size_t(Zone::toe)])&&v.chart&&v.chart<=pads.digits.size();
    const bool sole=v.weight[size_t(Zone::sole)]>0;
    if(!digit&&!sole&&!v.weight[size_t(Zone::palm)])return 1;
    const auto &h=digit?pads.digits[v.chart-1]:sole?pads.soles[v.rest.x<0]:pads.palms[v.rest.x<0];
    // 远处提高倍率后，若全身网格触及预算，仍给掌跖屈褶优先分配采样。
    const float width=spacing>1?view.span(v.view.z):view.detail_span(v.view.z);
    const float mid=smooth(.5f,1.f,(width-view.blend_start)/(view.blend_end-view.blend_start));
    if(!mid||h.along==Vec3{})return 1;
    const float pad=smooth(.05f,.74f,dot(unit(v.normal),h.volar));
    if(!pad)return 1;
    if(!digit){
      const float distance=sole?sole_fold_distance(h,v.rest):palm_fold_distance(h,v.rest);
      return 1-.48f*mid*pad*(1-smooth(2.f,5.f,distance));
    }
    const float u=dot(v.rest-h.origin,h.along);
    float nearest=7;
    for(int j=0;j<3;++j)if(h.joints[j].radius>0)
      nearest=std::min(nearest,std::abs(u-h.crease_centre(j)));
    return 1-.54f*mid*pad*(1-smooth(3.4f,6.5f,nearest));
  }
  uint32_t midpoint(uint32_t a,uint32_t b){
    if(const auto index=find_midpoint(a,b))return index;
    const uint32_t index=uint32_t(vertices.size());
    const auto hi=std::max(a,b);
    edges.push_back({0,std::min(a,b),edges[hi].head});edges[hi].head=index;
    const auto &p=vertices[a],&q=vertices[b];Vertex m;
    m.chart=blend_charts(p.chart,q.chart);
    if(relief.graft&&(p.graft||q.graft))m.graft=relief.midpoint(p.graft,q.graft);
    // 基于二分边的拓扑身份定位，避免把两层相距很近的表面当作同一个顶点。
    if(settings.previous&&p.previous!=UINT32_MAX&&q.previous!=UINT32_MAX)
      if(auto old=SampleTable::find(settings.previous->edges,p.previous,q.previous))m.previous=old;
    m.rest=(p.rest+q.rest)*.5f;m.view=(p.view+q.view)*.5f;
    m.normal=(p.normal+q.normal)*.5f;m.deformed=(p.deformed+q.deformed)*.5f;
    m.compression=(p.compression+q.compression)*.5f;
    for(size_t z=0;z<m.weight.size();++z)m.weight[z]=.5f*(p.weight[z]+q.weight[z]);
    const auto point=curved_midpoint(view,out.positions[a],out.positions[b],p.deformed,q.deformed,m.deformed,m.weight[0],m.view);
    vertices.push_back(m);
    out.positions.push_back(point);
    return index;
  }
  // 最长边二分。第一遍只看镜头，第二遍把同一条边的所有分点带给另一侧，包括 UV 缝和附件。
  bool split(const Face &f,int depth,float factor=1,float margin=0){
    if(stop.stop_requested())return false;
    if(f.zone!=Zone::none&&depth<38){
      const auto &ids=f.vertices;
      const SplitEdge edge(vertices[ids[0]].view,vertices[ids[1]].view,vertices[ids[2]].view);
      const auto centre=edge.centre;
      if(!depth)margin=relief.face(f.zone,vertices[ids[0]],vertices[ids[1]],vertices[ids[2]]);
      if(!depth&&view.detail_span(centre.z)>view.blend_start){
        // 迎向镜头的手背和轮廓优先。背面的共边仍会在 stitch 中补齐。
        const auto n=vertices[ids[0]].deformed+vertices[ids[1]].deformed+vertices[ids[2]].deformed;
        factor=view.back_scale(centre,n);
      }
      const int side=edge.side;
      const float size=edge.size;
      float step=view.step(centre)*spacing*factor;
      if((f.zone==Zone::finger||f.zone==Zone::palm||f.zone==Zone::toe||f.zone==Zone::sole)&&size<=step&&size>.46f*step)
        step*=std::min({pad_step(vertices[ids[0]]),pad_step(vertices[ids[1]]),pad_step(vertices[ids[2]])});
      if(pass)step=std::max(step,focus.step(view,centre,size,margin)*spacing);
      const bool probe_wall=!pass&&f.graft_area==GraftArea::vagina&&margin>.2f&&size>.075f&&size<=.19f;
      if(size>step&&edge.visible(view,margin)&&
         (!probe_wall||relief.wall_visible(vertices[ids[0]],vertices[ids[1]],vertices[ids[2]],centre,size,margin))){
        if(vertices.size()-s.positions.size()>=budget)return false;
        const auto m=midpoint(ids[side],ids[(side+1)%3]);
        if(settings.retain_samples)cuts.push_back((m<<2)|(side+1));
        for(auto child:divide(f,side,m))if(!split(child,depth+1,factor,margin))return false;
        return true;
      }
    }
    if(settings.retain_samples)cuts.push_back(0);
    out.faces.push_back(f);return true;
  }
  // 邻面累加仍按原始顺序。两个只写各自顶点的步骤可并发，保持逐点结果一致。
  void transform_points(auto op){
    std::atomic_size_t next=0;
    auto worker=[&]{
      while(!stop.stop_requested()){
        const auto begin=next.fetch_add(8192,std::memory_order_relaxed);
        if(begin>=vertices.size())return;
        const auto end=std::min(vertices.size(),begin+8192);
        for(auto i=begin;i<end;++i)op(i);
      }
    };
    skin_parallel(vertices.size()<250000?1:std::min(6u,skin_workers()),worker);
  }
  // 只平滑微观位移，不收缩基面或改变接缝。着色法线在原有平滑法线上
  // 叠加位移带来的方向变化，避免把细分前的三角面法线重新印在高光上。
  void shade(std::span<const float> graft_height){
    struct Neighbours {float sum=0,weight=0;};
    std::vector<Neighbours> adjacent(vertices.size());
    for(const auto &f:out.faces){
      if(stop.stop_requested())return;
      for(int j=0;j<3;++j){
        const auto a=f.vertices[j],b=f.vertices[(j+1)%3];
        auto &v=adjacent[a];v.sum+=vertices[b].height;++v.weight;
      }
    }
    transform_points([&](size_t i){
      auto &v=vertices[i];auto &a=adjacent[i];
      if(a.weight&&v.weight[0]<1){
        const float t=.19f+.24f*smooth(.009f,.072f,view.step(v.view)*spacing);
        v.height=std::lerp(v.height,a.sum/a.weight,t);
      }
      // 附件自身已经按步长滤波。邻域平滑之后再叠加，避免从外表面渗入内层或跨过焊缝。
      if(v.graft&&!graft_height.empty())v.height+=graft_height[v.graft-1];
      a.weight=0;
      // 最终轮采样完成后，静止法线不再使用。保留基面的原值供临时轮之间复用。
      if(!pass)v.normal=unit(v.deformed)*v.height;
    });
    if(stop.stop_requested())return;
    out.normals.resize(vertices.size());
    for(const auto &f:out.faces){
      if(stop.stop_requested())return;
      const auto [a,b,c]=f.vertices;
      if(vertices[a].height==0&&vertices[b].height==0&&vertices[c].height==0)continue;
      auto offset=[&](uint32_t i){return pass?unit(vertices[i].deformed)*vertices[i].height:vertices[i].normal;};
      const auto e=out.positions[b]-out.positions[a],g=out.positions[c]-out.positions[a],o=offset(a);
      const auto before=cross(e,g),after=cross(e+(offset(b)-o),g+(offset(c)-o));
      const auto area=length(before);
      if(area<1.e-19f)continue;
      const auto delta=unit(after)*area-before;
      for(auto id:f.vertices){out.normals[id]=out.normals[id]+delta;adjacent[id].weight+=area;}
    }
    transform_points([&](size_t i){
      const auto &v=vertices[i];const auto normal=unit(v.deformed);
      out.normals[i]=v.weight[0]==1?normal:unit(normal+out.normals[i]*(1/std::max(adjacent[i].weight,1.e-19f)));
      out.positions[i]=out.positions[i]+normal*v.height;
    });
  }
  void pack_vertices(SampleTable &table,const std::vector<SampleTable::Height> &heights)const{
    constexpr auto count=SampleTable::page_size;
    const auto &old=settings.previous;
    table.address.resize(out.positions.size(),UINT32_MAX);
    if(old){
      std::vector<uint32_t> used(old->pages.size());
      for(size_t i=0;i<vertices.size();++i){
        if(!(i&16383)&&stop.stop_requested())return;
        const auto id=vertices[i].previous;
        if(id==UINT32_MAX)continue;
        const auto &r=old->at(id);
        if(r.height!=heights[i]||r.position!=out.positions[i]||r.normal!=out.normals[i])continue;
        table.address[i]=old->address[id];
        ++used[table.address[i]/count];
      }
      // 太稀疏的旧页重新打包，避免移动数次后只为一个顶点保留整页。
      for(size_t i=0;i<used.size();++i){
        if(used[i]<count/2){used[i]=UINT32_MAX;continue;}
        used[i]=uint32_t(table.pages.size())*count;table.pages.push_back(old->pages[i]);
      }
      for(auto &a:table.address)if(a!=UINT32_MAX){
        const auto base=used[a/count];a=base==UINT32_MAX?UINT32_MAX:base+a%count;
      }
    }
    std::shared_ptr<SampleTable::Page> page;
    uint32_t next=uint32_t(table.pages.size())*count;
    for(size_t i=0;i<table.address.size();++i)if(table.address[i]==UINT32_MAX){
      if((i&4095)==0&&stop.stop_requested())return;
      if(next%count==0){page=std::make_shared<SampleTable::Page>();table.pages.push_back(page);}
      (*page)[next%count]={out.positions[i],out.normals[i],i<heights.size()?heights[i]:SampleTable::Height{}};
      table.address[i]=next++;
    }
  }
  using Clock=std::chrono::steady_clock;
  static double elapsed(Clock::time_point t){return std::chrono::duration<double,std::milli>(Clock::now()-t).count();}
  bool fits(size_t points,size_t faces,size_t skin,size_t splits)const{
    return SampleTable::minimum_bytes(points,faces,skin,splits,settings.need_base_normals)+
      (out.ridge.capacity()+out.complexion.capacity())*sizeof(ir::Vec2)<=settings.cache_limit;
  }
  Detail build(){
    const auto begin=Clock::now();
    if(settings.prepared && &settings.prepared->surface!=&s)settings.prepared=nullptr;
    if(settings.preview)vertices.reserve(s.positions.size()+std::min(settings.lod.first_budget,1000000));
    if(!fits(s.positions.size(),s.faces.size(),s.positions.size(),s.faces.size()))settings.retain_samples=false;
    if(settings.previous&&(settings.previous->base_vertices!=s.positions.size()||
                           settings.previous->profile!=settings.profile||
                           !settings.previous->lod.same_level(settings.lod,settings.profile.lod)))settings.previous.reset();
    normals();if(stop.stop_requested()||!std::isfinite(nearest))return {};
    const auto &q=view.quality;
    const float middle=view.middle(nearest);
    const size_t final_budget=size_t(std::lerp(double(q.budget),double(q.mid_budget),double(middle)));
    if(!settings.prepared||!settings.prepared->basis){
      centres=nails(s,vertices,pads);
      if(settings.prepared&&!stop.stop_requested())
        settings.prepared->basis=std::make_shared<Basis>(vertices,centres,pads,relief.points);
    }
    const auto &lod=settings.lod;
    const auto &profile=settings.profile;
    // 近处四肢在第一轮前固定毛囊，所有轮次沿用同一批随机位置与生毛比例。
    // 其它取景仍然推迟毛孔准备，避免影响掌跖和大范围预览。
    auto prepare_pores=[&]{
      follicles.bins_per_mm=4/std::max(1.f,float(profile.pore_width));
      if(middle<1)for(const auto &f:s.faces){if(stop.stop_requested())return;pores(f);}
    };
    const bool early=near_limb&&profile.hair&&profile.hair_density>0;
    if(early)prepare_pores();
    if(stop.stop_requested())return {};
    const auto setup=elapsed(begin);
    if(settings.preview&&lod.priority&&final_budget>=1000000&&final_budget>=4ull*lod.first_budget&&
       focus.locate(s,view,vertices,lod.tiles,stop,relief)){
      const auto retain=settings.retain_samples;settings.retain_samples=false;
      size_t limit=lod.first_budget;
      for(int i=0;i<lod.passes&&limit*3<final_budget;++i,limit*=4){
        // 小幅平移时上一张网格已经覆盖首轮范围，直接准备更宽的第二轮。
        if(!i&&settings.keep_first&&lod.passes>1&&limit*12<final_budget)continue;
        pass=i+1;focus.expand(limit,i,view);
        auto frame=generate(limit,setup);
        if(stop.stop_requested())return {};
        if(frame.positions.size()>s.positions.size()){
          last_pass=pass;last_points=vertices.size()-s.positions.size();
          settings.preview(std::move(frame),pass);
        }
        if(stop.stop_requested())return {};
        const bool enough=vertices.size()-s.positions.size()<limit/8;
        vertices.resize(s.positions.size());
        for(auto &v:vertices)v.height=0;
        if(enough)break;
      }
      settings.retain_samples=retain;pass=0;
    }
    if(stop.stop_requested())return {};
    const auto before_pores=Clock::now();
    if(!early)prepare_pores();
    if(stop.stop_requested())return {};
    return generate(final_budget,setup+elapsed(before_pores));
  }
  static Zone ridge_zone(const Vertex &v){
    const auto finger=v.weight[size_t(Zone::finger)],palm=v.weight[size_t(Zone::palm)];
    if(finger>palm)return Zone::finger;
    if(palm>0)return Zone::palm;
    const auto toe=v.weight[size_t(Zone::toe)],sole=v.weight[size_t(Zone::sole)];
    if(toe>sole)return Zone::toe;
    if(sole>0)return Zone::sole;
    return Zone::none;
  }
  void finish(SampleTable *table,const Follicles &pores,std::span<const float> graft_height){
    const auto &profile=settings.profile;
    const float amount=float(profile.strength);
    if(!out.ridge.empty()){
      // 指蹼上的顶点可能继承不同的甲板编号，但在掌侧仍属于同一片纹流。
      const auto ridge_chart=[&](uint32_t i){
        const auto z=ridge_zone(vertices[i]);
        return z==Zone::palm||z==Zone::sole?UINT32_MAX:vertices[i].chart;
      };
      // 纹心、甲面和视锥边缘存在没有有效相位的顶点。避免跨边对两个无关相位求导。
      for(const auto &f:out.faces){
        if(stop.stop_requested())return;
        for(int j=0;j<3;++j){
          const auto a=f.vertices[j],b=f.vertices[(j+1)%3];
          if(ridge_chart(a)!=ridge_chart(b)||std::abs(out.ridge[a].x-out.ridge[b].x)>18.85f)
            out.ridge[a].y=out.ridge[b].y=0;
        }
      }
      if(std::none_of(out.ridge.begin(),out.ridge.end(),[](auto v){return v.y!=0;}))
        std::vector<ir::Vec2>().swap(out.ridge);
    }
    shade(graft_height);if(stop.stop_requested())return;
    const auto skin_faces=out.faces.size();
    if(!pass&&!graft_height.empty()&&s.graft.kind==GraftKind::golden_palace&&profile.enabled)
      wall_filaments(out,table,vertices,s.positions.size(),s.graft,relief,view,settings.hair_slot+1,profile,stop);
    for(const auto &r:pores.roots)if(r.hair){
      if(stop.stop_requested())return;
      const float d=view.step(view.project(r.position))*spacing;
      const float h=height_mm(Zone::limb,{r.rest,{},d,0,{},profile})+pores.pits(r.rest,d,profile);
      const SampleTable::Strand start{r.seed,uint32_t(out.positions.size()),uint32_t(out.faces.size())};
      strand(out,r,r.position-out.origin+r.normal*(.001f*h*amount),view,settings.hair_slot,profile,pass);
      if(table&&out.positions.size()!=start.vertex)table->strands.push_back(start);
    }
    out.normals.resize(out.positions.size());
    for(size_t i=skin_faces;i<out.faces.size();++i){
      const auto &f=out.faces[i];const auto [a,b,c]=f.vertices;
      const auto n=unit(cross(out.positions[b]-out.positions[a],out.positions[c]-out.positions[a]));
      for(auto j:f.vertices)out.normals[j]=out.normals[j]+n;
    }
    for(size_t i=vertices.size();i<out.normals.size();++i)out.normals[i]=unit(out.normals[i]);
  }
  // 在最终网格上优先采样一部分点，临时帧只重算法线、缝合和简化毛干。
  // 最终采样继续写入其它顶点，不能修改临时帧所引用的数据。
  void show_progress(ProgressMesh mesh,std::span<const float> graft_height){
    Builder part{s,view,settings,stop};
    part.pass=last_pass+1;part.spacing=spacing;
    part.out=std::move(mesh.frame);part.out.origin=out.origin;
    part.out.reuse_mm=out.reuse_mm;part.out.preview_mm=out.preview_mm;
    part.vertices.reserve(mesh.source.size());part.out.positions.reserve(mesh.source.size());
    if(!out.ridge.empty())part.out.ridge.reserve(mesh.source.size());
    if(!out.complexion.empty())part.out.complexion.reserve(mesh.source.size());
    if(!out.base_normals.empty())part.out.base_normals.reserve(mesh.source.size());
    for(auto id:mesh.source){
      if(stop.stop_requested())return;
      part.vertices.push_back(vertices[id]);part.out.positions.push_back(out.positions[id]);
      if(!out.ridge.empty())part.out.ridge.push_back(out.ridge[id]);
      if(!out.complexion.empty())part.out.complexion.push_back(out.complexion[id]);
      if(!out.base_normals.empty())part.out.base_normals.push_back(out.base_normals[id]);
    }
    part.finish(nullptr,follicles,graft_height);
    if(!stop.stop_requested())part.settings.preview(std::move(part.out),part.pass);
  }
  Detail generate(size_t limit,double setup){
    const auto start=Clock::now();
    out=Detail{};out.setup_ms=setup;spacing=1;budget=limit;
    out.reuse_mm=std::clamp(nearest*.006f,.005f,view.middle(nearest)==1?1.5f:.25f);
    // 最近的基面角点可能处于画外。用实际命中的焦点深度限制临时画面的覆盖范围，
    // 保持上面的完整视图命中条件不变。
    out.preview_mm=std::min(.12f*focus.focus_depth,.6f*std::sqrt(focus.radius2)*view.span(focus.focus_depth));
    // 限制预留容量，同时避免高档位向量逐次扩容、复制和释放。
    const auto reserve=std::min<size_t>(budget,12000000);
    const auto capacity=s.positions.size()+reserve;
    vertices.reserve(capacity);edges.reserve(capacity);out.positions.reserve(capacity);
    out.faces.reserve(s.faces.size()+2*reserve);
    if(settings.retain_samples)cuts.reserve(s.faces.size()+4*reserve);
    if(settings.local_origin){
      const auto &c=view.camera.transform.value;
      const auto origin=ir::inverse(view.placement).point({c[3],c[7],c[11]});
      auto snap=[](float x){return std::round(x*64)/64;};
      out.origin={snap(origin.x),snap(origin.y),snap(origin.z)};
    }
    if(!pass&&budget>=2500000){
      SplitProbe probe{s,view,vertices,out.origin,stop,relief};
      probe.collect();
      // 预检只统计严格内部的边，随步长变大单调减少。若第二档仍超支，
      // 可连同第一档一起跳过，实际建网格时的误差阈值和重试序列保持一致。
      if(!stop.stop_requested()&&probe.exceeds(1.38f,budget)){
        out.budget_limited=true;out.retries=2;spacing=1.38f*1.38f;
        while(!stop.stop_requested()&&probe.exceeds(spacing,budget)){
          ++out.retries;spacing*=1.38f;
        }
      }else if(!stop.stop_requested()&&probe.exceeds(1,budget)){
        out.budget_limited=true;out.retries=1;spacing=1.38f;
      }
      if(stop.stop_requested())return {};
    }
    // 超预算时整块降级，避免遍历顺序导致半个视野没有细节。
    for(;;){
      out.positions=s.positions;for(auto &v:out.positions)v=v-out.origin;
      vertices.resize(s.positions.size());out.faces.clear();edges.assign(s.positions.size(),{});blends.clear();
      relief.points.resize(relief.base_points);
      cuts.clear();
      bool done=true;
      if(pass&&focus.visible.size()<s.faces.size()/4){
        // 快速轮只在候选面递归。视锥外仍保留整张基面，用于阴影、反射和相机移动。
        size_t first=0;
        for(auto i:focus.visible){
          out.faces.insert(out.faces.end(),s.faces.begin()+first,s.faces.begin()+i);
          if(!split(s.faces[i],0)){done=false;break;}
          first=i+1;
        }
        if(done)out.faces.insert(out.faces.end(),s.faces.begin()+first,s.faces.end());
      }else for(const auto &f:s.faces)if(!split(f,0)){done=false;break;}
      if(stop.stop_requested())return {};
      if(done)break;
      out.budget_limited=true;++out.retries;
      spacing*=1.38f;
    }
    // 选取中间网格只读二分边和顶点，可以与最终面缝合和采样数组准备同时进行。
    std::optional<ProgressMesh> progress;
    std::future<bool> selecting;
    const size_t added=vertices.size()-s.positions.size();
    if(!pass&&last_pass&&settings.lod.progress&&added>=2000000){
      const auto target=std::min<size_t>(1100000,added/5);
      if(target>=2*last_points){
        progress.emplace(s,view,vertices,edges,stop,std::move(focus),relief);
        selecting=std::async(std::launch::async,[&,target]{return progress->collect(target,last_points);});
      }
    }
    if(vertices.size()!=s.positions.size())stitch(out,edges,stop);
    if(stop.stop_requested())return {};
    out.split_ms=elapsed(start);
    const auto sampling=Clock::now();
    const auto &profile=settings.profile;
    const bool breast=profile.breast_mode!=0&&(s.breasts[0]||s.breasts[1])&&
      std::any_of(vertices.begin(),vertices.end(),[&](const Vertex &v){
        if(!relief.weight(v))return false;
        const auto side=v.rest.x<0;
        return length(v.rest-s.breasts[side].origin)<1.6f*relief.patterns[side].reach()&&
          view.fade(v.view,relief.margin(v.rest,0))>0;
      });
    const bool graft=relief.graft&&!relief.points.empty()&&
      std::any_of(vertices.begin(),vertices.end(),[&](const Vertex &v){
        return v.graft&&view.fade(v.view,relief.graft_margin(v))>0;
      });
    std::vector<float> graft_height;
    if(graft)graft_height.resize(relief.points.size());
    if((breast&&(profile.areola_pigment!=0||profile.areola_roughness!=0))||
       (graft&&(profile.genital_pigment!=0||profile.genital_roughness!=0||
         (s.graft.kind==GraftKind::golden_palace&&profile.wall_wetness!=0))))out.complexion.resize(vertices.size());
    std::shared_ptr<SampleTable> table;
    std::vector<SampleTable::Height> heights;
    if(settings.retain_samples&&fits(vertices.size(),out.faces.size(),vertices.size(),cuts.size())){
      table=std::make_shared<SampleTable>();
      table->profile=settings.profile;
      table->lod=settings.lod;
      table->base_vertices=s.positions.size();
      table->base_faces=s.faces.size();
      table->cuts=std::move(cuts);
      heights.resize(vertices.size());
    }
    std::atomic_size_t reused=0;
    const float amount=float(profile.strength);
    if(settings.need_base_normals)out.base_normals.resize(vertices.size());
    const float pixels=float(std::min(view.camera.width,view.camera.height));
    // 临时网格外围的步长可能远大于最终网格。按当前采样间距补齐纹脊的凹凸，
    // 拉远新露出的区域也能在首轮呈现；最终高度与缓存仍按原始步长求值。
    auto ridge_step=[&](const Vertex &v,float step){
      return pass?std::max(step,focus.sampling_step(view,v.view)*spacing):step;
    };
    if(profile.ridge_mid!=0&&profile.ridges!=0&&amount!=0&&
       std::any_of(vertices.begin(),vertices.end(),[&](const Vertex &v){
         const Zone zone=ridge_zone(v);
         if(zone==Zone::none||v.view.z<=0||view.fade(v.view)<=0)return false;
         const float period=ridge_period(zone,profile);
         return view.span(v.view.z)<pixels*period/1.65f&&
                (view.middle(v.view.z)>0||ridge_step(v,view.step(v.view)*spacing)*(1.25f+.36f*std::abs(float(profile.ridge_warp)))>.094f*period);
       }))out.ridge.resize(vertices.size());
    // Cycles 的 Normal 插口使用世界空间。只转换存在的法线，避免普通网格将缺省零向量归一化。
    const auto inv=settings.need_base_normals?ir::inverse(view.placement).value:ir::Transform{}.value;
    auto sample_vertex=[&](size_t i,size_t &hits){
      auto &v=vertices[i];
      const float local=breast?relief.weight(v):0;
      float fade=view.fade(v.view);
      const float pad_mm=(fade<1||v.view.z<-.2f)?
        (local>0?relief.margin(v.rest,0):graft?relief.graft_margin(v):0):0;
      if(pad_mm>0)fade=view.fade(v.view,pad_mm);
      if(settings.need_base_normals){
        auto axis=[&](int j){return inv[j]*v.deformed.x+inv[j+4]*v.deformed.y+inv[j+8]*v.deformed.z;};
        out.base_normals[i]=unit({axis(0),axis(1),axis(2)});
      }
      if(fade<=0||v.view.z<-.2f-pad_mm||v.weight[0]==1)return;
      const float mix=view.middle(v.view.z);
      float d=view.step(v.view)*spacing*view.back_scale(v.view,v.deformed)*pad_step(v);
      if(pass&&!out.ridge.empty()&&ridge_zone(v)!=Zone::none)d=ridge_step(v,d);
      const Sample sample{v.rest,unit(v.normal),d,v.compression,centres,profile};
      auto local_sample=[&](Zone zone,uint32_t id){
        auto local=sample;
        if(id)local.nail_centres=sample.nail_centres.subspan(id-1,1);
        if(zone==Zone::palm||zone==Zone::sole){
          const auto &surface=zone==Zone::sole?pads.soles[v.rest.x<0]:pads.palms[v.rest.x<0];
          if(surface.along!=Vec3{})local.pad=&surface;
        }else if((zone==Zone::finger||zone==Zone::toe||zone==Zone::toenail)&&id&&pads.digits[id-1].along!=Vec3{})
          local.pad=&pads.digits[id-1];
        return local;
      };
      const auto *old=v.previous==UINT32_MAX?nullptr:&settings.previous->at(v.previous).height;
      const bool reuse=old&&old->step==d&&old->mix==mix;
      // 掌面共享一个相位场。相邻手指的相位彼此独立，双纹心过渡带只保留几何。
      const auto candidate=ridge_zone(v);
      const bool shared_pad=candidate==Zone::palm||candidate==Zone::sole;
      const auto pad=out.ridge.empty()||(v.chart>centres.size()&&!shared_pad)?Zone::none:candidate;
      RidgeBump bump{};
      if(pad!=Zone::none){
        const float facing=std::abs(dot(unit(view.normal_direction(v.deformed)),unit(v.view)));
        bump.pixel_mm=view.span(v.view.z)/(pixels*std::max(.001f,facing));bump.middle=mix;
        if(reuse||mix==1){
          ridge_bump(pad,local_sample(pad,shared_pad?0:v.chart),bump);
        }
      }
      float h=0;
      if(reuse){
        h=old->value;++hits;
      }else{
        for(size_t z=1;z<v.weight.size();++z)if(v.weight[z]>0){
          const auto zone=Zone(z);
          auto eval=[&](uint32_t id){
            auto local=local_sample(zone,id);
            if(zone==Zone::genital){
              // 贴近后基础细纹也按局部毫米滤波，避免缩小的附件仍有等高的刻痕。
              float scale=1;
              if(graft&&v.graft){
                const auto &point=relief.points[v.graft-1];
                scale=std::lerp(1.f,point.scale(),smooth(0,1,point.weight));
              }
              if(!(scale>0))return 0.f;
              local.d/=scale;
              return scale*height_mm(zone,local);
            }
            const float close=mix<1?height_mm(zone,local,zone==pad?&bump:nullptr):0;
            const float broad=mix>0?mid_height_mm(zone,local):0;
            return std::lerp(close,broad,mix);
          };
          if(zone==Zone::palm||zone==Zone::sole)h+=v.weight[z]*eval(0);
          else if(v.chart<=centres.size())h+=v.weight[z]*eval(v.chart);
          else{
            // 分别求值再平滑交叉淡化。插值纹心坐标会拉伸纹脊并改变脊距。
            const auto &charts=blends[v.chart-centres.size()-1];
            float total=0,value=0;
            for(int j=0;j<3&&charts.ids[j];++j){
              const float amount=smooth(0,1,charts.weights[j]);
              total+=amount;value+=amount*eval(charts.ids[j]);
            }
            h+=v.weight[z]*value/total;
          }
        }
      }
      // 毛囊集合、视锥边缘和邻域会随取景变化，不能复用最终顶点高度或法线。
      if(pad!=Zone::none){
        const float w=v.weight[size_t(pad)];
        // 避免在指根交界处跨越两个相差几十个周期的相位场。
        bump.value.y*=w*amount*fade*smooth(.52f,.78f,w);
        out.ridge[i]=bump.value;
      }
      if(table)heights[i]={d,mix,h};
      float follicle_weight=1-mix;
      if(local>0){
        const float w=local;
        const auto extra=relief.patterns[v.rest.x<0].sample(v.rest,ridge_step(v,d),v.compression,profile);
        // 乳晕内不用躯干毛囊代替腺体。细小表皮纹理仍跟随原胸部参数。
        follicle_weight*=1-w*extra.coverage;
        h+=extra.height*w;
        if(!out.complexion.empty())out.complexion[i]={extra.complexion.x*w*fade,extra.complexion.y*w*fade};
      }
      if(graft&&v.graft){
        const auto id=v.graft-1;
        const auto extra=relief.graft.sample(v.rest,ridge_step(v,d),relief.points[id],profile);
        h*=extra.skin_weight;
        graft_height[id]=.001f*extra.height*amount*fade;
        if(!out.complexion.empty())out.complexion[i]={extra.complexion.x*fade,extra.complexion.y*fade};
      }
      if(follicle_weight>0)h+=follicle_weight*follicles.pits(v.rest,sample.d,profile);
      v.height=.001f*h*amount*fade;
    };
    // 每个顶点恰好采样一次。临时帧只读取第一批，余下的采样、打包可与其并行。
    auto sample_points=[&](size_t count,auto index){
      std::atomic_size_t next=0;
      auto sample_block=[&]{
        size_t hits=0;
        while(!stop.stop_requested()){
          const size_t begin=next.fetch_add(512,std::memory_order_relaxed);
          if(begin>=count)break;
          for(size_t i=begin;i<std::min(begin+512,count);++i){
            const auto id=index(i);
            if(id!=SIZE_MAX)sample_vertex(id,hits);
          }
        }
        reused.fetch_add(hits,std::memory_order_relaxed);
      };
      skin_parallel(count<64000?1:skin_workers(),sample_block);
    };
    if(selecting.valid()&&!selecting.get())progress.reset();
    if(stop.stop_requested())return {};
    if(table)table->edges=std::move(edges);
    else std::vector<EdgeLink>().swap(edges);
    if(progress){
      std::vector<uint8_t> done(vertices.size());
      for(auto id:progress->source)done[id]=1;
      sample_points(progress->source.size(),[&](size_t i){return size_t(progress->source[i]);});
      if(stop.stop_requested())return {};
      out.progress_points=progress->source.size()-s.positions.size();
      auto showing=std::async(std::launch::async,[&]{show_progress(std::move(*progress),graft_height);});
      sample_points(vertices.size(),[&](size_t i){return done[i]?SIZE_MAX:i;});
      // 全量平滑会改写中间点的高度，须等临时帧读完。
      showing.get();
    }else sample_points(vertices.size(),[](size_t i){return i;});
    if(stop.stop_requested())return {};
    out.sample_ms=elapsed(sampling);
    const auto finishing=Clock::now();
    finish(table.get(),follicles,graft_height);
    if(stop.stop_requested())return {};

    if(table&&fits(out.positions.size(),out.faces.size(),vertices.size(),table->cuts.size())){
      // 细分时按档位预留的容量可能远超实际视野，只在空间明显浪费时收紧。
      auto compact=[](auto &v){if(v.capacity()>v.size()+v.size()/4)v.shrink_to_fit();};
      compact(table->cuts);compact(table->edges);compact(out.base_normals);
      // UV、三角形与顶点页写入独立数组，二者只读取已完成的网格。
      std::future<void> faces;
      if(vertices.size()>=1000000&&skin_workers()>1)
        faces=std::async(std::launch::async,[&]{table->pack_faces(out,stop);});
      pack_vertices(*table,heights);
      if(faces.valid())faces.get();
      else if(!stop.stop_requested())table->pack_faces(out,stop);
      if(stop.stop_requested())return {};
      out.samples=std::move(table);out.reused=reused.load();
    }
    out.finish_ms=elapsed(finishing);
    return std::move(out);
  }
};
}
double projected_scale(const ir::Transform &placement,const ir::Camera &camera){
  return view_scale(placement,camera,nullptr);
}
bool near_surface(std::span<const Vec3> positions,const ir::Transform &placement,const ir::Camera &camera,const Profile &profile,const LodSettings &lod){
  const View view(placement,camera,profile,lod);
  if(!(view.scale>1.e-8f))return false;
  for(auto p:positions)if(view.sees(view.project(p),40))return true;
  return false;
}
float priority_step(std::span<const Vec3> positions,const ir::Transform &placement,const ir::Camera &camera,
                    const Profile &profile,const LodSettings &lod){
  const View view(placement,camera,profile,lod);
  float best=std::numeric_limits<float>::infinity();
  if(view.scale>1.e-8f)for(auto p:positions){
    const auto eye=view.project(p);
    if(eye.z>0&&!view.outside(eye))best=std::min(best,view.step(eye));
  }
  return best;
}
Detail refine(const Surface &surface,const ir::Transform &placement,const ir::Camera &camera,Settings settings,std::stop_token stop){
  if(stop.stop_requested()||surface.rest.size()!=surface.positions.size()||!near_surface(surface.positions,placement,camera,settings.profile,settings.lod))return {};
  // 只有离散的随机种子需要转换成整数。连续参数直接使用面板或场景中的值。
  for(auto field:{&Profile::seed,&Profile::fold_seed,&Profile::ridge_seed,&Profile::foot_fold_seed,&Profile::foot_ridge_seed}){
    double &v=settings.profile.*field;
    v=std::round(std::fmod(v,1.e8));
  }
  const View view(placement,camera,settings.profile,settings.lod);
  return Builder{surface,view,settings,stop}.build();
}

namespace {
// 各视图有相同的基面顺序。同步遍历它们的二分树，优先采用当前镜头的切分，
// 只在视锥外接入历史分支。顶点按共边焊接，不把两个完整角色叠在一起。
struct PatchCursor {
  const Detail &detail;
  const SampleTable &table;
  Vec3 offset;
  size_t index=0;
  void skip_children(){
    size_t pending=2;
    while(pending){--pending;if(table.cuts[index++])pending+=2;}
  }
};
struct Composition {
  const View &view;
  std::stop_token stop;
  Detail out;
  std::vector<EdgeLink> edges;
  std::vector<float> history_weight;
  std::vector<uint8_t> assigned;
  std::array<std::vector<PatchCursor*>,40> stack;
  bool base_normals;
  float weight(Vec3 local)const{
    const auto p=view.project(local+out.origin);
    if(p.z<=0)return 1;
    const float side=std::max(std::abs(p.x)-view.hx*p.z,std::abs(p.y)-view.hy*p.z);
    // 在当前网格开始淡出前完成过渡，视口内的着色和几何保持不变。
    return smooth(.002f+.003f*p.z,.018f+.024f*p.z,side);
  }
  // 同一纹心的相位由基型决定，与视角无关。只混合振幅，零振幅不带入无效相位。
  static ir::Vec2 blend_ridge(ir::Vec2 current,const Detail &old,uint32_t v,float w){
    const auto other=old.ridge.empty()?ir::Vec2{}:old.ridge[v];
    return {current.y!=0||other.y==0?current.x:other.x,std::lerp(current.y,other.y,w)};
  }
  static ir::Vec2 blend_complexion(ir::Vec2 current,const Detail &old,uint32_t v,float w){
    const auto other=old.complexion.empty()?ir::Vec2{}:old.complexion[v];
    return {std::lerp(current.x,other.x,w),std::lerp(current.y,other.y,w)};
  }
  void inherit(uint32_t id,const PatchCursor &layer,uint32_t v){
    const float w=history_weight[id];
    if(!w||assigned[id])return;
    const auto &old=layer.table.at(v);
    if(!old.height.step)return;
    out.positions[id]=out.positions[id]*(1-w)+(old.position+layer.offset)*w;
    out.normals[id]=unit(out.normals[id]*(1-w)+old.normal*w);
    if(!out.ridge.empty())out.ridge[id]=blend_ridge(out.ridge[id],layer.detail,v,w);
    if(!out.complexion.empty())out.complexion[id]=blend_complexion(out.complexion[id],layer.detail,v,w);
    assigned[id]=1;
  }
  uint32_t extend(uint32_t a,uint32_t b,const PatchCursor &layer,uint32_t v){
    if(auto id=SampleTable::find(edges,a,b))return id;
    const auto id=uint32_t(edges.size()),hi=std::max(a,b);
    edges.push_back({0,std::min(a,b),edges[hi].head});edges[hi].head=id;
    const auto &old=layer.table.at(v);
    const auto pos=old.position+layer.offset;
    const auto w=weight(pos);
    out.positions.push_back((out.positions[a]+out.positions[b])*(.5f*(1-w))+pos*w);
    out.normals.push_back(unit((out.normals[a]+out.normals[b])*(.5f*(1-w))+old.normal*w));
    if(base_normals)out.base_normals.push_back(layer.detail.base_normals[v]);
    if(!out.ridge.empty()){
      const auto x=out.ridge[a],y=out.ridge[b];
      out.ridge.push_back(blend_ridge({.5f*(x.x+y.x),.5f*(x.y+y.y)},layer.detail,v,w));
    }
    if(!out.complexion.empty()){
      const auto x=out.complexion[a],y=out.complexion[b];
      out.complexion.push_back(blend_complexion({.5f*(x.x+y.x),.5f*(x.y+y.y)},layer.detail,v,w));
    }
    history_weight.push_back(w);assigned.push_back(old.height.step!=0);
    return id;
  }
  void visit(const Face &f,size_t depth){
    if(stop.stop_requested())return;
    auto &children=stack[depth+1];children.clear();
    unsigned side=3;uint32_t m=0;
    for(auto *layer:stack[depth]){
      const auto code=layer->table.cuts[layer->index++];
      if(!code)continue;
      const auto edge=(code&3u)-1;
      if(side==3){
        const auto [a,b,c]=f.vertices;
        if(layer!=stack[0][0]&&!history_weight[a]&&!history_weight[b]&&!history_weight[c]){
          layer->skip_children();continue;
        }
        side=edge;
        m=layer==stack[0][0]?code>>2:extend(f.vertices[side],f.vertices[(side+1)%3],*layer,code>>2);
      }
      // 等长边在旋转后可能选中不同的对角线。保留优先级较高的一棵，防止交叉。
      if(side!=edge){layer->skip_children();continue;}
      if(layer!=stack[0][0])inherit(m,*layer,code>>2);
      children.push_back(layer);
    }
    if(!m){out.faces.push_back(f);return;}
    for(const auto &child:divide(f,side,m))visit(child,depth+1);
  }
  void strands(){
    std::unordered_set<uint32_t> seen;
    for(auto *layer:stack[0]){
      const auto &t=layer->table;
      for(size_t i=0;i<t.strands.size();++i){
        if(stop.stop_requested())return;
        const auto &s=t.strands[i];
        // 拉丝两端都属于当前曲面。历史机位的端点可能已被当前网格替代。
        if(s.filament?layer!=stack[0].front():!seen.insert(s.seed).second)continue;
        const bool more=i+1<t.strands.size();
        const size_t end=more?t.strands[i+1].vertex:t.address.size();
        const size_t last=more?t.strands[i+1].face:t.triangles.size();
        const auto start=uint32_t(out.positions.size());
        for(size_t j=s.vertex;j<end;++j){
          const auto &v=t.at(j);out.positions.push_back(v.position+layer->offset);out.normals.push_back(v.normal);
        }
        for(size_t j=s.face;j<last;++j){
          const auto &tri=t.triangles[j];
          auto ids=tri.vertices;for(auto &id:ids)id=start+(id-s.vertex);
          out.faces.push_back({ids,{},tri.flags&~SampleTable::smooth_bit,Zone::none,bool(tri.flags&SampleTable::smooth_bit)});
        }
        if(s.filament)++out.filaments;
        else ++out.hairs;
      }
    }
  }
};
}
Detail compose(std::span<const Face> base,const ir::Transform &placement,const ir::Camera &camera,
               const Detail &current,std::span<const Detail *const> history,std::stop_token stop){
  if(!current.samples||history.empty()||stop.stop_requested())return {};
  const auto &t=*current.samples;
  if(t.base_faces!=base.size())return {};
  const View view(placement,camera,t.profile,t.lod);
  Composition c{view,stop};
  c.base_normals=!current.base_normals.empty();
  std::vector<PatchCursor> layers{{current,t,{}}};
  size_t capacity=t.address.size(),faces=t.triangles.size();
  for(auto *d:history)if(d&&d->samples&&d->samples!=current.samples){
    const auto &old=*d->samples;
    if(old.base_vertices!=t.base_vertices||old.profile!=t.profile||!old.lod.same_level(t.lod,t.profile.lod)||
       old.base_faces!=base.size()||d->base_normals.empty()!=current.base_normals.empty())continue;
    layers.push_back({*d,old,d->origin-current.origin});
    capacity+=old.address.size()-old.base_vertices;
    faces+=old.triangles.size()-base.size();
  }
  if(layers.size()<2)return {};
  for(auto &l:layers)c.stack[0].push_back(&l);
  auto &out=c.out;out.origin=current.origin;out.reuse_mm=current.reuse_mm;
  c.edges.reserve(capacity);c.edges=t.edges;
  c.history_weight.reserve(capacity);c.assigned.reserve(capacity);
  out.positions.reserve(capacity);out.normals.reserve(capacity);out.faces.reserve(faces);
  if(c.base_normals){out.base_normals.reserve(capacity);out.base_normals=current.base_normals;}
  if(std::any_of(layers.begin(),layers.end(),[](const auto &l){return !l.detail.ridge.empty();})){
    out.ridge.reserve(capacity);out.ridge=current.ridge;out.ridge.resize(t.edges.size());
  }
  if(std::any_of(layers.begin(),layers.end(),[](const auto &l){return !l.detail.complexion.empty();})){
    out.complexion.reserve(capacity);out.complexion=current.complexion;out.complexion.resize(t.edges.size());
  }
  for(uint32_t i=0;i<t.edges.size();++i){
    if((i&4095)==0&&stop.stop_requested())return {};
    const auto &v=t.at(i);out.positions.push_back(v.position);out.normals.push_back(v.normal);
    c.history_weight.push_back(c.weight(v.position));c.assigned.push_back(0);
    if(i<t.base_vertices)for(size_t j=1;j<layers.size();++j)c.inherit(i,layers[j],i);
  }
  for(const auto &f:base){if(stop.stop_requested())return {};c.visit(f,0);}
  stitch(out,c.edges,stop);
  c.strands();
  if(stop.stop_requested())return {};
  return std::move(out);
}
}
