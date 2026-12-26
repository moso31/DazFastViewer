#include "editor/object_extension.h"
#include "editor/node_properties.h"
#include "runtime/decimal_float.h"
#include <cmath>

namespace dfv::editor {
namespace {
int skin_index(const Document &d,size_t target){const auto i=d.catalog.targets.at(target).instance;for(size_t s=0;s<d.skeletons.skins.size();++s)if(d.skeletons.skins[s].instance==i)return int(s);return -1;}
double root_scale(runtime::FormulaRuntime &formula,const Document &d,const Snapshot &snapshot,size_t t,const runtime::Properties &p,bool validate_scales=false){
  const auto &g=d.formulas.graphs.at(t);if(g.skin<0)return 1;const auto &skin=d.skeletons.skins.at(g.skin);const auto &poses=snapshot.poses.at(g.skin);
  runtime::configure_growth_formulas(formula,runtime::growth_baby_scale_formulas(d.catalog.targets[t],g),p.extension,runtime::growth_male_scale_formulas(d.catalog.targets[t],g));
  auto component=[](ir::Vec3 v,uint32_t a){return a==0?v.x:a==1?v.y:v.z;};
  for(size_t c=0;c<g.channels.size();++c){const auto &b=g.channels[c].binding;double value=0;
    if(b.property==runtime::Property::morph){if(g.morph_channels.at(b.index)!=int(c))continue;value=p.morphs.at(b.index);formula.set_unlimited(uint32_t(c),p.unlimited_morphs.contains(d.catalog.targets[t].morphs.at(b.index).id));}
    else{const auto &v=poses.at(b.index);const auto &j=skin.joints.at(b.index);switch(b.property){
      case runtime::Property::translation:value=component(v.translation_cm,b.axis);break;
      case runtime::Property::rotation:value=component(v.rotation_degrees,b.axis);break;
      case runtime::Property::scale:value=component(v.scale,b.axis);break;
      case runtime::Property::general_scale:value=v.general_scale*(b.index==0?skin.root_general_scale:1);break;
      case runtime::Property::center:value=component(j.center_cm,b.axis)+component(v.center_offset_cm,b.axis);break;
      case runtime::Property::end:value=component(j.end_cm,b.axis)+component(v.end_offset_cm,b.axis);break;
      case runtime::Property::orientation:value=component(j.orientation_degrees,b.axis)+component(v.orientation_offset_degrees,b.axis);break;
      default:break;
    }}formula.set(uint32_t(c),value);
  }
  formula.evaluate();
  if(validate_scales)for(size_t c=0;c<g.channels.size();++c){const auto p=g.channels[c].binding.property;
    if((p==runtime::Property::scale||p==runtime::Property::general_scale)&&(!std::isfinite(formula.values()[c])||formula.values()[c]<=0))throw std::runtime_error("本次生长会使骨骼缩放无效，已保留原值");
  }
  for(size_t c=0;c<g.channels.size();++c)if(g.channels[c].binding.property==runtime::Property::general_scale&&g.channels[c].binding.index==0)return runtime::decimal_derived_float(formula.values()[c]);
  return runtime::decimal_derived_float(skin.root_general_scale*poses.at(0).general_scale);
}
class MeasurementContext {
  const Document *document_=nullptr;size_t target_=0;bool character_=false;
  ir::Scene scene_;std::vector<runtime::Target> targets_;std::vector<runtime::Skin> skins_;std::vector<runtime::FormulaGraph> graphs_;
  std::unique_ptr<runtime::DeformationRuntime> runtime_;std::unique_ptr<runtime::WeightTopology> topology_;
  runtime::Properties previous_;std::vector<std::vector<runtime::JointPose>> previous_poses_;
  runtime::WeightResult cached_;bool cached_valid_=false;
  std::optional<ir::Transform> previous_world_;
  std::shared_ptr<const std::vector<ir::Vec3>> previous_positions_;
public:
  runtime::WeightResult measure(const Document &d,const Snapshot &snapshot,size_t target,std::optional<ir::Transform> world={},std::shared_ptr<const std::vector<ir::Vec3>> positions={},bool inspect=false){
    const bool character=snapshot.values.at(target).extension.kind==runtime::ExtensionKind::growth;
    if(document_!=&d||target_!=target||character_!=character){
      runtime_.reset();topology_.reset();cached_valid_=false;scene_={};targets_={d.catalog.targets.at(target)};auto &t=targets_[0];
      const auto &instance=d.loaded.scene.instances.at(t.instance);scene_.meshes={d.loaded.scene.meshes.at(instance.mesh)};scene_.meshes[0].subdivision={};scene_.meshes[0].graft_vertex_pairs.clear();scene_.meshes[0].graft_hidden_polygons.clear();scene_.meshes[0].graft_target_vertices=0;
      scene_.instances={instance};scene_.instances[0].mesh=0;scene_.instances[0].graft_source=-1;scene_.instances[0].shell_source=-1;scene_.instances[0].shell_root=-1;scene_.instances[0].prototype=-1;
      t.instance=0;t.parent.clear();t.ancestors.clear();t.conform_target.clear();t.rigid_follow={};t.smoothing.enabled=false;t.attachment_bind_rest=false;
      if(character){t.push_modifiers.clear();scene_.meshes[0].hidden_polygons.clear();}
      skins_.clear();const auto s=skin_index(d,target);if(s>=0){skins_={d.skeletons.skins[size_t(s)]};skins_[0].instance=0;}
      graphs_={d.formulas.graphs.at(target)};graphs_[0].skin=s>=0?0:-1;
      topology_=std::make_unique<runtime::WeightTopology>(scene_.meshes[0]);runtime_=std::make_unique<runtime::DeformationRuntime>(scene_,targets_,skins_,graphs_);document_=&d;target_=target;character_=character;
    }
    auto value=snapshot.values.at(target);runtime::validate_extension(value.extension);
    // 普通物体直接使用渲染工作线程发布的基础网格副本，包含服装跟随、骨骼与刚性附件结果。
    if(!character&&positions&&world){
      if(!cached_valid_||positions!=previous_positions_||world!=previous_world_)cached_=topology_->measure(*positions,*world,false,value.extension.density);
      previous_positions_=std::move(positions);previous_world_=world;cached_valid_=true;auto result=cached_;result.coefficient=value.extension.density/1000;result.kg=result.liters*result.coefficient;return result;
    }
    std::vector<std::vector<runtime::JointPose>> poses;const auto s=skin_index(d,target);if(s>=0)poses={snapshot.poses.at(s)};
    const auto &a=value.transform,&b=previous_.transform;
    const bool same=cached_valid_&&value.morphs==previous_.morphs&&value.unlimited_morphs==previous_.unlimited_morphs&&poses==previous_poses_&&a.translation_cm==b.translation_cm&&a.rotation_degrees==b.rotation_degrees&&a.scale==b.scale&&a.general_scale==b.general_scale&&value.extension.kind==previous_.extension.kind&&value.extension.age==previous_.extension.age&&value.extension.strength==previous_.extension.strength&&value.extension.baby_scale_isolated==previous_.extension.baby_scale_isolated&&value.extension.male_scale_isolated==previous_.extension.male_scale_isolated;
    if(same&&world==previous_world_&&(!inspect||!character||cached_.inspection)){auto result=cached_;if(!character){result.coefficient=value.extension.density/1000;result.kg=result.liters*result.coefficient;}return result;}
    previous_=value;previous_poses_=poses;previous_world_=world;cached_valid_=false;
    const auto &loaded_world=d.loaded.scene.instances.at(d.catalog.targets.at(target).instance).transform;
    const auto unparented=runtime::parameter_transform(value.transform,targets_[0],loaded_world)*loaded_world;
    std::vector<std::string> missing;
    if(character){
      if(s<0)throw std::runtime_error("当前角色缺少可测量骨架");
      const auto actual=runtime_->resolve_poses({value},poses).at(0).at(0);
      poses[0].assign(skins_[0].joints.size(),{});poses[0][0]=snapshot.poses.at(s).at(0);poses[0][0].translation_cm={};poses[0][0].rotation_degrees={};
      // 测量当前 Morph 的原皮；生长预设只在编辑年龄／体格时应用，不能在测量时覆盖。
      const auto measured=runtime_->resolve_poses({value},poses).at(0).at(0);
      if(actual.general_scale<=0||measured.general_scale<=0||actual.scale.x<=0||actual.scale.y<=0||actual.scale.z<=0||measured.scale.x<=0||measured.scale.y<=0||measured.scale.z<=0)throw std::runtime_error("测量需要正数根节点缩放");
      value.transform.general_scale*=actual.general_scale/measured.general_scale;
      value.transform.scale.x*=actual.scale.x/measured.scale.x;value.transform.scale.y*=actual.scale.y/measured.scale.y;value.transform.scale.z*=actual.scale.z/measured.scale.z;
    }
    runtime_->evaluate({value},poses);const auto measurement_world=world?*world*ir::inverse(unparented)*scene_.instances[0].transform:scene_.instances[0].transform;
    std::vector<ir::Vec3> rest_positions;
    if(character){auto rest=runtime_->effective_poses().at(0);for(auto &joint:rest)joint.rotation_degrees={};rest[0].translation_cm={};rest_positions=runtime::deform(skins_[0],rest,runtime_->skin_source(0));}
    // Pose Control 的 ERC 也可能重新写入旋转；最终测量使用归零旋转的骨架，保留体型缩放与骨长调整。
    auto result=topology_->measure(character?rest_positions:scene_.meshes[0].positions,measurement_world,character,value.extension.density,inspect);
    result.object_label=d.catalog.targets[target].label;
    result.missing_morphs=std::move(missing);
    cached_=result;cached_valid_=true;return result;
  }
};
}
bool growth_character(const Document &d,size_t t){
  const auto instance=d.catalog.targets.at(t).instance;const int index=skin_index(d,t);
  if(index<0||!d.catalog.targets[t].conform_target.empty())return false;
  for(const auto &o:d.loaded.objects)if(o.instance==instance){
    if(!o.figure||!o.conform_target.empty())return false;
    if(!o.content_type.empty()&&o.content_type!="Actor"&&!o.content_type.starts_with("Actor/"))return false;
  }
  // 部分可动道具也标为 Actor；生长表只适用于具备完整人形骨架的角色。
  const auto &skin=d.skeletons.skins[size_t(index)];
  auto has=[&](std::initializer_list<const char *> names){for(const auto &j:skin.joints)for(auto name:names)if(j.id==name||j.name==name)return true;return false;};
  return has({"hip","pelvis"})&&has({"head"})&&has({"lHand","l_hand"})&&has({"rHand","r_hand"})&&has({"lFoot","l_foot"})&&has({"rFoot","r_foot"});
}
bool has_active_growth_genitalia(const Document &d,const Snapshot &s,size_t host){
  const auto &target=d.catalog.targets.at(host);
  if(!runtime::growth_male(target))return false;
  for(const auto graft:geograft_targets(d,host)){
    const int skin=d.formulas.graphs.at(graft).skin;
    if(skin<0||!s.values.at(graft).graft_enabled)continue;
    const auto &instance=d.loaded.scene.instances.at(d.catalog.targets[graft].instance);
    if(runtime::growth_genitalia_joints(target,instance,d.skeletons.skins.at(size_t(skin))))return true;
  }
  return false;
}
void normalize_object_extensions(const Document &d,Snapshot &s){
  for(size_t t=0;t<s.values.size();++t){
    auto &v=s.values[t];
    if(v.extension.kind==runtime::ExtensionKind::growth&&!growth_character(d,t))v.extension.kind=runtime::ExtensionKind::density;
    if(water::find(d.waters,d.catalog.targets[t].id))v.selectable=false;
  }
}
bool updates_growth_morphs(const runtime::ObjectExtension &old,const runtime::ObjectExtension &next,bool apply_shape){
  const bool baby_edit=next.baby_enabled!=old.baby_enabled||next.baby_blend!=old.baby_blend||
    next.baby_strength!=old.baby_strength||next.baby_begin!=old.baby_begin||next.baby_end!=old.baby_end;
  // 只改婴儿期设置且前后均无贡献时，保留手调形体、实际缩放和待应用参数。
  if(baby_edit&&next.same_body_controls(old)&&next.age==old.age&&next.fixed_shape_age==old.fixed_shape_age&&
     next.curve==old.curve&&next.kind==old.kind&&runtime::growth_baby_weight(old)==0&&runtime::growth_baby_weight(next)==0)return false;
  if(next.fixed_shape_age)return apply_shape&&(!next.same_body_controls(old)||baby_edit);
  return apply_shape||(next.curve.enabled&&next.curve.planned_age!=old.curve.planned_age&&
    std::min(next.age,next.curve.planned_age)!=std::min(old.age,old.curve.planned_age));
}
std::vector<std::string> edit_growth(const Document &d,Snapshot &snapshot,size_t t,runtime::ObjectExtension next,bool apply_shape,double scale_step){
  runtime::validate_extension(next);if(!growth_character(d,t))throw std::runtime_error("请选择角色本体或其骨骼");
  const auto &old=snapshot.values.at(t);
  const auto scope=runtime::growth_edit_scope(old.extension,next);
  if(!scope.whole_body()&&apply_shape&&!next.growth_disabled&&scale_step==0){
    // 局部偏移首次编辑也叠加在当前角色上，保留导入形体、骨骼缩放与其他部位的旧参数。
    auto value=old;value.extension=next;auto missing=runtime::apply_growth(d.catalog.targets.at(t),value,scope);
    runtime::FormulaRuntime formula(d.formulas.graphs.at(t));root_scale(formula,d,snapshot,t,value,true);
    snapshot.values[t]=std::move(value);return missing;
  }
  next.baby_scale_isolated=old.extension.baby_scale_isolated||next.baby_scale_isolated;
  const bool curve_scale_changed=next.curve.enabled&&!runtime::same_growth_scale(next.curve,old.extension.curve);
  const bool update_morphs=updates_growth_morphs(old.extension,next,apply_shape);
  const bool active_edit=update_morphs||curve_scale_changed||scale_step!=0||next.age!=old.extension.age;
  next.male_scale_isolated=old.extension.male_scale_isolated||next.male_scale_isolated||(active_edit&&!next.growth_disabled&&!next.fixed_shape_age&&next.curve.enabled&&runtime::growth_male(d.catalog.targets.at(t)));
  if(next.growth_disabled){
    if(active_edit)throw std::runtime_error("当前角色已禁用生长功能");
    snapshot.values[t].extension=std::move(next);return {};
  }
  auto value=old;value.extension=next;std::vector<std::string> missing;
  // 关闭曲线或编辑未启用的曲线只保存参数，避免把现有 Scale 再做一遍浮点换算。
  if(!active_edit&&next.male_scale_isolated==old.extension.male_scale_isolated){snapshot.values[t].extension=std::move(next);return missing;}
  if(update_morphs)missing=runtime::apply_growth(d.catalog.targets.at(t),value);
  else if(next.fixed_shape_age&&next.baby_enabled&&next.age!=old.extension.age)
    runtime::refresh_baby_decay(d.catalog.targets.at(t),value,runtime::growth_baby_weight(old.extension));
  runtime::FormulaRuntime formula(d.formulas.graphs.at(t));
  const double base_before=root_scale(formula,d,snapshot,t,old),base_after=root_scale(formula,d,snapshot,t,value,true);
  const double before=runtime::decimal_derived_double(base_before*old.transform.general_scale*100);
  if(next.curve.enabled&&scale_step!=0)throw std::runtime_error("使用生长曲线时请编辑曲线，旧每年增长按钮不可用");
  const double after=next.curve.enabled?runtime::growth_curve_scale(next.curve,next.age):
    runtime::decimal_derived_double(before+next.sensitivity*(next.age-old.extension.age+scale_step));
  if(before<=0||after<=0||base_after<=0||!std::isfinite(before)||!std::isfinite(after)||!std::isfinite(base_after))throw std::runtime_error("本次生长会使缩放小于或等于零或超出有效范围，已保留原值");
  value.transform.general_scale=after/(base_after*100);
  if(!next.curve.enabled&&!next.fixed_shape_age){
    double origin_y=0;for(const auto &o:d.loaded.objects)if(o.instance==d.catalog.targets[t].instance){origin_y=o.translation_cm.y;break;}
    value.transform.translation_cm.y=float((origin_y+old.transform.translation_cm.y)*after/before-origin_y);
  }
  runtime::validate_transform(value.transform);snapshot.values[t]=std::move(value);return missing;
}
bool migrate_baby_decay(const Document &d,Snapshot &snapshot,size_t t){
  auto &saved=snapshot.values.at(t);
  auto legacy=saved.extension;
  // 旧版用形体年龄计算 Baby。只修正旧公式留下的输入，手工修改过的控制器保持原值。
  legacy.age=legacy.shape_age();
  auto value=saved;
  if(!runtime::refresh_baby_decay(d.catalog.targets.at(t),value,runtime::growth_baby_weight(legacy)))return false;
  runtime::FormulaRuntime formula(d.formulas.graphs.at(t));
  const double before=root_scale(formula,d,snapshot,t,saved),after=root_scale(formula,d,snapshot,t,value,true);
  if(before!=after)value.transform.general_scale*=before/after;
  runtime::validate_transform(value.transform);
  saved=std::move(value);
  return true;
}
void multiply_growth_scale(const Document &d,Snapshot &snapshot,size_t t,bool divide){
  if(!growth_character(d,t))throw std::runtime_error("请选择角色本体或其骨骼");
  auto value=snapshot.values.at(t);const auto &settings=value.extension;runtime::validate_extension(settings);
  if(settings.growth_disabled)throw std::runtime_error("当前角色已禁用生长功能");
  runtime::FormulaRuntime formula(d.formulas.graphs.at(t));const double base=root_scale(formula,d,snapshot,t,value);
  double percent=runtime::decimal_derived_double(base*value.transform.general_scale*100);
  percent=runtime::decimal_derived_double(divide?percent/settings.scale_multiplier:percent*settings.scale_multiplier);
  if(settings.scale_round){
    const double unit=std::pow(10.0,settings.scale_round_exponent);
    if(!std::isfinite(unit))throw std::runtime_error("取整位数超出当前 Scale 的有效范围，已保留原值");
    const double quotient=percent/unit;
    // 十进制输入在二进制乘除后可能略低于 .5，补偿舍入边界的浮点误差。
    percent=std::round(quotient+std::abs(quotient)*std::numeric_limits<double>::epsilon()*2)*unit;
  }
  if(!std::isfinite(percent)||percent<=0||base<=0)throw std::runtime_error("本次倍率或取整会产生无效 Scale，已保留原值");
  value.transform.general_scale=percent/(base*100);runtime::validate_transform(value.transform);
  snapshot.values[t]=std::move(value);
}
std::vector<size_t> global_growth_targets(const Document &d,const Snapshot &s){
  std::vector<size_t> result;
  if(d.catalog.targets.empty()||s.values.size()!=d.catalog.targets.size())return result;
  // 工具栏定时刷新。纯建筑、植被等场景无需逐次展开整个层次和显隐关系。
  if(std::none_of(s.values.begin(),s.values.end(),[](const auto &v){
    return v.extension.kind==runtime::ExtensionKind::growth&&!v.extension.growth_disabled;
  }))return result;
  const auto values=scene_properties(d,s);
  const auto visible=runtime::effective_visibility(d.catalog.targets,runtime::visibility_children(d.loaded.scene,d.catalog.targets),values);
  for(size_t t=0;t<d.catalog.targets.size();++t){
    const auto &ext=s.values[t].extension;
    if(visible[t]&&ext.kind==runtime::ExtensionKind::growth&&!ext.growth_disabled&&growth_character(d,t))result.push_back(t);
  }
  return result;
}
GlobalAgeEditResult edit_global_age(const Document &d,Snapshot &snapshot,double delta){
  if(!std::isfinite(delta)||delta==0)throw std::runtime_error("全局年龄步进增量无效");
  const auto targets=global_growth_targets(d,snapshot);
  GlobalAgeEditResult result;
  if(targets.empty())return result;
  auto candidate=snapshot;
  for(const size_t t:targets){
    auto next=candidate.values[t].extension;
    const double target_age=std::max(0.0,runtime::decimal_derived_double(next.age+delta));
    if(target_age==next.age)continue;
    next.age=target_age;
    try{
      auto missing=edit_growth(d,candidate,t,next,true,0);
      result.edited.push_back(t);
      if(!missing.empty())result.missing.emplace_back(t,std::move(missing));
    }catch(const std::exception &e){
      const auto &target=d.catalog.targets[t];
      throw std::runtime_error((target.label.empty()?target.id:target.label)+"："+e.what());
    }
  }
  // 保持 snapshot.values 和 poses 原地存储有效，避免参数面板已绑定的只读引用悬空。
  for(const size_t t:result.edited)snapshot.values[t]=std::move(candidate.values[t]);
  return result;
}
runtime::WeightResult measure_object(const Document &d,const Snapshot &s,size_t t,std::optional<ir::Transform> world,bool inspect){MeasurementContext c;return c.measure(d,s,t,world,{},inspect);}
ObjectMeasurement make_object_measurement(std::shared_ptr<const Document> document,size_t target){
  auto context=std::make_shared<MeasurementContext>();
  return [document=std::move(document),target,context](const Snapshot &s,std::optional<ir::Transform> world){return context->measure(*document,s,target,world);};
}
MeasurementService::MeasurementService():worker_([this](std::stop_token stop){
  MeasurementContext context;std::shared_ptr<const Document> active;
  while(!stop.stop_requested()){Request request;{std::unique_lock lock(mutex_);if(!ready_.wait(lock,stop,[&]{return pending_.serial!=0;}))return;request=std::move(pending_);pending_={};}
    active=request.document;if(!active){context=MeasurementContext{};continue;}
    Result r;r.serial=request.serial;try{r.weight=context.measure(*active,request.snapshot,request.target,request.world,request.positions,true);}catch(const std::exception &e){r.error=e.what();}
    {std::lock_guard lock(mutex_);if(!pending_.serial)result_=std::move(r);}
  }
}){}
MeasurementService::~MeasurementService(){worker_.request_stop();ready_.notify_all();}
void MeasurementService::request(uint64_t serial,std::shared_ptr<const Document> d,Snapshot s,size_t target,std::optional<ir::Transform> world,std::shared_ptr<const std::vector<ir::Vec3>> positions){std::lock_guard lock(mutex_);pending_={serial,std::move(d),std::move(s),target,world,std::move(positions)};ready_.notify_all();}
MeasurementService::Result MeasurementService::result(){std::lock_guard lock(mutex_);return result_;}
}
