#include "runtime/ragdoll_ground.h"
static int ragdoll_joint(const Skin &skin,const std::string &name){
  for(size_t j=0;j<skin.joints.size();++j)if(skin.joints[j].name==name)return int(j);
  throw std::runtime_error("缺少测试关节 "+name);
}
static RagdollInputs test_ragdoll_inputs(){
  RagdollInputs in;auto s=std::make_shared<Skin>();in.skin=s;
  auto bone=[&](const std::string &name,int parent,float x,float y){
    int i=int(s->joints.size());Joint j;j.name=name;j.id=name+"-2";j.parent=parent;j.center_cm={x,y,0};j.end_cm={x+2,y-6,0};
    for(auto &c:j.channels){c.present=true;c.minimum=-150;c.maximum=150;c.clamped=true;}
    s->joints.push_back(j);s->initial.emplace_back();
    for(float u:{-.02f,.02f})for(float v:{-.025f,.025f})for(float w:{-.03f,.03f}){
      in.skin_source.push_back({x*.01f+u,v,y*.01f+w});s->weights.push_back({{uint32_t(i),1}});
    }
    return i;
  };
  bone("Figure",-1,0,0);auto hip=bone("hip",0,0,100),abdomen=bone("abdomenLower",hip,0,115),chest=bone("chestLower",abdomen,0,135);
  bone("head",chest,0,160);
  for(std::string side:{"l","r"}){
    const float sign=side=="l"?1.f:-1.f;auto b=[&](const char *n,int p,float x,float y){return bone(side+n,p,sign*x,y);};
    int upper=b("ShldrBend",chest,15,145);upper=b("ShldrTwist",upper,24,139);
    int fore=b("ForearmBend",upper,34,131);fore=b("ForearmTwist",fore,44,122);auto hand=b("Hand",fore,53,117);b("Thumb3",hand,57,111);
    int leg=b("ThighBend",hip,9,99);leg=b("ThighTwist",leg,11,75);auto shin=b("Shin",leg,13,50);b("Foot",shin,14,9);
  }
  in.input=s->initial;in.effective=in.input;return in;
}
static void exercise_ragdoll(RagdollInputs input){
  const auto &s=*input.skin;const int hip=ragdoll_joint(s,"hip"),hand=ragdoll_joint(s,"lHand"),elbow=ragdoll_joint(s,"rForearmBend");
  auto layout=ragdoll_layout(s);check(layout.unavailable.empty()&&layout.parts.size()==16,"G8 物理部位不完整");
  check(layout.owner[hand]==layout.owner[ragdoll_joint(s,"lThumb3")],"拇指缺少手部碰撞归属");
  TransformValues object;object.translation_cm={19,130,-22};object.rotation_degrees={10,-20,18};object.scale={1.05f,1.1f,1.05f};input.world=make_transform(object);
  input.input[elbow].rotation_degrees.y=22;input.effective[elbow].rotation_degrees.y=22;
  const auto marker=[&](const auto &pose,int j){return input.world.point(joint_point(s,pose,j,true));};
  const auto dist=[](ir::Vec3 a,ir::Vec3 b){return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);};
  PhysicsOptions env;env.ground=false;RagdollSettings config;RagdollSimulation free(input,config,env);
  auto first=free.step();auto fall=first;for(int n=1;n<12;++n)fall=free.step();
  const auto initial=marker(input.effective,hip);check(initial.z>marker(first.pose,hip).z+.0003f&&initial.z>marker(fall.pose,hip).z+.12f,"单帧或连续下落未在世界空间生效");
  RagdollSimulation replay(input,config,env);check(replay.step().pose==first.pose,"布娃娃重置首帧不一致");
  for(double kg:{1e6+.25,std::numeric_limits<double>::max()}){
    auto heavy=config;heavy.mass=kg;
    check(ragdoll_from_json(ragdoll_json(heavy)).mass==kg,"大质量布娃娃参数保存后丢失");
    RagdollSimulation sim(input,heavy,env);for(int i=0;i<12;++i)sim.advance();
    check(dist(marker(sim.pose().pose,hip),marker(fall.pose,hip))<.001,"大质量布娃娃的自由落体异常");
  }
  for(int n=1;n<12;++n)replay.advance();
  check(replay.pose().pose==fall.pose,"分批输出改变了同一帧的最终姿势");
  const int thumb=ragdoll_joint(s,"lThumb3");
  const auto thumb_key=ragdoll_node_key(s,layout,thumb);
  check(!thumb_key.empty()&&thumb_key!=ragdoll_node_key(s,layout,hand),"拇指与手掌的固定键冲突");
  config.locks[thumb_key]=RagdollLock::position;
  RagdollSimulation fingertip(input,config,env);for(int n=0;n<12;++n)fingertip.advance();
  const auto tip=fingertip.pose();
  check(dist(marker(tip.pose,thumb),marker(input.effective,thumb))<.001&&initial.z-marker(tip.pose,hip).z>.015,"固定指尖时位置漂移或全身冻结");
  config.locks.clear();config.follow_weight=true;config.play_frames=true;
  auto legacy=ragdoll_json(config);legacy.erase("play_frames");
  check(!ragdoll_from_json(legacy).play_frames,"旧场景应沿用批量解算");
  config.enabled=true;config.locks["rForearmBend"]=RagdollLock::local;
  for(auto mode:{RagdollLock::world,RagdollLock::position,RagdollLock::orientation}){
    config.locks["lHand"]=mode;
    check(ragdoll_from_json(ragdoll_json(config))==config,"布娃娃配置或固定部位保存失败");
    RagdollSimulation doll(input,config,env);auto f=doll.step();
    for(int i=1;i<12;++i)f=doll.step();
    check(f.pose[elbow].rotation_degrees==input.input[elbow].rotation_degrees,"局部固定未保持输入角度");
    const double error=dist(marker(f.pose,hand),marker(input.effective,hand));
    const double angle=orientation_error_degrees(joint_orientation(s,f.pose,hand),joint_orientation(s,input.effective,hand));
    std::cout<<"lock="<<int(mode)<<" end_mm="<<error*1000<<" angle_deg="<<angle<<" hip_drop_m="<<initial.z-marker(f.pose,hip).z<<'\n';
    if(mode!=RagdollLock::orientation)check(error<.001,"固定手部的位置发生漂移");
    if(mode!=RagdollLock::position)check(angle<.2,"固定手部的朝向发生漂移");
    check(initial.z-marker(f.pose,hip).z>.015,"固定手部使整个身体冻结");
  }
  config.locks={{"lHand",RagdollLock::world},{"rHand",RagdollLock::world}};
  RagdollSimulation hanging(input,config,env);int frame=0;
  for(int end:{24,360}){
    while(frame<end){hanging.advance();++frame;}
    const auto held=hanging.pose();
    for(int j:{hand,ragdoll_joint(s,"rHand")}){
      const double mm=dist(marker(held.pose,j),marker(input.effective,j))*1000;
      std::cout<<"two_hands_frame="<<end<<" error_mm="<<mm<<'\n';
      check(mm<2,"同时固定左右手时固定点发生漂移");
    }
  }
}
static void ragdoll_regression(){
  check(!ragdoll_layout(Skin{}).unavailable.empty(),"不完整骨架被标记可解算");
  auto input=test_ragdoll_inputs();exercise_ragdoll(input);
  auto blended=*input.skin;
  for(auto &weights:blended.weights)weights={{1,.42},{2,.58}};
  auto rotated=blended.initial;rotated[1].rotation_degrees={-43,28,72};rotated[2].rotation_degrees={24,-70,80};rotated[1].scale={1.2f,.8f,1.1f};
  TransformValues transform;transform.rotation_degrees={-31,24,15};transform.scale={1.4f,1,.8f};
  const auto world=make_transform(transform);
  for(auto method:{SkinMethod::linear,SkinMethod::dual_quaternion}){
    blended.method=method;RagdollGround gpu(blended,input.skin_source);
    if(const auto lowest=gpu.minimum(blended,rotated,world)){
      float expected=1e10f;for(auto p:deform(blended,rotated,input.skin_source))expected=std::min(expected,world.point(p).z);
      check(std::abs(*lowest-expected)<.00005f,"GPU 蒙皮接地偏差超过 0.05 mm");
    }
  }
  const auto &skin=*input.skin;const auto layout=ragdoll_layout(skin);const int hip=layout.parts.front().joint;
  RagdollSettings config;for(const auto &part:layout.parts)config.locks[part.bone_name]=RagdollLock::world;
  PhysicsOptions env;env.ground=false;RagdollSimulation pinned(input,config,env);
  auto held=pinned.step();for(int i=1;i<10;++i)held=pinned.step();
  for(const auto &part:layout.parts){
    check(distance(joint_point(skin,held.pose,part.joint,true),joint_point(skin,input.effective,part.joint,true))<.0005,"全身固定仍有部位下落");
  }
  config.locks.clear();const float height=.25f;TransformValues above;above.translation_cm.y=95;input.world=make_transform(above);
  auto supported=[&](bool virtual_ground){
    env.ground=virtual_ground;env.ground_height=height;
    if(!virtual_ground){RagdollCollider floor;floor.mesh.positions={{-4,-4,height},{4,-4,height},{4,4,height},{-4,4,height}};
      floor.mesh.triangles={{{0,1,2}},{{0,2,3}}};input.colliders.push_back(std::move(floor));}
    RagdollSimulation doll(input,config,env);auto frame=doll.step();for(int i=1;i<90;++i)frame=doll.step();
    float z=input.world.point(joint_point(skin,frame.pose,hip)).z;
    check(z>height-.05f&&z<1.6f,"布娃娃没有被地面或场景网格接住");
    return z;
  };
  const float ground_z=supported(true),mesh_z=supported(false);
  std::cout<<"ground_hip_m="<<ground_z<<" mesh_hip_m="<<mesh_z<<'\n';
  auto driven=test_ragdoll_inputs();const int elbow=ragdoll_joint(skin,"rForearmBend"),hand=ragdoll_joint(skin,"lHand");
  driven.resolve_pose=[hip,elbow,hand](const std::vector<JointPose> &raw){
    auto pose=raw;pose[elbow].rotation_degrees.y+=raw[hip].translation_cm.y*.7f;
    pose[hand].rotation_degrees.z+=raw[hip].translation_cm.y*.3f;return pose;
  };
  config.locks={{"rForearmBend",RagdollLock::local},{"lHand",RagdollLock::world}};
  RagdollSimulation nonlinear(driven,config,env);auto frame=nonlinear.step();for(int i=1;i<12;++i)frame=nonlinear.step();
  const auto actual=driven.resolve_pose(frame.pose);
  check(std::abs(actual[elbow].rotation_degrees.y)<.06&&std::abs(frame.pose[elbow].rotation_degrees.y)>1,"角色控制器覆盖了固定局部角度");
  check(distance(joint_point(skin,actual,hand,true),joint_point(skin,driven.effective,hand,true))<.001&&
    orientation_error_degrees(joint_orientation(skin,actual,hand),joint_orientation(skin,driven.effective,hand))<.2,"角色控制器覆盖了手部世界固定");
}
static void ragdoll_figure(const std::filesystem::path &file,const std::filesystem::path &root){
  auto d=daz::load(file,{{root},false});auto skins=daz::load_skeletons(d);
  RagdollInputs input;input.skin=std::make_shared<Skin>(skins.skins.at(0));input.input=input.effective=input.skin->initial;
  input.skin_source=d.scene.meshes.at(d.scene.instances.at(input.skin->instance).mesh).positions;exercise_ragdoll(input);
  TransformValues above;above.translation_cm.y=35;input.world=make_transform(above);
  PhysicsOptions env;RagdollSimulation doll(input,{},env);auto landed=doll.step();for(int i=1;i<120;++i)landed=doll.step();
  const auto mesh=deform(*input.skin,landed.pose,input.skin_source);float floor=std::numeric_limits<float>::max();
  for(auto p:mesh)floor=std::min(floor,input.world.point(p).z);
  const float hip_height=input.world.point(joint_point(*input.skin,landed.pose,ragdoll_joint(*input.skin,"hip"))).z;
  std::cout<<"ground_after_120_hip_m="<<hip_height<<" skin_min_z_m="<<floor<<'\n';
  check(hip_height>0&&hip_height<1.2f&&floor>-.001f&&floor<.08f,"G8 自由下落后显示蒙皮未被地面支撑");
}
