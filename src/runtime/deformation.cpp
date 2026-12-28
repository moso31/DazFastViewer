#include "runtime/deformation.h"
#include "runtime/geometry_shell.h"
#include "diagnostics/load_profile.h"
#include "runtime/evaluation_cancel.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <functional>
#include <utility>

namespace dfv::runtime {
PosePreview DeformationRuntime::preview_pose(size_t host,
    const std::vector<JointPose> &solved,std::span<const uint32_t> controls,std::span<const ir::Vec3> points) const {
  PosePreview result;
  const auto &actor=skins_.at(host);
  auto &body=result.points[actor.instance];
  // 手柄代理的顶点按三角面首次出现的顺序编号。大网格的稀疏代理不能直接用来绘制。
  if(controls.size()==skin_.source(host).size()&&points.size()==controls.size()){
    body.resize(points.size());
    for(size_t v=0;v<points.size();++v)body.at(controls[v])=points[v];
  }else body=deform(actor,solved,skin_.source(host));

  // 沿 Fit To 顺序传递骨骼增量，保留衣物已有的局部调节和 ERC。即使手贴到
  // 躯干上，泳装也只会受它自身绑定的骨骼影响。
  std::map<size_t,std::vector<JointPose>> changed;
  changed.emplace(host,solved);
  for(auto t:conform_.order()){
    const auto *link=conform_.link(t);
    if(!link||link->follower_skin<0||link->source_skin<0)continue;
    const size_t src=link->source_skin,dst=link->follower_skin;
    const auto it=changed.find(src);
    if(it==changed.end())continue;
    const auto &skin=skins_[dst];
    // 大型叶子附件已有稀疏绑定，等待后台求值期间只更新共享实例的矩阵。
    if(std::any_of(preview_candidates_.begin(),preview_candidates_.end(),
                   [&](const auto &a){return a.follower==skin.instance;}))continue;
    auto pose=effective_poses_[dst];
    for(size_t j=0;j<link->joints.size();++j){
      const int k=link->joints[j];if(k<0)continue;
      const auto &a=effective_poses_[src][k],&b=it->second[k];
      if(a==b)continue;
      auto &p=pose[j];
      auto shift=[](ir::Vec3 &x,ir::Vec3 a,ir::Vec3 b){x.x+=b.x-a.x;x.y+=b.y-a.y;x.z+=b.z-a.z;};
      shift(p.translation_cm,a.translation_cm,b.translation_cm);
      shift(p.rotation_degrees,a.rotation_degrees,b.rotation_degrees);
      p.scale.x*=b.scale.x/a.scale.x;p.scale.y*=b.scale.y/a.scale.y;p.scale.z*=b.scale.z/a.scale.z;
      p.general_scale*=b.general_scale/a.general_scale;
    }
    if(pose==effective_poses_[dst]&&!link->retarget_skeleton)continue;
    if(scene_.instances[skin.instance].visible){
      result.points[skin.instance]=link->retarget_skeleton?
        deform_retargeted(skin,skins_[src],link->joints,pose,it->second,skin_.source(dst)):
        deform(skin,pose,skin_.source(dst));
    }
    changed.emplace(dst,std::move(pose));
  }
  // 直接挂到关节的道具沿关节坐标系移动。已保存的绑定姿势在求相对变换时抵消。
  for(const auto &[s,pose]:changed){
    if(std::none_of(attachments_.begin(),attachments_.end(),[&](const auto &a){return a.skin==s;}))continue;
    const auto &skin=skins_[s];
    const auto &world=scene_.instances[skin.instance].transform;
    const auto before=joint_transforms(skin,effective_poses_[s]),after=joint_transforms(skin,pose);
    for(const auto &a:attachments_)if(a.skin==s&&before[a.joint]!=after[a.joint])
      result.motion[targets_[a.target].instance]=world*after[a.joint]*ir::inverse(world*before[a.joint]);
  }
  for(const auto &a:surface_attachments_){
    const auto source=targets_[a.source].instance;
    const auto it=result.points.find(source);if(it==result.points.end())continue;
    const auto &o=scene_.instances[source];const auto &from=scene_.meshes[o.mesh].positions;
    const auto &follow=targets_[a.target].rigid_follow;
    std::vector<ir::Vec3> before,after;
    for(auto v:follow.vertices){before.push_back(from.at(v));after.push_back(it->second.at(v));}
    if(before!=after)result.motion[targets_[a.target].instance]=o.transform*fit_rigid(before,after,follow.rotate)*ir::inverse(o.transform);
  }
  // 道具下的子物体可能隔着空节点，取最近的已绑定祖先。
  if(!result.motion.empty()){
    std::map<std::string,ir::Transform> parents;
    for(const auto &t:targets_)if(auto it=result.motion.find(t.instance);it!=result.motion.end())
      parents.emplace("#"+t.id.substr(0,t.id.rfind('/')),it->second);
    for(const auto &t:targets_)for(const auto &id:t.ancestors)if(auto it=parents.find(id);it!=parents.end()){
      result.motion.try_emplace(t.instance,it->second);break;
    }
  }
  return result;
}

DeformationRuntime::DeformationRuntime(const DeformationRuntime &s,ir::Scene &scene)
  :targets_(s.targets_),skins_(s.skins_),graphs_(s.graphs_),morph_(s.morph_,scene),skin_(s.skin_,scene),conform_(s.conform_),abdomens_(s.abdomens_),
   collision_(s.collision_,scene,[this](uint32_t a,uint32_t b){return morph_.relative_transform(a,b);},
     [this](uint32_t instance,const std::vector<ir::Vec3> &input,std::vector<ir::Vec3> &positions){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance){morph_.constrain_collision(t,input,positions);break;}},
     [this](uint32_t instance){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance)return morph_.garment_revision(t);return uint64_t(0);}),
   garment_collision_active_(s.garment_collision_active_),push_before_(s.push_before_),push_after_(s.push_after_),
   previous_(s.previous_),previous_poses_(s.previous_poses_),effective_(s.effective_),effective_poses_(s.effective_poses_),
   poses_before_rigidity_(s.poses_before_rigidity_),previous_followed_(s.previous_followed_),formula_cache_current_(s.formula_cache_current_),pending_local_formulas_(s.pending_local_formulas_),
   attachments_(s.attachments_),surface_attachments_(s.surface_attachments_),grafts_(s.grafts_),genitalia_(s.genitalia_),graft_masks_(s.graft_masks_),
   mask_bases_(s.mask_bases_),graft_visibility_(s.graft_visibility_),scene_(scene),payload_leases_(s.payload_leases_),
   evaluated_(s.evaluated_),collision_enabled_(s.collision_enabled_),geometry_dependencies_(s.geometry_dependencies_),required_instances_(s.required_instances_),
   preview_candidates_(s.preview_candidates_),defer_attachments_(s.defer_attachments_),attachment_changed_(s.attachment_changed_) {
  for(const auto &f:s.formulas_)formulas_.push_back(std::make_unique<FormulaRuntime>(*f));
  baby_scale_formulas_=s.baby_scale_formulas_;
  male_scale_formulas_=s.male_scale_formulas_;
  if(s.garment_collision_)garment_collision_=std::make_unique<CollisionRuntime>(*s.garment_collision_,scene,
    [this](uint32_t a,uint32_t b){return morph_.relative_transform(a,b);},
    [this](uint32_t instance,const std::vector<ir::Vec3> &input,std::vector<ir::Vec3> &positions){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance){morph_.constrain_collision(t,input,positions);break;}},
    [this](uint32_t instance){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance)return morph_.garment_revision(t);return uint64_t(0);});
}
namespace {
float component(ir::Vec3 v,uint32_t axis) {return axis==0?v.x:axis==1?v.y:v.z;}
void component(ir::Vec3 &v,uint32_t axis,double value) {if(!std::isfinite(float(value))) throw std::runtime_error("骨骼通道超出有效数值范围");(axis==0?v.x:axis==1?v.y:v.z)=float(value);}
double bone_input(const Binding &b,const Skin &skin,const std::vector<JointPose> &poses) {
  const auto &p=poses.at(b.index);const auto &j=skin.joints.at(b.index);
  switch(b.property) {
    case Property::translation:return component(p.translation_cm,b.axis);
    case Property::rotation:return component(p.rotation_degrees,b.axis);
    case Property::scale:return component(p.scale,b.axis);
    case Property::general_scale:return p.general_scale*(b.index==0?skin.root_general_scale:1);
    case Property::center:return component(j.center_cm,b.axis)+component(p.center_offset_cm,b.axis);
    case Property::end:return component(j.end_cm,b.axis)+component(p.end_offset_cm,b.axis);
    case Property::orientation:return component(j.orientation_degrees,b.axis)+component(p.orientation_offset_degrees,b.axis);
    default:throw std::runtime_error("无效骨骼输入绑定");
  }
}
void bone_output(const Binding &b,const Skin &skin,std::vector<JointPose> &poses,double value) {
  auto &p=poses.at(b.index);const auto &j=skin.joints.at(b.index);
  switch(b.property) {
    case Property::translation:component(p.translation_cm,b.axis,value);break;
    case Property::rotation:component(p.rotation_degrees,b.axis,value);break;
    case Property::scale:component(p.scale,b.axis,value);break;
    case Property::general_scale:if(!std::isfinite(float(value))) throw std::runtime_error("无效总体缩放");p.general_scale=float(value)/(b.index==0?skin.root_general_scale:1);break;
    case Property::center:component(p.center_offset_cm,b.axis,value-component(j.center_cm,b.axis));break;
    case Property::end:component(p.end_offset_cm,b.axis,value-component(j.end_cm,b.axis));break;
    case Property::orientation:component(p.orientation_offset_degrees,b.axis,value-component(j.orientation_degrees,b.axis));break;
    default:throw std::runtime_error("无效骨骼输出绑定");
  }
}
}
void sync_aliases(const Target &target,Properties &values) {for(size_t m=0;m<target.morphs.size();++m) if(target.morphs[m].alias_morph>=0) values.morphs[m]=values.morphs.at(size_t(target.morphs[m].alias_morph));}
void set_parameter(const Target &target,Properties &values,size_t index,float value) {
  const auto &p=target.morphs.at(index);if(!p.unsupported.empty()) throw std::runtime_error(p.unsupported);if(!std::isfinite(value)) throw std::runtime_error("参数必须为有限值");
  if(p.value_type=="bool"||p.value_type=="int") value=std::round(value);
  const auto resolved=p.alias_morph>=0?size_t(p.alias_morph):index;
  values.morphs.at(resolved)=value;if(p.value_type!="bool") values.unlimited_morphs.insert(target.morphs[resolved].id);sync_aliases(target,values);
}
DeformationRuntime::DeformationRuntime(ir::Scene &scene,const std::vector<Target> &targets,const std::vector<Skin> &skins,const std::vector<FormulaGraph> &graphs,const DeformationRuntime *reuse,ConformPreparation preparation)
  :targets_(targets),skins_(skins),graphs_(graphs),morph_(scene,targets),skin_(scene,skins),conform_(scene,targets,skins,graphs,reuse?&reuse->conform_:nullptr,preparation),collision_(scene,targets,[this](uint32_t a,uint32_t b){return morph_.relative_transform(a,b);},
      [this](uint32_t instance,const std::vector<ir::Vec3> &input,std::vector<ir::Vec3> &positions){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance){morph_.constrain_collision(t,input,positions);break;}},
      [this](uint32_t instance){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance)return morph_.garment_revision(t);return uint64_t(0);}),scene_(scene) {
  if(reuse) collision_.reuse(reuse->collision_);
  for(const auto &link:conform_.links())if(link.retarget_skeleton){
    skin_.retarget(size_t(link.follower_skin),size_t(link.source_skin),link.joints);
    morph_.prepose(link.follower,link.prepose);collision_.reference_positions(targets_[link.follower].instance,morph_.base_positions(link.follower));
  }
  cross_fit_collision_reference(collision_);
  if(graphs.size()!=targets.size()) throw std::runtime_error("角色和公式图数量不一致");
  if(preparation==ConformPreparation::full)for(size_t t=0;t<targets.size();++t)
    if(targets[t].character&&targets[t].conform_target.empty()&&graphs[t].skin>=0)
      abdomens_.try_emplace(t,t,scene,targets,skins.at(graphs[t].skin),conform_);
  for(const auto &g:graphs) formulas_.push_back(std::make_unique<FormulaRuntime>(g));
  for(size_t t=0;t<targets.size();++t){baby_scale_formulas_.push_back(growth_baby_scale_formulas(targets[t],graphs[t]));male_scale_formulas_.push_back(growth_male_scale_formulas(targets[t],graphs[t]));}
  for(const auto &target:targets) {Properties p;for(const auto &m:target.morphs) p.morphs.push_back(m.evaluable||m.unsupported.empty()?m.initial:0);sync_aliases(target,p);previous_.push_back(p);}
  for(const auto &skin:skins) previous_poses_.push_back(skin.initial);
  // Fit To 决定变换继承，包含父层级与适配关系方向不同的头发 / 头皮链。
  for(size_t t:conform_.order()) if(const auto *link=conform_.link(t)) morph_.bind_parent(t,link->source);
  // Fit To 的拓扑顺序也保证嵌套插件先对齐宿主，再对齐自己的附件。
  for(size_t t:conform_.order()) {
    const auto follower=targets[t].instance;const auto &mesh=scene.meshes.at(scene.instances.at(follower).mesh);
    if(mesh.graft_vertex_pairs.empty()||targets[t].conform_target.empty()) continue;
    const auto *link=conform_.link(t);if(!link) throw std::runtime_error("GeoGraft 缺少 Fit To 绑定");
    const auto source=targets[link->source].instance;const auto &host=scene.meshes.at(scene.instances.at(source).mesh);
    if(host.positions.size()!=mesh.graft_target_vertices||(mesh.graft_target_polygons&&host.source_polygon_count!=mesh.graft_target_polygons)) throw std::runtime_error("GeoGraft 目标拓扑不匹配");
    for(const auto &pair:mesh.graft_vertex_pairs) if(pair[0]>=mesh.positions.size()||pair[1]>=host.positions.size()) throw std::runtime_error("GeoGraft 顶点对越界");
    grafts_.push_back({follower,source});
    scene.instances[follower].graft_source=int(source);
    if(graphs[t].skin>=0){
      const auto joints=growth_genitalia_joints(targets[link->source],scene.instances[follower],skins.at(size_t(graphs[t].skin)));
      if(joints)genitalia_.emplace(t,GenitaliaBinding{link->source,*joints});
    }
  }
  bind_graft_masks();
  for(size_t t=0;t<targets.size();++t) if(!targets[t].rigid_follow.target.empty()) {
    const auto &follow=targets[t].rigid_follow;size_t source=0;
    while(source<targets.size()&&follow.target!="#"+targets[source].id.substr(0,targets[source].id.rfind('/'))) ++source;
    if(source==targets.size()) throw std::runtime_error("刚性跟随目标不存在："+follow.target);
    const auto &instance=scene.instances.at(targets[source].instance);const auto &mesh=scene.meshes.at(instance.mesh);
    if(follow.vertex_count&&follow.vertex_count!=mesh.positions.size()) throw std::runtime_error("刚性跟随的参考顶点数量不匹配");
    SurfaceAttachment attachment{t,source,instance.transform,{}};for(auto v:follow.vertices) attachment.reference.push_back(mesh.positions.at(v));
    for(size_t s=0;s<skins.size();++s)if(skins[s].instance==targets[source].instance){attachment.skin=int(s);break;}
    morph_.bind_parent(t,source);surface_attachments_.push_back(std::move(attachment));
  }
  for(size_t t=0;t<targets.size();++t) if(targets[t].conform_target.empty()&&targets[t].rigid_follow.target.empty()) {
    auto ancestors=targets[t].ancestors;if(ancestors.empty()) ancestors.push_back(targets[t].parent);
    bool bound=false;
    for(const auto &ancestor:ancestors) {
      // 有网格的父对象已传递自身附件变换，不能再绑定更远的骨骼而重复叠加。
      bool object_parent=false;for(const auto &target:targets) object_parent|=ancestor=="#"+target.id.substr(0,target.id.rfind('/'));
      if(object_parent) break;
      for(size_t s=0;s<skins.size()&&!bound;++s) {
        const auto &skin=skins[s];size_t parent=0;while(parent<targets.size()&&targets[parent].instance!=skin.instance) ++parent;
        if(parent==targets.size()) continue;
        for(size_t j=0;j<skin.joints.size();++j) if(!skin.joints[j].scene_id.empty()&&ancestor=="#"+skin.joints[j].scene_id) {
          const auto figure=scene.instances.at(skin.instance).transform;
          const auto bind=joint_transforms(skin,targets[t].attachment_bind_rest?std::vector<JointPose>(skin.joints.size()):skin.initial);
          morph_.bind_parent(t,parent);attachments_.push_back({t,s,j,figure,ir::inverse(figure*bind[j])});bound=true;break;
        }
      }
      if(bound) break;
    }
  }
  geometry_dependencies_=GeometryDependencies(scene_,targets_);
  for(const auto &a:attachments_)geometry_dependencies_.add(targets_[a.target].instance,skins_[a.skin].instance);
  for(const auto &link:conform_.links())geometry_dependencies_.add(targets_[link.follower].instance,targets_[link.source].instance);
  for(const auto &link:conform_.links()){
    const auto follower=targets_[link.follower].instance,source=targets_[link.source].instance;
    const auto &instance=scene.instances[follower];const auto &mesh=scene.meshes[instance.mesh];
    if(mesh.positions.size()<200000||link.surface.empty()||instance.graft_source>=0||instance.shell_source>=0||
       instance.prototype>=0||geometry_dependencies_.used_as_source(follower)||!targets_[link.follower].push_modifiers.empty())continue;
    AttachmentPreview preview{follower,source};
    const auto stride=std::max<size_t>(1,link.surface.size()/64);
    for(size_t v=0;v<link.surface.size();v+=stride)for(auto anchor:link.surface[v].vertices)preview.anchors.push_back(anchor);
    std::sort(preview.anchors.begin(),preview.anchors.end());
    preview.anchors.erase(std::unique(preview.anchors.begin(),preview.anchors.end()),preview.anchors.end());
    preview_candidates_.push_back(std::move(preview));
  }
}
void DeformationRuntime::feed(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,std::vector<std::vector<float>> &weights,std::vector<std::vector<JointPose>> &resolved,std::vector<std::vector<float>> *followed,bool allow_local) {
  diagnostics::Scope scope("formula_feed");
  if(values.size()!=targets_.size()||poses.size()!=skins_.size()) throw std::runtime_error("变形快照数量不一致");
  weights.resize(targets_.size());resolved=poses;
  if(followed)followed->resize(targets_.size());
  std::vector<bool> local_targets;
  if(allow_local&&formula_cache_current_&&!genitalia_.empty()&&same_body_inputs(values,poses)){
    // prepare 的快照可能被另一个角色的端点编辑取代；先恢复所有尚未提交的公式。
    local_targets=pending_local_formulas_;
    for(const auto &[t,b]:genitalia_)if(values[t].graft_enabled!=previous_[t].graft_enabled||values[b.host].extension!=previous_[b.host].extension){
      if(growth_genitalia_scales(values[b.host].extension,values[t].graft_enabled)==
         growth_genitalia_scales(previous_[b.host].extension,previous_[t].graft_enabled))continue;
      if(local_targets.empty())local_targets.resize(targets_.size());local_targets[t]=true;
    }
  }
  pending_local_formulas_=local_targets;
  if(local_targets.empty())formula_cache_current_=false;
  else {weights=effective_;resolved=poses_before_rigidity_;if(followed)*followed=previous_followed_;}
  for(size_t s=0;s<skins_.size();++s) validate_pose(skins_[s],poses[s]);
  for(size_t t:conform_.order()) {
    if(!local_targets.empty()){
      if(const auto *link=conform_.link(t);link&&local_targets[link->source])local_targets[t]=true;
      if(!local_targets[t])continue;
      const auto skin=graphs_[t].skin;if(skin>=0)resolved[skin]=poses[skin];
    }
    if(values[t].morphs.size()!=targets_[t].morphs.size()) throw std::runtime_error("Morph 快照数量不一致");const auto &g=graphs_[t];auto &runtime=*formulas_[t];
    const auto *link=conform_.link(t);std::vector<JointPose> inherited;
    if(link&&g.skin>=0) {inherited=conform_pose(*link,skins_,resolved,poses.at(size_t(g.skin)));resolved[size_t(g.skin)]=inherited;}
    if(const auto binding=genitalia_.find(t);binding!=genitalia_.end()){
      const auto &[host,joints]=binding->second;
      if(const auto scales=growth_genitalia_scales(values[host].extension,values[t].graft_enabled)){
        auto &pose=resolved[size_t(g.skin)];
        for(size_t i=0;i<joints.size();++i)pose[joints[i]].general_scale=(*scales)[i];
      }
    }
    // 在相同姿势下去掉宿主 Morph 输入，保留衣物自己的基础适配、调整及 JCM。
    // 二次公式求值仅发生在启用局部约束的衣物上，不执行额外蒙皮。
    std::unique_ptr<FormulaRuntime> local;
    if(followed&&link&&(!values[t].disabled_deformation_regions.empty()||values[t].forefoot_uniformity>0))local=std::make_unique<FormulaRuntime>(g);
    for(uint32_t c=0;c<g.channels.size();++c) {const auto &binding=g.channels[c].binding;
      if(binding.property==Property::morph) {if(g.morph_channels[binding.index]!=int(c)) continue;double input=values[t].morphs[binding.index];
        runtime.set_unlimited(c,values[t].unlimited_morphs.contains(targets_[t].morphs[binding.index].id));
        if(local){local->set_unlimited(c,values[t].unlimited_morphs.contains(targets_[t].morphs[binding.index].id));local->set(c,input);}
        if(link&&link->morph_sources.at(binding.index)>=0) input+=weights.at(link->source).at(size_t(link->morph_sources[binding.index]));runtime.set(c,input);}
      else {const auto input=bone_input(binding,skins_.at(size_t(g.skin)),resolved.at(size_t(g.skin)));runtime.set(c,input);if(local)local->set(c,input);}}
    configure_growth_formulas(runtime,baby_scale_formulas_[t],values[t].extension,male_scale_formulas_[t]);
    if(local)configure_growth_formulas(*local,baby_scale_formulas_[t],values[t].extension,male_scale_formulas_[t]);
    runtime.evaluate();
    const auto &result=runtime.values();auto &value=weights[t];value.resize(targets_[t].morphs.size());
    for(size_t m=0;m<value.size();++m) {const int c=g.morph_channels[m];if(c>=0&&targets_[t].morphs[m].evaluable) value[m]=float(result[size_t(c)]);if(!std::isfinite(value[m])) throw std::runtime_error("Morph 求值超出有效数值范围");}
    if(local){local->evaluate();auto &transfer=followed->at(t);transfer.resize(value.size());for(size_t m=0;m<value.size();++m){const int c=g.morph_channels[m];if(c>=0&&targets_[t].morphs[m].evaluable)transfer[m]=value[m]-float(local->values()[size_t(c)]);}}
    for(size_t c=0;c<g.channels.size();++c) if(g.channels[c].binding.property!=Property::morph) bone_output(g.channels[c].binding,skins_.at(size_t(g.skin)),resolved.at(size_t(g.skin)),result[c]);
    // 目标 ERC 已包含体型骨长 / 中心调整，服装不能再次叠加相同公式。
    if(link&&g.skin>=0) for(size_t j=0;j<link->joints.size();++j) if(link->joints[j]>=0) resolved[size_t(g.skin)][j]=inherited[j];
  }
}
bool DeformationRuntime::same_shape(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses) const {
  if(!genitalia_.empty()&&(!formula_cache_current_||!pending_local_formulas_.empty()))return false;
  if(!same_body_inputs(values,poses))return false;
  for(const auto &[t,binding]:genitalia_){
    const auto host=binding.host;
    if(values[t].graft_enabled==previous_[t].graft_enabled&&values[host].extension==previous_[host].extension)continue;
    if(growth_genitalia_scales(values[host].extension,values[t].graft_enabled)!=
       growth_genitalia_scales(previous_[host].extension,previous_[t].graft_enabled))return false;
  }
  return true;
}
bool DeformationRuntime::same_body_inputs(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses) const {
  if(!evaluated_||values.size()!=previous_.size()||poses!=previous_poses_)return false;
  for(size_t t=0;t<values.size();++t) if(values[t].morphs!=previous_[t].morphs||values[t].unlimited_morphs!=previous_[t].unlimited_morphs||values[t].extension.baby_scale_isolated!=previous_[t].extension.baby_scale_isolated||values[t].extension.male_scale_isolated!=previous_[t].extension.male_scale_isolated||values[t].disabled_deformation_regions!=previous_[t].disabled_deformation_regions||values[t].forefoot_uniformity!=previous_[t].forefoot_uniformity||values[t].follow_smoothing_iterations!=previous_[t].follow_smoothing_iterations||values[t].torso_correction_iterations!=previous_[t].torso_correction_iterations) return false;
  return true;
}
bool DeformationRuntime::reframe(const std::vector<ir::Transform> &frames) {
  if(frames.size()!=targets_.size())throw std::runtime_error("变换参考框架数量不一致");
  for(const auto &link:conform_.links())if(frames.at(link.source)!=frames.at(link.follower))return false;
  auto attachment_frames=frames;
  for(const auto &a:attachments_)for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==skins_[a.skin].instance)attachment_frames[a.target]=frames[t];
  for(const auto &a:surface_attachments_)attachment_frames[a.target]=frames[a.source];
  morph_.set_reference_frames(frames,attachment_frames);return true;
}
std::vector<std::vector<JointPose>> DeformationRuntime::resolve_poses(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses) {
  prepared_shape_.reset();
  std::vector<std::vector<float>> weights;std::vector<std::vector<JointPose>> result;feed(values,poses,weights,result);conform_.rigidity_pose(result);return result;
}
JointPoseResolver DeformationRuntime::actor_pose_resolver(size_t target) const {
  const auto &graph=graphs_.at(target);
  if(graph.skin<0||conform_.link(target))return {};
  const auto &skin=skins_.at(size_t(graph.skin));
  return [&graph,&skin,formulas=*formulas_.at(target)](const std::vector<JointPose> &input) mutable {
    auto result=input;
    for(uint32_t c=0;c<graph.channels.size();++c){
      const auto &binding=graph.channels[c].binding;
      if(binding.property!=Property::morph)formulas.set(c,bone_input(binding,skin,input));
    }
    formulas.evaluate();
    for(size_t c=0;c<graph.channels.size();++c){
      const auto &binding=graph.channels[c].binding;
      if(binding.property!=Property::morph)bone_output(binding,skin,result,formulas.values()[c]);
    }
    return result;
  };
}
PayloadProgress DeformationRuntime::prepare(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,bool retry) {
  if(same_shape(values,poses)&&geometry_dependencies_.required(scene_,targets_,values)==required_instances_){prepared_shape_.reset();return {};}
  if(!prepared_shape_||!prepared_shape_->matches(values,poses)){
    prepared_shape_.reset();PreparedShape next;
    try {feed(values,poses,next.weights,next.resolved,&next.followed,true);}
    catch(...) {std::vector<std::vector<float>> rollback_weights;std::vector<std::vector<JointPose>> rollback_poses;feed(previous_,previous_poses_,rollback_weights,rollback_poses);throw;}
    next.values=values;next.poses=poses;prepared_shape_=std::move(next);
  }
  auto &shape=*prepared_shape_;if(shape.ready)return {};
  const auto &weights=shape.weights,&followed=shape.followed;
  PayloadProgress progress;std::vector<std::shared_ptr<const OffsetBuffer>> leases;std::set<MorphPayload *> seen;
  for(size_t t=0;t<weights.size();++t) for(size_t m=0;m<weights[t].size();++m) if(weights[t][m]!=0||(!followed[t].empty()&&followed[t][m]!=0)) {
    const auto &p=targets_[t].morphs[m].payload;if(!p||!seen.insert(p.get()).second) continue;
    p->request(retry);if(auto data=p->acquire()) leases.push_back(std::move(data));
    else if(p->state()==PayloadState::failed) {if(progress.error.empty()) progress.error=targets_[t].morphs[m].label+"："+p->error();}
    else ++progress.pending;
  }
  payload_leases_=std::move(leases);trim_morph_cache();shape.ready=!progress.pending&&progress.error.empty();return progress;
}
void DeformationRuntime::cross_fit_collision_reference(CollisionRuntime &collision) {
  for(const auto &link:conform_.links())if(link.cross_base) {
    auto reference=morph_.base_positions(link.source);
    for(size_t v=0;v<reference.size();++v){const auto p=link.base_offsets[v];reference[v].x-=p.x;reference[v].y-=p.y;reference[v].z-=p.z;}
    collision.reference_surface(targets_[link.follower].instance,reference);
  }
}
void DeformationRuntime::update_garment_collision(const std::vector<Properties> &values) {
  // dForce 衣物的基础网格可以穿入身体；没有显式平滑碰撞时，仍在当前姿势下
  // 对 Fit To 宿主执行静态避让。这不重建 dForce 的时间线模拟或布料褶皱。
  std::vector<bool> active(targets_.size());
  for(size_t t=0;t<targets_.size();++t){const auto &target=targets_[t];const auto &instance=scene_.instances[target.instance];const auto &mesh=scene_.meshes[instance.mesh];
    const auto *link=conform_.link(t);const bool cross=link&&link->cross_base;
    active[t]=(cross||target.dynamic_cloth||values[t].forefoot_uniformity>0||!values[t].disabled_deformation_regions.empty())&&!target.conform_target.empty()&&graphs_[t].skin>=0&&mesh.graft_vertex_pairs.empty()&&instance.shell_source<0&&!(target.smoothing.enabled&&target.smoothing.collision_iterations>0&&!target.smoothing.collision_target.empty());}
  for(size_t t=0;t<active.size();++t)if(active[t]&&!targets_[t].dynamic_cloth&&values[t].forefoot_uniformity==0){const auto *link=conform_.link(t);if(link&&link->cross_base)continue;const auto regions=deformation_regions(scene_.meshes[scene_.instances[targets_[t].instance].mesh]);active[t]=std::any_of(regions.begin(),regions.end(),[&](const auto &r){return values[t].disabled_deformation_regions.contains(r.id);});}
  if(active==garment_collision_active_)return;
  if(std::none_of(active.begin(),active.end(),[](bool value){return value;})){garment_collision_active_=active;garment_collision_.reset();return;}
  // 复用现有防穿插，不改写资产设置；普通服装按局部保形或前掌参数启用。
  auto targets=targets_;
  for(size_t t=0;t<targets.size();++t){auto &s=targets[t].smoothing;s.enabled=active[t];if(active[t]){s.collision_target=targets[t].conform_target;if(!s.collision_target.starts_with('#'))s.collision_target.insert(s.collision_target.begin(),'#');s.collision_iterations=6;s.smoothing_iterations=8;s.weight=.5f;}}
  auto collision=std::make_unique<CollisionRuntime>(scene_,targets,[this](uint32_t a,uint32_t b){return morph_.relative_transform(a,b);},
      [this](uint32_t instance,const std::vector<ir::Vec3> &input,std::vector<ir::Vec3> &positions){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance){morph_.constrain_collision(t,input,positions);break;}},
      [this](uint32_t instance){for(size_t t=0;t<targets_.size();++t)if(targets_[t].instance==instance)return morph_.garment_revision(t);return uint64_t(0);});
  for(size_t t=0;t<targets_.size();++t)collision->reference_positions(targets_[t].instance,morph_.base_positions(t));
  cross_fit_collision_reference(*collision);
  if(garment_collision_)collision->reuse(*garment_collision_);
  garment_collision_=std::move(collision);garment_collision_active_=active;
}
ir::Delta DeformationRuntime::collide(ir::Delta delta) {
  delta=push(std::move(delta),false);
  if(collision_enabled_){delta=collision_.evaluate(std::move(delta),true,required_instances_);if(garment_collision_)delta=garment_collision_->evaluate(std::move(delta),true,required_instances_);}
  return push(std::move(delta),true);
}
ir::Delta DeformationRuntime::push(ir::Delta delta,bool post_smooth) {
  auto &caches=post_smooth?push_after_:push_before_;
  for(const auto &target:targets_) {
    if(std::none_of(target.push_modifiers.begin(),target.push_modifiers.end(),[&](const auto &p){return p.post_smooth==post_smooth&&p.offset_m!=0;}))continue;
    const auto index=scene_.instances[target.instance].mesh;auto &mesh=scene_.meshes[index];auto &cache=caches[index];
    auto edit=std::find_if(delta.meshes.begin(),delta.meshes.end(),[&](const auto &d){return d.index==index;});
    if(edit==delta.meshes.end()&&cache.initialized)continue;
    const auto &input=edit==delta.meshes.end()?mesh.positions:edit->positions;auto output=input;
    if(cache.initialized&&cache.input==input)output=cache.output;else apply_mesh_push(mesh,output,target.push_modifiers,post_smooth);
    const bool changed=!cache.initialized||cache.output!=output;cache.input=input;cache.output=std::move(output);cache.initialized=true;mesh.positions=cache.output;
    if(changed){if(edit==delta.meshes.end())delta.meshes.push_back({index,cache.output});else edit->positions=cache.output;}
    else if(edit!=delta.meshes.end())delta.meshes.erase(edit);
  }
  return delta;
}
bool DeformationRuntime::needs_refinement(const ir::Delta &delta) const {
  if(defer_attachments_){
    if(attachment_changed_)return true;
    for(const auto &a:preview_candidates_)if(required_instances_[a.follower]){
      const auto mesh=scene_.instances[a.source].mesh;
      if(std::any_of(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==mesh;}))return true;
    }
  }
  return collision_.affected(delta,required_instances_)||(garment_collision_&&garment_collision_->affected(delta,required_instances_));
}
std::vector<bool> DeformationRuntime::foreground_required() const {
  auto required=required_instances_;
  if(defer_attachments_)for(const auto &a:preview_candidates_)required[a.follower]=false;
  return required;
}
void DeformationRuntime::post_skin(ir::Delta &delta,const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,const std::vector<bool> &required) {
  for(auto &[t,correction]:abdomens_){
    const auto s=graphs_[t].skin;
    correction.evaluate(scene_,delta,targets_[t],graphs_[t],*formulas_[t],poses[s],skin_.source(s),conform_,required);
  }
  for(size_t t=0;t<values.size();++t)if(!values[t].disabled_deformation_regions.empty()) {
    const auto mesh=scene_.instances[targets_[t].instance].mesh;
    for(auto &edit:delta.meshes)if(edit.index==mesh){morph_.constrain_skinned(t,edit.positions);scene_.meshes[mesh].positions=edit.positions;}
  }
}
ir::Delta DeformationRuntime::evaluate(const std::vector<Properties> &values,const std::vector<std::vector<JointPose>> &poses,bool abdomen_compression) try {
  evaluation_checkpoint();
  auto prepared=std::exchange(prepared_shape_,std::nullopt);
  for(const auto &v:values)if(v.follow_smoothing_iterations<0||v.torso_correction_iterations<0)throw std::runtime_error("服装跟随迭代次数不能为负数");
  auto required=geometry_dependencies_.required(scene_,targets_,values);const bool same_required=required==required_instances_;
  attachment_changed_=false;
  if(defer_attachments_&&!same_required)for(const auto &a:preview_candidates_)
    if(required[a.follower]&&(required_instances_.empty()||!required_instances_[a.follower]))attachment_changed_=true;
  required_instances_=std::move(required);
  const auto foreground=foreground_required();
  bool reskin=false;
  for(size_t t=0;t<values.size();++t)reskin|=morph_.set_hd_graft_shape(t,values[t].hd_graft_shape);
  // 项目开关可在姿势完全不变时切换。从原蒙皮重算，衣物也从各自缓存的原始位置更新。
  for(auto &[t,correction]:abdomens_)if(correction.set_enabled(abdomen_compression)){
    skin_.invalidate(graphs_[t].skin);
    reskin=true;
  }
  if(!same_required)evaluated_=false; // 验证失败后重试也必须补算刚恢复可见的附件。
  if(same_required&&same_shape(values,poses)) {
    diagnostics::Scope scope("transform_only");
    // 实例编辑不参与骨骼 / ERC 输入；沿已有依赖树传播矩阵即可。
    for(const auto &p:values) validate_transform(p.transform);
    for(size_t t=0;t<values.size();++t) {morph_.set_transform(t,values[t].transform);morph_.set_visible(t,values[t].visible);morph_.set_graft_enabled(t,values[t].graft_enabled);}
    auto geometry=morph_.evaluate(foreground);
    if(reskin){
      geometry=skin_.evaluate(std::move(geometry),foreground);
      post_skin(geometry,values,effective_poses_,foreground);
    }
    auto delta=update_geometry_shells(scene_,weld_grafts(follow_surfaces(collide(weld_grafts(activate_grafts(values,std::move(geometry)))),effective_poses_)));previous_=values;return delta;
  }
  std::vector<std::vector<float>> weights,followed;auto resolved=poses;
  try {
    for(const auto &p:values) validate_transform(p.transform);
    const bool ready=prepared&&prepared->ready&&prepared->matches(values,poses);
    if(ready){weights=std::move(prepared->weights);followed=std::move(prepared->followed);resolved=std::move(prepared->resolved);}
    else feed(values,poses,weights,resolved,&followed,true);
    // 命令行调用保持同步语义；编辑器先调用 prepare，资源就绪后才提交形变。
    if(!ready){
      std::vector<std::shared_ptr<const OffsetBuffer>> leases;
      for(size_t t=0;t<weights.size();++t) for(size_t m=0;m<weights[t].size();++m) if((weights[t][m]!=0||(!followed[t].empty()&&followed[t][m]!=0))&&targets_[t].morphs[m].payload) leases.push_back(targets_[t].morphs[m].payload->ensure());
      payload_leases_=std::move(leases);trim_morph_cache();
    }
    for(size_t s=0;s<skins_.size();++s) validate_pose(skins_[s],resolved[s]);
  } catch(...) {std::vector<std::vector<float>> rollback_weights;std::vector<std::vector<JointPose>> rollback_poses;feed(previous_,previous_poses_,rollback_weights,rollback_poses);throw;}
  update_garment_collision(values);
  for(size_t t=0;t<weights.size();++t) {
    morph_.set_forefoot_uniformity(t,values[t].forefoot_uniformity);
    morph_.set_deformation_regions(t,values[t].disabled_deformation_regions,followed[t]);
    for(size_t m=0;m<weights[t].size();++m) if(targets_[t].morphs[m].evaluable||targets_[t].morphs[m].unsupported.empty()) morph_.set_morph(t,m,weights[t][m],false);
    morph_.set_transform(t,values[t].transform);
    morph_.set_visible(t,values[t].visible);
    morph_.set_graft_enabled(t,values[t].graft_enabled);
  }
  conform_.project(weights,morph_,values,foreground);
  if(!genitalia_.empty())poses_before_rigidity_=resolved;
  conform_.rigidity_pose(resolved);
  if(defer_attachments_)for(size_t t=0;t<values.size();++t){
    const auto i=targets_[t].instance;if(foreground[i]||!required_instances_[i])continue;
    const auto skin=graphs_[t].skin;
    for(const auto *link=conform_.link(t);link;link=conform_.link(link->source)){
      const auto s=link->source;
      if(effective_.empty()||weights[s]!=effective_[s]||values[s].disabled_deformation_regions!=previous_[s].disabled_deformation_regions||
         values[s].follow_smoothing_iterations!=previous_[s].follow_smoothing_iterations||values[s].torso_correction_iterations!=previous_[s].torso_correction_iterations)
        attachment_changed_=true;
    }
    if(effective_.empty()||weights[t]!=effective_[t]||(skin>=0&&resolved[skin]!=effective_poses_[skin])||
       values[t]!=previous_[t])attachment_changed_=true;
  }
  // 先完成可取消的投射，再写入蒙皮缓存，避免中断后留下未发布的脚部权重。
  for(size_t t=0;t<weights.size();++t)if(graphs_[t].skin>=0&&(values[t].forefoot_uniformity>0||previous_[t].forefoot_uniformity>0)&&(!evaluated_||values[t].forefoot_uniformity!=previous_[t].forefoot_uniformity)){auto reference=scene_.meshes[scene_.instances[targets_[t].instance].mesh];reference.positions=morph_.base_positions(t);skin_.set_forefoot(size_t(graphs_[t].skin),values[t].forefoot_uniformity,reference);}
  for(size_t s=0;s<resolved.size();++s) skin_.set_pose(s,resolved[s]);
  std::vector<std::vector<ir::Transform>> joints(skins_.size());
  for(const auto &a:attachments_) {
    if(joints[a.skin].empty()) joints[a.skin]=joint_transforms(skins_[a.skin],resolved[a.skin]);
    const auto &now=resolved[a.skin][a.joint].center_offset_cm;const auto &initial=skins_[a.skin].initial[a.joint].center_offset_cm;
    const auto moved=ir::Transform::translate({(now.x-initial.x)*.01f,-(now.z-initial.z)*.01f,(now.y-initial.y)*.01f});
    // 刚性附件还需继承关节中心的 Morph 位移。
    morph_.set_attachment(a.target,a.figure*joints[a.skin][a.joint]*moved*a.inverse_bind);
  }
  auto skinned=skin_.evaluate(morph_.evaluate(foreground),foreground);
  post_skin(skinned,values,resolved,foreground);
  // 碰撞必须看当前姿势的 GeoGraft 接缝，不能读取上一帧在末尾焊接的边界。
  // 最后的焊接仍保留，用于刚性跟随或插件自身碰撞之后的边界一致性。
  auto delta=update_geometry_shells(scene_,weld_grafts(follow_surfaces(collide(weld_grafts(activate_grafts(values,std::move(skinned)))),resolved)),!evaluated_);
  effective_=std::move(weights);effective_poses_=std::move(resolved);previous_=values;previous_poses_=poses;evaluated_=true;
  if(!genitalia_.empty()){previous_followed_=std::move(followed);pending_local_formulas_.clear();formula_cache_current_=true;}
  return delta;
}catch(const EvaluationCancelled &){
  // 已完成附件的缓存可复用；下一次强制走形体分支，消费所有尚未发布的 dirty 网格。
  evaluated_=false;throw;
}
void DeformationRuntime::bind_graft_masks() {
  std::vector<std::set<uint32_t>> known(scene_.instances.size());
  for(size_t t:conform_.order()) {
    const auto follower=targets_[t].instance;const auto &instance=scene_.instances[follower];
    const auto &mesh=scene_.meshes[instance.mesh];const auto *link=conform_.link(t);
    if(instance.shell_source>=0||!mesh.graft_target_vertices||!link)continue;
    const auto source=targets_[link->source].instance;
    graft_masks_.push_back({follower,source,!mesh.graft_vertex_pairs.empty()});
    known[source].insert(mesh.graft_hidden_polygons.begin(),mesh.graft_hidden_polygons.end());
  }
  std::vector<uint8_t> visited(scene_.instances.size());
  std::function<void(uint32_t)> shell_mask=[&](uint32_t i) {
    if(visited[i]==2)return;if(visited[i]==1)throw std::runtime_error("Geometry Shell 遮罩存在循环");visited[i]=1;
    const auto &instance=scene_.instances[i];
    if(instance.shell_source>=0) {
      const auto source=uint32_t(instance.shell_source);shell_mask(source);
      known[i].insert(known[source].begin(),known[source].end());
      const auto &own=scene_.meshes[instance.mesh].shell_hidden_polygons;known[i].insert(own.begin(),own.end());
    }
    visited[i]=2;
  };
  mask_bases_.resize(scene_.meshes.size());
  for(size_t m=0;m<scene_.meshes.size();++m)mask_bases_[m].insert(scene_.meshes[m].hidden_polygons.begin(),scene_.meshes[m].hidden_polygons.end());
  // 只移除可以重新求出的遮罩，保留其他隐藏面；无接缝服装的遮罩仍独立贡献。
  for(uint32_t i=0;i<scene_.instances.size();++i)if(scene_.instances[i].prototype<0) {
    shell_mask(i);auto &base=mask_bases_[scene_.instances[i].mesh];for(auto p:known[i])base.erase(p);
  }
}
ir::Delta DeformationRuntime::activate_grafts(const std::vector<Properties> &values,ir::Delta delta) {
  if(evaluated_&&std::equal(values.begin(),values.end(),previous_.begin(),[](const auto &a,const auto &b){return a.graft_enabled==b.graft_enabled;}))return delta;
  std::vector<bool> enabled(scene_.instances.size(),true);std::set<uint32_t> editable;
  for(size_t t=0;t<targets_.size();++t) {
    const auto i=targets_[t].instance;editable.insert(i);
    const auto &instance=scene_.instances[i];
    if(instance.graft_source>=0&&instance.shell_source<0)enabled[i]=values[t].graft_enabled;
  }
  std::vector<uint8_t> visited(scene_.instances.size());
  std::function<void(uint32_t)> inherit=[&](uint32_t i) {
    if(visited[i]==2)return;if(visited[i]==1)throw std::runtime_error("GeoGraft 启用关系存在循环");visited[i]=1;
    const auto &instance=scene_.instances[i];
    for(auto source:{instance.graft_source,instance.shell_source,instance.prototype})if(source>=0) {inherit(uint32_t(source));enabled[i]=enabled[i]&&enabled[size_t(source)];}
    visited[i]=2;
  };
  for(uint32_t i=0;i<scene_.instances.size();++i) {
    inherit(i);auto &instance=scene_.instances[i];if(instance.graft_enabled==enabled[i])continue;
    instance.graft_enabled=enabled[i];delta.grafts.push_back({i,enabled[i]});
    // Shell 零件和 DAZ Instance 没有独立属性快照，停用时记住它们原来的显隐。
    if(!editable.contains(i)) {
      if(!enabled[i]) {graft_visibility_[i]=instance.visible;instance.visible=false;}
      else if(auto found=graft_visibility_.find(i);found!=graft_visibility_.end()) {instance.visible=found->second;graft_visibility_.erase(found);}
      delta.visibility.push_back({i,instance.visible});
    }
  }
  auto masks=mask_bases_;
  for(const auto &binding:graft_masks_)if(!binding.switchable||enabled[binding.follower]) {
    const auto &mesh=scene_.meshes[scene_.instances[binding.follower].mesh];auto &mask=masks[scene_.instances[binding.source].mesh];
    mask.insert(mesh.graft_hidden_polygons.begin(),mesh.graft_hidden_polygons.end());
  }
  std::fill(visited.begin(),visited.end(),0);
  std::function<void(uint32_t)> shell_mask=[&](uint32_t i) {
    if(visited[i]==2)return;if(visited[i]==1)throw std::runtime_error("Geometry Shell 遮罩存在循环");visited[i]=1;
    const auto &instance=scene_.instances[i];
    if(instance.shell_source>=0) {
      const auto source=uint32_t(instance.shell_source);shell_mask(source);
      const auto &inherited=masks[scene_.instances[source].mesh];auto &mask=masks[instance.mesh];mask.insert(inherited.begin(),inherited.end());
      const auto &own=scene_.meshes[instance.mesh].shell_hidden_polygons;mask.insert(own.begin(),own.end());
    }
    visited[i]=2;
  };
  for(uint32_t i=0;i<scene_.instances.size();++i)if(scene_.instances[i].prototype<0)shell_mask(i);
  for(uint32_t m=0;m<masks.size();++m) {
    std::vector<uint32_t> hidden(masks[m].begin(),masks[m].end());auto &mesh=scene_.meshes[m];
    if(mesh.hidden_polygons!=hidden) {mesh.hidden_polygons=hidden;delta.masks.push_back({m,std::move(hidden)});}
  }
  return delta;
}
ir::Delta DeformationRuntime::weld_grafts(ir::Delta delta) {
  for(auto &g:grafts_) {
    if(!scene_.instances[g.follower].graft_enabled) {g.initialized=false;continue;}
    const auto mesh_index=scene_.instances[g.follower].mesh,host_index=scene_.instances[g.source].mesh;
    // 消去共同祖先变换，整体移动角色时不重复修改几何或引入舍入漂移。
    const auto relative=morph_.relative_transform(g.follower,g.source);
    if(g.initialized&&relative.value==g.relative.value&&std::none_of(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==mesh_index||e.index==host_index;})) continue;
    g.initialized=true;g.relative=relative;
    auto &mesh=scene_.meshes[mesh_index];const auto &host=scene_.meshes[host_index];bool changed=false;
    for(const auto &pair:mesh.graft_vertex_pairs) {
      const auto point=relative.point(host.positions[pair[1]]);auto &p=mesh.positions[pair[0]];
      changed|=p.x!=point.x||p.y!=point.y||p.z!=point.z;p=point;
    }
    if(!changed) continue;
    auto found=std::find_if(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==mesh_index;});
    if(found==delta.meshes.end()) delta.meshes.push_back({mesh_index,mesh.positions});else found->positions=mesh.positions;
  }
  return delta;
}
ir::Delta DeformationRuntime::follow_surfaces(ir::Delta delta,const std::vector<std::vector<JointPose>> &resolved) {
  std::map<int,ir::Transform> roots;
  for(const auto &a:surface_attachments_) {
    const auto &follow=targets_[a.target].rigid_follow;std::vector<ir::Vec3> points;
    const auto mesh_index=scene_.instances.at(targets_[a.source].instance).mesh;
    if(evaluated_&&std::none_of(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==mesh_index;})) continue;
    const auto &mesh=scene_.meshes.at(mesh_index);for(auto v:follow.vertices) points.push_back(mesh.positions.at(v));
    ir::Transform root;auto reference=a.reference;
    if(a.skin>=0){auto found=roots.find(a.skin);if(found==roots.end())found=roots.emplace(a.skin,joint_transforms(skins_.at(a.skin),resolved.at(a.skin)).front()).first;root=found->second;for(auto &p:reference)p=root.point(p);}
    // scale_modes=none suppresses local surface stretch, not the Figure's ERC /
    // root scale. Fit in the already-scaled reference frame, then restore that
    // frame once. The saved instance scale remains in a.frame (never reapplied).
    morph_.set_attachment(a.target,a.frame*fit_rigid(reference,points,follow.rotate)*root*ir::inverse(a.frame));
  }
  // 刚性附件有自身碰撞修改器时，必须在最终挂接位置重新检查。
  const auto follow_delta=collide(morph_.evaluate(foreground_required()));
  for(const auto &edit:follow_delta.meshes) {
    auto found=std::find_if(delta.meshes.begin(),delta.meshes.end(),[&](const auto &previous){return previous.index==edit.index;});
    if(found==delta.meshes.end()) delta.meshes.push_back(edit);else *found=edit;
  }
  for(const auto &edit:follow_delta.instances) {
    auto found=std::find_if(delta.instances.begin(),delta.instances.end(),[&](const auto &previous){return previous.index==edit.index;});
    if(found==delta.instances.end()) delta.instances.push_back(edit);else *found=edit;
  }
  return delta;
}
std::vector<GraftSeam> DeformationRuntime::graft_seams() const {
  std::vector<GraftSeam> result;
  for(const auto &g:grafts_) {
    if(!scene_.instances[g.follower].graft_enabled)continue;
    const auto &follower=scene_.instances[g.follower],&source=scene_.instances[g.source];
    const auto &mesh=scene_.meshes[follower.mesh],&host=scene_.meshes[source.mesh];GraftSeam seam{g.follower,g.source,mesh.graft_vertex_pairs.size()};
    for(const auto &pair:mesh.graft_vertex_pairs) {
      const auto a=follower.transform.point(mesh.positions[pair[0]]),b=source.transform.point(host.positions[pair[1]]);
      const double x=double(a.x)-b.x,y=double(a.y)-b.y,z=double(a.z)-b.z;seam.max_gap_m=std::max(seam.max_gap_m,std::sqrt(x*x+y*y+z*z));
    }
    result.push_back(seam);
  }
  return result;
}
FormulaStats DeformationRuntime::formula_stats() const {FormulaStats out;for(const auto &f:formulas_) {out.expressions+=f->stats().expressions;out.channels+=f->stats().channels;}return out;}
}
