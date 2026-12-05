#pragma once
#include "editor/gizmo.h"
#include "runtime/ragdoll.h"
#include <algorithm>
#include <cmath>

namespace dfv::editor {
struct RagdollView {
  bool clay=false;
  uint64_t pin_generation=0;
  int pin_target=-1;
  bool operator==(const RagdollView &) const=default;
};

struct RagdollMarker {
  struct Node {int joint;runtime::RagdollLock mode;};
  ir::Vec2 center;
  std::vector<Node> nodes;
};

// 坐标和命中半径都使用 Win32 视口客户区的物理像素。
struct RagdollMarkerFrame {
  std::shared_ptr<const runtime::Skin> skin;
  uint64_t generation=0,revision=0,camera_epoch=0;
  int target=-1,width=0,height=0;
  float radius=0;
  std::vector<RagdollMarker> markers;

  const RagdollMarker *hit(int x,int y) const {
    if(x<0||y<0||x>=width||y>=height)return nullptr;
    for(const auto &m:markers){
      const float dx=x-m.center.x,dy=y-m.center.y;
      if(dx*dx+dy*dy<=radius*radius)return &m;
    }
    return nullptr;
  }
};

class RagdollMarkerProjection {
  struct Anchor {ir::Vec3 position;RagdollMarker::Node node;};
  std::vector<Anchor> anchors_;
  runtime::RagdollLayout layout_;
  ir::Transform world_;
  std::shared_ptr<const RagdollMarkerFrame> frame_;
public:
  std::shared_ptr<const RagdollMarkerFrame> project(std::shared_ptr<const runtime::Skin> skin,uint64_t generation,
      int target,uint64_t revision,const runtime::RagdollSettings &settings,const std::vector<runtime::JointPose> &pose,
      const ir::Transform &world,const CameraState &camera,int width,int height,float dpi){
    const bool new_skin=!frame_||frame_->skin!=skin||frame_->generation!=generation||frame_->target!=target;
    if(new_skin)layout_=runtime::ragdoll_layout(*skin);
    const bool new_pose=new_skin||frame_->revision!=revision||world!=world_;
    const float radius=11*dpi;
    if(!new_pose&&frame_->camera_epoch==camera.epoch&&frame_->width==width&&frame_->height==height&&frame_->radius==radius)return frame_;
    if(new_pose){
      anchors_.clear();world_=world;
      const auto transforms=runtime::joint_transforms(*skin,pose);
      for(size_t j=0;j<skin->joints.size();++j){
        if(runtime::ragdoll_node_key(*skin,layout_,int(j)).empty())continue;
        const auto end=skin->joints[j].end_cm,offset=pose[j].end_offset_cm;
        const auto p=transforms[j].point({.01f*(end.x+offset.x),-.01f*(end.z+offset.z),.01f*(end.y+offset.y)});
        anchors_.push_back({world.point(p),{int(j),runtime::ragdoll_node_mode(*skin,layout_,settings.locks,int(j))}});
      }
    }
    auto next=std::make_shared<RagdollMarkerFrame>();
    next->skin=std::move(skin);next->generation=generation;next->target=target;next->revision=revision;
    next->camera_epoch=camera.epoch;next->width=width;next->height=height;next->radius=radius;
    for(const auto &a:anchors_){
      ir::Vec2 p;if(!viewport_project(camera,width,height,a.position,p))continue;
      p={std::round(p.x),std::round(p.y)};
      if(!(p.x>=0&&p.x<width&&p.y>=0&&p.y<height))continue;
      auto &markers=next->markers;
      const auto nearby=std::find_if(markers.begin(),markers.end(),[&](const RagdollMarker &m){
        return std::abs(p.x-m.center.x)<2*radius&&std::abs(p.y-m.center.y)<2*radius;
      });
      if(nearby==markers.end())markers.push_back({p,{a.node}});else nearby->nodes.push_back(a.node);
    }
    frame_=next;return frame_;
  }
  void clear(){frame_.reset();}
};
}
