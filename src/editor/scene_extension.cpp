#include "editor/scene_extension.h"
#include "editor/prop_split.h"
#include "editor/object_extension.h"
#include "city/document.h"
#include "crowd/document.h"
#include "water/document.h"
#include "liquid/document.h"
#include "cloud/document.h"
#include "editor/group_transforms.h"
#include "editor/node_properties.h"
#include "render_ir/options_json.h"
#include "runtime/physics_json.h"
#include "daz/documents.h"
#include "daz/resource_paths.h"
#include "diagnostics/load_profile.h"
#include <fstream>
#include <chrono>
#include <cmath>
#include <limits>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _WIN32
#include <windows.h>
#endif

namespace dfv::editor {
namespace {
using J=nlohmann::json;namespace fs=std::filesystem;
std::string path_string(const fs::path &p){const auto s=p.generic_u8string();return {s.begin(),s.end()};}
J vec(ir::Vec3 v){return J::array({v.x,v.y,v.z});}
ir::Vec3 vector(const J &v){if(v.size()!=3)throw std::runtime_error("DUFEX 向量长度错误");ir::Vec3 r{v.at(0).get<float>(),v.at(1).get<float>(),v.at(2).get<float>()};if(!std::isfinite(r.x)||!std::isfinite(r.y)||!std::isfinite(r.z))throw std::runtime_error("DUFEX 数值无效");return r;}
template<class T> J transform(const T &v){return {{"translation_cm",vec(v.translation_cm)},{"rotation_degrees",vec(v.rotation_degrees)},{"scale",vec(v.scale)},{"general_scale",v.general_scale}};}
template<class T> void read_transform(T &v,const J &j){v.translation_cm=vector(j.at("translation_cm"));v.rotation_degrees=vector(j.at("rotation_degrees"));v.scale=vector(j.at("scale"));v.general_scale=j.at("general_scale").get<decltype(v.general_scale)>();}
J extension(const runtime::ObjectExtension &v){
  runtime::validate_extension(v);const auto &c=v.curve;J points=J::array();for(const auto &p:c.shape.points)points.push_back({p.age,p.rate});
  J curve={{"interpolation","pchip"},{"planned_age",c.planned_age},{"growth_factor",c.growth_factor},{"puberty_weight",c.puberty_weight},{"height_in_cm",c.height_in_cm},{"growth_in_cm",c.growth_in_cm},{"enabled",c.enabled},{"birth_scale",c.birth_scale},{"adult_scale",c.adult_scale},{"minimum_growth",c.minimum_growth},{"minimum_mode",int(c.minimum_mode)},
    {"genitalia_child_scale",c.genitalia_child_scale},{"genitalia_adult_scale",c.genitalia_adult_scale},
    {"shape",{{"reference_template",c.shape.reference_template},{"points",points}}}};
  J result={{"kind",int(v.kind)},{"growth_disabled",v.growth_disabled},{"age",v.age},{"age_step",v.age_step},{"sensitivity",v.sensitivity},{"strength",v.strength},{"density",v.density},{"scale_multiplier",v.scale_multiplier},{"scale_round",v.scale_round},{"scale_round_exponent",v.scale_round_exponent},{"baby_enabled",v.baby_enabled},{"baby_begin",v.baby_begin},{"baby_end",v.baby_end},{"baby_strength",v.baby_strength},{"baby_blend",v.baby_blend},{"baby_scale_isolated",v.baby_scale_isolated},{"male_scale_isolated",v.male_scale_isolated},{"growth_curve",curve}};
  if(v.fixed_shape_age)result["fixed_shape_age"]=*v.fixed_shape_age;
  if(v.baby_enabled)result["baby_age_version"]=1;
  result["fatness"]=v.fatness;
  result["waist_offset"]=v.waist_offset;
  result["fullness_offset"]=v.fullness_offset;
  result["shoulder_offset"]=v.shoulder_offset;
  return result;
}
runtime::ObjectExtension read_extension(const J &j){
  runtime::ObjectExtension v;v.kind=runtime::ExtensionKind(j.at("kind").get<int>());v.growth_disabled=j.value("growth_disabled",false);v.age=j.at("age");v.age_step=j.at("age_step");v.sensitivity=j.at("sensitivity");v.strength=j.at("strength");v.density=j.at("density");v.scale_multiplier=j.value("scale_multiplier",1.0);v.scale_round=j.value("scale_round",false);v.scale_round_exponent=j.value("scale_round_exponent",1);v.baby_enabled=j.value("baby_enabled",v.baby_enabled);v.baby_begin=j.value("baby_begin",v.baby_begin);v.baby_end=j.value("baby_end",v.baby_end);v.baby_strength=j.value("baby_strength",v.baby_strength);v.baby_blend=j.value("baby_blend",true);v.baby_scale_isolated=j.value("baby_scale_isolated",false);
  // 三项试用版保存了局部偏移，肥胖当时直接取整体体型。更早的文件缺省肥胖为 0.5。
  v.fatness=j.value("fatness",j.contains("waist_offset")||j.contains("fullness_offset")?v.strength:.5);
  // 旧版腰宽和丰满以 0.5 为中档。读取只转换控件数值，保留已保存的形体。
  v.waist_offset=j.contains("waist_offset")?j.at("waist_offset").get<double>():j.value("waist_width",.5)-.5;
  v.fullness_offset=j.contains("fullness_offset")?j.at("fullness_offset").get<double>():j.value("fullness",.5)-.5;
  v.shoulder_offset=j.value("shoulder_offset",0.);
  if(j.contains("fixed_shape_age"))v.fixed_shape_age=j.at("fixed_shape_age").get<double>();
  v.male_scale_isolated=j.value("male_scale_isolated",false);
  if(j.contains("growth_curve")){const auto &saved=j.at("growth_curve");auto &c=v.curve;
    c.enabled=saved.at("enabled");c.birth_scale=saved.at("birth_scale");c.adult_scale=saved.at("adult_scale");c.minimum_growth=saved.at("minimum_growth");c.minimum_mode=runtime::GrowthMinimumMode(saved.at("minimum_mode").get<int>());
    c.genitalia_child_scale=saved.value("genitalia_child_scale",c.genitalia_child_scale);
    c.genitalia_adult_scale=saved.value("genitalia_adult_scale",c.genitalia_adult_scale);
    const bool legacy=!saved.contains("shape");const auto &shape=legacy?saved:saved.at("shape");
    c.planned_age=legacy?saved.value("adult_age",18.):saved.at("planned_age").get<double>();c.growth_factor=legacy?1.:saved.at("growth_factor").get<double>();
    c.puberty_weight=saved.value("puberty_weight",1.);c.height_in_cm=saved.value("height_in_cm",false);c.growth_in_cm=saved.value("growth_in_cm",false);
    c.shape.reference_template=shape.at("reference_template");
    const auto &points=shape.at("points");if(!points.is_array()||points.size()!=c.shape.points.size())throw std::runtime_error("生长曲线阶段数量无效");
    for(size_t i=0;i<c.shape.points.size();++i){if(!points[i].is_array()||points[i].size()!=2)throw std::runtime_error("生长曲线阶段格式无效");c.shape.points[i]={points[i][0].get<double>(),points[i][1].get<double>()};}
    const auto interpolation=saved.value("interpolation",std::string{"smoothstep"});
    if(interpolation=="smoothstep")runtime::migrate_growth_curve(c);else if(interpolation!="pchip")throw std::runtime_error("未知生长曲线插值格式");
    // 旧版的模板标记无法反映手工改动；保留已有阶段和实际增长，作为自定义形状载入。
    if(legacy){runtime::validate_growth_curve(c);runtime::mark_growth_shape_custom(c);}
  }
  runtime::validate_extension(v);return v;
}
J favorites(const std::optional<runtime::FavoriteState> &v){return v?J{{"nodes",v->nodes},{"fallback",v->fallback}}:J{};}
std::optional<runtime::FavoriteState> read_favorites(const J &j){if(j.is_null())return {};runtime::FavoriteState v;v.nodes=j.at("nodes").get<decltype(v.nodes)>();v.fallback=j.at("fallback").get<decltype(v.fallback)>();return v;}
size_t target_index(const Document &d,const std::string &id){for(size_t i=0;i<d.catalog.targets.size();++i)if(d.catalog.targets[i].id==id)return i;throw std::runtime_error("DUFEX 对象不存在："+id);}
std::shared_ptr<Document> load_source(const fs::path &source,const std::vector<fs::path> &roots,const std::function<void(const std::string &)> &progress,bool defer=false){
  diagnostics::Scope scope("source_document");
  auto d=std::make_shared<Document>();d->source_file=source;
  if(!source.empty()){
    {diagnostics::Scope phase("daz_scene");d->loaded=daz::load(source,{roots,false,defer});}
    std::vector<fs::path> resolved=roots;for(const auto &r:d->loaded.report["content_roots"])resolved.push_back(fs::u8path(r.get<std::string>()));
    {diagnostics::Scope phase("morph_catalog");d->catalog=daz::discover_morphs(d->loaded,resolved,progress,true);}
    {diagnostics::Scope phase("skeletons");d->skeletons=daz::load_skeletons(d->loaded);}
    {diagnostics::Scope phase("formulas");d->formulas=daz::enable_formulas(d->catalog,d->skeletons,&d->loaded.scene);}
  }
  return d;
}
void replay(Document &d,J operations,const std::vector<fs::path> &roots,const fs::path &folder,const std::function<void(const std::string &)> &progress,int depth=0){
  if(depth>32||!operations.is_array())throw std::runtime_error("DUFEX 场景结构无效");
  auto source_path=[&](const J &j){auto p=fs::u8path(j.get<std::string>());return p.empty()||p.is_absolute()?p:folder/p;};
  for(auto &op:operations){const auto kind=op.at("op").get<std::string>();
    diagnostics::Scope operation_scope(diagnostics::active?"replay/"+kind:std::string{});
    auto archive=d.loaded.archive;const auto key=op.value("archive",std::string{});if(!key.empty()){if(!d.archives.contains(key))throw std::runtime_error("场景操作缺少底稿："+key);archive=d.archives.at(key);}daz::DocumentScope source_scope(archive);
    if(kind=="append"){auto s=load_source(source_path(op.at("file")),roots,progress,true);s->archives=d.archives;replay(*s,std::move(op.at("operations")),roots,folder,progress,depth+1);op["operations"]=s->operations;append_document(d,std::move(*s),op.at("prefix"));}
    else if(kind=="city") {auto config=city::config_from_json(op.at("config"));if(config.directory.is_relative())config.directory=folder/config.directory;city::install(d,city::generate(config,op.at("id"),roots,progress),false);}
    else if(kind=="city_remove")city::remove(d,op.at("id"),false);
    else if(kind=="water")water::install(d,water::from_json(op.at("water")),false);
    else if(kind=="crowd")crowd::install(d,op.at("id"),op.at("base_z"),roots,false);
    else if(kind=="liquid"){
      auto system=liquid::from_json(op.at("liquid"));liquid::install(d,system,false);
      op["liquid"]=liquid::json(system);
    }
    else if(kind=="cloud")cloud::install(d,cloud::from_json(op.at("cloud")),false);
    else if(kind=="studio")ir::add_studio(d.loaded.scene);
    else if(kind=="remove"){auto v=initial_snapshot(d);remove_target(d,v,target_index(d,op.at("target")));}
    else if(kind=="remove_nodes"){auto v=initial_snapshot(d);remove_selection(d,v,{},op.at("nodes").get<std::vector<std::string>>());}
    else if(kind=="remove_light"){auto v=initial_snapshot(d);const auto id=op.at("id").get<std::string>();const auto found=std::find_if(v.lights.begin(),v.lights.end(),[&](const auto &l){return l.id==id;});if(found!=v.lights.end())remove_light(d,v,size_t(found-v.lights.begin()));}
    else if(kind=="attach")attach_import(d,target_index(d,op.at("first")),target_index(d,op.at("host")));
    else if(kind=="fit")fit_attachment(d,target_index(d,op.at("target")),op.at("host").get<std::string>().empty()?-1:int(target_index(d,op.at("host"))));
    else if(kind=="copy_outfit") {std::vector<size_t> clothing,hosts;for(const auto &id:op.at("clothing"))clothing.push_back(target_index(d,id));for(const auto &id:op.at("hosts"))hosts.push_back(target_index(d,id));auto snapshot=initial_snapshot(d);copy_outfit(d,snapshot,target_index(d,op.at("source")),clothing,hosts);}
    else if(kind=="copy_nodes"){auto snapshot=initial_snapshot(d);copy_selection(d,snapshot,{},op.at("nodes").get<std::vector<std::string>>(),{},op.at("children").get<bool>(),op.at("prefix").get<std::string>());}
    else if(kind=="prop_draft")restore_prop_draft(d,op);
    else if(kind=="static_prop"){auto snapshot=initial_snapshot(d);restore_static_prop(d,snapshot,op);}
    else if(kind=="split_prop"){auto snapshot=initial_snapshot(d);restore_split_prop(d,snapshot,op);}
    else if(kind=="materials")apply_materials(d,target_index(d,op.at("target")),daz::load(source_path(op.at("file")),{roots,false}));
    else if(kind=="surface_materials"||kind=="paste_material"||kind=="material_uv"){
      std::vector<MaterialSurface> surfaces;for(const auto &s:op.at("surfaces")){const auto &scene=d.loaded.scene;auto i=std::find_if(scene.instances.begin(),scene.instances.end(),[&](const auto &v){return v.id==s.at("instance").get<std::string>();});if(i==scene.instances.end())throw std::runtime_error("材质预设对象不存在");const auto &slots=scene.meshes.at(i->mesh).material_slots;auto slot=std::find(slots.begin(),slots.end(),s.at("slot").get<std::string>());if(slot==slots.end())throw std::runtime_error("材质预设表面不存在");surfaces.push_back({size_t(i-scene.instances.begin()),size_t(slot-slots.begin())});}
      auto snapshot=initial_snapshot(d);if(kind=="paste_material")paste_material(d,snapshot,op.at("material"),surfaces);else if(kind=="material_uv")change_material_uv(d,{op.at("uri"),op.at("owner"),op.at("label")},surfaces);else apply_surface_materials(d,snapshot,daz::load(source_path(op.at("file")),{roots,false}),surfaces);
    }
    else throw std::runtime_error("DUFEX 含未知场景操作："+kind);
  }
  d.operations=std::move(operations);
}
J structure(const Document &d){
  J result={{"nodes",J::object()},{"instances",J::object()},{"bindings",J::object()}};const auto &scene=d.loaded.scene;
  auto ref=[&](int i){return i<0?std::string{}:scene.instances.at(size_t(i)).id;};
  for(const auto &n:d.loaded.nodes)result["nodes"][n.id]={{"parent",n.parent},{"group",n.group},{"label",n.label},{"visible",n.visible}};
  for(const auto &i:scene.instances){const auto &mesh=scene.meshes.at(i.mesh);result["instances"][i.id]={{"prototype",ref(i.prototype)},{"graft",ref(i.graft_source)},{"shell",ref(i.shell_source)},{"shell_root",ref(i.shell_root)},{"shell_offset",i.shell_offset},{"instance_node",i.instance_node},{"instance_group",i.instance_group},{"vertices",mesh.positions.size()},{"polygons",mesh.source_polygon_count},{"curves",mesh.curves.size()},{"graft_pairs",mesh.graft_vertex_pairs},{"graft_masks",mesh.graft_hidden_polygons},{"shell_masks",mesh.shell_hidden_polygons}};}
  for(const auto &t:d.catalog.targets)result["bindings"][t.id]={{"parent",t.parent},{"fit",t.conform_target},{"collision",t.smoothing.collision_target},{"rigid",t.rigid_follow.target}};
  return result;
}
bool city_operations(const J &ops){for(const auto &op:ops){const auto kind=op.value("op",std::string{});if(kind=="city"||kind=="city_remove"||(kind=="append"&&city_operations(op.at("operations"))))return true;}return false;}
}
std::filesystem::path extension_path(std::filesystem::path p){p.replace_extension(".dufex");return p;}
J snapshot_json(const Document &d,const Snapshot &s,bool water_state){
  if(s.generation!=d.generation||s.values.size()!=d.catalog.targets.size()||s.poses.size()!=d.skeletons.skins.size())throw std::runtime_error("保存快照与场景不匹配");
  J j={{"objects",J::object()},{"poses",J::object()},{"subdivision",s.subdivision_levels},{"options",ir::options_json(s.options)},{"lights",J::array()}};
  if(s.view){for(float v:*s.view)if(!std::isfinite(v))throw std::runtime_error("观察相机数值无效");if((*s.view)[3]<=0)throw std::runtime_error("观察相机距离无效");j["view"]=*s.view;}
  if(s.view&&s.view_roll!=0){if(!std::isfinite(s.view_roll))throw std::runtime_error("观察相机滚转无效");j["view_roll"]=s.view_roll;}
  for(size_t t=0;t<s.values.size();++t){const auto &v=s.values[t];const auto &target=d.catalog.targets[t];runtime::validate_transform(v.transform);J m=J::object();
    for(size_t i=0;i<target.morphs.size();++i){const auto &p=target.morphs[i];if(p.alias_morph>=0||runtime::legacy_extension_channel(p.label)||(!p.evaluable&&!p.unsupported.empty()))continue;const auto value=v.morphs.at(i);if(!std::isfinite(value))throw std::runtime_error("Morph 值无效");if(value!=p.initial)m[p.id]=value;}
    if(!std::isfinite(v.forefoot_uniformity)||v.forefoot_uniformity<0||v.forefoot_uniformity>1)throw std::runtime_error("前掌统一权重必须在 0–100% 之间");
    if(v.follow_smoothing_iterations<0||v.torso_correction_iterations<0)throw std::runtime_error("服装跟随次数不能为负数");
    j["objects"][target.id]={{"transform",transform(v.transform)},{"visible",v.visible},{"selectable",v.selectable},{"graft_enabled",v.graft_enabled},{"local_shadow",v.local_shadow},{"forefoot_uniformity",v.forefoot_uniformity},{"disabled_deformation_regions",v.disabled_deformation_regions},{"morphs",m},{"unlimited",v.unlimited_morphs},{"ground_ratio",v.ground_alignment_ratio},{"ground_offset_cm",v.ground_alignment_offset_cm},{"ground_body_only",v.ground_alignment_body_only},{"extension",extension(v.extension)},{"favorites",favorites(v.favorites)},{"physics",runtime::physics_json(v.physics)}};
    if(!v.growth_morph_inputs.empty()){
      auto &inputs=j["objects"][target.id]["growth_morph_inputs"];
      for(const auto &[label,input]:v.growth_morph_inputs)inputs[label]={input.base,input.applied};
    }
    if(v.ragdoll!=runtime::RagdollSettings{})j["objects"][target.id]["ragdoll"]=runtime::ragdoll_json(v.ragdoll);
    if(v.micro_skin!=skin::defaults){
      auto &profile=j["objects"][target.id]["micro_skin"];
      profile={{"enabled",v.micro_skin.enabled},{"hair",v.micro_skin.hair}};
      for(const auto &field:skin::fields){
        const auto value=v.micro_skin.*field.value;
        if(!std::isfinite(value))throw std::runtime_error("皮肤微观参数必须是有限数");
        profile[field.key]=value;
      }
    }
    const auto &hd=v.hd_nipples;
    if(hd!=runtime::HdNippleSettings{}){
      runtime::validate_hd_nipples(hd);
      j["objects"][target.id]["hd_nipples"]={{"frames",hd.frames},{"frequency_hz",hd.frequency_hz},{"damping_ratio",hd.damping_ratio},{"play_frames",hd.play_frames}};
    }
    if(const auto &offsets=v.hd_graft_shape.offsets){
      runtime::validate_hd_graft_shape(v.hd_graft_shape,d.loaded.scene.meshes.at(d.loaded.scene.instances.at(target.instance).mesh));
      auto &points=j["objects"][target.id]["hd_graft_offsets_m"]=J::array();
      for(auto offset:*offsets)points.push_back(vec(offset));
    }
    if(runtime::growth_male(target))j["objects"][target.id]["extension"]["male_baby_version"]=1;
    j["objects"][target.id]["follow_smoothing_iterations"]=v.follow_smoothing_iterations;j["objects"][target.id]["torso_correction_iterations"]=v.torso_correction_iterations;
  }
  for(size_t i=0;i<s.poses.size();++i){const auto &skin=d.skeletons.skins[i];runtime::validate_pose(skin,s.poses[i]);J poses=J::object();for(size_t b=0;b<skin.joints.size();++b){const auto &p=s.poses[i][b];auto v=transform(p);v["center_offset_cm"]=vec(p.center_offset_cm);v["end_offset_cm"]=vec(p.end_offset_cm);v["orientation_offset_degrees"]=vec(p.orientation_offset_degrees);poses[skin.joints[b].id]=v;}j["poses"][skin.id]=poses;}
  for(const auto &l:s.lights)j["lights"].push_back({{"id",l.id},{"transform",l.transform.value},{"power",vec(l.power)},{"width",l.width},{"height",l.height},{"kind",int(l.kind)},{"angle",l.angle}});
  j["pins"]=J::array();for(const auto &p:s.pose_pins){const auto &skin=d.skeletons.skins.at(size_t(p.skin));j["pins"].push_back({{"skin",skin.id},{"joint",skin.joints.at(size_t(p.joint)).id},{"world",vec(p.world)},{"position",p.position},{"angle",p.angle},{"orientation",p.world_orientation.value}});}
  validate_material_overrides(d.loaded.scene,s.material_overrides);j["materials"]=s.material_overrides;
  validate_group_transforms(d,s.group_transforms);j["groups"]=J::object();for(const auto &[id,v]:s.group_transforms)j["groups"][id]=transform(v);
  validate_node_properties(d,s.node_properties);j["node_properties"]=J::object();for(const auto &[id,v]:s.node_properties)j["node_properties"][id]={{"visible",v.visible},{"selectable",v.selectable}};
  validate_instance_ground(d.loaded.scene,s.instance_ground);j["instance_ground"]=J::object();for(const auto &[id,v]:s.instance_ground)j["instance_ground"][id]={{"offset_m",v.offset_m},{"ratio",v.ratio},{"offset_cm",v.offset_cm},{"body_only",v.body_only}};
  if(water_state){j["waters"]=J::array();for(const auto &w:s.water_overrides)j["waters"].push_back(water::json(*w));}
  if(water_state)for(const auto &[id,c]:s.crowds)j["crowds"][id]=crowd::json(c);
  if(water_state&&!s.liquid_overrides.empty()) {
    j["liquids"]=J::array();
    for(const auto &[id,system]:s.liquid_overrides)j["liquids"].push_back(liquid::json(system));
  }
  if(water_state){j["clouds"]=J::array();for(const auto &v:s.cloud_overrides)j["clouds"].push_back(cloud::json(*v));}
  j["cities"]=city::json(s.city_views);j["control_favorites"]=favorites(s.control_favorites);j["parameter_settings"]=s.parameter_settings;return j;
}
void apply_snapshot_json(const Document &d,Snapshot &s,const J &j,J *compatibility){
  J migrated=J::array();
  std::vector<size_t> restore_growth,restore_baby_decay;
  cloud::Clouds clouds;for(const auto &value:j.value("clouds",J::array())){auto v=cloud::from_json(value);const auto *base=cloud::find(d.clouds,v->id);if(!base||cloud::find(clouds,v->id)||v->config.x!=base->config.x||v->config.y!=base->config.y||v->config.height!=base->config.height||v->config.thickness!=base->config.thickness)throw std::runtime_error("体积云快照引用无效");clouds.push_back(std::move(v));}
  water::Waters waters;for(const auto &value:j.value("waters",J::array())){auto w=water::from_json(value);const auto *base=water::find(d.waters,w->id);if(!base||water::find(waters,w->id)||w->config.x!=base->config.x||w->config.y!=base->config.y||w->config.level!=base->config.level)throw std::runtime_error("水体参数快照引用无效");waters.push_back(std::move(w));}
  auto next=s;
  next.liquid_overrides.clear();
  if(j.contains("crowds"))for(const auto &[id,value]:j.at("crowds").items()){
    if(!d.crowds.contains(id))throw std::runtime_error("人群体积引用无效");
    next.crowds[id]=crowd::from_json(value);
  }
  for(const auto &value:j.value("liquids",J::array())) {
    auto system=liquid::from_json(value);
    if(!d.liquids.contains(system.id)||!next.liquid_overrides.emplace(system.id,system).second)
      throw std::runtime_error("液体参数快照引用无效");
  }
  next.parameter_settings=j.value("parameter_settings",J::object()).get<runtime::ParameterSettingsState>();next.city_views=city::views_from_json(j.value("cities",J::object()));for(const auto &[id,v]:next.city_views)if(std::none_of(d.cities.begin(),d.cities.end(),[&](const auto &c){return c->id==id;}))throw std::runtime_error("城市视图引用无效");
  next.view.reset();if(j.contains("view")){next.view=j.at("view").get<std::array<float,6>>();for(float v:*next.view)if(!std::isfinite(v))throw std::runtime_error("观察相机数值无效");if((*next.view)[3]<=0)throw std::runtime_error("观察相机距离无效");}
  next.view_roll=next.view?j.value("view_roll",0.f):0.f;
  if(!std::isfinite(next.view_roll))throw std::runtime_error("观察相机滚转无效");
  next.group_transforms.clear();const auto groups=j.value("groups",J::object());for(const auto &[id,value]:groups.items())read_transform(next.group_transforms[id],value);validate_group_transforms(d,next.group_transforms);
  next.node_properties.clear();const auto node_states=j.value("node_properties",J::object());for(const auto &[id,v]:node_states.items())next.node_properties[id]={v.value("visible",true),v.value("selectable",true)};validate_node_properties(d,next.node_properties);
  for(const auto &[id,o]:j.at("objects").items()){const auto t=target_index(d,id);auto &v=next.values.at(t);const auto &target=d.catalog.targets[t];read_transform(v.transform,o.at("transform"));runtime::validate_transform(v.transform);v.visible=o.at("visible");v.extension=read_extension(o.at("extension"));v.ground_alignment_ratio=o.at("ground_ratio");if(!std::isfinite(v.ground_alignment_ratio))throw std::runtime_error("地面对齐比例无效");
    auto iterations=[&](const char *key,int fallback){const double n=o.value(key,double(fallback));if(!std::isfinite(n)||n<0||n>std::numeric_limits<int>::max()||n!=std::floor(n))throw std::runtime_error("服装跟随次数必须是非负整数");return int(n);};
    v.follow_smoothing_iterations=iterations("follow_smoothing_iterations",96);v.torso_correction_iterations=iterations("torso_correction_iterations",192);
    v.ground_alignment_offset_cm=o.value("ground_offset_cm",0.);v.ground_alignment_body_only=o.value("ground_body_only",false);if(!std::isfinite(v.ground_alignment_offset_cm))throw std::runtime_error("地面对齐偏移无效");
    v.graft_enabled=o.value("graft_enabled",true);
    v.local_shadow=o.value("local_shadow",false);
    v.forefoot_uniformity=o.value("forefoot_uniformity",0.f);if(!std::isfinite(v.forefoot_uniformity)||v.forefoot_uniformity<0||v.forefoot_uniformity>1)throw std::runtime_error("前掌统一权重必须在 0–100% 之间");
    v.disabled_deformation_regions=o.value("disabled_deformation_regions",std::set<std::string>{});
    v.growth_morph_inputs.clear();
    if(o.contains("growth_morph_inputs")){
      const auto &inputs=o.at("growth_morph_inputs");
      if(!inputs.is_object())throw std::runtime_error("DUFEX 局部形变底值格式无效");
      for(const auto &[label,pair]:inputs.items()){
        if(!pair.is_array()||pair.size()!=2)throw std::runtime_error("DUFEX 局部形变底值格式无效");
        const runtime::GrowthMorphInput input{pair.at(0).get<float>(),pair.at(1).get<float>()};
        if(!std::isfinite(input.base)||!std::isfinite(input.applied))throw std::runtime_error("DUFEX 局部形变底值超出范围");
        v.growth_morph_inputs.emplace(label,input);
      }
    }
    v.selectable=o.value("selectable",true);
    v.physics=runtime::physics_object_from_json(o.value("physics",J{}));
    v.ragdoll=runtime::ragdoll_from_json(o.value("ragdoll",J{}));
    v.micro_skin={};
    if(o.contains("micro_skin")){
      const auto &profile=o.at("micro_skin");
      v.micro_skin.enabled=profile.value("enabled",false);v.micro_skin.hair=profile.value("hair",true);
      for(const auto &field:skin::fields){
        auto &value=v.micro_skin.*field.value;
        value=profile.value(field.key,field.legacy?v.micro_skin.*field.legacy:value);
        if(!std::isfinite(value))throw std::runtime_error("无效的皮肤微观参数");
      }
      // 旧版为每个角色写入全部默认值。仅更新原来的默认振幅，保留手调值和显式的零。
      if(!profile.contains("wall_strength")){
        if(v.micro_skin.vaginal_folds_um==280)v.micro_skin.vaginal_folds_um=skin::defaults.vaginal_folds_um;
        if(v.micro_skin.vaginal_wrinkles_um==85)v.micro_skin.vaginal_wrinkles_um=skin::defaults.vaginal_wrinkles_um;
      }else if(!profile.contains("wall_outer_mix")){
        if(v.micro_skin.vaginal_folds_um==3200)v.micro_skin.vaginal_folds_um=skin::defaults.vaginal_folds_um;
        if(v.micro_skin.vaginal_wrinkles_um==350)v.micro_skin.vaginal_wrinkles_um=skin::defaults.vaginal_wrinkles_um;
      }
      if(!profile.contains("wall_bridge_span_mm")&&v.micro_skin.wall_strand_span_mm<=0)v.micro_skin.wall_bridge_span_mm=0;
    }
    v.hd_nipples={};
    v.hd_graft_shape={};
    if(o.contains("hd_graft_offsets_m")){
      const auto &points=o.at("hd_graft_offsets_m");
      const auto &mesh=d.loaded.scene.meshes.at(d.loaded.scene.instances.at(target.instance).mesh);
      if(!points.is_array()||points.size()!=mesh.positions.size())throw std::runtime_error("附件形变与网格顶点数量不一致");
      auto offsets=std::make_shared<std::vector<ir::Vec3>>();offsets->reserve(points.size());
      for(const auto &point:points)offsets->push_back(vector(point));
      v.hd_graft_shape={std::move(offsets)};runtime::validate_hd_graft_shape(v.hd_graft_shape,mesh);
    }
    if(o.contains("hd_nipples")){
      const auto &saved=o.at("hd_nipples");auto &hd=v.hd_nipples;
      const double frames=saved.value("frames",double(hd.frames));
      if(frames<1||frames>std::numeric_limits<int>::max()||frames!=std::floor(frames))throw std::runtime_error("HD nipples 物理帧数无效");
      hd.frames=int(frames);hd.frequency_hz=saved.value("frequency_hz",hd.frequency_hz);
      hd.damping_ratio=saved.value("damping_ratio",hd.damping_ratio);hd.play_frames=saved.value("play_frames",hd.play_frames);
      runtime::validate_hd_nipples(hd);
    }
    v.favorites=read_favorites(o.value("favorites",J{}));v.unlimited_morphs=o.at("unlimited").get<std::set<std::string>>();
    const bool male=runtime::growth_male(target);
    // 旧版男性可能保存了从未参与求值的 Baby 开关。
    const bool legacy_baby=male&&!o.at("extension").contains("male_baby_version");
    if(legacy_baby){v.extension.baby_enabled=false;v.extension.baby_scale_isolated=false;}
    const bool unavailable=male&&!runtime::growth_baby_morph(target);
    if(legacy_baby||unavailable){
      for(size_t i=0;i<target.morphs.size();++i)if(target.morphs[i].id.starts_with(runtime::male_baby_prefix))v.morphs[i]=target.morphs[i].initial;
      std::erase_if(v.unlimited_morphs,[](const auto &mid){return mid.starts_with(runtime::male_baby_prefix);});
    }
    bool skipped_baby=false;
    for(const auto &[mid,value]:o.at("morphs").items()){
      const double saved=value.get<double>();if(!std::isfinite(saved)||std::abs(saved)>std::numeric_limits<float>::max())throw std::runtime_error("DUFEX Morph 数值无效");
      if(unavailable&&mid.starts_with(runtime::male_baby_prefix)){skipped_baby=true;continue;}
      auto m=std::find_if(target.morphs.begin(),target.morphs.end(),[&](const auto &m){return m.id==mid;});
      if(m==target.morphs.end()){
        if(target.excluded_scene_morphs.contains(mid)){
          if(saved!=0)throw std::runtime_error("DUFEX 参数已归属其他对象，无法自动恢复非零值："+mid+"（对象："+id+"）");
          migrated.push_back({{"code","dufex_inactive_scene_morph"},{"target",id},{"id",mid},{"value",saved},{"message","已兼容旧存档中归属其他实例且已归零的重复 Morph"}});continue;
        }
        throw std::runtime_error("DUFEX 参数不存在："+mid+"（对象："+id+"）");
      }
      if(runtime::legacy_extension_channel(m->label))continue;
      v.morphs[size_t(m-target.morphs.begin())]=float(saved);
    }
    if(unavailable){
      const bool blended=v.extension.kind==runtime::ExtensionKind::growth&&v.extension.baby_blend&&runtime::growth_baby_weight(v.extension)>0;
      if(v.extension.baby_enabled||skipped_baby)migrated.push_back({{"code","g8m_baby_unavailable"},{"target",id},{"id",id},{"message","缺少男性 Baby 移植所需的资产，已恢复常规生长形态"}});
      v.extension.baby_enabled=false;
      if(blended)restore_growth.push_back(t);
    }else if(v.extension.kind==runtime::ExtensionKind::growth&&v.extension.baby_enabled&&v.extension.baby_scale_isolated&&
             v.extension.age!=v.extension.shape_age()&&!o.at("extension").contains("baby_age_version")){
      restore_baby_decay.push_back(t);
    }
    runtime::sync_aliases(target,v);
  }
  for(const auto &[id,poses]:j.at("poses").items()){const auto it=std::find_if(d.skeletons.skins.begin(),d.skeletons.skins.end(),[&](const auto &v){return v.id==id;});if(it==d.skeletons.skins.end())throw std::runtime_error("DUFEX 骨架不存在："+id);auto &out=next.poses.at(size_t(it-d.skeletons.skins.begin()));
    for(const auto &[bone,p]:poses.items()){auto b=std::find_if(it->joints.begin(),it->joints.end(),[&](const auto &v){return v.id==bone;});if(b==it->joints.end())throw std::runtime_error("DUFEX 骨骼不存在："+bone);auto &v=out.at(size_t(b-it->joints.begin()));read_transform(v,p);v.center_offset_cm=vector(p.at("center_offset_cm"));v.end_offset_cm=vector(p.at("end_offset_cm"));v.orientation_offset_degrees=vector(p.at("orientation_offset_degrees"));}runtime::validate_pose(*it,out);
  }
  // 骨骼输入全部恢复后再补偿配方的根缩放，与正常生长编辑使用相同的实际 Scale。
  for(auto t:restore_baby_decay)if(migrate_baby_decay(d,next,t)){
    const auto &id=d.catalog.targets.at(t).id;
    migrated.push_back({{"code","baby_decay_age"},{"id",id},{"target",id},{"message","已按当前年龄修正旧版婴儿期衰减"}});
  }
  for(auto t:restore_growth){const bool disabled=next.values[t].extension.growth_disabled;next.values[t].extension.growth_disabled=false;edit_growth(d,next,t,next.values[t].extension);next.values[t].extension.growth_disabled=disabled;}
  // 旧版快照未保存头灯，沿用底稿中 General Render 的开关。
  next.options=ir::options_from_json(j.at("options"),ir::number(d.loaded.scene.options.environment,"Auto Headlamp",1));
  next.subdivision_levels=j.at("subdivision").get<std::map<std::string,int>>();for(const auto &[id,l]:next.subdivision_levels)if(l<0||l>6)throw std::runtime_error("DUFEX 细分等级无效");
  next.lights.clear();std::set<std::string> ids;for(const auto &l:j.at("lights")){ir::AreaLight v;v.id=l.at("id");if(!ids.insert(v.id).second)throw std::runtime_error("DUFEX 灯光身份重复");v.transform.value=l.at("transform").get<std::array<float,12>>();for(auto x:v.transform.value)if(!std::isfinite(x))throw std::runtime_error("DUFEX 灯光变换无效");v.power=vector(l.at("power"));v.width=l.at("width");v.height=l.at("height");v.angle=l.at("angle");const int kind=l.at("kind");if(kind<0||kind>3||!std::isfinite(v.width)||v.width<=0||!std::isfinite(v.height)||v.height<=0||!std::isfinite(v.angle))throw std::runtime_error("DUFEX 灯光参数无效");v.kind=ir::LightKind(kind);next.lights.push_back(v);}
  next.pose_pins.clear();for(const auto &p:j.value("pins",J::array())){auto skin=std::find_if(d.skeletons.skins.begin(),d.skeletons.skins.end(),[&](const auto &v){return v.id==p.at("skin").get<std::string>();});if(skin==d.skeletons.skins.end())throw std::runtime_error("固定关节的角色不存在");auto joint=std::find_if(skin->joints.begin(),skin->joints.end(),[&](const auto &v){return v.id==p.at("joint").get<std::string>();});if(joint==skin->joints.end())throw std::runtime_error("固定关节不存在");runtime::PosePin pin;pin.skin=int(skin-d.skeletons.skins.begin());pin.joint=int(joint-skin->joints.begin());pin.world=vector(p.at("world"));pin.position=p.at("position");pin.angle=p.at("angle");pin.world_orientation.value=p.at("orientation").get<std::array<float,12>>();for(auto v:pin.world_orientation.value)if(!std::isfinite(v))throw std::runtime_error("固定角度无效");next.pose_pins.push_back(pin);}
  next.material_overrides=j.value("materials",J::object()).get<MaterialOverrides>();validate_material_overrides(d.loaded.scene,next.material_overrides);
  const auto instance_ground=j.value("instance_ground",J::object());next.instance_ground.clear();for(const auto &[id,v]:instance_ground.items())next.instance_ground[id]={v.at("offset_m").get<double>(),v.at("ratio").get<double>(),v.value("offset_cm",0.),v.value("body_only",false)};validate_instance_ground(d.loaded.scene,next.instance_ground);
  next.cloud_overrides=std::move(clouds);next.water_overrides=std::move(waters);next.control_favorites=read_favorites(j.value("control_favorites",J{}));s=std::move(next);if(compatibility)*compatibility=std::move(migrated);
}
J scene_extension_json(const Document &d,const Snapshot &s){
  J j={{"schema","daz-fast-viewer-scene-extension"},{"version",1},{"source",path_string(d.source_file)},{"operations",d.operations},{"state",snapshot_json(d,s)},{"archives",J::object()}};
  for(const auto &[id,a]:d.archives)j["archives"][id]=a->json();
  if(d.loaded.archive){const auto id=d.loaded.archive->identity();j["archives"][id]=d.loaded.archive->json();j["source_archive"]=id;}
  if(d.loaded.report.is_object())j["content_roots"]=d.loaded.report.value("content_roots",J::array());return j;
}
bool legacy_scene_extension(const Document &d){return !d.cities.empty()||city_operations(d.operations);}
void save_scene_extension(const fs::path &file,const Document &d,const Snapshot &s){
  const auto destination=fs::absolute(file).lexically_normal();auto ext=destination.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),::towlower);if(ext!=L".dufex")throw std::runtime_error("扩展文件必须使用 .dufex 后缀");
  if(!d.source_file.empty()&&daz::source_key(destination)==daz::source_key(d.source_file))throw std::runtime_error("不能覆盖源场景");
  J j=scene_extension_json(d,s);const bool legacy=legacy_scene_extension(d);
  if(!legacy){if(!d.source_file.empty()&&!d.loaded.archive)throw std::runtime_error("缺少已加载场景的完整底稿，请重新打开后保存");j["version"]=2;j["structure"]=structure(d);j["state"].erase("cities");for(auto &o:j["state"]["objects"])o.erase("physics");}
  const auto body=daz::gzip_document(j.dump());auto temporary=destination;temporary+=L".tmp-"+std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count());
  try{std::ofstream stream(temporary,std::ios::binary|std::ios::trunc);stream.write(body.data(),std::streamsize(body.size()));stream.flush();if(!stream)throw std::runtime_error("扩展文件写入失败");stream.close();if(!stream)throw std::runtime_error("扩展文件关闭失败");
#ifdef _WIN32
    if(!MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("扩展文件原子替换失败");
#else
    fs::rename(temporary,destination);
#endif
  }catch(...){std::error_code ec;fs::remove(temporary,ec);throw;}
}
RestoredScene load_scene_extension(const fs::path &file,const std::vector<fs::path> &roots,uint64_t generation,const std::function<void(const std::string &)> &progress){
  const auto j=J::parse(daz::document_bytes(file));
  return restore_scene_extension(j,fs::absolute(file).parent_path(),roots,generation,progress);
}
RestoredScene restore_scene_extension(const J &j,const fs::path &folder,const std::vector<fs::path> &roots,uint64_t generation,const std::function<void(const std::string &)> &progress){
  diagnostics::Scope scope("restore_scene");
  const auto version=j.at("version").get<int>();if(j.at("schema")!="daz-fast-viewer-scene-extension"||(version!=1&&version!=2))throw std::runtime_error("不支持的 DUFEX 格式或版本");
  if(version==2&&city_operations(j.at("operations")))throw std::runtime_error("DUFEX v2 尚未包含城市 PCG 序列化");
  std::map<std::string,std::shared_ptr<daz::SourceArchive>> archives;const auto archive_data=j.value("archives",J::object());for(const auto &[id,value]:archive_data.items())archives[id]=daz::SourceArchive::read(value);
  const auto key=j.value("source_archive",std::string{});if(!key.empty()&&!archives.contains(key))throw std::runtime_error("场景根底稿不存在");
  daz::DocumentScope source_scope(key.empty()?nullptr:archives.at(key));
  auto source=fs::u8path(j.at("source").get<std::string>());if(!source.empty()&&source.is_relative())source=folder/source;
  if(version==2&&!source.empty()&&(key.empty()||!archives.at(key)->find(source)))throw std::runtime_error("DUFEX v2 缺少完整场景底稿");
  auto resolved=roots;for(const auto &r:j.value("content_roots",J::array())){auto p=fs::u8path(r.get<std::string>());if(fs::is_directory(p)&&std::find(resolved.begin(),resolved.end(),p)==resolved.end())resolved.push_back(p);}
  auto d=load_source(source,resolved,progress);d->archives=std::move(archives);d->generation=generation;replay(*d,j.at("operations"),resolved,folder,progress);
  if(version==2&&structure(*d)!=j.at("structure"))throw std::runtime_error("场景结构或依赖资产已变化，无法完整恢复保存的关系");
  auto s=initial_snapshot(*d);J compatibility;apply_snapshot_json(*d,s,j.at("state"),&compatibility);
  for(const auto &entry:compatibility){d->loaded.report["warnings"].push_back(entry);if(progress)progress(entry.at("message").get<std::string>()+"："+entry.at("id").get<std::string>());}
  if(!daz::resolve_environment_map(s.options,source.empty()?folder/"scene.dufex":source,resolved)){
    const auto *map=ir::option(s.options.environment,"Environment Map");
    const auto message="未找到环境贴图："+(map?map->image_uri:std::string{});
    d->loaded.report["warnings"].push_back({{"code","environment_map_missing"},{"id",s.options.environment.id},{"message",message}});if(progress)progress(message);
  }
  // 复制材质操作和手动覆盖保存的是文件路径，也必须适应内容库盘符迁移。
  auto relocate=[&](fs::path &path){std::error_code ec;if(path.empty()||fs::is_regular_file(path,ec))return;for(const auto &candidate:daz::relocated_library_paths(path,resolved))if(fs::is_regular_file(candidate,ec)){path=fs::weakly_canonical(candidate);return;}};
  for(auto &texture:d->loaded.scene.textures){relocate(texture.file);for(auto &layer:texture.layers)relocate(layer.file);}
  auto relocate_json=[&](J &value){auto p=fs::u8path(value.get<std::string>());relocate(p);value=path_string(p);};
  for(auto &[instance,surfaces]:s.material_overrides)for(auto &[slot,patch]:surfaces)for(auto &[id,value]:patch)
    if(material_parameter(id).kind==MaterialParameter::texture&&value.is_object()){
      relocate_json(value.at("file"));if(value.contains("layers"))for(auto &layer:value.at("layers"))relocate_json(layer.at("file"));
    }
  for(const auto &[id,system]:s.liquid_overrides)liquid::install(*d,system);
  s.liquid_overrides.clear();
  for(const auto &w:s.water_overrides)water::install(*d,w);s.water_overrides.clear();for(const auto &v:s.cloud_overrides)cloud::install(*d,v);s.cloud_overrides.clear();normalize_object_extensions(*d,s);d->loaded.scene.lights=s.lights;release_load_data(*d);return {std::move(d),std::move(s)};
}
}
