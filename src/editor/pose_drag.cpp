#include "editor/pose_drag.h"

namespace dfv::editor {
std::vector<uint32_t> build_pose_proxy(const runtime::Skin &skin,const ir::Mesh &mesh,const std::vector<ir::Vec3> &source,
  runtime::Skin &proxy_skin,ir::Mesh &proxy,std::vector<ir::Vec3> &proxy_source) {
  proxy={};proxy_skin=skin;proxy_skin.weights.clear();proxy_source.clear();
  std::vector<uint32_t> indices(source.size(),UINT32_MAX),controls;
  constexpr size_t triangle_budget=40000;const size_t stride=std::max(size_t(1),(mesh.triangles.size()+triangle_budget-1)/triangle_budget);
  for(size_t t=0;t<mesh.triangles.size();t+=stride) {auto triangle=mesh.triangles[t];
    for(auto &v:triangle.vertices) {
      auto &index=indices.at(v);
      if(index==UINT32_MAX){
        index=uint32_t(controls.size());controls.push_back(v);
        proxy_source.push_back(source[v]);proxy_skin.weights.push_back(skin.weights.at(v));
      }
      v=index;
    }
    proxy.triangles.push_back(triangle);
  }
  return controls;
}
void PoseDrag::begin(const runtime::Skin &skeleton,const ir::Mesh &mesh,const std::vector<ir::Vec3> &source,
  const std::vector<runtime::JointPose> &input,const std::vector<runtime::JointPose> &effective,
  ir::Transform world,int bone,runtime::PosePointer pointer,CameraState camera,int width,int height,
  std::vector<runtime::IkGoal> pins,const ir::Vec3 *surface) {
  active=false;moved=false;press=pointer;pointer_revision_=0;input_=input;effective_=solved_=effective;
  solver_=runtime::ik_limits(skeleton,input,effective);chain_=runtime::ik_chain(solver_,bone);if(chain_.empty()) return;
  pins_=std::move(pins);for(const auto &pin:pins_) {if(pin.joint==bone&&pin.fix_position) return;for(int j:runtime::ik_chain(solver_,pin.joint)) if(std::find(chain_.begin(),chain_.end(),j)==chain_.end()) chain_.push_back(j);}
  if(std::none_of(chain_.begin(),chain_.end(),[&](int j){for(int c=3;c<6;++c) if(runtime::editable_channel(solver_,j,c)) return true;return false;})) return;
  joint=bone;world_=world;inverse_=ir::inverse(world);camera_=camera;width_=width;height_=height;
  goal={bone,true,runtime::joint_point(solver_,effective,bone,true),1};start_=world.point(goal.position);
  const auto m=camera.matrix();
  auto project_depth=[&](ir::Vec3 p){return (p.x-m[3])*m[2]+(p.y-m[7])*m[6]+(p.z-m[11])*m[10];};
  // 极近景中能点到表面，骨端却可能在相机后方。此时只用命中点确定
  // 拖动平面和深度，仍将相对位移施加给原关节，防止按下时跳到表面。
  surface_anchor=surface&&project_depth(start_)<=0;
  if(surface_anchor)start_=*surface;
  const float depth=project_depth(start_);if(!(depth>0))return;
  marker_=start_;goal_start_=goal.position;
  for(int j:{3,7,11})inverse_.value[j]=0;
  pixel_scale_=2*std::tan(.4f)*depth/std::max(1,std::min(width,height));
  // 原有的局部 0.01 mm 阈值在万倍近景会吞掉几十个像素的输入。
  // 取横纵方向中更精细的一侧，限制到约四分之一像素。
  auto pixel=[&](int i){
    const auto axis=inverse_.point({m[i],m[i+4],m[i+8]});
    return pixel_scale_*float(std::hypot(axis.x,axis.y,axis.z));
  };
  tolerance_m_=std::clamp(.25f*std::min(pixel(0),pixel(1)),1.e-7f,1.e-5f);
  controls=build_pose_proxy(skeleton,mesh,source,proxy_skin_,proxy,source_);
  proxy.positions=runtime::deform(proxy_skin_,effective,source_);active=true;result={};
}
bool PoseDrag::update(runtime::PosePointer pointer) {
  if(!active||pointer.cancelled||pointer.serial!=press.serial||pointer.revision==pointer_revision_||(!pointer.moved&&!pointer.depth_steps&&!moved)) return false;
  const auto m=camera_.matrix();const float dx=(pointer.x-press.start_x)*pixel_scale_,dy=-(pointer.y-press.start_y)*pixel_scale_;
  ir::Vec3 point={start_.x+m[0]*dx+m[1]*dy,start_.y+m[4]*dx+m[5]*dy,start_.z+m[8]*dx+m[9]*dy};
  if(pointer.depth_steps) {
    // 固定按下时的相机和目标，累计每格约 2% 的距离变化，避免对求解结果反复缩放。
    // 沿当前屏幕射线拉近/推远，同时缩放横纵偏移，调节深度时屏幕位置不跳动。
    const double ratio=std::exp(-.02*pointer.depth_steps);if(!std::isfinite(ratio)||ratio<=0) return false;
    point={float(m[3]+(double(point.x)-m[3])*ratio),float(m[7]+(double(point.y)-m[7])*ratio),float(m[11]+(double(point.z)-m[11])*ratio)};
    if(!std::isfinite(point.x)||!std::isfinite(point.y)||!std::isfinite(point.z))return false;
  }
  marker_=point;
  const auto shift=inverse_.point({point.x-start_.x,point.y-start_.y,point.z-start_.z});
  goal.position={goal_start_.x+shift.x,goal_start_.y+shift.y,goal_start_.z+shift.z};
  pointer_revision_=pointer.revision;moved=true;
  auto goals=pins_;goals.insert(goals.begin(),goal);result=runtime::solve_ik(solver_,solved_,chain_,goals,24,tolerance_m_);
  proxy.positions=runtime::deform(proxy_skin_,solved_,source_);bones.clear();
  const auto matrices=runtime::joint_transforms(solver_,solved_);
  auto at=[&](int j,bool end) {const auto a=end?solver_.joints[j].end_cm:solver_.joints[j].center_cm,b=end?solved_[j].end_offset_cm:solved_[j].center_offset_cm;return world_.point(matrices[j].point({(a.x+b.x)*.01f,-(a.z+b.z)*.01f,(a.y+b.y)*.01f}));};
  for(int j:chain_) bones.push_back({at(j,false),at(j,true)});
  return true;
}
std::vector<runtime::JointPose> PoseDrag::commit(const runtime::Skin &skin,const std::function<std::vector<runtime::JointPose>(const std::vector<runtime::JointPose>&)> &resolve) {
  auto proposed=input();if(pins_.empty()) return proposed;
  auto goals=pins_;goals.insert(goals.begin(),goal);result=runtime::refine_ik_input(skin,proposed,chain_,goals,resolve);return proposed;
}
}
