#include "runtime/extremity_shapes.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <cctype>

namespace dfv::runtime {
namespace {
using V=ir::Vec3;
V add(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
V sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
V mul(V a,float b){return {a.x*b,a.y*b,a.z*b};}
float dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float length(V a){return std::sqrt(dot(a,a));}
V unit(V a){const auto n=length(a);return n>1e-8f?mul(a,1/n):V{};}
V position(V cm){return {cm.x*.01f,-cm.z*.01f,cm.y*.01f};}
V centimeters(V p){return {p.x*100,p.z*100,-p.y*100};}
float smooth(float a,float b,float x){x=std::clamp((x-a)/(b-a),0.f,1.f);return x*x*(3-2*x);}
float bell(float x,float center,float width){const auto u=(x-center)/width;return std::exp(-u*u);}
std::string normalized(std::string s){s.erase(std::remove(s.begin(),s.end(),'_'),s.end());for(auto &c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
int find(const Skin &skin,const std::string &name){for(size_t j=0;j<skin.joints.size();++j)if(normalized(skin.joints[j].name)==normalized(name)||normalized(skin.joints[j].id)==normalized(name))return int(j);return -1;}
bool below(const Skin &skin,int j,int root){for(;j>=0;j=skin.joints[j].parent)if(j==root)return true;return false;}
struct Digit {
  std::vector<int> joints;
  std::vector<V> points;
  std::vector<float> distances;
  float size=0;
  V root() const{return points.front();}
  V tip() const{return points.back();}
};
struct Region {
  int root=-1;
  bool hand=false;
  char side=0;
  V origin{},forward{},across{},normal{};
  float size=0,heel=0,bottom=0;
  std::vector<Digit> digits;
  std::vector<int> digit_for_joint;
  std::vector<float> weight;
  std::vector<std::array<float,5>> digit_weights;
};
Region region(const ir::Mesh &mesh,const Skin &skin,char side,bool hand){
  Region r;r.hand=hand;r.side=side;const std::string p(1,side);r.root=find(skin,p+(hand?"Hand":"Foot"));if(r.root<0)return r;
  r.origin=position(skin.joints[r.root].center_cm);r.digit_for_joint.resize(skin.joints.size(),-1);
  const char *fingers[]={"Thumb1","Index1","Mid1","Ring1","Pinky1"};
  const char *toes[]={"BigToe","SmallToe1","SmallToe2","SmallToe3","SmallToe4"};
  const char *alternate[]={"BigToe1","IndexToe1","MidToe1","RingToe1","PinkyToe1"};
  for(int i=0;i<5;++i){
    int first=find(skin,p+(hand?fingers[i]:toes[i]));
    if(first<0&&!hand)first=find(skin,p+alternate[i]);
    if(first<0){r.root=-1;return r;}
    Digit d;
    for(size_t j=0;j<skin.joints.size();++j)if(below(skin,int(j),first)){d.joints.push_back(int(j));d.points.push_back(position(skin.joints[j].center_cm));r.digit_for_joint[j]=i;}
    d.points.push_back(position(skin.joints[d.joints.back()].end_cm));d.distances.push_back(0);
    for(size_t j=1;j<d.points.size();++j){d.size+=length(sub(d.points[j],d.points[j-1]));d.distances.push_back(d.size);}
    if(d.size<1e-5f){r.root=-1;return r;}r.digits.push_back(std::move(d));
  }
  if(hand){
    r.forward=unit(sub(r.digits[2].root(),r.origin));
    r.across=unit(sub(r.digits[1].root(),r.digits[4].root()));
    r.normal=unit(cross(r.forward,r.across));r.across=unit(cross(r.normal,r.forward));
    r.size=dot(sub(r.digits[2].root(),r.origin),r.forward);
  }else{
    r.forward=sub(r.digits[2].root(),r.origin);r.forward.z=0;r.forward=unit(r.forward);r.normal={0,0,1};
    r.across=unit(cross(r.forward,r.normal));if(dot(sub(r.digits[0].root(),r.digits[4].root()),r.across)<0)r.across=mul(r.across,-1);
    r.size=dot(sub(r.digits[2].root(),r.origin),r.forward);
  }
  if(r.size<1e-5f||length(r.normal)<.5f){r.root=-1;return r;}
  r.weight.resize(mesh.positions.size());r.digit_weights.resize(mesh.positions.size());r.heel=0;r.bottom=r.origin.z;
  for(size_t v=0;v<mesh.positions.size();++v){
    double total=0;for(const auto &w:skin.weights[v])total+=w.weight;if(total<=0)continue;
    for(const auto &w:skin.weights[v])if(below(skin,int(w.joint),r.root)){
      const auto k=float(w.weight/total);r.weight[v]+=k;const auto digit=r.digit_for_joint[w.joint];if(digit>=0)r.digit_weights[v][digit]+=k;
    }
    if(r.weight[v]>.5f){r.heel=std::min(r.heel,dot(sub(mesh.positions[v],r.origin),r.forward));r.bottom=std::min(r.bottom,mesh.positions[v].z);}
  }
  return r;
}
struct Sample {V radial{};float t=0,along=0,joint=0;};
Sample sample(const Digit &d,V p){
  Sample s;float best=INFINITY;
  for(size_t j=1;j<d.points.size();++j){const auto axis=sub(d.points[j],d.points[j-1]);const auto n=dot(axis,axis);if(n<1e-12f)continue;
    const float projection=dot(sub(p,d.points[j-1]),axis)/n;
    const float u=std::clamp(projection,0.f,1.f);const auto q=add(d.points[j-1],mul(axis,u));const auto dist=dot(sub(p,q),sub(p,q));
    if(dist<best){
      best=dist;s.radial=sub(p,q);s.radial=sub(s.radial,mul(axis,dot(s.radial,axis)/n));
      const float segment_length=std::sqrt(n);
      s.t=(d.distances[j-1]+u*segment_length)/d.size;
      // 移动很窄的作用区时，趾蹼和趾帽上超出骨端的点仍有各自的纵向位置。
      const bool outside=(j==1&&projection<0)||(j+1==d.points.size()&&projection>1);
      s.along=outside?(d.distances[j-1]+projection*segment_length)/d.size:s.t;
    }
  }
  for(size_t j=0;j+1<d.distances.size();++j)s.joint=std::max(s.joint,bell(s.t,d.distances[j]/d.size,.075f));return s;
}
struct MedialSection {float along=0;V lateral{};};
MedialSection medial_section(const Region &r,V p,float weight){
  const float ball=dot(sub(r.digits[0].root(),r.origin),r.forward);
  const float width=.5f*dot(sub(r.digits[0].root(),r.digits[4].root()),r.across);
  if(ball-r.heel<1e-5f||width<1e-5f)return {};
  const auto q=sub(p,r.origin);
  const float along=(dot(q,r.forward)-r.heel)/(ball-r.heel);
  if(along<=0||along>=1)return {};
  const float side=smooth(0,width*.80f,dot(q,r.across));
  const float low=1-smooth(r.size*.2f,r.size*.8f,p.z-r.bottom);
  return {along,mul(r.across,width*.58f*side*low*weight)};
}
float forefoot_band(float along,FootShapeProfiles::Window window){
  if(window.span<=0)return 0;
  // 原饱满峰位于跟至拇趾根距离的 76%～79%。前后平移后，围绕峰值中点伸缩整个轮廓。
  constexpr double peak=.775;
  const double center=peak-window.position*.01;
  const double scale=double(window.span)/FootShapeProfiles::forefoot_span;
  const double mapped=peak+(along-center)/scale;
  if(mapped<=.42||mapped>=1)return 0;
  const float t=float(mapped);
  float band=smooth(.42f,.76f,t)*(1-smooth(.79f,1.f,t));
  // 只在覆盖区越过解剖边界时压柔边缘，保留区间内部的峰位和强度。
  const double past_heel=(peak-.42)*scale-center,past_toe=center+(1-peak)*scale-1;
  if(past_heel>0)band*=smooth(0,float(std::min(past_heel,.14)),along);
  if(past_toe>0)band*=smooth(0,float(std::min(past_toe,.14)),1-along);
  return band;
}
std::shared_ptr<FootShapeProfiles> foot_profile_samples(const ir::Mesh &mesh,const std::vector<Region> &regions){
  auto profile=std::make_shared<FootShapeProfiles>();
  auto append=[&](size_t vertex,uint8_t region,float along,V delta){
    if(length(delta)<=1e-9f)return;
    profile->sampled_regions|=uint16_t(1u<<region);
    profile->samples.push_back({uint32_t(vertex),region,along,delta});
  };
  for(size_t v=0;v<mesh.positions.size();++v){
    for(const auto &r:regions){
      if(r.hand||r.weight[v]<=0)continue;
      const auto medial=medial_section(r,mesh.positions[v],r.weight[v]);
      append(v,r.side=='l'?FootShapeProfiles::left_forefoot:FootShapeProfiles::right_forefoot,medial.along,medial.lateral);
      for(size_t digit=0;digit<r.digits.size();++digit){
        const float weight=r.digit_weights[v][digit];
        if(weight<=0)continue;
        const auto section=sample(r.digits[digit],mesh.positions[v]);
        const auto toe=uint8_t(digit+(r.side=='r'?5:0));
        append(v,toe,section.along,mul(section.radial,.62f*weight));
      }
    }
  }
  return profile;
}
enum Kind {palm_width,palm_length,palm_thickness,finger_length,finger_width,finger_taper,knuckles,finger_pad,fingertip,
  foot_length,forefoot_width,midfoot_width,heel_width,heel_fullness,instep,arch,medial_ball,medial_waist,
  toe_length,toe_width,bigtoe_angle,bigtoe_base,toe_spread,toe_shift,roman,toe_root_width,toe_tip_taper};
struct Definition {std::string id,label;const char *detail;Kind kind;bool hand;int digit=-1;};
const std::array<std::string,5> toe_names={"第一趾","第二趾","第三趾","第四趾","第五趾"};
const std::array<std::string,5> toe_groups={"第一趾（拇趾）","第二趾","第三趾","第四趾","第五趾（小趾）"};
const Definition definitions[]={
 {"palm_width","手掌宽度","正值加宽，负值收窄；保持手腕过渡，五指根部随掌宽移动。",palm_width,true},
 {"palm_length","手掌长度","正值延长手掌，负值缩短；手指整体随掌端移动。",palm_length,true},
 {"palm_thickness","手掌厚度","正值增厚掌部，负值变薄，向手腕和指根平滑过渡。",palm_thickness,true},
 {"finger_length","手指长度","在当前角色和生长结果上增加或减少指长；五指关节同步修正。",finger_length,true},
 {"finger_width","手指粗细","正值增粗，负值变细；保留每根手指原有比例。",finger_width,true},
 {"finger_taper","指尖收细","正值使手指从根部向前逐渐收细，形成圆锥轮廓；负值使前段饱满。",finger_taper,true},
 {"knuckles","骨节突出","正值突出指根和指间关节，负值柔化骨节轮廓；可与掌宽、指粗独立组合。",knuckles,true},
 {"finger_pad","手指厚度","独立调整手指掌背方向的厚度，配合粗细调出饱满或扁薄的截面。",finger_pad,true},
 {"fingertip","指端饱满","调整末节的横向饱满程度，正值圆厚，负值纤细。",fingertip,true},
 {"foot_length","脚掌长度","调整踝前至趾根的长度，保留后跟；脚趾随前掌整体移动。",foot_length,false},
 {"forefoot_width","前脚掌宽度","正值加宽前掌，负值收窄；趾根和脚趾同步移动。",forefoot_width,false},
 {"midfoot_width","中足宽度","控制足部中段的收腰，独立于前掌和后跟。",midfoot_width,false},
 {"heel_width","脚跟宽度","控制后跟的左右宽窄，平滑连接中足。",heel_width,false},
 {"heel_fullness","脚跟饱满","控制后跟向后突出及下部厚度，保持踝部过渡。",heel_fullness,false},
 {"instep","足背高度","正值抬高足背，负值压低，保持足底接地高度。",instep,false},
 {"arch","足弓高度","正值抬高中足内侧的足底弧线，负值降低足弓；不是站姿旋转。",arch,false},
 {"toe_length","脚趾整体长度","五趾统一增减长度，同时修正趾间关节。",toe_length,false},
 {"toe_width","脚趾粗细","统一调整五趾粗细，保留各趾长度。",toe_width,false},
 {"bigtoe_angle","拇趾向第二趾偏斜","正值向第二趾偏，负值远离第二趾；左右脚方向自动镜像，可与拇趾根部突出组合。",bigtoe_angle,false},
 {"bigtoe_base","拇趾根部突出","控制拇趾根部内侧轮廓；配合偏斜改变前掌内侧形状。",bigtoe_base,false},
 {"toe_spread","脚趾间距","正值增加趾间距，负值收拢；改变趾列的静止形状。",toe_spread,false},
 {"roman","前三趾平齐","0 保持当前差异，1 将基础网格前三趾前缘拉向共同位置；可叠加单趾微调。",roman,false},
 {"toe_root_width","趾根粗细","负值收细，正值加粗。用「趾根收细位置」和「趾根收细范围」选择要调整的趾段。",toe_root_width,false},
 {"toe_tip_taper","趾尖收尖","正值使趾腹前方逐渐收尖，负值使趾尖更圆宽。可与趾根粗细分别调整。",toe_tip_taper,false},
 {"thumb_length","拇指长度","沿拇指从指根到指尖增减长度，关节随指长移动。",finger_length,true,0},
 {"index_length","食指长度","沿食指从指根到指尖增减长度，关节随指长移动。",finger_length,true,1},
 {"middle_length","中指长度","沿中指从指根到指尖增减长度，关节随指长移动。",finger_length,true,2},
 {"ring_length","无名指长度","沿无名指从指根到指尖增减长度，关节随指长移动。",finger_length,true,3},
 {"pinky_length","小指长度","沿小指从指根到指尖增减长度，关节随指长移动。",finger_length,true,4},
 {"medial_ball_fullness","内侧前掌饱满度","正值填起拇趾关节后方的前掌内缘，负值收进。用饱满位置移动隆起，用饱满范围调整前后覆盖长度。",medial_ball,false},
 {"medial_waist_fullness","内侧足腰饱满度","正值向内侧填起前掌与脚跟之间的足弓侧壁，负值加深这段轮廓的收腰。",medial_waist,false}
};
const Definition digit_shapes[]={
 {"length","长度","沿该趾骨轴增减长度，关节同步移动。",toe_length,false},
 {"width","粗细","正值增粗整根脚趾，负值收细。",toe_width,false},
 {"root_width","根部粗细","调整这根脚趾的局部粗细，可与整体值叠加或抵消。",toe_root_width,false},
 {"tip_taper","尖端收尖","正值收尖该趾前端，负值使趾尖更圆宽。",toe_tip_taper,false},
 {"shift","横向偏移","正值使趾端向拇趾侧移动，负值向小趾侧移动，趾根保持原位。",toe_shift,false}
};
V field(const Region &r,const Definition &def,V p,float weight,const std::array<float,5> &dw){
  const auto kind=def.kind;
  if(weight<=0)return {};const auto q=sub(p,r.origin);const float y=dot(q,r.forward),x=dot(q,r.across),z=dot(q,r.normal),u=y/r.size;
  V out{};
  if(kind==palm_width)out=mul(r.across,x*.25f*smooth(0,.7f,u));
  if(kind==palm_length)out=mul(r.forward,.22f*r.size*smooth(0,1,u));
  if(kind==palm_thickness)out=mul(r.normal,z*.4f*smooth(0,.3f,u)*(1-smooth(.75f,1.15f,u)));
  const float s=(y-r.heel)/(r.size-r.heel),low=1-smooth(r.size*.2f,r.size*.8f,p.z-r.bottom);
  if(kind==foot_length)out=mul(r.forward,.22f*r.size*smooth(0,1,u));
  if(kind==forefoot_width)out=mul(r.across,x*.3f*smooth(.25f,.85f,s));
  if(kind==midfoot_width)out=mul(r.across,x*.4f*bell(s,.43f,.23f));
  if(kind==heel_width)out=mul(r.across,x*.4f*(1-smooth(.15f,.5f,s))*low);
  if(kind==heel_fullness)out=add(mul(r.forward,-r.size*.12f*(1-smooth(.05f,.4f,s))*low),mul(r.normal,(p.z-r.bottom)*.3f*(1-smooth(.1f,.4f,s))*low));
  if(kind==instep)out=mul(r.normal,(p.z-r.bottom)*.35f*bell(s,.5f,.32f)*smooth(0,r.size*.1f,p.z-r.bottom));
  if(kind==arch)out=mul(r.normal,r.size*.10f*bell(s,.44f,.20f)*smooth(-r.size*.12f,r.size*.18f,x)*low);
  if(kind==medial_waist){
    const auto section=medial_section(r,p,weight);
    const float band=smooth(.12f,.43f,section.along)*(1-smooth(.50f,.81f,section.along));
    return mul(section.lateral,band);
  }
  if(kind==bigtoe_base){const auto b=sub(p,r.digits[0].root());out=mul(r.across,r.size*.09f*bell(dot(b,r.forward),0,r.size*.17f)*bell(dot(b,r.across),r.size*.07f,r.size*.18f)*low);}
  out=mul(out,weight);
  for(size_t i=0;i<r.digits.size();++i){
    if(dw[i]<=0||(def.digit>=0&&i!=size_t(def.digit)))continue;
    const auto &d=r.digits[i];const auto from=sub(p,d.root());
    if(kind==finger_length||kind==toe_length){
      const auto axis=unit(sub(d.tip(),d.root()));
      out=add(out,mul(mul(axis,dot(from,axis)*.28f),dw[i]));
      continue;
    }
    const auto a=sample(d,p);V delta{};
    if(kind==finger_width||kind==toe_width)delta=mul(a.radial,.35f);
    if(kind==toe_tip_taper)delta=mul(a.radial,-.72f*smooth(.64f,1.f,a.t));
    if(kind==finger_taper)delta=mul(a.radial,-.55f*smooth(.05f,1,a.t));
    if(kind==knuckles)delta=mul(a.radial,.45f*a.joint);
    if(kind==finger_pad)delta=mul(r.normal,dot(a.radial,r.normal)*.45f);
    if(kind==fingertip)delta=mul(a.radial,.45f*smooth(.6f,.88f,a.t));
    if(kind==bigtoe_angle&&i==0)delta=mul(r.across,-dot(from,r.forward)*.4f);
    if(kind==toe_spread)delta=mul(r.across,dot(sub(d.root(),r.digits[2].root()),r.across)*.25f*smooth(0,.6f,a.t));
    if(kind==toe_shift)delta=mul(r.across,d.size*.27f*smooth(0,.85f,a.t));
    if(kind==roman&&i<3){float goal=0;for(size_t k=0;k<3;++k)goal+=dot(r.digits[k].tip(),r.forward)/3;delta=mul(r.forward,(goal-dot(d.tip(),r.forward))*std::clamp(a.t,0.f,1.f));}
    out=add(out,mul(delta,dw[i]));
  }
  return out;
}
bool moves_joints(Kind kind){
  switch(kind){
    case palm_width:case palm_length:case finger_length:case foot_length:case forefoot_width:case midfoot_width:
    case heel_width:case toe_length:case bigtoe_angle:case toe_spread:case toe_shift:case roman:return true;
    default:return false;
  }
}
uint16_t profile_regions(const Definition &def,char side){
  if(def.kind==medial_ball){
    constexpr uint16_t left=1u<<FootShapeProfiles::left_forefoot,right=1u<<FootShapeProfiles::right_forefoot;
    return side=='l'?left:side=='r'?right:left|right;
  }
  const uint16_t digits=def.digit<0?0x1f:uint16_t(1u<<def.digit);
  return uint16_t((side=='r'?0:digits)|(side=='l'?0:digits<<5));
}
}
void FootShapeProfiles::add_scope(Scope scope){
  scopes.push_back(scope);
  control_regions[scope.position]=scope.regions;
  control_regions[scope.span]=scope.regions;
}
FootShapeProfiles::Windows FootShapeProfiles::windows(const std::vector<float> &weights) const{
  Windows result{};
  for(const auto &scope:scopes)for(size_t region=0;region<result.size();++region)if(scope.regions&(1u<<region)){
    result[region].position+=weights[scope.position];
    result[region].span+=weights[scope.span];
  }
  return result;
}
OffsetBuffer FootShapeProfiles::offsets(uint16_t regions,const Windows &windows) const{
  OffsetBuffer result;
  for(const auto &section:samples){
    if(!(regions&(1u<<section.region)))continue;
    const auto &window=windows[section.region];
    float weight;
    if(section.region>=left_forefoot)weight=forefoot_band(section.along,window);
    else{
      if(window.span<=0)continue;
      const double along=toe_position+(100.0*section.along-window.position)*toe_span/window.span;
      if(along<=-12||along>=66)continue;
      const float t=float(along*.01);
      weight=smooth(-.12f,.18f,t)*(1-smooth(.38f,.66f,t));
    }
    if(weight==0)continue;
    const auto delta=mul(section.delta,weight);
    if(!result.empty()&&result.back().vertex==section.vertex)result.back().delta=add(result.back().delta,delta);
    else result.push_back({section.vertex,delta});
  }
  std::erase_if(result,[](const SparseOffset &o){return length(o.delta)<=1e-9f;});
  return result;
}
bool extremity_shape(const Morph &m){return m.id.starts_with("dfv://extremity/v1/");}
void append_extremity_shapes(Target &target,FormulaGraph &graph,const ir::Mesh &mesh,const Skin &skin){
  if(!target.character||skin.weights.size()!=mesh.positions.size()||skin.static_local_weights)return;
  if(std::any_of(target.morphs.begin(),target.morphs.end(),extremity_shape))return;
  std::vector<Region> regions;for(bool hand:{true,false})for(char side:{'l','r'}){auto r=region(mesh,skin,side,hand);if(r.root>=0)regions.push_back(std::move(r));}
  auto add_channel=[&](Morph m){
    const auto index=uint32_t(target.morphs.size());
    Channel c;c.binding={Property::morph,index,0};c.minimum=m.minimum;c.maximum=m.maximum;c.initial=m.initial;
    graph.morph_channels.push_back(int(graph.channels.size()));graph.channels.push_back(c);
    m.source_offset_count=m.offsets.size();target.morphs.push_back(std::move(m));
    return index;
  };
  auto profile=foot_profile_samples(mesh,regions);
  FootShapeProfiles::Windows defaults;
  for(size_t region=0;region<defaults.size();++region)defaults[region]=FootShapeProfiles::neutral(region);
  auto profile_control=[&](const std::string &id,const std::string &label,const std::string &group,float minimum,float maximum,float initial,const char *detail){
    Morph m;m.id="dfv://extremity/v1/"+id;m.channel_id="DFV_Extremity_"+id;m.channel_name=m.channel_id;
    m.label=label;m.group=group;m.source="DazFastViewer";m.kind="native_shape";m.limitation=detail;
    m.minimum=minimum;m.maximum=maximum;m.initial=initial;m.step=1;m.evaluable=true;
    return add_channel(std::move(m));
  };
  auto append=[&](const Definition &def,char side=0){
    Morph m;m.label=def.label;m.group=def.hand?"/特殊处理/手部形状":"/特殊处理/脚部形状";
    std::string id=def.id;
    const std::string foot=side=='l'?"左脚":side=='r'?"右脚":"双脚同步";
    const bool single_toe=!def.hand&&def.digit>=0;
    if(single_toe){
      m.group+="/单趾形状/"+foot+"/"+toe_groups[def.digit];
      m.label=toe_names[def.digit]+m.label;
      if(def.digit==0)m.label+="（拇趾）";
      if(def.digit==4)m.label+="（小趾）";
      id="toe_"+std::to_string(def.digit+1)+"_"+id;
    }else if(def.kind==toe_root_width||def.kind==toe_tip_taper)m.group+="/脚趾轮廓";
    if(def.kind==medial_ball||def.kind==medial_waist)m.group+="/足内侧轮廓";
    if(side&&!def.hand){m.label=foot+m.label;id.insert(0,side=='l'?"left_":"right_");}
    if(def.kind==finger_length&&def.digit>=0){
      m.group+="/单指长度";
      if(side){
        const std::string hand=side=='l'?"左手":"右手";
        m.group+="/"+hand;m.label=hand+m.label;id.insert(0,side=='l'?"left_":"right_");
      }
    }
    m.id="dfv://extremity/v1/"+id;m.channel_id="DFV_Extremity_"+id;m.channel_name=m.channel_id;
    m.source="DazFastViewer";m.kind="native_shape";m.limitation=std::string(def.detail)+" 0 保留当前形状，建议先在 -1～1 内调整。";
    if(!side)m.limitation+="左右同步。";
    m.minimum=-1;m.maximum=1;m.step=.1f;m.evaluable=true;m.auto_follow=true;m.source_vertex_count=int64_t(mesh.positions.size());
    if(def.kind==toe_root_width||def.kind==medial_ball){
      const uint16_t affected=profile_regions(def,side)&profile->sampled_regions;
      if(!affected)return;
      m.foot_profile_scope=int(profile->scopes.size());m.offsets=profile->offsets(affected,defaults);
      const auto group=m.group;
      const auto strength=add_channel(std::move(m));
      const auto prefix=id.substr(0,id.rfind('_')+1);
      if(def.kind==medial_ball){
        const auto label=(side?foot:std::string{})+"内侧前掌饱满";
        const auto position=profile_control(prefix+"position",label+"位置（后移 %）",group,-15,35,0,
          "正值把饱满处移向脚跟，负值移向拇趾根。每 1% 相当于脚跟到拇趾根距离的 1%。双脚与单侧位置可叠加，默认 0。");
        const auto span=profile_control(prefix+"span",label+(side?"范围增减（%）":"范围（%）"),group,
          side?-100:0,100,side?0:FootShapeProfiles::forefoot_span,side?
          "在双脚的饱满范围上增减跟至拇趾根距离的百分点，负值更集中，正值更宽。合计小于等于 0 时关闭该侧前掌填充。":
          "以当前饱满处为中心调整前后覆盖长度，单位为跟至拇趾根距离的百分比。默认 58%，数值越小越集中。");
        profile->add_scope({affected,strength,position,span});
        return;
      }
      const auto label=single_toe?(side?foot:"")+toe_names[def.digit]+"根部":"趾根";
      const auto position=profile_control(prefix+"position",label+(single_toe?"收细位置偏移（%）":"收细位置（%）"),group,single_toe?-100:0,100,
        single_toe?0:FootShapeProfiles::toe_position,single_toe?
        "在整体收细位置上增减脚趾长度的百分点。正值移向趾尖，负值移向趾根。双脚和单侧偏移可叠加。":
        "沿每根脚趾移动粗细调整的中心。0 在趾根，100 在趾尖，默认 27。配合「趾根粗细」使用。");
      const auto span=profile_control(prefix+"span",label+(single_toe?"收细范围增减（%）":"收细范围（%）"),group,single_toe?-100:0,100,
        single_toe?0:FootShapeProfiles::toe_span,single_toe?
        "在整体覆盖长度上增减脚趾长度的百分点。正值放宽，负值缩窄。合计小于等于 0 时关闭该趾的局部粗细形变。":
        "覆盖长度占每根脚趾长度的百分比，包含两端的平滑过渡。数值越小越集中，默认 78。");
      profile->add_scope({affected,strength,position,span});
      return;
    }
    std::vector<V> offsets(mesh.positions.size()),centers(skin.joints.size()),ends(centers.size());
    for(const auto &r:regions)if(r.hand==def.hand&&(!side||r.side==side)){
      for(size_t v=0;v<offsets.size();++v)if(r.weight[v]>0)offsets[v]=add(offsets[v],field(r,def,mesh.positions[v],r.weight[v],r.digit_weights[v]));
      // 纯截面形变保持骨轴；比例、趾列与偏斜用相同场移动中心和端点。
      if(!moves_joints(def.kind))continue;
      for(size_t j=0;j<skin.joints.size();++j)if(below(skin,int(j),r.root)){
        std::array<float,5> dw{};if(r.digit_for_joint[j]>=0)dw[r.digit_for_joint[j]]=1;
        centers[j]=add(centers[j],centimeters(field(r,def,position(skin.joints[j].center_cm),1,dw)));
        ends[j]=add(ends[j],centimeters(field(r,def,position(skin.joints[j].end_cm),1,dw)));
      }
    }
    for(size_t v=0;v<offsets.size();++v)if(length(offsets[v])>1e-9f)m.offsets.push_back({uint32_t(v),offsets[v]});
    if(m.offsets.empty())return;
    const auto input=uint32_t(graph.channels.size()),index=add_channel(std::move(m));
    if(!moves_joints(def.kind))return;
    for(uint32_t channel=0;channel<input;++channel){const auto &b=graph.channels[channel].binding;if(b.property!=Property::center&&b.property!=Property::end)continue;
      const auto p=(b.property==Property::center?centers:ends).at(b.index);const float delta=b.axis==0?p.x:b.axis==1?p.y:p.z;if(std::abs(delta)<1e-6f)continue;
      Expression e;e.owner=index;e.output=channel;e.linear_input=int(input);e.coefficient=delta;graph.expressions.push_back(e);++target.morphs.back().formula_count;
    }
  };
  for(const auto &def:definitions){
    append(def);
    if((def.kind==finger_length&&def.digit>=0)||def.kind==medial_ball||def.kind==medial_waist){append(def,'l');append(def,'r');}
  }
  for(int digit=0;digit<5;++digit)for(auto def:digit_shapes){
    def.digit=digit;append(def);append(def,'l');append(def,'r');
  }
  if(!profile->scopes.empty())target.foot_profiles=std::move(profile);
  graph.prepare();
}
}
