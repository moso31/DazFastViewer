#include "runtime/hd_nipple_physics.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace dfv::runtime {
namespace {
constexpr double radians=std::numbers::pi/180.,dt=1./240.;
ir::Vec3 difference(ir::Vec3 a,ir::Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
double dot(ir::Vec3 a,ir::Vec3 b){return double(a.x)*b.x+double(a.y)*b.y+double(a.z)*b.z;}
bool named(const Joint &j,const std::string &name){
  return j.name==name||j.id==name||std::find(j.aliases.begin(),j.aliases.end(),name)!=j.aliases.end();
}
// 取真实骨骼变换后的世界端点。已知 skin 矩阵，避免逐端点重算整套骨架。
std::array<ir::Vec3,12> endpoints(const Skin &skin,const HdNippleRig &rig,const std::vector<JointPose> &pose,const ir::Transform &world){
  const auto matrices=joint_transforms(skin,pose);std::array<ir::Vec3,12> points;
  for(size_t i=0;i<rig.size();++i){
    const int j=rig[i];const auto transform=world*matrices.at(j);
    for(int tip=0;tip<2;++tip){
      const auto p=tip?skin.joints[j].end_cm:skin.joints[j].center_cm;
      const auto offset=tip?pose[j].end_offset_cm:pose[j].center_offset_cm;
      points[2*i+tip]=transform.point({.01f*(p.x+offset.x),-.01f*(p.z+offset.z),.01f*(p.y+offset.y)});
    }
  }
  return points;
}
}
void validate_hd_nipples(const HdNippleSettings &s){
  if(s.frames<1||!std::isfinite(s.frequency_hz)||s.frequency_hz<=0||!std::isfinite(s.damping_ratio)||s.damping_ratio<0)
    throw std::runtime_error("附件解算需要正的帧数与回弹频率，以及非负阻尼比");
}
std::optional<HdNippleRig> hd_nipple_rig(const Skin &skin){
  HdNippleRig rig;
  for(int i=0;i<6;++i){
    const auto name=std::string(i<3?"Left Breast ":"Right Breast ")+std::to_string(i%3+1);
    const auto found=std::find_if(skin.joints.begin(),skin.joints.end(),[&](const auto &j){return named(j,name);});
    if(found==skin.joints.end()||found->parent<0)return {};
    rig[i]=int(found-skin.joints.begin());
    if(i%3?found->parent!=rig[i-1]:!named(skin.joints.at(found->parent),i<3?"lPectoral":"rPectoral"))return {};
  }
  return rig;
}
void HdNippleMotion::apply(const Skin &skin,const HdNippleRig &rig,std::vector<JointPose> &input) const{
  for(size_t i=0;i<angle.size();++i){
    const int j=rig[i/3],c=3+int(i%3);
    if(angle[i]==0||!editable_channel(skin,j,c))continue;
    const float base=joint_value(input.at(j),c);
    const auto &limit=skin.joints[j].channels[c];float value=float(base+angle[i]/radians);
    if(limit.clamped)value=std::clamp(value,std::min(base,limit.minimum),std::max(base,limit.maximum));
    set_joint_value(skin,input,j,c,value,false);
  }
}
HdNippleSprings::HdNippleSprings(const Skin &skin,const HdNippleRig &rig,const std::vector<JointPose> &input,
    const std::vector<JointPose> &rest,ir::Transform world,double gravity,const HdNippleSettings &settings){
  validate_hd_nipples(settings);validate_pose(skin,input);validate_pose(skin,rest);
  const double omega=2*std::numbers::pi*settings.frequency_hz;
  stiffness_=omega*omega;velocity_factor_=1/(1+2*settings.damping_ratio*omega*dt+stiffness_*dt*dt);
  if(!(stiffness_>0)||!std::isfinite(stiffness_)||!(velocity_factor_>0)||!std::isfinite(gravity)||gravity<0)
    throw std::runtime_error("附件解算参数超出数值范围");
  // 整体平移不产生重力矩，去掉它也能避免远离原点的角色丢失角度差分精度。
  world.value[3]=world.value[7]=world.value[11]=0;
  const auto points=endpoints(skin,rig,rest,world);
  for(size_t i=0;i<rig.size();++i)for(int axis=0;axis<3;++axis){
    const auto k=3*i+axis;const int j=rig[i],c=3+axis;
    if(!editable_channel(skin,j,c))continue;
    const auto &limit=skin.joints[j].channels[c];const auto base=joint_value(input[j],c);
    minimum_[k]=limit.clamped?std::min(0.,radians*(limit.minimum-base)):-std::numbers::pi/2;
    maximum_[k]=limit.clamped?std::max(0.,radians*(limit.maximum-base)):std::numbers::pi/2;
    auto probe=rest;const auto v=joint_value(rest[j],c);
    set_joint_value(skin,probe,j,c,v+.5f,false);const auto plus=endpoints(skin,rig,probe,world);
    set_joint_value(skin,probe,j,c,v-.5f,false);const auto minus=endpoints(skin,rig,probe,world);
    double torque=0,inertia=0;
    // 对当前关节下游的每段均匀质量沿长度积分，按资产的变换顺序和实际缩放求重力矩。
    for(size_t b=i;b<(i/3+1)*3;++b){
      const auto segment=difference(points[2*b+1],points[2*b]);const double length=std::sqrt(dot(segment,segment));
      const auto a=difference(plus[2*b],minus[2*b]),z=difference(plus[2*b+1],minus[2*b+1]);
      torque-=length*gravity*(a.z+z.z)/(2*radians);
      inertia+=length*((dot(a,a)+dot(a,z)+dot(z,z))/(3*radians*radians)+.04*length*length);
    }
    if(inertia>1e-14)acceleration_[k]=torque/inertia;
  }
}
bool HdNippleSprings::advance(HdNippleMotion &motion,int frames) const{
  for(int frame=0;frame<frames;++frame){
    bool settled=true;
    for(size_t i=0;i<acceleration_.size();++i){
      auto &q=motion.angle[i],&v=motion.velocity[i];
      for(int sub=0;sub<4;++sub){
        v=(v+dt*(acceleration_[i]-stiffness_*q))*velocity_factor_;
        const double next=q+dt*v;q=std::clamp(next,minimum_[i],maximum_[i]);
        if(q!=next)v=0;
      }
      const double equilibrium=std::clamp(acceleration_[i]/stiffness_,minimum_[i],maximum_[i]);
      if(std::abs(q-equilibrium)<1e-8&&std::abs(v)<1e-6){q=equilibrium;v=0;}
      else settled=false;
    }
    if(settled)return true;
  }
  return false;
}
}
