#include "extremity_fixture.h"
#include "runtime/extremity_shapes.h"
#include "editor/scene_extension.h"
#include "editor/object_extension.h"
#include "runtime/subdivision.h"
#include <iostream>
#include <fstream>
#include <tuple>

using namespace dfv;namespace fs=std::filesystem;using J=nlohmann::json;
static void check(bool ok,const char *message){if(!ok)throw std::runtime_error(message);}
static size_t index(const runtime::Target &t,const std::string &id){for(size_t i=0;i<t.morphs.size();++i)if(t.morphs[i].id=="dfv://extremity/v1/"+id)return i;throw std::runtime_error("缺少参数："+id);}
static constexpr size_t shape_count=158;

static void check_toe_profiles(const runtime::Skin &skin,const std::vector<ir::Vec3> &rest,
                               const std::vector<ir::Vec3> &narrow_roots,const std::vector<ir::Vec3> &pointed_tips){
  std::set<std::string> roots,tips;
  for(size_t v=0;v<rest.size();++v){
    const auto &bone=skin.joints[skin.weights[v][0].joint];
    if(bone.name.find("Toe")==std::string::npos){
      check(narrow_roots[v]==rest[v]&&pointed_tips[v]==rest[v],"趾形影响到前掌或其他部位");
      continue;
    }
    // 样本的每根脚趾沿 -Y，由两段等长的圆柱组成。
    const auto &root=bone.name.ends_with("_2")?skin.joints[bone.parent]:bone;
    const float t=(-rest[v].y*100-root.center_cm.z)/(2*(root.end_cm.z-root.center_cm.z));
    auto radius=[&](ir::Vec3 p){return std::hypot(p.x-root.center_cm.x*.01f,p.z-root.center_cm.y*.01f);};
    check(narrow_roots[v].y==rest[v].y&&pointed_tips[v].y==rest[v].y,"截面形变改变了趾长");
    if(t<.60f)check(pointed_tips[v]==rest[v],"趾尖收尖改变了趾根");
    if(t>.69f)check(narrow_roots[v]==rest[v],"趾根收细改变了趾腹前缘");
    if(std::abs(t-.25f)<.01f){
      check(radius(narrow_roots[v])<radius(rest[v])*.6f,"趾根截面未收细");
      roots.insert(root.name);
    }
    if(t>.98f){
      check(radius(pointed_tips[v])<radius(rest[v])*.4f,"趾尖截面未收尖");
      tips.insert(root.name);
    }
  }
  check(roots.size()==10&&tips==roots,"局部轮廓没有覆盖左右五趾");
}
static void foot_follower_test(){
  auto d=extremity_fixture();auto scene=d.loaded.scene;const auto &skin=d.skeletons.skins[0];
  ir::Mesh patches;
  auto attach=[&](std::array<uint32_t,3> vertices){
    scene.meshes[0].triangles.push_back({vertices});
    const auto start=uint32_t(patches.positions.size());
    for(auto v:vertices)patches.positions.push_back(scene.meshes[0].positions[v]);
    patches.triangles.push_back({{start,start+1,start+2}});
  };
  // 三个独立贴片，分别贴在拇趾 25%、75% 处和同侧前掌内缘。
  for(const std::string joint:{"lBigToe","lBigToe_2"}){
    const auto first=std::find_if(skin.weights.begin(),skin.weights.end(),[&](const auto &w){return skin.joints[w[0].joint].name==joint;});
    check(first!=skin.weights.end(),"样本缺少拇趾");
    const auto ring=uint32_t(first-skin.weights.begin())+2*12;
    attach({ring,ring+4,ring+8});
  }
  const auto &body=scene.meshes[0].positions;
  auto foot=std::find_if(body.begin(),body.end(),[](ir::Vec3 p){return std::abs(p.x-.064f)<1e-6f&&std::abs(p.y+.09f)<1e-6f;});
  check(foot!=body.end(),"缺少前掌贴片样本");
  const auto start=uint32_t(foot-body.begin());attach({start,start+1,start+2});
  ir::Instance inst;inst.mesh=1;inst.id="sock/mesh";scene.meshes.push_back(patches);scene.instances.push_back(inst);
  runtime::Target sock;sock.id=inst.id;sock.instance=1;sock.conform_target="#figure";
  auto s=editor::initial_snapshot(d);s.values.emplace_back();
  d.catalog.targets.push_back(sock);d.formulas.graphs.emplace_back();
  auto &values=s.values[0];const auto &target=d.catalog.targets[0];
  runtime::DeformationRuntime r(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);r.defer_collision();
  values.morphs[index(target,"toe_root_width")]=-1;values.morphs[index(target,"toe_root_span")]=26;
  values.morphs[index(target,"toe_root_position")]=25;
  for(float center:{25.f,75.f,25.f}){
    values.morphs[index(target,"left_toe_1_root_position")]=center-25;r.evaluate(s.values,s.poses);
    for(size_t i=0;i<patches.positions.size();++i){
      const auto p=scene.meshes[1].positions[i],q=patches.positions[i];
      const bool moved=std::hypot(p.x-q.x,p.y-q.y,p.z-q.z)>1e-5f;
      check(moved==(i<6&&((i<3)==(center==25))),"移动趾根收细位置后附件仍沿用旧截面");
    }
  }
  values.morphs[index(target,"toe_root_width")]=0;values.morphs[index(target,"medial_ball_fullness")]=1;
  for(float shift:{0.f,25.f,0.f}){
    values.morphs[index(target,"left_medial_ball_position")]=shift;r.evaluate(s.values,s.poses);
    for(size_t i=0;i<patches.positions.size();++i){
      const bool moved=std::abs(scene.meshes[1].positions[i].x-patches.positions[i].x)>1e-4f;
      check(moved==(i>=6&&shift==0),"移动前掌饱满位置后附件仍沿用旧轮廓");
    }
  }
  values.morphs[index(target,"left_medial_ball_position")]=15;
  for(float span_delta:{0.f,-34.f,0.f}){
    values.morphs[index(target,"left_medial_ball_span")]=span_delta;r.evaluate(s.values,s.poses);
    const bool moved=std::abs(scene.meshes[1].positions[6].x-patches.positions[6].x)>1e-4f;
    check(moved==(span_delta==0),"前掌范围改变后贴片没跟随新的覆盖区");
  }
}
static void individual_toes_test(){
  auto d=extremity_fixture();auto s=editor::initial_snapshot(d);auto scene=d.loaded.scene;
  const auto &target=d.catalog.targets[0];const auto &skin=d.skeletons.skins[0];
  runtime::DeformationRuntime r(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  auto set=[&](const std::string &id,float value){s.values[0].morphs[index(target,id)]=value;};
  auto evaluate=[&]{r.evaluate(s.values,s.poses);return scene.meshes[0].positions;};
  const auto rest=evaluate();
  const std::array<std::string,5> names={"BigToe","SmallToe1","SmallToe2","SmallToe3","SmallToe4"};
  for(int digit=0;digit<5;++digit)for(const std::string side:{"","left_","right_"}){
    const auto prefix=side+"toe_"+std::to_string(digit+1)+"_";
    auto matches=[&](const std::string &bone){return bone.substr(1).starts_with(names[digit])&&(side.empty()||bone.front()==side.front());};
    for(const std::string kind:{"width","tip_taper","length","root_width","shift"}){
      set(prefix+kind,.8f);const auto single=evaluate();
      for(size_t j=0;j<skin.joints.size();++j)if(!matches(skin.joints[j].name))
        check(r.effective_poses()[0][j]==s.poses[0][j],"单趾调整越过了目标趾骨");
      set(prefix+kind,0);
      if(kind!="shift")set("toe_"+kind,.8f);
      const auto all=evaluate();
      for(size_t v=0;v<rest.size();++v){
        const bool selected=matches(skin.joints[skin.weights[v][0].joint].name);
        if(!selected)check(single[v]==rest[v],"单趾调整影响了其他脚趾或对侧");
        else if(kind!="shift")check(single[v]==all[v],"指定脚趾遗漏了整体形变的一部分");
      }
      check(single!=rest,"指定脚趾没有位移");
      if(kind!="shift")set("toe_"+kind,0);
    }
  }
  set("toe_root_width",-1);set("toe_root_position",25);set("toe_root_span",26);const auto near=evaluate();
  set("toe_root_position",75);const auto far=evaluate();set("toe_root_position",25);
  set("toe_2_root_position",20);set("left_toe_2_root_position",30);set("right_toe_2_root_position",-20);
  const auto shifted=evaluate();
  for(size_t v=0;v<rest.size();++v){
    const auto &bone=skin.joints[skin.weights[v][0].joint].name;
    check(shifted[v]==(bone.starts_with("lSmallToe1")?far[v]:near[v]),"整体强度没有使用每根脚趾各自的位置");
  }
  set("toe_2_root_span",-26);set("right_toe_2_root_span",26);const auto disabled=evaluate();
  for(size_t v=0;v<rest.size();++v){
    const auto &bone=skin.joints[skin.weights[v][0].joint].name;
    check(disabled[v]==(bone.starts_with("lSmallToe1")?rest[v]:near[v]),"覆盖区增减没有按侧叠加");
  }
  set("toe_2_root_span",0);set("right_toe_2_root_span",0);
  set("toe_2_root_width",.5f);set("left_toe_2_root_width",.5f);const auto canceled=evaluate();
  for(size_t v=0;v<rest.size();++v)if(skin.joints[skin.weights[v][0].joint].name.starts_with("lSmallToe1"))
    check(std::hypot(canceled[v].x-rest[v].x,canceled[v].y-rest[v].y,canceled[v].z-rest[v].z)<1e-7,"单侧强度不能抵消整体强度");
}
static void medial_contour_test(){
  auto d=extremity_fixture();auto s=editor::initial_snapshot(d);auto scene=d.loaded.scene;
  const auto &target=d.catalog.targets[0];const auto &skin=d.skeletons.skins[0];
  runtime::DeformationRuntime r(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  r.evaluate(s.values,s.poses);const auto rest=scene.meshes[0].positions;
  std::array<float,2> peak_y{};size_t part=0;
  for(const std::string id:{"left_medial_waist_fullness","left_medial_ball_fullness"}){
    const auto m=index(target,id);s.values[0].morphs[m]=1;r.evaluate(s.values,s.poses);
    float peak=0;
    for(size_t v=0;v<rest.size();++v){
      const auto p=rest[v],q=scene.meshes[0].positions[v];
      if(skin.joints[skin.weights[v][0].joint].name!="lFoot"||p.x>=.10f||p.y>=.04f||p.y<=-.12f)
        check(q==p,"足内侧饱满度移动了趾列、外侧、对侧或脚跟");
      check(q.y==p.y&&q.z==p.z&&q.x<=p.x,"足内侧填充没有沿内缘向外，或改变了足底高度");
      if(p.x-q.x>peak){peak=p.x-q.x;peak_y[part]=p.y;}
    }
    check(peak>.012f&&r.effective_poses()[0]==s.poses[0],"足内侧轮廓位移不足或移动了骨架");
    s.values[0].morphs[m]=0;++part;
  }
  check(peak_y[0]-peak_y[1]>.025f,"前掌与足腰的饱满度集中在同一位置");
  auto set=[&](const std::string &id,float value){s.values[0].morphs[index(target,id)]=value;};
  auto evaluate=[&]{r.evaluate(s.values,s.poses);return scene.meshes[0].positions;};
  set("left_medial_ball_position",12.5f);check(evaluate()==rest,"只有位置输入时产生了饱满度");
  set("medial_ball_fullness",1);const auto rear=evaluate();
  set("left_medial_ball_position",0);const auto normal=evaluate();
  auto center=[&](const std::vector<ir::Vec3> &shape){
    double sum=0,moment=0;
    for(size_t v=0;v<rest.size();++v){
      const auto p=rest[v],q=shape[v];
      if(skin.joints[skin.weights[v][0].joint].name!="lFoot"||p.x>=.10f||p.y>=.04f||p.y<=-.12f){
        check(q==normal[v],"单侧前掌位置影响了对侧、脚趾、脚跟或外侧");continue;
      }
      check(q.y==p.y&&q.z==p.z,"位置参数移动了前掌顶点的前后坐标或接地高度");
      const float width=p.x-q.x;sum+=width;moment+=width*p.y;
    }
    check(sum>0,"前掌饱满区消失");return moment/sum;
  };
  // 样本的跟至拇趾根距离为 16 厘米，后移 12.5% 应平移 2 厘米。
  check(std::abs(center(rear)-center(normal)-.02)<.001,"前掌饱满区没有按足长比例后移");
  set("left_medial_ball_position",-10);check(center(evaluate())<center(normal)-.01,"负值无法向拇趾根前移");
  set("medial_ball_position",12.5f);set("left_medial_ball_position",0);set("right_medial_ball_position",-12.5f);
  check(evaluate()==rear,"双脚位置和单侧位置没有按侧叠加");
  set("medial_ball_position",0);set("right_medial_ball_position",0);check(evaluate()==normal,"位置归零未恢复原轮廓");
  set("left_medial_ball_position",15);
  auto section=[&](float span_delta){
    set("left_medial_ball_span",span_delta);const auto shape=evaluate();
    size_t covered=0;float peak=0,peak_y=0;
    for(size_t v=0;v<rest.size();++v){
      const auto p=rest[v],q=shape[v];
      if(skin.joints[skin.weights[v][0].joint].name!="lFoot"||p.x>=.10f||p.y>=.04f||p.y<=-.12f){
        check(q==normal[v],"单脚范围越过了足缘或改动了另一侧");continue;
      }
      if(std::abs(p.x-.064f)>1e-6f||std::abs(p.z-.002f)>1e-6f)continue;
      const float width=p.x-q.x;
      if(width>1e-7f)++covered;
      if(width>peak){peak=width;peak_y=p.y;}
    }
    return std::tuple{covered,peak,peak_y};
  };
  const auto [narrow_count,narrow_height,narrow_y]=section(-22);
  const auto [normal_count,normal_height,normal_y]=section(0);
  const auto [wide_count,wide_height,wide_y]=section(20);
  check(narrow_count<normal_count&&normal_count<wide_count&&narrow_height==normal_height&&wide_height==normal_height&&
        narrow_y==normal_y&&wide_y==normal_y,"前掌范围没有独立伸缩，或改变了峰位和强度");
  set("left_medial_ball_span",-22);const auto narrow=evaluate();
  set("medial_ball_span",36);set("left_medial_ball_span",0);set("right_medial_ball_span",22);
  check(evaluate()==narrow,"双脚与单侧的范围没有叠加");
  for(float span_delta:{-36.f,-50.f}){
    set("left_medial_ball_span",span_delta);const auto off=evaluate();
    for(size_t v=0;v<rest.size();++v){
      const bool left=skin.joints[skin.weights[v][0].joint].name.starts_with("l");
      check(off[v]==(left?rest[v]:normal[v]),"有效范围小于等于零时没有单独关闭左脚填充");
    }
  }
  set("medial_ball_fullness",0);set("left_medial_waist_fullness",.7f);const auto waist=evaluate();
  set("medial_ball_position",25);set("medial_ball_span",80);check(evaluate()==waist,"前掌位置或范围改变了独立的足腰饱满度");
}
static void unit_tests(){
  auto d=extremity_fixture();auto s=editor::initial_snapshot(d);const auto &target=d.catalog.targets[0];check(target.morphs.size()==shape_count,"手足参数未完整生成");
  auto scene=d.loaded.scene;runtime::DeformationRuntime r(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);r.evaluate(s.values,s.poses);const auto original=scene.meshes[0].positions;
  check(original==d.loaded.scene.meshes[0].positions,"默认值修改了原网格");
  const auto &profile=*target.foot_profiles;
  for(size_t i=0;i<target.morphs.size();++i){
    if(profile.control_regions.contains(i))continue;
    auto &v=s.values[0];runtime::set_parameter(target,v,i,1);r.evaluate(s.values,s.poses);const auto shaped=scene.meshes[0].positions;
    check(shaped!=original,"原生参数没有改变网格");check(shaped[0]==original[0],"手足形变影响了躯干");
    for(auto p:shaped)check(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"形变产生非有限顶点");
    if(!target.morphs[i].channel_id.starts_with("DFV_Extremity_left_")&&!target.morphs[i].channel_id.starts_with("DFV_Extremity_right_")){
      const size_t half=(shaped.size()-1)/2;for(size_t v=1;v<=half;++v){const auto a=shaped[v],b=shaped[v+half];check(std::abs(a.x+b.x)<1e-6f&&std::abs(a.y-b.y)<1e-6f&&std::abs(a.z-b.z)<1e-6f,"左右手脚形变未正确镜像");}
    }
    check(r.evaluate(s.values,s.poses).meshes.empty(),"相同输入重复形变或累积漂移");
    runtime::set_parameter(target,v,i,0);r.evaluate(s.values,s.poses);check(scene.meshes[0].positions==original,"归零不能精确复原");
  }
  auto &v=s.values[0];
  auto set=[&](const std::string &id,float value){runtime::set_parameter(target,v,index(target,id),value);r.evaluate(s.values,s.poses);};
  const auto &skin=d.skeletons.skins[0];
  set("toe_root_width",-1);const auto narrow_roots=scene.meshes[0].positions;set("toe_root_width",0);
  set("toe_tip_taper",1);check_toe_profiles(skin,original,narrow_roots,scene.meshes[0].positions);
  check(target.morphs[index(target,"toe_root_width")].formula_count==0&&target.morphs[index(target,"toe_tip_taper")].formula_count==0,"趾形修正改变了趾骨转轴");
  set("toe_tip_taper",0);
  set("toe_root_span",26);set("toe_root_position",25);
  check(scene.meshes[0].positions==original,"只编辑位置或范围就改变了脚趾");
  set("toe_root_width",-1);const auto proximal=scene.meshes[0].positions;
  set("toe_root_position",75);const auto distal=scene.meshes[0].positions;
  set("toe_root_span",72);size_t proximal_count=0,distal_count=0,wide_count=0;
  for(size_t n=0;n<original.size();++n){
    const bool near=proximal[n]!=original[n],far=distal[n]!=original[n];
    check(!(near&&far),"平移收细中心后仍作用在原来的趾段");
    proximal_count+=near;distal_count+=far;wide_count+=scene.meshes[0].positions[n]!=original[n];
  }
  check(proximal_count&&distal_count&&wide_count>distal_count,"位置或覆盖长度未改变实际作用区域");
  set("toe_root_span",0);check(scene.meshes[0].positions==original,"覆盖长度为零时仍存在收细");
  set("toe_root_span",profile.toe_span);set("toe_root_position",profile.toe_position);
  check(scene.meshes[0].positions==narrow_roots,"复原覆盖区后没有恢复默认轮廓");
  set("toe_root_width",0);
  set("finger_length",-.75f);
  const auto all_fingers=scene.meshes[0].positions;const auto all_joints=r.effective_poses()[0];
  set("finger_length",0);
  for(const auto &[id,bone]:std::map<std::string,std::string>{{"thumb","Thumb"},{"index","Index"},{"middle","Mid"},{"ring","Ring"},{"pinky","Pinky"}}){
    for(const std::string prefix:{"","left_","right_"}){
      const auto control=prefix+id+"_length";set(control,-.75f);
      auto matches=[&](const std::string &name){return name.substr(1).starts_with(bone)&&(prefix.empty()||prefix.front()==name.front());};
      for(size_t j=0;j<skin.joints.size();++j)
        check(r.effective_poses()[0][j]==(matches(skin.joints[j].name)?all_joints[j]:s.poses[0][j]),"单指长度的关节修正越界或缺失");
      for(size_t n=0;n<original.size();++n)
        check(scene.meshes[0].positions[n]==(matches(skin.joints[skin.weights[n][0].joint].name)?all_fingers[n]:original[n]),"单指长度改变了其他手指或遗漏当前手指");
      set(control,0);
    }
  }
  set("toe_root_width",-1.25f);set("toe_root_position",43);set("toe_root_span",105);set("toe_tip_taper",.7f);set("index_length",.4f);set("left_index_length",-.2f);
  set("toe_2_root_width",-.4f);set("left_toe_2_root_position",-33);set("right_toe_5_root_span",14);set("left_medial_ball_fullness",.8f);
  set("medial_ball_position",5);set("left_medial_ball_position",36.25f);set("medial_ball_span",75);set("left_medial_ball_span",-29.5f);
  const auto finger=index(target,"finger_length"),taper=index(target,"finger_taper");runtime::set_parameter(target,v,finger,-.75f);runtime::set_parameter(target,v,taper,1.7f);r.evaluate(s.values,s.poses);
  const auto shaped=scene.meshes[0].positions;check(r.effective_poses()[0]!=s.poses[0],"指长未修正关节位置");
  s.parameter_settings[target.id]["parameters//DazFastViewer#dfv://extremity/v1/finger_taper"]={true,-2,2,.025};
  const auto saved=editor::snapshot_json(d,s);auto restored=editor::initial_snapshot(d);editor::apply_snapshot_json(d,restored,saved);
  check(restored.values==s.values&&restored.parameter_settings==s.parameter_settings,"保存重载丢失形状、超范围值或编辑设置");
  auto fresh=d.loaded.scene;runtime::DeformationRuntime reopened(fresh,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);reopened.evaluate(restored.values,restored.poses);check(fresh.meshes[0].positions==shaped,"重载形状不一致");
  for(size_t j=0;j<d.skeletons.skins[0].joints.size();++j)if(d.skeletons.skins[0].joints[j].name=="lMid2")restored.poses[0][j].rotation_degrees.y=55;
  reopened.evaluate(restored.values,restored.poses);check(fresh.meshes[0].positions!=shaped,"改变指形后手指不能弯曲");
  auto next=v.extension;next.age=16;next.strength=next.fatness=1;v.extension=next;runtime::apply_growth(target,v);check(v.morphs[taper]==1.7f&&v.morphs[finger]==-.75f,"生长重算覆盖局部形状");
  const auto copies=editor::copy_selection(d,s,{0},{},{},false,"shape-copy/");check(copies.size()==1&&s.values[copies[0]].morphs==s.values[0].morphs,"复制未保留形状");
  s.values[copies[0]].morphs[taper]=0;check(s.values[0].morphs[taper]==1.7f,"副本修改影响原角色");
  foot_follower_test();individual_toes_test();medial_contour_test();
  std::cout<<shape_count<<" parameters / individual toes / medial contours / toe placement and span / fitted patches / individual fingers / neutral / reset / scope / joint centers / pose / serialization / copy / growth: PASS\n";
}
static void real_probe(const fs::path &folder,const fs::path &project){
  J settings;std::ifstream(project)>>settings;std::vector<fs::path> roots;for(const auto &r:settings.at("content_roots"))roots.push_back(fs::u8path(r.get<std::string>()));
  editor::Document d;d.generation=1;d.source_file=folder/"big01.duf";std::cout<<"Loading big_01\n";
  d.loaded=daz::load(d.source_file,{roots,false});d.catalog=daz::discover_morphs(d.loaded,roots,{},true);d.skeletons=daz::load_skeletons(d.loaded);d.formulas=daz::enable_formulas(d.catalog,d.skeletons,&d.loaded.scene);
  auto s=editor::initial_snapshot(d);J state;std::ifstream(folder/"big01-state.json")>>state;editor::apply_snapshot_json(d,s,state);
  check(d.catalog.targets.size()==1,"基准不止一个本体");const auto &target=d.catalog.targets[0];const auto mesh=d.loaded.scene.instances[target.instance].mesh;
  auto scene=d.loaded.scene;runtime::DeformationRuntime r(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);r.defer_collision();
  r.evaluate(s.values,s.poses);
  const auto &body=scene.meshes[mesh];const auto &world=scene.instances[target.instance].transform;
  ir::Bounds toes;
  for(const auto &face:body.triangles)if(face.polygon_group<body.polygon_groups.size()&&body.polygon_groups[face.polygon_group]=="lToe")
    for(auto v:face.vertices)toes.add(world.point(body.positions[v]));
  check(!toes.empty,"真实角色缺少左脚趾面组");
  const auto center=toes.center();
  J report;report["target"]=target.id;report["parameters"]=J::array();
  report["posed_toe_center_m"]={center.x,center.y,center.z};report["posed_toe_extent_m"]=toes.extent();
  // 使用基型默认零姿势；保留已保存 Morph 和对象尺寸。
  for(auto &pose:s.poses)for(auto &p:pose)p={};s.values[0].transform.rotation_degrees={};s.values[0].transform.translation_cm={};
  r.evaluate(s.values,s.poses);const auto original=scene.meshes[mesh].positions;
  auto preview_mesh=scene.meshes[mesh];preview_mesh.subdivision.level=1;runtime::Subdivision sub(preview_mesh);
  J geometry;geometry["groups"]=preview_mesh.polygon_groups;geometry["triangles"]=J::array();for(const auto &t:sub.triangles())geometry["triangles"].push_back({t.vertices[0],t.vertices[1],t.vertices[2],t.polygon_group});
  const std::set<std::string> previews={"original","combined","medial_contour","medial_rear_8","medial_rear_15","medial_narrow","medial_wide","individual_toes","bigtoe_out","toe_profile","toe_proximal","toe_distal","toe_wide","DFV_Extremity_left_index_length","DFV_Extremity_finger_taper","DFV_Extremity_knuckles","DFV_Extremity_toe_2_length","DFV_Extremity_bigtoe_angle","DFV_Extremity_forefoot_width","DFV_Extremity_heel_width","DFV_Extremity_arch","DFV_Extremity_instep","DFV_Extremity_heel_fullness"};
  auto capture=[&](const std::string &name){if(!previews.contains(name))return;r.evaluate(s.values,s.poses);J p=J::array();for(auto v:sub.evaluate(scene.meshes[mesh].positions))p.push_back({v.x,v.y,v.z});geometry["variants"][name]=std::move(p);};capture("original");
  auto set=[&](const char *id,float v){runtime::set_parameter(target,s.values[0],index(target,id),v);};
  const auto saved_values=s.values[0];
  const auto &profile=*target.foot_profiles;
  for(size_t m=0;m<target.morphs.size();++m)if(runtime::extremity_shape(target.morphs[m])){
    const auto &morph=target.morphs[m];
    const auto control=std::find_if(profile.scopes.begin(),profile.scopes.end(),[m](const auto &scope){return scope.position==m||scope.span==m;});
    const bool coverage=control!=profile.scopes.end();
    if(coverage)runtime::set_parameter(target,s.values[0],control->strength,.9f);
    r.evaluate(s.values,s.poses);const auto baseline=scene.meshes[mesh].positions;
    // 真实保存的整体覆盖可能很窄。单趾百分比用温和的偏移，保证落在有顶点的趾段内。
    float trial=coverage?(morph.initial!=0?50.f:18.f):1.f;
    if(trial==s.values[0].morphs[m])trial=0;
    runtime::set_parameter(target,s.values[0],m,trial);
    r.evaluate(s.values,s.poses);
    double max=0;size_t moved=0;for(size_t v=0;v<baseline.size();++v){auto p=scene.meshes[mesh].positions[v],o=baseline[v];const double dist=std::hypot(double(p.x-o.x),double(p.y-o.y),double(p.z-o.z));max=std::max(max,dist);moved+=dist>1e-7;}
    check(moved>0,"真实参数未改变顶点");report["parameters"].push_back({{"id",morph.id},{"vertices",moved},{"max_m",max}});capture(morph.channel_id);
    s.values[0]=saved_values;r.evaluate(s.values,s.poses);check(scene.meshes[mesh].positions==original,"真实角色参数调回原值不能恢复");
  }
  set("medial_ball_position",0);set("medial_ball_span",runtime::FootShapeProfiles::forefoot_span);
  set("left_medial_ball_position",0);set("left_medial_ball_span",0);
  set("left_medial_ball_fullness",1.f);set("left_medial_waist_fullness",.7f);capture("medial_contour");
  set("left_medial_ball_position",8);capture("medial_rear_8");
  set("left_medial_ball_span",-22);capture("medial_narrow");
  set("left_medial_ball_span",20);capture("medial_wide");set("left_medial_ball_span",0);
  set("left_medial_ball_position",15);capture("medial_rear_15");set("left_medial_ball_position",0);
  set("left_toe_2_root_width",-.6f);set("left_toe_2_root_span",25.f);set("left_toe_2_tip_taper",.45f);
  capture("individual_toes");s.values[0]=saved_values;
  set("toe_width",.4f);set("toe_root_width",-.85f);set("toe_tip_taper",.55f);
  set("toe_root_position",32);set("toe_root_span",62);capture("toe_profile");
  set("toe_root_position",25);set("toe_root_span",44);capture("toe_proximal");
  set("toe_root_position",52);capture("toe_distal");
  set("toe_root_span",76);capture("toe_wide");
  s.values[0]=saved_values;
  set("bigtoe_angle",-1);capture("bigtoe_out");set("bigtoe_angle",0);
  set("left_medial_ball_fullness",1);set("left_medial_ball_position",15);set("left_medial_ball_span",-18);
  set("finger_taper",.55f);set("finger_length",-.4f);set("left_index_length",.8f);set("knuckles",.3f);set("palm_width",.35f);set("forefoot_width",.5f);set("heel_width",-.35f);set("bigtoe_angle",.4f);set("bigtoe_base",.35f);set("toe_2_length",.65f);set("toe_root_width",-.9f);set("toe_root_position",50);set("toe_root_span",43);set("toe_tip_taper",.7f);capture("combined");
  check(report["parameters"].size()==shape_count,"真实角色未生成全部手脚参数");
  const auto combined=scene.meshes[mesh].positions;editor::save_scene_extension(folder/"big01-shapes.dufex",d,s);auto restored=editor::load_scene_extension(folder/"big01-shapes.dufex",roots,2);auto reopened_scene=restored.document->loaded.scene;runtime::DeformationRuntime rr(reopened_scene,restored.document->catalog.targets,restored.document->skeletons.skins,restored.document->formulas.graphs);rr.defer_collision();rr.evaluate(restored.snapshot.values,restored.snapshot.poses);check(reopened_scene.meshes[mesh].positions==combined,"真实 DUFEX 重开改变形状");report["dufex_roundtrip"]=true;
  std::ofstream(folder/"geometry.json")<<geometry.dump();std::ofstream(folder/"report.json")<<report.dump(2);std::cout<<"big_01: "<<report["parameters"].size()<<" parameters, DUFEX roundtrip PASS\n";
}
int main(int argc,char **argv){try{std::cout<<std::unitbuf;unit_tests();if(argc==3)real_probe(fs::absolute(fs::u8path(argv[1])),fs::absolute(fs::u8path(argv[2])));return 0;}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}}
