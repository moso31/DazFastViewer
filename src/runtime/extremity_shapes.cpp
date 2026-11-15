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
  V origin{},forward{},across{},normal{};
  float size=0,heel=0,bottom=0;
  std::vector<Digit> digits;
  std::vector<int> digit_for_joint;
  std::vector<float> weight;
  std::vector<std::array<float,5>> digit_weights;
};
Region region(const ir::Mesh &mesh,const Skin &skin,char side,bool hand){
  Region r;r.hand=hand;const std::string p(1,side);r.root=find(skin,p+(hand?"Hand":"Foot"));if(r.root<0)return r;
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
struct Sample {V radial{};float t=0,joint=0;};
Sample sample(const Digit &d,V p){
  Sample s;float best=INFINITY;
  for(size_t j=1;j<d.points.size();++j){const auto axis=sub(d.points[j],d.points[j-1]);const auto n=dot(axis,axis);if(n<1e-12f)continue;
    const float u=std::clamp(dot(sub(p,d.points[j-1]),axis)/n,0.f,1.f);const auto q=add(d.points[j-1],mul(axis,u));const auto dist=dot(sub(p,q),sub(p,q));
    if(dist<best){best=dist;s.radial=sub(p,q);s.radial=sub(s.radial,mul(axis,dot(s.radial,axis)/n));s.t=(d.distances[j-1]+u*std::sqrt(n))/d.size;}
  }
  for(size_t j=0;j+1<d.distances.size();++j)s.joint=std::max(s.joint,bell(s.t,d.distances[j]/d.size,.075f));return s;
}
enum Kind {palm_width,palm_length,palm_thickness,finger_length,finger_width,finger_taper,knuckles,finger_pad,fingertip,
  foot_length,forefoot_width,midfoot_width,heel_width,heel_fullness,instep,arch,toe_length,toe_width,bigtoe_angle,bigtoe_base,toe_spread,toe0,toe1,toe2,toe3,toe4,roman};
struct Definition {const char *id,*label,*detail;Kind kind;bool hand;};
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
 {"toe_1_length","第一趾长度（拇趾）","独立增减拇趾长度。",toe0,false},
 {"toe_2_length","第二趾长度","增加可形成第二趾较长的趾列。",toe1,false},
 {"toe_3_length","第三趾长度","独立增减第三趾长度。",toe2,false},
 {"toe_4_length","第四趾长度","独立增减第四趾长度。",toe3,false},
 {"toe_5_length","第五趾长度","独立增减小趾长度。",toe4,false},
 {"roman","前三趾平齐","0 保持当前差异，1 将基础网格前三趾前缘拉向共同位置；可叠加单趾微调。",roman,false}
};
V field(const Region &r,Kind kind,V p,float weight,const std::array<float,5> &dw){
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
  if(kind==bigtoe_base){const auto b=sub(p,r.digits[0].root());out=mul(r.across,r.size*.09f*bell(dot(b,r.forward),0,r.size*.17f)*bell(dot(b,r.across),r.size*.07f,r.size*.18f)*low);}
  out=mul(out,weight);
  for(size_t i=0;i<r.digits.size();++i){if(dw[i]<=0)continue;const auto &d=r.digits[i];const auto a=sample(d,p);const auto from=sub(p,d.root());V delta{};
    if(kind==finger_length||kind==toe_length||(kind>=toe0&&kind<=toe4&&size_t(kind-toe0)==i))delta=mul(unit(sub(d.tip(),d.root())),dot(from,unit(sub(d.tip(),d.root())))*.28f);
    if(kind==finger_width||kind==toe_width)delta=mul(a.radial,.35f);
    if(kind==finger_taper)delta=mul(a.radial,-.55f*smooth(.05f,1,a.t));
    if(kind==knuckles)delta=mul(a.radial,.45f*a.joint);
    if(kind==finger_pad)delta=mul(r.normal,dot(a.radial,r.normal)*.45f);
    if(kind==fingertip)delta=mul(a.radial,.45f*smooth(.6f,.88f,a.t));
    if(kind==bigtoe_angle&&i==0)delta=mul(r.across,-dot(from,r.forward)*.4f);
    if(kind==toe_spread)delta=mul(r.across,dot(sub(d.root(),r.digits[2].root()),r.across)*.25f*smooth(0,.6f,a.t));
    if(kind==roman&&i<3){float goal=0;for(size_t k=0;k<3;++k)goal+=dot(r.digits[k].tip(),r.forward)/3;delta=mul(r.forward,(goal-dot(d.tip(),r.forward))*std::clamp(a.t,0.f,1.f));}
    out=add(out,mul(delta,dw[i]));
  }
  return out;
}
}
bool extremity_shape(const Morph &m){return m.id.starts_with("dfv://extremity/v1/");}
void append_extremity_shapes(Target &target,FormulaGraph &graph,const ir::Mesh &mesh,const Skin &skin){
  if(!target.character||skin.weights.size()!=mesh.positions.size()||skin.static_local_weights)return;
  if(std::any_of(target.morphs.begin(),target.morphs.end(),extremity_shape))return;
  std::vector<Region> regions;for(bool hand:{true,false})for(char side:{'l','r'}){auto r=region(mesh,skin,side,hand);if(r.root>=0)regions.push_back(std::move(r));}
  for(const auto &def:definitions){
    Morph m;m.id="dfv://extremity/v1/"+std::string(def.id);m.channel_id="DFV_Extremity_"+std::string(def.id);m.channel_name=m.channel_id;m.label=def.label;
    m.group=def.hand?"/特殊处理/手部形状":"/特殊处理/脚部形状";m.source="DazFastViewer";m.kind="native_shape";m.limitation=std::string(def.detail)+" 0 保留原形；建议先在 -1～1 内调整。左右同步。";
    m.minimum=-1;m.maximum=1;m.step=.1f;m.evaluable=true;m.auto_follow=true;m.source_vertex_count=int64_t(mesh.positions.size());
    std::vector<V> offsets(mesh.positions.size()),centers(skin.joints.size()),ends(centers.size());
    for(const auto &r:regions)if(r.hand==def.hand){
      for(size_t v=0;v<offsets.size();++v)if(r.weight[v]>0)offsets[v]=add(offsets[v],field(r,def.kind,mesh.positions[v],r.weight[v],r.digit_weights[v]));
      // 纯截面形变保持骨轴；比例、趾列与偏斜用相同场移动中心和端点。
      if(def.kind==palm_thickness||def.kind==finger_width||def.kind==finger_taper||def.kind==knuckles||def.kind==finger_pad||def.kind==fingertip||def.kind==toe_width||def.kind==arch||def.kind==instep||def.kind==heel_fullness||def.kind==bigtoe_base)continue;
      for(size_t j=0;j<skin.joints.size();++j)if(below(skin,int(j),r.root)){
        std::array<float,5> dw{};if(r.digit_for_joint[j]>=0)dw[r.digit_for_joint[j]]=1;
        centers[j]=add(centers[j],centimeters(field(r,def.kind,position(skin.joints[j].center_cm),1,dw)));
        ends[j]=add(ends[j],centimeters(field(r,def.kind,position(skin.joints[j].end_cm),1,dw)));
      }
    }
    for(size_t v=0;v<offsets.size();++v)if(length(offsets[v])>1e-9f)m.offsets.push_back({uint32_t(v),offsets[v]});
    if(m.offsets.empty())continue;
    const auto index=uint32_t(target.morphs.size()),input=uint32_t(graph.channels.size());m.source_offset_count=m.offsets.size();target.morphs.push_back(std::move(m));
    Channel c;c.binding={Property::morph,index,0};c.minimum=-1;c.maximum=1;graph.channels.push_back(c);graph.morph_channels.push_back(int(input));
    for(uint32_t channel=0;channel<input;++channel){const auto &b=graph.channels[channel].binding;if(b.property!=Property::center&&b.property!=Property::end)continue;
      const auto p=(b.property==Property::center?centers:ends).at(b.index);const float delta=b.axis==0?p.x:b.axis==1?p.y:p.z;if(std::abs(delta)<1e-6f)continue;
      Expression e;e.owner=index;e.output=channel;e.linear_input=int(input);e.coefficient=delta;graph.expressions.push_back(e);++target.morphs.back().formula_count;
    }
  }
  graph.prepare();
}
}
