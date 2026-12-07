#include "runtime/ragdoll.h"
#include "runtime/ragdoll_ground.h"
#include "runtime/morph.h"
#include "runtime/pose_edit.h"
#include "runtime/physics_world.h"
#include <Jolt/Physics/Ragdoll/Ragdoll.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <numeric>
#include <limits>
#include <optional>

namespace dfv::runtime {
namespace {
using namespace JPH;
using Pose=std::vector<JointPose>;
int find_joint(const Skin &skin,const std::string &name) {
  for(size_t i=0;i<skin.joints.size();++i){
    const auto &j=skin.joints[i];
    if(j.name==name||j.id==name||std::find(j.aliases.begin(),j.aliases.end(),name)!=j.aliases.end())return int(i);
  }
  return -1;
}
Vec3 jv(ir::Vec3 p){return {p.x,p.y,p.z};}
ir::Vec3 iv(Vec3 p){return {p.GetX(),p.GetY(),p.GetZ()};}
Vec3 direction(const ir::Transform &t,Vec3 v){return jv(t.point(iv(v)))-jv(t.point({}));}
Quat quaternion(const ir::Transform &t) {
  const auto &a=t.value;
  return Mat44(Vec4(a[0],a[4],a[8],0),Vec4(a[1],a[5],a[9],0),Vec4(a[2],a[6],a[10],0),Vec4(0,0,0,1)).GetQuaternion().Normalized();
}
ir::Transform rotation(Quat q) {
  auto x=q*Vec3::sAxisX(),y=q*Vec3::sAxisY(),z=q*Vec3::sAxisZ();
  return {{x.GetX(),y.GetX(),z.GetX(),0,x.GetY(),y.GetY(),z.GetY(),0,x.GetZ(),y.GetZ(),z.GetZ(),0}};
}
void check_cancel(const std::function<bool()> &cancel){if(cancel&&cancel())throw std::runtime_error("布娃娃准备已取消");}
// 按实际体型和蒙皮权重选取外壳支撑点，手指、脚趾和脸部也计入所属刚体。
RefConst<Shape> body_shape(const std::vector<Vec3> &points,float fallback) {
  if(points.size()>=4){
    Array<Vec3> samples;
    for(int x=-1;x<=1;++x)for(int y=-1;y<=1;++y)for(int z=-1;z<=1;++z){
      if(!x&&!y&&!z)continue;
      const Vec3 axis{float(x),float(y),float(z)};
      const auto extreme=std::max_element(points.begin(),points.end(),[&](Vec3 a,Vec3 b){return a.Dot(axis)<b.Dot(axis);});
      samples.push_back(*extreme);
    }
    auto shape=ConvexHullShapeSettings(samples,std::min(.002f,fallback*.1f)).Create();
    if(!shape.HasError())return shape.Get();
  }
  return new SphereShape(fallback);
}
}
RagdollLayout ragdoll_layout(const Skin &skin) {
  RagdollLayout result;
  result.owner.assign(skin.joints.size(),-1);
  auto add=[&](std::string label,const std::string &name,const std::string &twist,int parent,float mass,float swing,float roll,int hinge=-1){
    const int j=find_joint(skin,name),t=twist.empty()?-1:find_joint(skin,twist);
    if(j<0||(!twist.empty()&&t<0)){if(result.unavailable.empty())result.unavailable="缺少 G8 骨骼 "+(j<0?name:twist);}
    const int index=int(result.parts.size());
    result.parts.push_back({std::move(label),name,j,t,parent,hinge,mass,swing,roll});
    if(j>=0)result.owner[j]=index;
    if(t>=0)result.owner[t]=index;
    return index;
  };
  const int hip=add("骨盆","hip","",-1,12,0,0);
  const int abdomen=add("腹部","abdomenLower","",hip,8,20,18);
  const int chest=add("胸部","chestLower","",abdomen,14,22,20);
  add("头部","head","",chest,5,38,55);
  for(const std::string side:{"l","r"}){
    const std::string label=side=="l"?"左":"右";
    const int arm=add(label+"上臂",side+"ShldrBend",side+"ShldrTwist",chest,2.1f,72,55);
    const int forearm=add(label+"前臂",side+"ForearmBend",side+"ForearmTwist",arm,1.3f,0,0,1);
    add(label+"手",side+"Hand","",forearm,.55f,45,35);
    const int thigh=add(label+"大腿",side+"ThighBend",side+"ThighTwist",hip,7.5f,60,40);
    const int shin=add(label+"小腿",side+"Shin","",thigh,3.7f,0,0,0);
    add(label+"脚",side+"Foot","",shin,1,35,30);
  }
  if(skin.static_local_weights)result.unavailable="此角色的 TriAx 蒙皮不支持动态关节";
  for(size_t j=0;j<skin.joints.size();++j)if(result.owner[j]<0&&skin.joints[j].parent>=0)
    result.owner[j]=result.owner.at(size_t(skin.joints[j].parent));
  return result;
}

std::string ragdoll_node_key(const Skin &skin,const RagdollLayout &layout,int joint) {
  const int owner=layout.owner.at(joint);
  if(owner<0||!layout.unavailable.empty())return {};
  const auto &part=layout.parts[owner];
  if(part.twist<0&&joint==part.joint)return part.bone_name;
  const auto &bone=skin.joints[joint];
  return "joint/"+(bone.id.empty()?bone.name:bone.id);
}
RagdollLock ragdoll_node_mode(const Skin &skin,const RagdollLayout &layout,const RagdollLocks &locks,int joint){
  const auto key=ragdoll_node_key(skin,layout,joint);
  if(key.empty())return RagdollLock::free;
  if(auto it=locks.find(key);it!=locks.end())return it->second;
  const auto &part=layout.parts[layout.owner[joint]];
  if(part.twist==joint)if(auto it=locks.find(part.bone_name);it!=locks.end())return it->second;
  return RagdollLock::free;
}
void set_ragdoll_node_mode(const Skin &skin,const RagdollLayout &layout,RagdollLocks &locks,int joint,RagdollLock mode){
  const auto key=ragdoll_node_key(skin,layout,joint);if(key.empty())return;
  const auto &part=layout.parts[layout.owner[joint]];
  if(part.twist==joint)locks.erase(part.bone_name);
  if(mode==RagdollLock::free)locks.erase(key);else locks[key]=mode;
}

struct RagdollSimulation::Impl {
  RagdollInputs source;
  RagdollLayout layout;
  Skin limits;
  Pose solved;
  ir::Transform inverse_world,world_rotation,mirror;
  std::vector<RagdollLock> modes;
  std::vector<IkGoal> goals;
  std::vector<int> pin_chain;
  std::vector<int> shared_pin_chain;
  std::vector<int> local_joints;
  std::vector<Skin> orientation_rigs;
  std::optional<float> ground_height;
  std::unique_ptr<RagdollGround> ground_gpu;
  bool has_locks=false;
  PhysicsWorld world;
  Ref<JPH::Ragdoll> doll;
  std::vector<Ref<TwoBodyConstraint>> anchors;
  std::vector<HingeConstraint *> knees;
  int substeps=2;
  const Skin &skin() const{return *source.skin;}
  ir::Vec3 point(const Pose &pose,int joint,bool end=false) const{return joint_point(skin(),pose,joint,end);}
  Quat orientation(const Pose &pose,int joint) const{return quaternion(world_rotation*joint_orientation(skin(),pose,joint)*mirror);}
  Mat44 body_frame(const Pose &pose,const RagdollPart &part) const {
    return Mat44::sRotationTranslation(orientation(pose,part.twist>=0?part.twist:part.joint),jv(source.world.point(point(pose,part.joint))));
  }
  Impl(RagdollInputs input,const dfv::runtime::RagdollSettings &settings,const PhysicsOptions &env,const std::function<bool()> &cancel)
      :source(std::move(input)),layout(ragdoll_layout(skin())),limits(ik_limits(skin(),source.input,source.effective)),
       solved(source.effective),inverse_world(ir::inverse(source.world)),world_rotation(rotation_frame(source.world)),world(env),substeps(env.quality+2) {
    if(!layout.unavailable.empty())throw std::runtime_error(layout.unavailable);
    if(direction(world_rotation,Vec3::sAxisX()).Cross(direction(world_rotation,Vec3::sAxisY())).Dot(direction(world_rotation,Vec3::sAxisZ()))<0)mirror.value[0]=-1;
    for(const auto &collider:source.colliders){check_cancel(cancel);world.add_static_mesh(collider.mesh,collider.world,cancel);}
    source.colliders.clear();
    Pose neutral=solved;
    for(auto &p:neutral)p.rotation_degrees={};
    const auto vertices=deform(skin(),solved,source.skin_source);
    std::vector<Mat44> rest,initial;
    for(const auto &p:layout.parts){rest.push_back(body_frame(neutral,p));initial.push_back(body_frame(solved,p));}
    std::vector<std::vector<Vec3>> vertices_by_part(rest.size());
    for(size_t i=0;i<vertices.size();++i){
      if((i&2047)==0)check_cancel(cancel);
      const auto &weights=skin().weights[i];if(weights.empty())continue;
      const auto strongest=std::max_element(weights.begin(),weights.end(),[](const auto &a,const auto &b){return a.weight<b.weight;});
      const int owner=layout.owner.at(strongest->joint);
      if(owner>=0)vertices_by_part[owner].push_back(initial[owner].InversedRotationTranslation()*jv(source.world.point(vertices[i])));
    }
    const float height=(rest[3].GetTranslation()-rest[0].GetTranslation()).Length();
    auto config=Ref<JPH::RagdollSettings>(new JPH::RagdollSettings);
    config->mSkeleton=new Skeleton;
    const float total=std::accumulate(layout.parts.begin(),layout.parts.end(),0.f,[](float n,const auto &p){return n+p.mass_fraction;});
    // 此世界只有同一角色和静态碰撞体。刚体质量与膝部力矩使用同一质量单位，
    // 保留质量比、角加速度与接触响应，同时让 Jolt 的单精度惯量保持可逆。
    const double kg_per_unit=std::max(1.,settings.mass/reference_body_mass_kg);
    const auto part_mass=[&](const RagdollPart &p){return float((settings.mass/kg_per_unit)*p.mass_fraction/total);};
    for(size_t i=0;i<rest.size();++i){
      const auto &p=layout.parts[i];const auto &j=skin().joints[p.joint];
      const auto it=settings.locks.find(p.bone_name);
      const RagdollLock lock=it==settings.locks.end()?RagdollLock::free:it->second;
      modes.push_back(lock);
      config->mSkeleton->AddJoint(j.name.c_str(),p.parent);
      auto &body=config->mParts.emplace_back();
      body.SetShape(body_shape(vertices_by_part[i],std::clamp(height*.055f,.002f,.15f)));
      body.mPosition=RVec3(rest[i].GetTranslation());body.mRotation=rest[i].GetQuaternion();
      body.mMotionType=lock==RagdollLock::world?EMotionType::Kinematic:EMotionType::Dynamic;body.mObjectLayer=1;
      body.mFriction=float(settings.friction);body.mAngularDamping=float(settings.damping);body.mLinearDamping=float(settings.damping);
      body.mOverrideMassProperties=EOverrideMassProperties::CalculateInertia;body.mMassPropertiesOverride.mMass=part_mass(p);
      if(p.parent<0)continue;
      TransformValues axes;const auto offset=neutral[p.joint].orientation_offset_degrees;
      axes.rotation_degrees={j.orientation_degrees.x+offset.x,j.orientation_degrees.y+offset.y,j.orientation_degrees.z+offset.z};
      const auto frame=world_rotation*joint_orientation(skin(),neutral,p.joint)*make_transform(axes);
      if(p.hinge_axis>=0){
        auto *h=new HingeConstraintSettings;
        const auto axis=direction(frame,p.hinge_axis==0?Vec3::sAxisX():Vec3::sAxisZ()).Normalized()*mirror.value[0];
        h->mHingeAxis1=h->mHingeAxis2=axis;h->mNormalAxis1=h->mNormalAxis2=axis.GetNormalizedPerpendicular();
        h->mPoint1=h->mPoint2=body.mPosition;const auto &limit=j.channels[3+p.hinge_axis];
        h->mLimitsMin=DegreesToRadians(std::clamp(limit.minimum,-180.f,0.f));h->mLimitsMax=DegreesToRadians(std::clamp(limit.maximum,0.f,180.f));
        body.mToParent=h;
      }else if(p.bone_name.ends_with("ThighBend")||p.bone_name.ends_with("Foot")){
        // 以 DAZ Y 为扭转轴，Z 为内外展轴，X 为屈伸轴。左右髋的内收限位互为镜像。
        auto *c=new SixDOFConstraintSettings;
        c->mPosition1=c->mPosition2=body.mPosition;c->mSwingType=ESwingType::Pyramid;
        c->mAxisX1=c->mAxisX2=direction(frame,Vec3::sAxisZ()).Normalized()*mirror.value[0];
        c->mAxisY1=c->mAxisY2=direction(frame,-Vec3::sAxisY()).Normalized()*mirror.value[0];
        for(auto a:{SixDOFConstraintSettings::TranslationX,SixDOFConstraintSettings::TranslationY,SixDOFConstraintSettings::TranslationZ})c->MakeFixedAxis(a);
        auto limit=[&](auto axis,const JointChannel &channel,float fallback){
          if(channel.locked)c->MakeFixedAxis(axis);
          else c->SetLimitedAxis(axis,DegreesToRadians(channel.clamped?std::clamp(channel.minimum,-179.f,0.f):-fallback),
            DegreesToRadians(channel.clamped?std::clamp(channel.maximum,0.f,179.f):fallback));
        };
        limit(SixDOFConstraintSettings::RotationX,p.twist>=0?skin().joints[p.twist].channels[4]:j.channels[4],p.twist_degrees);
        limit(SixDOFConstraintSettings::RotationY,j.channels[5],p.swing_degrees);
        limit(SixDOFConstraintSettings::RotationZ,j.channels[3],p.swing_degrees);
        body.mToParent=c;
      }else{
        auto *c=new SwingTwistConstraintSettings;
        const auto axis=(jv(source.world.point(point(neutral,p.twist>=0?p.twist:p.joint,true)))-rest[i].GetTranslation()).NormalizedOr(Vec3::sAxisZ());
        c->mPosition1=c->mPosition2=body.mPosition;c->mTwistAxis1=c->mTwistAxis2=axis;c->mPlaneAxis1=c->mPlaneAxis2=axis.GetNormalizedPerpendicular();
        c->mNormalHalfConeAngle=c->mPlaneHalfConeAngle=DegreesToRadians(p.swing_degrees);c->mTwistMinAngle=-DegreesToRadians(p.twist_degrees);c->mTwistMaxAngle=DegreesToRadians(p.twist_degrees);
        body.mToParent=c;
      }
    }
    config->Stabilize();config->CalculateConstraintPriorities();config->DisableParentChildCollisions(rest.data());config->CalculateBodyIndexToConstraintIndex();
    auto leg=[](const std::string &n){return n.ends_with("ThighBend")||n.ends_with("Shin")||n.ends_with("Foot");};
    auto filter=Ref<GroupFilterTable>(new GroupFilterTable(*static_cast<const GroupFilterTable *>(config->mParts.front().mCollisionGroup.GetGroupFilter())));
    for(size_t a=0;a<layout.parts.size();++a)for(size_t b=0;b<a;++b){
      const auto &x=layout.parts[a].bone_name,&y=layout.parts[b].bone_name;
      if(leg(x)&&leg(y)&&x.front()!=y.front())filter->EnableCollision(uint32_t(a),uint32_t(b));
    }
    for(auto &body:config->mParts)body.mCollisionGroup.SetGroupFilter(filter);
    doll=config->CreateRagdoll(1,0,&world.system);
    if(!doll)throw std::runtime_error("无法创建布娃娃刚体");
    doll->SetPose(RVec3::sZero(),initial.data());
    anchors.reserve(modes.size());
    for(size_t i=0;i<modes.size();++i)bind_lock(i,*config);
    for(size_t i=0;i<modes.size();++i){
      const auto &part=layout.parts[i];
      if(part.hinge_axis!=0||modes[i]==RagdollLock::local)continue;
      auto *knee=static_cast<HingeConstraint *>(doll->GetConstraint(config->GetConstraintIndexForBodyIndex(int(i))));
      const float length=(rest[i].GetTranslation()-rest[part.parent].GetTranslation()).Length();
      const float segment_weight=part_mass(part)*9.81f;
      knee->GetMotorSettings()=MotorSettings(.95f,.75f);
      knee->GetMotorSettings().SetTorqueLimit(.65f*segment_weight*length);
      knees.push_back(knee);
    }
    for(size_t j=0;j<skin().joints.size();++j){
      const auto key=ragdoll_node_key(skin(),layout,int(j));
      if(!key.starts_with("joint/"))continue;
      const auto it=settings.locks.find(key);if(it==settings.locks.end())continue;
      if(it->second==RagdollLock::local)local_joints.push_back(int(j));
      else bind_node(layout.owner[j],int(j),it->second,false);
    }
    for(int j:local_joints)for(int c=3;c<6;++c)limits.joints[j].channels[c].locked=true;
    std::erase_if(pin_chain,[&](int j){return std::find(local_joints.begin(),local_joints.end(),j)!=local_joints.end();});
    if(goals.size()>1){
      shared_pin_chain=pin_chain;
      for(const auto &goal:goals)for(int j=goal.joint;j>=0&&layout.owner[j]>=0;j=skin().joints[j].parent)
        if(std::find(shared_pin_chain.begin(),shared_pin_chain.end(),j)==shared_pin_chain.end()&&
           std::find(local_joints.begin(),local_joints.end(),j)==local_joints.end())shared_pin_chain.push_back(j);
    }
    build_orientation_rigs();
    has_locks=!goals.empty()||!local_joints.empty();
    if(env.ground&&std::none_of(goals.begin(),goals.end(),[](const auto &goal){return goal.fix_position;}))ground_height=env.ground_height;
    else source.skin_source.clear();
    if(ground_height&&source.allow_gpu_ground&&source.skin_source.size()>=2048)
      ground_gpu=std::make_unique<RagdollGround>(skin(),source.skin_source);
    check_cancel(cancel);
    doll->AddToPhysicsSystem(EActivation::Activate);
    for(const auto &anchor:anchors)world.system.AddConstraint(anchor);
  }
  void bind_lock(size_t i,const JPH::RagdollSettings &config) {
    const auto &p=layout.parts[i];auto mode=modes[i];if(mode==RagdollLock::free)return;
    if(mode==RagdollLock::local){
      local_joints.push_back(p.joint);if(p.twist>=0)local_joints.push_back(p.twist);
    }
    if(mode==RagdollLock::local&&p.parent>=0){
      auto *old=doll->GetConstraint(config.GetConstraintIndexForBodyIndex(int(i)));
      FixedConstraintSettings fixed;
      fixed.mPoint1=fixed.mPoint2=RVec3(jv(source.world.point(point(solved,p.joint))));
      anchors.emplace_back(fixed.Create(*old->GetBody1(),*old->GetBody2()));old->SetEnabled(false);
      return;
    }
    if(mode==RagdollLock::local)mode=RagdollLock::orientation;
    // 代理原点是近端关节；编辑器的固定点在关节末端，包括缩放和 Morph 偏移。
    bind_node(int(i),p.twist>=0?p.twist:p.joint,mode,mode==RagdollLock::world);
  }
  void bind_node(int i,int last,RagdollLock mode,bool kinematic){
    const auto &p=layout.parts[i];
    IkGoal g;g.joint=last;g.position=point(solved,last,true);g.orientation=joint_orientation(skin(),solved,last);
    g.fix_position=mode!=RagdollLock::orientation;g.fix_orientation=mode!=RagdollLock::position;goals.push_back(g);
    for(auto j:ik_chain(skin(),last))if(std::find(pin_chain.begin(),pin_chain.end(),j)==pin_chain.end())pin_chain.push_back(j);
    if(skin().joints[p.joint].name.ends_with("Hand")){
      int collar=find_joint(skin(),skin().joints[p.joint].name.substr(0,1)+"Collar");if(collar>=0)pin_chain.push_back(collar);
    }
    if(p.parent<0)pin_chain.push_back(p.joint);
    if(kinematic||modes[i]==RagdollLock::world)return;
    auto &bi=world.system.GetBodyInterface();const auto id=doll->GetBodyID(int(i));const auto anchor=RVec3(jv(source.world.point(g.position)));
    if(mode==RagdollLock::position){
      PointConstraintSettings c;c.mPoint1=c.mPoint2=anchor;
      anchors.emplace_back(bi.CreateConstraint(&c,BodyID(),id));
    }else if(mode==RagdollLock::world){
      FixedConstraintSettings c;c.mPoint1=c.mPoint2=anchor;
      anchors.emplace_back(bi.CreateConstraint(&c,BodyID(),id));
    }else{
      SixDOFConstraintSettings c;c.mPosition1=c.mPosition2=anchor;
      for(auto a:{SixDOFConstraintSettings::RotationX,SixDOFConstraintSettings::RotationY,SixDOFConstraintSettings::RotationZ})c.MakeFixedAxis(a);
      anchors.emplace_back(bi.CreateConstraint(&c,BodyID(),id));
    }
  }
  void build_orientation_rigs(){
    for(const auto &part:layout.parts){
      auto &rig=orientation_rigs.emplace_back();
      if(part.twist>=0&&skin().joints[part.twist].parent!=part.joint)continue;
      for(int j:{part.joint,part.twist})if(j>=0){
        auto bone=limits.joints[j];bone.parent=int(rig.joints.size())-1;
        rig.joints.push_back(std::move(bone));
      }
    }
  }
  void fit_orientation(size_t i,IkGoal goal){
    const auto &part=layout.parts[i];const auto &rig=orientation_rigs[i];
    int chain[]={part.joint,part.twist};
    if(rig.joints.empty()){
      solve_ik(limits,solved,std::span(chain,part.twist>=0?2:1),std::span(&goal,1),24);return;
    }
    const int parent=skin().joints[part.joint].parent;
    if(parent>=0)goal.orientation=ir::inverse(joint_orientation(skin(),solved,parent))*goal.orientation;
    Pose local{solved[part.joint]};if(part.twist>=0)local.push_back(solved[part.twist]);
    goal.joint=int(local.size()-1);const int indices[]={0,1};
    solve_ik(rig,local,std::span(indices,local.size()),std::span(&goal,1),24);
    for(size_t j=0;j<local.size();++j)solved[chain[j]].rotation_degrees=local[j].rotation_degrees;
  }
  ~Impl(){
    for(const auto &anchor:anchors)world.system.RemoveConstraint(anchor);
    doll->RemoveFromPhysicsSystem();
  }
  void shift_hip(Pose &pose,Vec3 local_delta) const {
    const int hip=layout.parts.front().joint,parent=skin().joints[hip].parent;
    if(parent>=0)local_delta=direction(ir::inverse(joint_transforms(skin(),pose)[parent]),local_delta);
    auto &translation=pose[hip].translation_cm;
    translation.x+=100*local_delta.GetX();translation.y+=100*local_delta.GetZ();translation.z-=100*local_delta.GetY();
  }
  void align_pins(Pose &pose,const Skin &joint_limits,bool shared=false) const {
    if(goals.empty())return;
    solve_ik(joint_limits,pose,shared?shared_pin_chain:pin_chain,goals,32);
    if(modes.front()==RagdollLock::world||modes.front()==RagdollLock::position)return;
    Vec3 correction=Vec3::sZero();int count=0;
    for(const auto &g:goals)if(g.fix_position){correction+=jv(g.position)-jv(point(pose,g.joint,true));++count;}
    if(count)shift_hip(pose,correction/float(count));
  }
  void measure_pins(const Pose &pose,RagdollFrame &frame) const {
    frame.pin_error_m=frame.pin_error_degrees=0;
    for(const auto &g:goals){
      if(g.fix_position)frame.pin_error_m=std::max(frame.pin_error_m,double(direction(source.world,jv(g.position)-jv(point(pose,g.joint,true))).Length()));
      if(g.fix_orientation)frame.pin_error_degrees=std::max(frame.pin_error_degrees,orientation_error_degrees(g.orientation,joint_orientation(skin(),pose,g.joint)));
    }
  }
  Pose to_input(const Pose &input,const Pose &before,const Pose &after) const {
    auto result=ik_input(input,before,after);
    const int hip=layout.parts.front().joint;
    auto &t=result[hip].translation_cm;const auto &a=after[hip].translation_cm,&b=before[hip].translation_cm;
    t={t.x+a.x-b.x,t.y+a.y-b.y,t.z+a.z-b.z};
    return result;
  }
  void correct_ground(RagdollFrame &frame) const {
    if(!ground_height)return;
    // 凸包和弯曲的显示蒙皮在接地时会有间隙。用实际蒙皮最低点修正允许平移的骨盆。
    const auto actual=source.resolve_pose?source.resolve_pose(frame.pose):solved;
    const auto minimum=ground_gpu?ground_gpu->minimum(skin(),actual,source.world):std::nullopt;
    frame.ground_checked=true;frame.gpu_ground=minimum.has_value();
    float lowest=minimum.value_or(*ground_height);
    if(!minimum)for(const auto &vertex:deform(skin(),actual,source.skin_source))lowest=std::min(lowest,source.world.point(vertex).z);
    const float lift=*ground_height-lowest;
    if(lift<.00005f)return;
    auto raised=actual;
    shift_hip(raised,direction(inverse_world,Vec3(0,0,lift)));
    frame.pose=to_input(frame.pose,actual,raised);
  }
  void refine_driven_pose(RagdollFrame &result) const {
    if(!source.resolve_pose||!has_locks)return;
    RagdollFrame candidate=result;
    double best=std::numeric_limits<double>::infinity();
    for(int attempt=0;attempt<4;++attempt){
      const auto actual=source.resolve_pose(candidate.pose);
      measure_pins(actual,candidate);
      Pose corrected=actual;
      for(int j:local_joints){
          for(int channel=3;channel<6;++channel){
            const auto held=joint_value(source.effective[j],channel);
            const auto error=std::abs(joint_value(actual[j],channel)-held);
            candidate.pin_error_degrees=std::max(candidate.pin_error_degrees,double(error));
            if(error>0&&editable_channel(skin(),j,channel))set_joint_value(skin(),corrected,j,channel,held,false);
          }
      }
      const double score=candidate.pin_error_m*1000+candidate.pin_error_degrees;
      if(score>=best)break;
      best=score;result=candidate;
      if((candidate.pin_error_m<.0002&&candidate.pin_error_degrees<.05)||attempt==3)break;
      if(!goals.empty())align_pins(corrected,ik_limits(skin(),candidate.pose,actual),!shared_pin_chain.empty());
      auto next=to_input(candidate.pose,actual,corrected);
      if(next==candidate.pose)break;
      candidate.pose=std::move(next);
    }
  }
  void advance() {
    // 深屈膝时产生有限的被动回弹，卸载后允许小腿舒展。中段角度仍可自由摆动。
    for(auto *knee:knees){
      const float angle=knee->GetCurrentAngle(),start=std::min(DegreesToRadians(65.f),.65f*knee->GetLimitsMax());
      if(angle>start){knee->SetTargetAngle(start);knee->SetMotorState(EMotorState::Position);}
      else knee->SetMotorState(EMotorState::Off);
    }
    if(world.system.Update(1.f/60,substeps,&world.temp,&world.jobs)!=EPhysicsUpdateError::None)throw std::runtime_error("布娃娃物理碰撞预算不足");
  }
  RagdollFrame sample() {
    solved=source.effective;
    const auto &parts=layout.parts;std::vector<Mat44> frames(parts.size());RVec3 root;
    doll->GetPose(root,frames.data());const int hip=parts.front().joint;
    shift_hip(solved,jv(inverse_world.point(iv(Vec3(root))))-jv(point(solved,hip)));
    const auto inverse_rotation=ir::inverse(world_rotation);
    for(size_t i=0;i<parts.size();++i){
      const auto &p=parts[i];if(modes[i]==RagdollLock::local)continue;
      IkGoal goal;goal.joint=p.twist>=0?p.twist:p.joint;goal.fix_position=false;goal.fix_orientation=true;
      goal.orientation=inverse_rotation*rotation(frames[i].GetQuaternion())*mirror;
      fit_orientation(i,goal);
    }
    RagdollFrame result;
    for(int attempt=0;attempt<5&&!goals.empty();++attempt){
      align_pins(solved,limits,attempt>0&&!shared_pin_chain.empty());measure_pins(solved,result);
      if(result.pin_error_m<.0002&&result.pin_error_degrees<.05)break;
    }
    result.pose=to_input(source.input,source.effective,solved);
    correct_ground(result);
    refine_driven_pose(result);
    validate_pose(skin(),result.pose);
    return result;
  }
};
RagdollSimulation::RagdollSimulation(RagdollInputs input,const dfv::runtime::RagdollSettings &settings,const PhysicsOptions &env,const std::function<bool()> &cancel) {
  validate_ragdoll(settings);validate_physics(env);
  if(!input.skin)throw std::runtime_error("布娃娃缺少角色骨架");
  validate_pose(*input.skin,input.input);validate_pose(*input.skin,input.effective);
  initialize_physics();impl_=std::make_unique<Impl>(std::move(input),settings,env,cancel);
}
RagdollSimulation::~RagdollSimulation()=default;
void RagdollSimulation::advance(){impl_->advance();}
RagdollFrame RagdollSimulation::pose(){return impl_->sample();}
RagdollFrame RagdollSimulation::step(){advance();return pose();}
}
