#include "editor/scene_extension.h"
#include "daz/documents.h"
#include "daz/content_entry.h"
#include <fstream>
#include <future>
#include <iostream>
#include <thread>

using namespace dfv;
using namespace dfv::editor;
using J=nlohmann::json;
namespace fs=std::filesystem;
static void check(bool v,const char *message){if(!v)throw std::runtime_error(message);}
template<class F> static void rejects(F f){bool failed=false;try{f();}catch(const std::exception &){failed=true;}check(failed,"invalid scene accepted");}
static void write(const fs::path &file,const J &j){std::ofstream(file,std::ios::binary)<<j.dump();}
static Document load(const fs::path &file,const fs::path &root,std::vector<fs::path> roots={}){roots.insert(roots.begin(),root);Document d;d.source_file=file;d.loaded=daz::load(file,{roots});d.catalog=daz::discover_morphs(d.loaded,roots,{},true);d.skeletons=daz::load_skeletons(d.loaded);d.formulas=daz::enable_formulas(d.catalog,d.skeletons);return d;}
static ir::Scene evaluate(const Document &d,const Snapshot &s){
  auto scene=d.loaded.scene;runtime::DeformationRuntime runtime(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
  for(;;){auto resources=runtime.prepare(s.values,s.poses);if(!resources.error.empty())throw std::runtime_error(resources.error);if(!resources.pending)break;check(std::chrono::steady_clock::now()<deadline,"lazy morph timed out");std::this_thread::sleep_for(std::chrono::milliseconds(1));}
  runtime.evaluate(s.values,s.poses);return scene;
}
static void equal_geometry(const ir::Scene &a,const ir::Scene &b){
  check(a.instances.size()==b.instances.size(),"instance count changed");
  for(size_t n=0;n<a.instances.size();++n){const auto &x=a.instances[n],&y=b.instances[n];check(x.id==y.id&&x.transform==y.transform&&x.visible==y.visible,"instance state changed");
    const auto &m=a.meshes[x.mesh],&k=b.meshes[y.mesh];check(m.positions==k.positions&&m.hidden_polygons==k.hidden_polygons&&m.graft_vertex_pairs==k.graft_vertex_pairs,"evaluated geometry changed");}
}
static void inactive_scene_morphs(const fs::path &folder){
  const auto file=folder/"instance-morphs.duf";
  auto native=J::parse(R"({
    "asset_info":{"type":"scene"},"node_library":[{"id":"figure","type":"figure"}],
    "geometry_library":[{"id":"mesh","vertices":{"count":4,"values":[[0,0,0],[100,0,0],[100,100,0],[0,100,0]]},"polygon_material_groups":{"count":1,"values":["Skin"]},"polylist":{"count":1,"values":[[0,0,0,1,2,3]]},"default_uv_set":"#uv"}],
    "uv_set_library":[{"id":"uv","vertex_count":4,"uvs":{"count":4,"values":[[0,0],[1,0],[1,1],[0,1]]}}],
    "modifier_library":[{"id":"Eyelash Long","parent":"#mesh","channel":{"id":"value","type":"float","label":"Eyelash Long","current_value":1},"morph":{"vertex_count":4,"deltas":{"count":1,"values":[[1,20,0,0]]}}}],
    "scene":{"nodes":[],"modifiers":[{"url":"#Eyelash%20Long","parent":"#shape0"},{"url":"#Eyelash%20Long-1","parent":"#shape1"}]}
  })");
  auto second=native["modifier_library"][0];second["id"]="Eyelash Long-1";native["modifier_library"].push_back(second);
  auto control=second;control["id"]="controller";control.erase("morph");native["modifier_library"].push_back(control);
  native["scene"]["modifiers"].push_back({{"url","#controller"},{"parent","#shape0"}});
  for(int i=0;i<4;++i){
    J geometry={{"id","shape"+std::to_string(i)},{"url","#mesh"}};
    native["scene"]["nodes"].push_back({{"id","person"+std::to_string(i)},{"url","#figure"},{"geometries",J::array({geometry})}});
    native["scene"]["materials"].push_back({{"id","material"+std::to_string(i)},{"geometry","#shape"+std::to_string(i)},{"groups",{"Skin"}},{"diffuse",{{"channel",{{"value",{.2,.4,.6}}}}}}});
  }
  write(file,native);auto d=load(file,folder);auto s=initial_snapshot(d);
  const auto first_id=daz::source_key(file)+"#Eyelash Long",second_id=first_id+"-1";
  for(size_t t=0;t<4;++t){const auto &target=d.catalog.targets[t];
    check(target.excluded_scene_morphs.contains(first_id)==(t!=0)&&target.excluded_scene_morphs.contains(second_id)==(t!=1),"旧实例 Morph 来源记录或缓存复用错误");
    check(!target.excluded_scene_morphs.contains(daz::source_key(file)+"#controller"),"控制器被当作可安全丢弃的几何 Morph");
    s.values[t].transform.translation_cm.x=double(t)*125;
    for(size_t m=0;m<target.morphs.size();++m)if(target.morphs[m].id==(t==0?first_id:second_id))s.values[t].morphs[m]=t==0?0.f:.6f;
  }
  s.values[0].micro_skin.enabled=true;s.values[0].micro_skin.pore_depth=32.25;
  s.values[0].micro_skin.pore_rim=8.5;s.values[0].micro_skin.pore_warp=6.75;s.values[0].micro_skin.ridge_warp=8.5;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//micro_skin/pore_depth"]={false,0,12,.05};
  s.values[0].micro_skin.detail_range=32;
  s.values[0].micro_skin.breast_mode=2;s.values[0].micro_skin.breast_seed=28271;
  s.values[0].micro_skin.duct_count=21;s.values[0].micro_skin.duct_depth=12.75;
  s.values[0].micro_skin.nipple_tip=-2.35;s.values[0].micro_skin.nipple_shoulder=1.3;
  s.values[0].micro_skin.nipple_indent=.46;s.values[0].micro_skin.nipple_base=-.23;s.values[0].micro_skin.nipple_oval=-.4;
  s.values[0].micro_skin.nipple_folds=2.25;s.values[0].micro_skin.nipple_root_folds=.55;
  s.values[0].micro_skin.nipple_mid_folds=4.8;s.values[0].micro_skin.nipple_fold_density=1.7;
  s.values[0].micro_skin.gland_height=6.5;s.values[0].micro_skin.areola_pigment=0;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//micro_skin/duct_depth"]={false,0,7,.025};
  s.values[0].micro_skin.foot_fold_seed=12879;s.values[0].micro_skin.foot_ridge_seed=3940;
  s.values[0].micro_skin.fold_seed=28019;
  s.values[0].micro_skin.ridge_seed=169;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//micro_skin/fold_seed"]={true,0,30000,1};
  s.values[0].micro_skin.scale_jitter=1.72;s.values[0].micro_skin.scale_warp=.67;
  s.view=std::array<float,6>{.2f,0,1,.005f,.4f,2.6f};s.view_roll=-2.36f;
  s.values[0].micro_skin.lod=3;s.values[0].micro_skin.secondary=1.42;s.values[0].micro_skin.ridge_breaks=.52;s.values[0].micro_skin.ridge_mid=1.35;
  s.values[0].micro_skin.chest_depth=9.25;s.values[0].micro_skin.genital_warp=7.5;
  s.values[0].micro_skin.chest_fine=.44;s.values[0].micro_skin.genital_grain_warp=2.4;
  s.values[0].micro_skin.genital_mode=0;s.values[0].micro_skin.genital_seed=17461;
  s.values[0].micro_skin.genital_veins=18.75;s.values[0].micro_skin.genital_vein_width=.81;
  s.values[0].micro_skin.genital_folds=4;s.values[0].micro_skin.genital_mid_folds=1.42;s.values[0].micro_skin.genital_fold_density=5;
  s.values[0].micro_skin.genital_pigment=0;s.values[0].micro_skin.genital_roughness=.6;
  s.values[0].micro_skin.labia_majora_relief_um=207;s.values[0].micro_skin.labia_majora_furrows_um=0;
  s.values[0].micro_skin.labia_minora_rim_um=317;s.values[0].micro_skin.labia_minora_rim_width_mm=.75;
  s.values[0].micro_skin.labia_minora_folds_um=68;s.values[0].micro_skin.labia_minora_pigment=3.5;
  s.values[0].micro_skin.clitoral_hood_folds_um=31;s.values[0].micro_skin.clitoral_glans_relief_um=125.5;
  s.values[0].micro_skin.clitoral_glans_roughness=.28;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//micro_skin/clitoral_glans_relief_um"]={false,0,18,.25};
  s.values[0].micro_skin.wall_grain_width_um=17.875;
  s.values[0].micro_skin.wall_micro_sac=1.51;
  s.values[0].micro_skin.wall_cm_pleat=3.875;
  s.values[0].micro_skin.wall_strand_diameter_um=38;
  s.values[0].micro_skin.wall_bridge_span_mm=29.5;
  s.values[0].micro_skin.wall_outer_mix=.625;
  s.values[0].micro_skin.wall_pelvis_strength=4.25;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//micro_skin/wall_pelvis_strength"]={false,0,5,.125};
  s.values[0].micro_skin.wall_fade_mm=13.75;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//micro_skin/wall_fade_mm"]={false,0,24,.125};
  s.parameter_settings[d.catalog.targets[0].id]["parameters//micro_skin/wall_grain_width_um"]={false,1,35,.125};
  s.values[1].micro_skin.enabled=true;s.values[1].micro_skin.hair=false;s.values[1].micro_skin.ridge_warp=.23;
  s.parameter_settings[d.catalog.targets[1].id]["parameters//micro_skin/ridge_warp"]={true,0,2,.01};
  auto expected=snapshot_json(d,s);auto legacy=expected;
  check(!expected["objects"][d.catalog.targets[2].id].contains("micro_skin"),"默认对象写入了不必要的微观参数");
  for(size_t t=0;t<4;++t)legacy["objects"][d.catalog.targets[t].id]["morphs"][t==0?second_id:first_id]=0;
  auto restored=initial_snapshot(d);J compatibility;apply_snapshot_json(d,restored,legacy,&compatibility);
  check(restored.values[0].micro_skin==s.values[0].micro_skin,"局部结构数值在保存或加载时发生变化");
  check(snapshot_json(d,restored)==expected&&compatibility.size()==4,"旧存档的零值重复 Morph 未兼容或覆盖了有效编辑");
  const auto object=d.catalog.targets[0].id;
  {
    auto old=expected;auto &p=old["objects"][object]["micro_skin"];
    p.erase("pore_rim");
    p.erase("breast_mode");p.erase("breast_seed");p.erase("duct_count");p.erase("duct_depth");p.erase("gland_height");p.erase("areola_pigment");
    for(const auto &field:skin::fields)if(std::string_view(field.group).ends_with("外生殖结构")||std::string_view(field.group).starts_with("女性内壁结构"))p.erase(field.key);
    p["vaginal_folds_um"]=280;p["vaginal_wrinkles_um"]=85;
    for(auto name:{"nipple_tip","nipple_shoulder","nipple_base","nipple_indent","nipple_oval","nipple_mid_folds","nipple_fold_density"})p.erase(name);
    p.erase("foot_fold_seed");p.erase("foot_ridge_seed");p.erase("detail_range");p.erase("fold_seed");p.erase("ridge_seed");
    for(const auto &field:skin::fields)if(field.legacy)p.erase(field.key);
    p["coarse"]=2.7;p["fine_warp"]=.31;p["grain"]=1.27;
    auto before=initial_snapshot(d);apply_snapshot_json(d,before,old);
    const auto &skin=before.values[0].micro_skin;
    check(skin.pore_rim==1&&skin.pore_depth==32.25,"旧场景的孔缘没有使用默认高度或覆盖了孔深");
    check(skin.foot_fold_seed==0&&skin.foot_ridge_seed==0,"旧场景未采用足部种子默认值");
    check(skin.detail_range==1,"旧场景改变了细节距离");
    check(skin.nipple_tip==0&&skin.nipple_base==0&&skin.nipple_oval==0&&skin.nipple_folds==2.25&&skin.nipple_root_folds==2.25&&
          skin.nipple_mid_folds==1&&skin.nipple_fold_density==1,"旧场景的褶皱深度没有同时传给端面和根部");
    check(skin.breast_mode==1&&skin.duct_count==7&&skin.duct_depth==1&&skin.breast_seed==0&&skin.areola_pigment==1,
          "旧场景的乳晕结构没有使用自动适配默认值");
    check(skin.fold_seed==0&&skin.ridge_seed==0,"旧场景未使用默认手部种子");
    check(skin.genital_mode==1&&skin.genital_seed==0&&skin.genital_veins==1&&skin.genital_folds==1&&
          skin.genital_mid_folds==1&&skin.genital_fold_density==1&&skin.genital_pigment==1&&skin.genital_roughness==1,
          "旧场景未启用默认的附件自动适配");
    check(skin.labia_majora_relief_um==40&&skin.labia_minora_rim_um==100&&skin.labia_minora_rim_width_mm==1.6&&
          skin.clitoral_hood_folds_um==55&&skin.clitoral_glans_relief_um==8&&
          skin.labia_stretch_um==34&&skin.labia_pebble_um==16&&skin.clitoral_junction_um==42&&
          skin.vaginal_folds_um==1200&&skin.vaginal_wrinkles_um==220&&skin.vaginal_introitus_um==200&&
          skin.cervical_folds_um==320&&skin.wall_grain_width_um==24&&skin.wall_strength==.8,"女性分区未使用基型默认值");
    check(skin.chest_depth==2.7&&skin.genital_depth==2.7&&skin.chest_fine_warp==.31&&skin.genital_grain==1.27,
          "旧场景未保留原有身体沟槽设置");
    p["vaginal_folds_um"]=0;p["vaginal_wrinkles_um"]=113.75;
    auto custom=initial_snapshot(d);apply_snapshot_json(d,custom,old);
    check(custom.values[0].micro_skin.vaginal_folds_um==0&&custom.values[0].micro_skin.vaginal_wrinkles_um==113.75,
          "旧场景的零振幅或手调值被覆盖");
    p["wall_strength"]=.8;p["vaginal_folds_um"]=3200;p["vaginal_wrinkles_um"]=350;
    apply_snapshot_json(d,custom,old);
    const auto &updated=custom.values[0].micro_skin;
    check(updated.vaginal_folds_um==1200&&updated.vaginal_wrinkles_um==220&&updated.wall_outer_mix==.85&&
          updated.wall_fade_mm==8&&updated.wall_pelvis_strength==1&&updated.wall_bridge_span_mm==34,
          "旧版自然混合场景未切换到柔和的内外过渡");
    p["wall_strand_span_mm"]=0;
    apply_snapshot_json(d,custom,old);
    check(custom.values[0].micro_skin.wall_bridge_span_mm==0,"旧版关闭拉丝的存档引入了跨壁长丝");
    p["wall_outer_mix"]=0;
    apply_snapshot_json(d,custom,old);
    check(custom.values[0].micro_skin.vaginal_folds_um==3200&&custom.values[0].micro_skin.vaginal_wrinkles_um==350&&
          custom.values[0].micro_skin.wall_outer_mix==0,"新版明确设置的旧幅度被二次迁移");
  }
  for(double value:{.5,1e-100}){auto bad=legacy;bad["objects"][object]["transform"]["translation_cm"][0]=999;bad["objects"][object]["morphs"][second_id]=value;rejects([&]{apply_snapshot_json(d,restored,bad);});check(snapshot_json(d,restored)==expected,"失败恢复留下部分修改");}
  {auto bad=legacy;bad["objects"][object]["morphs"]["missing"]=0;rejects([&]{apply_snapshot_json(d,restored,bad);});}
  {auto bad=legacy;bad["objects"][d.catalog.targets[1].id]["morphs"][daz::source_key(file)+"#controller"]=0;rejects([&]{apply_snapshot_json(d,restored,bad);});}
  const auto saved=folder/"instance-morphs.dufex";save_scene_extension(saved,d,s);auto encoded=daz::read_document_file(saved);encoded["state"]=legacy;
  // 原文件消失后，仍依据存档底稿确认实例归属。
  fs::remove(file);auto old=restore_scene_extension(encoded,folder,{folder},3);
  check(snapshot_json(*old.document,old.snapshot)==expected,"冻结底稿的旧参数兼容失败");equal_geometry(evaluate(d,s),evaluate(*old.document,old.snapshot));
  save_scene_extension(saved,*old.document,old.snapshot);auto again=load_scene_extension(saved,{folder},4);
  for(size_t t=0;t<4;++t)check(again.snapshot.values.at(t).micro_skin==s.values[t].micro_skin,"重开 DUFEX 后角色微观参数错位");
  check(again.snapshot.parameter_settings==s.parameter_settings,"重开 DUFEX 后微观编辑规则丢失");
  check(snapshot_json(*again.document,again.snapshot)==expected,"兼容后的再次保存与加载改变状态");
}
static void roundtrip(const fs::path &folder){
  const auto original_folder=folder/fs::u8path("原始场景");fs::create_directory(original_folder);const auto file=original_folder/"source.duf";
  auto native=J::parse(R"({
    "asset_info":{"type":"scene"},"vendor_extension":{"unknown":[1,"preserve",{"curves":[[0,2],[1,3]]}]},
    "node_library":[{"id":"figure","type":"figure"},{"id":"bone","type":"bone","parent":"#figure"}],
    "geometry_library":[{"id":"mesh","vertices":{"count":4,"values":[[0,0,0],[100,0,0],[100,100,0],[0,100,0]]},"polygon_material_groups":{"count":1,"values":["Skin"]},"polylist":{"count":1,"values":[[0,0,0,1,2,3]]},"default_uv_set":"#uv"}],
    "uv_set_library":[{"id":"uv","vertex_count":4,"uvs":{"count":4,"values":[[0,0],[1,0],[1,1],[0,1]]}}],
    "modifier_library":[{"id":"skin","skin":{"node":"#figure","geometry":"#mesh","vertex_count":4,"joints":[{"node":"#bone","node_weights":{"count":4,"values":[[0,1],[1,1],[2,1],[3,1]]}}]}},
      {"id":"Raise","parent":"#mesh","channel":{"id":"value","type":"float","value":0,"min":0,"max":1},"morph":{"vertex_count":4,"deltas":{"count":1,"values":[[1,20,0,0]]}}}],
    "scene":{"nodes":[{"id":"group","type":"node"},{"id":"figure","url":"#figure","parent":"#group","geometries":[{"id":"shape","url":"#mesh"}]},{"id":"bone","url":"#bone","parent":"#figure"},
      {"id":"copy","translation":[{"id":"x","value":250}],"extra":[{"type":"studio/node/instance"},{"channels":[{"channel":{"id":"Instance Target","node":"#figure"}}]}]}],
      "modifiers":[{"id":"raise","url":"#Raise","parent":"#figure","channel":{"current_value":0.1}}],
      "materials":[{"id":"skinmat","geometry":"#shape","groups":["Skin"],"diffuse":{"channel":{"value":[0.2,0.4,0.6]}}}],
      "animations":[{"url":"figure:?rotation/x","keys":[[0,10],[1,20]]}],"extra":[{"type":"vendor/unknown","data":{"values":[1,2,3]}}]}
  })");
  native["scene"]["nodes"][0]["extra"]=J::array({{{"type","studio/node/group_node"}}});
  write(file,native);auto d=load(file,folder);check(d.catalog.targets.size()==1&&d.skeletons.skins.size()==1,"fixture identities changed");
  ir::add_studio(d.loaded.scene);d.operations.push_back({{"op","studio"}});
  auto s=initial_snapshot(d);s.values[0].transform.translation_cm={11,22,33};s.values[0].morphs[0]=.7f;s.poses[0][1].rotation_degrees.z=42;
  s.values[0].disabled_deformation_regions={"Toes"};
  s.values[0].forefoot_uniformity=.75f;
  s.view=std::array<float,6>{1,2,3,4,.5f,.2f};s.group_transforms["group"].translation_cm.x=7;s.material_overrides[d.loaded.scene.instances[0].id]["Skin"]["roughness"]=.63;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//Raise"]={true,-2,3,.025};s.parameter_settings["@environment"]["exposure"]={false,0,1,.2};s.parameter_settings[d.catalog.targets[0].id]["ground/GroundAlignmentOffset"]={true,-20,40,.5};
  s.subdivision_levels[subdivision_mesh(d,0).id]=2;for(const auto &i:d.loaded.scene.instances)if(i.prototype>=0)s.instance_ground[i.id].offset_m=.24;
  s.pose_pins.push_back({});s.pose_pins.back().skin=0;s.pose_pins.back().joint=1;s.pose_pins.back().world={1,2,3};
  const auto saved=folder/"standalone.dufex";save_scene_extension(saved,d,s);const auto encoded=daz::read_document_file(saved);
  check(encoded.at("version")==2&&!encoded.at("state").contains("cities"),"v2 schema wrong");
  for(const auto &o:encoded.at("state").at("objects"))check(!o.contains("physics"),"physics persisted in v2");
  check(daz::supported_content_entry(saved)&&daz::content_asset(saved,{folder})==saved,"DUFEX content resolution failed");
  const auto before=snapshot_json(d,s);
  {auto prop_document=d;auto prop_state=s;const auto root=prepare_prop_copy(prop_document,prop_state,0);const auto draft_file=folder/"prop-draft.dufex";save_scene_extension(draft_file,prop_document,prop_state);
    auto draft=load_scene_extension(draft_file,{folder},7);check(!draft.document->catalog.targets[root].prop_draft.empty(),"待固定 Prop 重开后丢失转换阶段");
    draft.snapshot.poses.back()[1].rotation_degrees.z=65;draft.snapshot.values[root].transform.translation_cm.x+=80;freeze_prop_copy(*draft.document,draft.snapshot,root);
    const auto prop_file=folder/"static-prop.dufex";save_scene_extension(prop_file,*draft.document,draft.snapshot);auto restored=load_scene_extension(prop_file,{folder},8);
    check(restored.document->catalog.targets[root].static_prop&&restored.document->skeletons.skins.size()==d.skeletons.skins.size(),"静态 Prop 重开后恢复了骨骼");
    check(snapshot_json(*restored.document,restored.snapshot)==snapshot_json(*draft.document,draft.snapshot),"Prop 重开后参数或材质改变");equal_geometry(evaluate(*restored.document,restored.snapshot),evaluate(*draft.document,draft.snapshot));
    check(restored.snapshot.values[0]==s.values[0]&&restored.snapshot.poses[0]==s.poses[0],"Prop 保存重载修改原角色");
  }
  // 同一 DUF 另存不同文件名，之后保存某一版本不能覆盖另一个版本或源文件。
  {
    const auto a=folder/"version-a.dufex",b=folder/"version-b.dufex";auto version=s;
    save_scene_extension(a,d,version);const auto first=daz::read_document_file(a);
    version.values[0].transform.translation_cm.x=87;save_scene_extension(b,d,version);
    auto second=load_scene_extension(b,{folder},2);check(second.snapshot.values[0].transform.translation_cm.x==87,"另存版本未保存独立状态");
    second.snapshot.values[0].transform.translation_cm.x=99;save_scene_extension(b,*second.document,second.snapshot);
    check(daz::read_document_file(a)==first&&daz::read_document_file(file)==native,"保存版本 B 覆盖了版本 A 或原 DUF");
    auto original=load_scene_extension(a,{folder},3);auto updated=load_scene_extension(b,{folder},4);
    check(snapshot_json(*original.document,original.snapshot)==before&&updated.snapshot.values[0].transform.translation_cm.x==99,"多个 DUFEX 版本不能独立重新打开");
  }
  {auto bad=before;bad["parameter_settings"].begin().value().begin().value()["step"]=0;rejects([&]{auto copy=s;apply_snapshot_json(d,copy,bad);});auto copy=s;auto legacy=before;legacy.erase("parameter_settings");apply_snapshot_json(d,copy,legacy);check(copy.parameter_settings.empty(),"旧场景错误继承当前 UI 设置");}
  // Plain v1 is still readable, and its first v2 save freezes its source.
  auto v1=scene_extension_json(d,s);v1.erase("archives");v1.erase("source_archive");write(folder/"legacy.dufex",v1);
  auto old=load_scene_extension(folder/"legacy.dufex",{folder},3);check(snapshot_json(*old.document,old.snapshot)==before,"v1 compatibility failed");
  // Same original path, different revisions: both imports retain independent inline geometry and lazy morph data.
  native["geometry_library"][0]["vertices"]["values"][1][0]=130;native["modifier_library"][1]["morph"]["deltas"]["values"][0][1]=60;write(file,native);
  auto incoming=load(file,folder);d.generation=4;append_document(d,std::move(incoming),"second/");auto combined=initial_snapshot(d);combined.values[0].morphs[0]=.7f;combined.values[1].morphs[0]=.7f;
  fs::remove(file);fs::remove(original_folder);
  // Evaluate only after deletion, so no warm payload can conceal a disk dependency.
  const auto expected=evaluate(d,combined);save_scene_extension(folder/"combined.dufex",d,combined);
  auto combined_restore=load_scene_extension(folder/"combined.dufex",{folder},5);equal_geometry(expected,evaluate(*combined_restore.document,combined_restore.snapshot));
  auto refreshed=refresh_parameters(*combined_restore.document,1,{folder});equal_geometry(expected,evaluate(*refreshed,combined_restore.snapshot));
  // Two revisions of one material preset can supply different inline UVs to two figures.
  const auto preset_file=folder/"uv-preset.duf";auto preset=J::parse(R"({"asset_info":{"type":"preset_material"},"uv_set_library":[{"id":"Alt","vertex_count":4,"uvs":{"count":4,"values":[[0.25,0.75],[1,0],[1,1],[0,1]]}}],"scene":{"materials":[{"id":"Skin","groups":["Skin"],"uv_set":"#Alt"}]}})");
  auto &material_doc=*combined_restore.document;auto &material_state=combined_restore.snapshot;
  const MaterialSurface first{material_doc.catalog.targets[0].instance,0},second{material_doc.catalog.targets[1].instance,0};
  write(preset_file,preset);apply_surface_materials(material_doc,material_state,daz::load(preset_file,{{folder}}),{first});
  preset["uv_set_library"][0]["uvs"]["values"][0][0]=.75;write(preset_file,preset);apply_surface_materials(material_doc,material_state,daz::load(preset_file,{{folder}}),{second});fs::remove(preset_file);
  save_scene_extension(folder/"uv.dufex",material_doc,material_state);auto uv_restore=load_scene_extension(folder/"uv.dufex",{folder},6);
  for(auto surface:{first,second}){
    const auto &scene=uv_restore.document->loaded.scene;const auto &i=scene.instances[surface.instance];const auto uv=daz::material_uv_set(scene.materials[i.materials[0]]);
    const auto a=material_archive(*uv_restore.document,surface,uv.owner);check(a&&a->find(preset_file),"surface preset archive lost");
    auto catalog=daz::discover_material_uv_sets(uv_restore.document->loaded,surface.instance,{{folder}},{a});check(catalog.warnings.empty()&&catalog.sets.size()>=2,"frozen inline UV cannot be rediscovered");
    check(scene.meshes[i.mesh].triangles[0].uv[0].x==(surface.instance==first.instance?.25f:.75f),"same-path material revisions mixed");
  }
  auto reopen=[&]{return load_scene_extension(saved,{folder},9);};auto concurrent=std::async(std::launch::async,reopen);auto restored=reopen();auto parallel=concurrent.get();
  check(snapshot_json(*restored.document,restored.snapshot)==before&&snapshot_json(*parallel.document,parallel.snapshot)==before,"independent restore changed state");
  const auto root=encoded.at("source_archive").get<std::string>();const auto &raw=encoded.at("archives").at(root).begin().value();
  check(J::parse(raw.at("document").get<std::string>()).at("vendor_extension")==native.at("vendor_extension"),"unknown original data lost");
  equal_geometry(evaluate(*restored.document,restored.snapshot),evaluate(*parallel.document,parallel.snapshot));
  save_scene_extension(folder/"resaved.dufex",*restored.document,restored.snapshot);auto twice=load_scene_extension(folder/"resaved.dufex",{folder},10);check(snapshot_json(*twice.document,twice.snapshot)==before,"second generation save changed state");
  auto invalid=encoded;invalid["archives"][root].begin().value()["document"]="{}";rejects([&]{restore_scene_extension(invalid,folder,{folder},1);});
  invalid=encoded;invalid["structure"]["instances"].begin().value()["prototype"]="missing";rejects([&]{restore_scene_extension(invalid,folder,{folder},1);});
  auto bad=restored.snapshot;bad.values[0].transform.general_scale=0;rejects([&]{save_scene_extension(saved,*restored.document,bad);});check(daz::read_document_file(saved)==encoded,"failed save changed prior file");
  bad=restored.snapshot;bad.values[0].physics.enabled=true;save_scene_extension(folder/"no-physics.dufex",*restored.document,bad);auto no_physics=load_scene_extension(folder/"no-physics.dufex",{folder},1);check(!no_physics.snapshot.values[0].physics.enabled,"physics restored from v2");
}
int main(int argc,char **argv){try{
  const auto folder=fs::temp_directory_path()/("dfv-dufex-v2-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directories(folder);roundtrip(folder);inactive_scene_morphs(folder);
  if(argc>1){std::vector<fs::path> roots;for(int i=2;i<argc;++i)roots.push_back(fs::u8path(argv[i]));const auto file=fs::u8path(argv[1]);
    if(file.extension()==".dufex"){
      std::cout<<"正在加载实际 DUFEX"<<std::endl;
      const auto input=daz::read_document_file(file);auto loaded=load_scene_extension(file,roots,1);
      std::cout<<"实际 DUFEX 加载成功，正在验证另存后重新加载"<<std::endl;
      const auto before=snapshot_json(*loaded.document,loaded.snapshot);const auto saved=folder/"real.dufex";save_scene_extension(saved,*loaded.document,loaded.snapshot);
      auto restored=load_scene_extension(saved,roots,2);check(snapshot_json(*restored.document,restored.snapshot)==before,"实际 DUFEX 再次保存与加载改变状态");
      auto expected=input.at("state");size_t migrated=0;
      for(const auto &warning:loaded.document->loaded.report["warnings"])if(warning.value("code","")=="dufex_inactive_scene_morph"){
        expected["objects"][warning.at("target").get<std::string>()]["morphs"].erase(warning.at("id").get<std::string>());++migrated;std::cout<<warning.dump()<<'\n';
      }
      auto snapshot=initial_snapshot(*loaded.document);apply_snapshot_json(*loaded.document,snapshot,expected);check(snapshot_json(*loaded.document,snapshot)==before,"兼容处理改变了其他存档编辑");
      check(daz::read_document_file(file)==input,"验收覆盖了原始 DUFEX");
      std::cout<<"PASS real DUFEX: "<<before["objects"].size()<<" objects, "<<before["poses"].size()<<" poses, "<<input["operations"].size()<<" operations, "<<migrated<<" inactive duplicates; state preserved after resave\n";
    }else{auto d=load(file,file.parent_path(),roots);auto s=initial_snapshot(d);for(auto &v:s.values)v.transform.translation_cm.x+=.1f;const auto saved=folder/"real.dufex";save_scene_extension(saved,d,s);auto restored=load_scene_extension(saved,roots,2);check(snapshot_json(d,s)==snapshot_json(*restored.document,restored.snapshot),"real scene state mismatch");size_t grafts=0,shells=0;for(const auto &i:d.loaded.scene.instances){grafts+=i.graft_source>=0;shells+=i.shell_source>=0;}std::cout<<"real scene: "<<d.loaded.scene.instances.size()<<" instances, "<<d.skeletons.skins.size()<<" skins, "<<grafts<<" grafts, "<<shells<<" shells, "<<fs::file_size(saved)<<" bytes\n";}
  }
  fs::remove_all(folder);std::cout<<"PASS DUFEX v2 frozen sources, independent versions, lazy morphs, poses, instances, camera, unknown data, v1 and corruption\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}}
