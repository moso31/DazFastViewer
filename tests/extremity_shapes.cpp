#include "extremity_fixture.h"
#include "runtime/extremity_shapes.h"
#include "editor/scene_extension.h"
#include "editor/object_extension.h"
#include "runtime/subdivision.h"
#include <iostream>
#include <fstream>

using namespace dfv;namespace fs=std::filesystem;using J=nlohmann::json;
static void check(bool ok,const char *message){if(!ok)throw std::runtime_error(message);}
static size_t index(const runtime::Target &t,const std::string &id){for(size_t i=0;i<t.morphs.size();++i)if(t.morphs[i].id=="dfv://extremity/v1/"+id)return i;throw std::runtime_error("缺少参数："+id);}
static void unit_tests(){
  auto d=extremity_fixture();auto s=editor::initial_snapshot(d);const auto &target=d.catalog.targets[0];check(target.morphs.size()==27,"手足参数未完整生成");
  auto scene=d.loaded.scene;runtime::DeformationRuntime r(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);r.evaluate(s.values,s.poses);const auto original=scene.meshes[0].positions;
  check(original==d.loaded.scene.meshes[0].positions,"默认值修改了原网格");
  for(size_t i=0;i<target.morphs.size();++i){
    auto &v=s.values[0];runtime::set_parameter(target,v,i,1);r.evaluate(s.values,s.poses);const auto shaped=scene.meshes[0].positions;
    check(shaped!=original,"原生参数没有改变网格");check(shaped[0]==original[0],"手足形变影响了躯干");
    for(auto p:shaped)check(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"形变产生非有限顶点");
    const size_t half=(shaped.size()-1)/2;for(size_t v=1;v<=half;++v){const auto a=shaped[v],b=shaped[v+half];check(std::abs(a.x+b.x)<1e-6f&&std::abs(a.y-b.y)<1e-6f&&std::abs(a.z-b.z)<1e-6f,"左右手脚形变未正确镜像");}
    check(r.evaluate(s.values,s.poses).meshes.empty(),"相同输入重复形变或累积漂移");
    runtime::set_parameter(target,v,i,0);r.evaluate(s.values,s.poses);check(scene.meshes[0].positions==original,"归零不能精确复原");
  }
  auto &v=s.values[0];const auto finger=index(target,"finger_length"),taper=index(target,"finger_taper");runtime::set_parameter(target,v,finger,-.75f);runtime::set_parameter(target,v,taper,1.7f);r.evaluate(s.values,s.poses);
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
  std::cout<<"27 parameters / neutral / reset / scope / joint centers / pose / serialization / copy / growth: PASS\n";
}
static void real_probe(const fs::path &folder,const fs::path &project){
  J settings;std::ifstream(project)>>settings;std::vector<fs::path> roots;for(const auto &r:settings.at("content_roots"))roots.push_back(fs::u8path(r.get<std::string>()));
  editor::Document d;d.generation=1;d.source_file=folder/"big01.duf";std::cout<<"Loading big_01\n";
  d.loaded=daz::load(d.source_file,{roots,false});d.catalog=daz::discover_morphs(d.loaded,roots,{},true);d.skeletons=daz::load_skeletons(d.loaded);d.formulas=daz::enable_formulas(d.catalog,d.skeletons,&d.loaded.scene);
  auto s=editor::initial_snapshot(d);J state;std::ifstream(folder/"big01-state.json")>>state;editor::apply_snapshot_json(d,s,state);
  check(d.catalog.targets.size()==1,"基准不止一个本体");const auto &target=d.catalog.targets[0];const auto mesh=d.loaded.scene.instances[target.instance].mesh;
  // 使用基型默认零姿势；保留已保存 Morph 和对象尺寸。
  for(auto &pose:s.poses)for(auto &p:pose)p={};s.values[0].transform.rotation_degrees={};s.values[0].transform.translation_cm={};
  auto scene=d.loaded.scene;runtime::DeformationRuntime r(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);r.defer_collision();r.evaluate(s.values,s.poses);const auto original=scene.meshes[mesh].positions;
  J report;report["target"]=target.id;report["parameters"]=J::array();
  auto preview_mesh=scene.meshes[mesh];preview_mesh.subdivision.level=1;runtime::Subdivision sub(preview_mesh);
  J geometry;geometry["groups"]=preview_mesh.polygon_groups;geometry["triangles"]=J::array();for(const auto &t:sub.triangles())geometry["triangles"].push_back({t.vertices[0],t.vertices[1],t.vertices[2],t.polygon_group});
  const std::set<std::string> previews={"original","combined","bigtoe_out","DFV_Extremity_finger_taper","DFV_Extremity_knuckles","DFV_Extremity_toe_2_length","DFV_Extremity_bigtoe_angle","DFV_Extremity_forefoot_width","DFV_Extremity_heel_width","DFV_Extremity_arch","DFV_Extremity_instep","DFV_Extremity_heel_fullness"};
  auto capture=[&](const std::string &name){if(!previews.contains(name))return;r.evaluate(s.values,s.poses);J p=J::array();for(auto v:sub.evaluate(scene.meshes[mesh].positions))p.push_back({v.x,v.y,v.z});geometry["variants"][name]=std::move(p);};capture("original");
  for(size_t m=0;m<target.morphs.size();++m)if(runtime::extremity_shape(target.morphs[m])){
    const auto &morph=target.morphs[m];s.values[0].morphs[m]=1;r.evaluate(s.values,s.poses);double max=0;size_t moved=0;for(size_t v=0;v<original.size();++v){auto p=scene.meshes[mesh].positions[v],o=original[v];const double dist=std::hypot(double(p.x-o.x),double(p.y-o.y),double(p.z-o.z));max=std::max(max,dist);moved+=dist>1e-7;}
    check(moved>0,"真实参数未改变顶点");report["parameters"].push_back({{"id",morph.id},{"vertices",moved},{"max_m",max}});capture(morph.channel_id);s.values[0].morphs[m]=0;r.evaluate(s.values,s.poses);check(scene.meshes[mesh].positions==original,"真实角色参数归零不能恢复");
  }
  auto set=[&](const char *id,float v){runtime::set_parameter(target,s.values[0],index(target,id),v);};
  set("bigtoe_angle",-1);capture("bigtoe_out");set("bigtoe_angle",0);
  set("finger_taper",.55f);set("finger_length",-.4f);set("knuckles",.3f);set("palm_width",.35f);set("forefoot_width",.5f);set("heel_width",-.35f);set("bigtoe_angle",.4f);set("bigtoe_base",.35f);set("toe_2_length",.65f);capture("combined");
  check(report["parameters"].size()==27,"真实角色未生成全部手脚参数");std::ofstream(folder/"geometry.json")<<geometry.dump();
  const auto combined=scene.meshes[mesh].positions;editor::save_scene_extension(folder/"big01-shapes.dufex",d,s);auto restored=editor::load_scene_extension(folder/"big01-shapes.dufex",roots,2);auto reopened_scene=restored.document->loaded.scene;runtime::DeformationRuntime rr(reopened_scene,restored.document->catalog.targets,restored.document->skeletons.skins,restored.document->formulas.graphs);rr.defer_collision();rr.evaluate(restored.snapshot.values,restored.snapshot.poses);check(reopened_scene.meshes[mesh].positions==combined,"真实 DUFEX 重开改变形状");report["dufex_roundtrip"]=true;
  std::ofstream(folder/"geometry.json")<<geometry.dump();std::ofstream(folder/"report.json")<<report.dump(2);std::cout<<"big_01: "<<report["parameters"].size()<<" parameters, DUFEX roundtrip PASS\n";
}
int main(int argc,char **argv){try{std::cout<<std::unitbuf;unit_tests();if(argc==3)real_probe(fs::absolute(fs::u8path(argv[1])),fs::absolute(fs::u8path(argv[2])));return 0;}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}}
