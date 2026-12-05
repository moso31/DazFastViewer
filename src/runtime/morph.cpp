#include "runtime/morph.h"
#include "runtime/extremity_shapes.h"
#include "runtime/visibility.h"
#include "diagnostics/load_profile.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <functional>

namespace dfv::runtime {
MorphRuntime::MorphRuntime(const MorphRuntime &s,ir::Scene &scene)
  :scene_(scene),targets_(s.targets_),values_(s.values_),bases_(s.bases_),preposes_(s.preposes_),follow_offsets_(s.follow_offsets_),
   followed_weights_(s.followed_weights_),garment_references_(s.garment_references_),follow_revisions_(s.follow_revisions_),
   transforms_(s.transforms_),attachments_(s.attachments_),reference_frames_(s.reference_frames_),attachment_frames_(s.attachment_frames_),
   parents_(s.parents_),visibility_children_(s.visibility_children_),active_(s.active_),foot_profile_offsets_(s.foot_profile_offsets_),dirty_meshes_(s.dirty_meshes_),dirty_transforms_(s.dirty_transforms_),stats_(s.stats_) {
  for(const auto &g:s.garment_deformation_)garment_deformation_.push_back(g?std::make_unique<GarmentDeformation>(*g):nullptr);
}
static void finite(ir::Vec3 p) {
  if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)) throw std::runtime_error("属性包含非有限数值");
}
static bool same(ir::Vec3 a,ir::Vec3 b) {return a.x==b.x && a.y==b.y && a.z==b.z;}
static ir::Vec3 direction(const ir::Transform &t,ir::Vec3 v){const auto &m=t.value;return {m[0]*v.x+m[1]*v.y+m[2]*v.z,m[4]*v.x+m[5]*v.y+m[6]*v.z,m[8]*v.x+m[9]*v.y+m[10]*v.z};}
MorphRuntime::MorphRuntime(ir::Scene &scene,const std::vector<Target> &targets):scene_(scene),targets_(targets) {
  diagnostics::Scope scope("morph_construct");
  visibility_children_=visibility_children(scene,targets);
  parents_.resize(targets.size(),-1);follow_offsets_.resize(targets.size());attachments_.resize(targets.size());
  reference_frames_.resize(targets.size());attachment_frames_.resize(targets.size());
  garment_deformation_.resize(targets.size());followed_weights_.resize(targets.size());follow_revisions_.resize(targets.size());
  garment_references_.resize(targets.size());
  foot_profile_offsets_.resize(targets.size());
  for(size_t i=0;i<targets.size();++i) {
    auto ancestors=targets[i].ancestors;if(ancestors.empty()) ancestors.push_back(targets[i].parent);
    for(const auto &parent:ancestors) {for(size_t j=0;j<targets.size();++j) if(i!=j&&parent=="#"+targets[j].id.substr(0,targets[j].id.rfind('/'))) {parents_[i]=int(j);break;}if(parents_[i]>=0) break;}
  }
  for(size_t i=0;i<parents_.size();++i) {std::set<int> seen;for(int p=int(i);p>=0;p=parents_[size_t(p)]) if(!seen.insert(p).second) throw std::runtime_error("编辑对象的父子关系存在循环");}
  std::set<uint32_t> used_meshes;
  for(const auto &target:targets) {
    const auto &instance=scene.instances.at(target.instance);const auto &mesh=scene.meshes.at(instance.mesh);
    if(!used_meshes.insert(instance.mesh).second) throw std::runtime_error("可编辑对象必须拥有独立网格实例");
    bases_.push_back(mesh.positions);transforms_.push_back(instance.transform);active_.emplace_back();
    Properties property;
    property.visible=target.initial_visible.value_or(instance.visible);
    property.selectable=target.initial_selectable;
    for(const auto &m:target.morphs) {
      if(!std::isfinite(m.minimum)||!std::isfinite(m.maximum)||!std::isfinite(m.initial)||m.minimum>m.maximum)
        throw std::runtime_error("Morph 范围无效");
      std::vector<uint8_t> vertices(m.offsets.empty()?0:mesh.positions.size());
      for(const auto &offset:m.offsets) {
        finite(offset.delta);
        if(offset.vertex>=mesh.positions.size() || vertices[offset.vertex]) throw std::runtime_error("Morph 顶点索引越界或重复");vertices[offset.vertex]=1;
      }
      property.morphs.push_back(0);
    }
    values_.push_back(std::move(property));
    const auto index=values_.size()-1;
    for(size_t m=0;m<target.morphs.size();++m) if(target.morphs[m].unsupported.empty()||target.morphs[m].evaluable) set_morph(index,m,target.morphs[m].initial);
  }
}
bool MorphRuntime::set_hd_graft_shape(size_t target,const HdGraftShape &shape) {
  auto &previous=values_.at(target).hd_graft_shape;if(previous==shape)return false;
  validate_hd_graft_shape(shape,scene_.meshes.at(scene_.instances.at(targets_[target].instance).mesh));
  previous=shape;dirty_meshes_.insert(target);return true;
}
bool MorphRuntime::set_morph(size_t target,size_t index,float value,bool enforce_limits) {
  const auto &m=targets_.at(target).morphs.at(index);auto &current=values_.at(target).morphs.at(index);
  if(!m.unsupported.empty()&&!m.evaluable) throw std::runtime_error(m.unsupported);
  if(!std::isfinite(value)) throw std::runtime_error("Morph 权重必须为有限数值");
  if(enforce_limits&&m.clamped) value=std::clamp(value,m.minimum,m.maximum);
  if(current==value) return false;
  current=value;
  const auto &profile=targets_[target].foot_profiles;
  if(profile){
    const auto control=profile->control_regions.find(index);
    if(control!=profile->control_regions.end())for(const auto &scope:profile->scopes)if(scope.regions&control->second){
      foot_profile_offsets_[target].erase(scope.strength);
      if(values_[target].morphs[scope.strength]!=0)dirty_meshes_.insert(target);
    }
  }
  if(!values_[target].disabled_deformation_regions.empty()||values_[target].forefoot_uniformity>0)++follow_revisions_[target];
  if(value==0) active_[target].erase(index);else active_[target].insert(index);
  if(m.has_offsets()) dirty_meshes_.insert(target);return true;
}
OffsetView MorphRuntime::morph_offsets(size_t target,size_t index){
  const auto &actor=targets_[target];
  const auto &morph=actor.morphs[index];
  if(morph.foot_profile_scope<0)return morph.data();
  const auto &profile=*actor.foot_profiles;
  const auto affected=profile.scopes[morph.foot_profile_scope].regions;
  auto &cache=foot_profile_offsets_[target];
  if(const auto it=cache.find(index);it!=cache.end())return OffsetView(it->second);
  const auto windows=profile.windows(values_[target].morphs);
  for(size_t region=0;region<windows.size();++region)if(affected&(1u<<region)){
    if(windows[region]!=profile.neutral(region)){
      auto offsets=std::make_shared<const OffsetBuffer>(profile.offsets(affected,windows));
      cache.emplace(index,offsets);
      return OffsetView(offsets);
    }
  }
  return morph.data();
}
void validate_transform(const TransformValues &v) {
  finite(v.translation_cm);finite(v.rotation_degrees);finite(v.scale);
  if(!std::isfinite(float(v.general_scale))||float(v.general_scale)==0) throw std::runtime_error("总体缩放必须为渲染范围内的有限非零值");
  if(v.scale.x==0 || v.scale.y==0 || v.scale.z==0) throw std::runtime_error("缩放不能为零");
}
ir::Transform make_transform(const TransformValues &v,const std::string &order) {
  validate_transform(v);
    ir::Transform scale;scale.value[0]=v.scale.x*v.general_scale;scale.value[5]=v.scale.y*v.general_scale;scale.value[10]=v.scale.z*v.general_scale;
    ir::Transform rotation;
    for(char c:order) {
      const int axis=c-'X';if(axis<0||axis>2) throw std::runtime_error("无效旋转顺序");
      const float angle=(axis==0?v.rotation_degrees.x:axis==1?v.rotation_degrees.y:v.rotation_degrees.z)*std::numbers::pi_v<float>/180;
      ir::Transform r;const int j=(axis+1)%3,k=(axis+2)%3;
      r.value[j*4+j]=r.value[k*4+k]=std::cos(angle);r.value[j*4+k]=-std::sin(angle);r.value[k*4+j]=std::sin(angle);rotation=r*rotation;
    }
    ir::Transform conversion;conversion.value={.01f,0,0,0,0,0,-.01f,0,0,.01f,0,0};
    ir::Transform inverse;inverse.value={100,0,0,0,0,0,100,0,0,-100,0,0};
    return conversion*ir::Transform::translate(v.translation_cm)*rotation*scale*inverse;
}
bool MorphRuntime::set_transform(size_t target,const TransformValues &v) {
  validate_transform(v);
  auto &old=values_.at(target).transform;
  if(same(old.translation_cm,v.translation_cm)&&same(old.rotation_degrees,v.rotation_degrees)&&same(old.scale,v.scale)&&old.general_scale==v.general_scale) return false;
  old=v;dirty_transform(target);return true;
}
void MorphRuntime::set_visible(size_t target,bool visible) {values_.at(target).visible=visible;}
void MorphRuntime::set_graft_enabled(size_t target,bool enabled) {values_.at(target).graft_enabled=enabled;}
void MorphRuntime::dirty_transform(size_t target) {
  dirty_transforms_.insert(target);
  for(size_t i=0;i<parents_.size();++i) for(int p=parents_[i];p>=0;p=parents_[size_t(p)]) if(size_t(p)==target) {dirty_transforms_.insert(i);break;}
}
void MorphRuntime::bind_parent(size_t target,size_t parent) {
  if(target>=parents_.size()||parent>=parents_.size()) throw std::runtime_error("附件父节点越界");
  for(int p=int(parent);p>=0;p=parents_[size_t(p)]) if(size_t(p)==target) throw std::runtime_error("骨骼附件父子关系存在循环");
  parents_[target]=int(parent);dirty_transform(target);
}
void MorphRuntime::set_attachment(size_t target,const ir::Transform &delta) {
  auto &old=attachments_.at(target);if(old.value==delta.value) return;
  old=delta;dirty_transform(target);
}
void MorphRuntime::prepose(size_t target,const std::vector<ir::Transform> &transforms) {
  auto &base=bases_.at(target);if(transforms.size()!=base.size()||preposes_.contains(target))throw std::runtime_error("无效或重复的 Clone 静止姿势转换");
  for(size_t v=0;v<base.size();++v)base[v]=transforms[v].point(base[v]);preposes_[target]=transforms;
  garment_deformation_[target].reset();garment_references_[target].clear();++follow_revisions_[target];dirty_meshes_.insert(target);
}
bool MorphRuntime::set_follow_offsets(size_t target,const std::vector<ir::Vec3> &offsets) {
  if(offsets.size()!=bases_.at(target).size()) throw std::runtime_error("服装跟随顶点数量不一致");
  for(auto p:offsets) finite(p);
  auto &old=follow_offsets_.at(target);
  if(old.size()==offsets.size()&&std::equal(old.begin(),old.end(),offsets.begin(),same)) return false;
  // 初次绑定的全零位移不使静止网格变脏。
  const bool changed=!old.empty()||std::any_of(offsets.begin(),offsets.end(),[](ir::Vec3 p) {return !same(p,{});});
  old=offsets;if(changed) dirty_meshes_.insert(target);return changed;
}
void MorphRuntime::set_deformation_regions(size_t target,const std::set<std::string> &disabled,const std::vector<float> &followed) {
  auto &old=values_.at(target).disabled_deformation_regions;
  if(old==disabled&&followed_weights_[target]==followed)return;
  old=disabled;followed_weights_[target]=followed;++follow_revisions_[target];dirty_meshes_.insert(target);
  if(!disabled.empty()&&!garment_deformation_[target]) {
    auto mesh=scene_.meshes.at(scene_.instances.at(targets_[target].instance).mesh);mesh.positions=bases_[target];
    garment_deformation_[target]=std::make_unique<GarmentDeformation>(mesh);
  }
}
void MorphRuntime::constrain_follow_offsets(size_t target,std::vector<ir::Vec3> &offsets) {
  const auto &disabled=values_[target].disabled_deformation_regions;const float forefoot=values_[target].forefoot_uniformity;if(disabled.empty()&&forefoot==0)return;
  auto reference=bases_[target];std::vector<ir::Vec3> authored(reference.size());
  const auto &followed=followed_weights_[target];
  for(size_t m=0;m<targets_[target].morphs.size();++m) {
    const float transfer=followed.empty()?0:followed.at(m),local=values_[target].morphs[m]-transfer;
    if(local==0&&transfer==0)continue;
    for(const auto &d:morph_offsets(target,m)) {
      const auto delta=preposes_.contains(target)?direction(preposes_.at(target)[d.vertex],d.delta):d.delta;
      auto &p=reference[d.vertex];p.x+=local*delta.x;p.y+=local*delta.y;p.z+=local*delta.z;
      auto &a=authored[d.vertex];a.x+=transfer*delta.x;a.y+=transfer*delta.y;a.z+=transfer*delta.z;
    }
  }
  for(size_t v=0;v<offsets.size();++v){offsets[v].x+=authored[v].x;offsets[v].y+=authored[v].y;offsets[v].z+=authored[v].z;}
  garment_deformation_[target]->constrain(disabled,reference,offsets);
  // 平均蒙皮无法修复进入蒙皮之前的自动体型传递。前掌以衣物自身的
  // Morph 为参考，仅将自动传递部分拟合为整体位移、旋转和统一缩放。
  garment_deformation_[target]->constrain_forefoot(reference,offsets,forefoot);
  garment_references_[target]=std::move(reference);
  // MorphRuntime 仍使用完整 ERC 权重；这里只写回相对于这些权重的修正。
  for(size_t v=0;v<offsets.size();++v){offsets[v].x-=authored[v].x;offsets[v].y-=authored[v].y;offsets[v].z-=authored[v].z;}
}
void MorphRuntime::constrain_skinned(size_t target,std::vector<ir::Vec3> &positions) const {
  const auto &disabled=values_[target].disabled_deformation_regions;const auto &reference=garment_references_[target];
  if(disabled.empty()||reference.empty())return;
  std::vector<ir::Vec3> offsets(positions.size());for(size_t v=0;v<positions.size();++v)offsets[v]={positions[v].x-reference[v].x,positions[v].y-reference[v].y,positions[v].z-reference[v].z};
  garment_deformation_[target]->constrain(disabled,reference,offsets,true);
  for(size_t v=0;v<positions.size();++v)positions[v]={reference[v].x+offsets[v].x,reference[v].y+offsets[v].y,reference[v].z+offsets[v].z};
}
void MorphRuntime::set_forefoot_uniformity(size_t target,float strength) {
  if(!std::isfinite(strength)||strength<0||strength>1)throw std::runtime_error("前掌统一权重必须在 0–100% 之间");
  auto &old=values_[target].forefoot_uniformity;if(old==strength)return;old=strength;++follow_revisions_[target];
  if(strength>0&&!garment_deformation_[target]){auto mesh=scene_.meshes[scene_.instances[targets_[target].instance].mesh];mesh.positions=bases_[target];garment_deformation_[target]=std::make_unique<GarmentDeformation>(mesh);}
}
void MorphRuntime::constrain_collision(size_t target,const std::vector<ir::Vec3> &input,std::vector<ir::Vec3> &positions) const {
  const auto &disabled=values_[target].disabled_deformation_regions;const float forefoot=values_[target].forefoot_uniformity;if((disabled.empty()&&forefoot==0)||!garment_deformation_[target])return;
  std::vector<ir::Vec3> offsets(positions.size());for(size_t v=0;v<positions.size();++v)offsets[v]={positions[v].x-input[v].x,positions[v].y-input[v].y,positions[v].z-input[v].z};
  // 过渡已在蒙皮后完成；碰撞中只对关闭部位保形，开启部位必须保留完整避让量。
  garment_deformation_[target]->constrain(disabled,input,offsets,true,false);
  // 前掌共享权重后，碰撞也使用整体拟合；兼容使用下划线的鞋类分区命名。
  garment_deformation_[target]->constrain_forefoot(input,offsets,forefoot);
  if(forefoot>0)garment_deformation_[target]->limit_foot_collision(input,offsets,forefoot);
  for(size_t v=0;v<positions.size();++v)positions[v]={input[v].x+offsets[v].x,input[v].y+offsets[v].y,input[v].z+offsets[v].z};
}
ir::Transform parameter_transform(const TransformValues &v,const Target &t,const ir::Transform &loaded_transform) {
  ir::Transform result;
  if(!same(v.translation_cm,{})||!same(v.rotation_degrees,{})||!same(v.scale,{1,1,1})||v.general_scale!=1) {
    auto rotation=v;rotation.translation_cm={};
    rotation.rotation_degrees={v.rotation_degrees.x+t.base_rotation_degrees.x,v.rotation_degrees.y+t.base_rotation_degrees.y,v.rotation_degrees.z+t.base_rotation_degrees.z};
    TransformValues base;base.rotation_degrees=t.base_rotation_degrees;
    const auto frame=t.has_edit_frame?t.edit_frame:ir::Transform::translate(loaded_transform.point({}));
    TransformValues translation;translation.translation_cm=v.translation_cm;
    result=result*t.translation_frame*make_transform(translation)*ir::inverse(t.translation_frame)*frame*make_transform(rotation,t.rotation_order)*ir::inverse(make_transform(base,t.rotation_order))*ir::inverse(frame);
  }
  return result;
}
void MorphRuntime::set_reference_frames(const std::vector<ir::Transform> &frames,const std::vector<ir::Transform> &attachment_frames) {
  if(frames.size()!=targets_.size()||attachment_frames.size()!=targets_.size())throw std::runtime_error("变换参考框架数量不一致");
  for(size_t t=0;t<frames.size();++t)if(frames[t]!=reference_frames_[t]||attachment_frames[t]!=attachment_frames_[t])dirty_transform(t);
  reference_frames_=frames;attachment_frames_=attachment_frames;
}
ir::Transform MorphRuntime::local_transform(size_t target,const ir::Transform &frame) const {
  auto relative=[&](const ir::Transform &f){return f==frame?ir::Transform{}:ir::inverse(frame)*f;};
  const auto f=relative(reference_frames_[target]),a=relative(attachment_frames_[target]);
  return a*attachments_[target]*ir::inverse(a)*f*parameter_transform(values_[target].transform,targets_[target],transforms_[target])*ir::inverse(f);
}
ir::Transform MorphRuntime::relative_transform(uint32_t source,uint32_t follower) const {
  int a=-1,b=-1;for(size_t t=0;t<targets_.size();++t) {if(targets_[t].instance==source) a=int(t);if(targets_[t].instance==follower) b=int(t);}
  if(a<0||b<0) return ir::inverse(scene_.instances.at(source).transform)*scene_.instances.at(follower).transform;
  std::vector<size_t> left,right;for(int t=a;t>=0;t=parents_[t]) left.push_back(size_t(t));for(int t=b;t>=0;t=parents_[t]) right.push_back(size_t(t));
  while(!left.empty()&&!right.empty()&&left.back()==right.back()) {left.pop_back();right.pop_back();}
  // Cancel a shared Group frame before multiplying, preserving exact relative geometry
  // for clothing, grafts and collision caches during a rigid move of the whole group.
  const auto frame=reference_frames_[a];
  ir::Transform l,r;for(auto i=left.rbegin();i!=left.rend();++i) l=l*local_transform(*i,frame);for(auto i=right.rbegin();i!=right.rend();++i) r=r*local_transform(*i,frame);
  const auto relative=frame==reference_frames_[b]?ir::Transform{}:ir::inverse(frame)*reference_frames_[b];
  return ir::inverse(l*transforms_[a])*(r*relative*transforms_[b]);
}
ir::Delta MorphRuntime::evaluate(const std::vector<bool> &required) {
  diagnostics::Scope scope("morph_evaluate");
  ir::Delta delta;
  const auto visibility=effective_visibility(targets_,visibility_children_,values_);
  for(size_t t=0;t<targets_.size();++t) {
    const bool visible=visibility[t];
    auto &instance=scene_.instances.at(targets_[t].instance);
    if(instance.visible!=visible) {instance.visible=visible;delta.visibility.push_back({targets_[t].instance,visible});}
  }
  for(auto it=dirty_meshes_.begin();it!=dirty_meshes_.end();) {
    const size_t target=*it;
    if(!required.empty()&&!required.at(targets_[target].instance)){++it;continue;}
    auto positions=bases_[target];
    for(auto index:active_[target]) {
      const float weight=values_[target].morphs[index];
      for(const auto &offset:morph_offsets(target,index)) {
        const auto delta=preposes_.contains(target)?direction(preposes_.at(target)[offset.vertex],offset.delta):offset.delta;
        auto &p=positions[offset.vertex];p.x+=weight*delta.x;p.y+=weight*delta.y;p.z+=weight*delta.z;
        ++stats_.offsets_visited;
      }
    }
    for(size_t v=0;v<follow_offsets_[target].size();++v) {const auto d=follow_offsets_[target][v];positions[v].x+=d.x;positions[v].y+=d.y;positions[v].z+=d.z;}
    if(const auto &offsets=values_[target].hd_graft_shape.offsets){
      for(size_t v=0;v<positions.size();++v){const auto d=(*offsets)[v];positions[v].x+=d.x;positions[v].y+=d.y;positions[v].z+=d.z;}
    }
    const auto mesh=scene_.instances.at(targets_[target].instance).mesh;
    for(auto p:positions) finite(p);
    scene_.meshes[mesh].positions=positions;delta.meshes.push_back({mesh,std::move(positions)});++stats_.morph_evaluations;
    it=dirty_meshes_.erase(it);
  }
  std::function<ir::Transform(size_t)> edit_transform=[&](size_t target) {
    auto result=local_transform(target);
    if(parents_[target]>=0) result=edit_transform(size_t(parents_[target]))*result;
    return result;
  };
  for(auto target:dirty_transforms_) {
    const auto transform=edit_transform(target)*reference_frames_[target]*transforms_[target];
    const auto instance=targets_[target].instance;scene_.instances[instance].transform=transform;
    delta.instances.push_back({instance,transform});++stats_.transform_evaluations;
  }
  dirty_transforms_.clear();return delta;
}
}
