#include "liquid/document.h"
#include "editor/document.h"
#include "editor/object_hierarchy.h"
#include "runtime/picking.h"
#include "runtime/subdivision.h"
#include <string_view>

namespace dfv::liquid {
const System *find(const editor::Document &d,const editor::Snapshot &s,const std::string &id) {
  const auto key=id.ends_with("/surface")?id.substr(0,id.size()-8):id;
  if(auto o=s.liquid_overrides.find(key);o!=s.liquid_overrides.end())return &o->second;
  auto it=d.liquids.find(key);return it==d.liquids.end()?nullptr:&it->second;
}
std::vector<std::pair<std::string,std::string>> collision_candidates(const editor::Document &d,const editor::Snapshot &s) {
  const auto &scene=d.loaded.scene;
  const editor::ObjectTargets objects(d);
  std::vector<std::string_view> names(scene.instances.size());
  for(const auto &object:d.loaded.objects)names.at(object.instance)=object.label;
  for(size_t t=0;t<d.catalog.targets.size();++t) {
    const auto &label=d.catalog.targets[objects.primary[t]].label;
    if(!label.empty())names.at(d.catalog.targets[t].instance)=label;
  }

  // 普通实例在场景树中沿用节点名称，散布条目显示各自的名称。
  std::map<std::string_view,std::string_view> node_names;
  for(const auto &node:d.loaded.nodes)node_names.emplace(node.id,node.label.empty()?node.id:node.label);
  const runtime::InstanceGroups groups(scene);
  std::vector<std::pair<std::string,std::string>> candidates;
  for(size_t i=0;i<scene.instances.size();++i) {
    const auto &instance=scene.instances[i];
    if(scene.meshes.at(instance.mesh).triangles.empty()||find(d,s,instance.id))continue;
    auto name=names[i];
    if(name.empty()) {
      const auto &root=scene.instances[groups.roots[i]];
      name=root.instance_label;
      if(root.prototype>=0&&root.instance_node==root.instance_group&&!root.instance_node.empty()){
        const auto node=node_names.find(root.instance_node);
        name=node==node_names.end()?std::string_view(root.instance_node):node->second;
      }
    }
    candidates.emplace_back(instance.id,name.empty()?std::string_view(instance.id):name);
  }
  return candidates;
}
void install(editor::Document &d,const System &system,bool record) {
  validate(system);
  auto geometry=surface(initial_state(system),system.particle_spacing(),{},system.smooth_surface);
  const auto &id=system.id;
  auto &scene=d.loaded.scene;
  auto it=std::find_if(scene.instances.begin(),scene.instances.end(),[&](const auto &v){return v.id==id+"/surface";});
  if(d.liquids.contains(id)) {
    if(it==scene.instances.end())throw std::runtime_error("液体场景绑定缺失");
    scene.meshes.at(it->mesh)=std::move(geometry);
  } else {
    if(it!=scene.instances.end()||std::any_of(d.loaded.nodes.begin(),d.loaded.nodes.end(),[&](const auto &n){return n.id==id;}))
      throw std::runtime_error("液体场景身份重复");
    ir::Material material;material.id=id+"/material";material.base_color={1,1,1};
    material.transmission=1;material.ior=1.333f;material.roughness=.025f;
    ir::Instance instance;instance.id=id+"/surface";instance.instance_node=id;instance.instance_label="液体";
    instance.transform=ir::Transform::translate(system.origin);
    instance.materials={uint32_t(scene.materials.size())};instance.mesh=uint32_t(scene.meshes.size());
    runtime::Target target;target.id=instance.id;target.instance=uint32_t(scene.instances.size());target.label=instance.instance_label;
    daz::AssetNode node;node.id=id;node.label=target.label;
    d.loaded.nodes.push_back(node);d.catalog.targets.push_back(target);d.formulas.graphs.emplace_back();
    scene.instances.push_back(instance);scene.meshes.push_back(std::move(geometry));scene.materials.push_back(material);
  }
  d.liquids[id]=system;++d.asset_revision;scene.validate();
  if(record) {
    nlohmann::json op={{"op","liquid"},{"liquid",json(system)}};
    if(!d.operations.empty()&&d.operations.back().value("op","")=="liquid"&&d.operations.back().at("liquid").at("id")==id)
      d.operations.back()=std::move(op);
    else d.operations.push_back(std::move(op));
  }
}
Inputs inputs(const ir::Scene &scene,const System &s) {
  Inputs result;
  auto locate=[&](const std::string &id)->const ir::Instance & {
    auto it=std::find_if(scene.instances.begin(),scene.instances.end(),[&](const auto &v){return v.id==id;});
    if(it==scene.instances.end())throw std::runtime_error("液体场景引用已移除："+id);
    return *it;
  };
  result.world=locate(s.id+"/surface").transform;
  for(const auto &id:s.colliders) {
    const auto &v=locate(id);
    if(v.id==s.id+"/surface")throw std::runtime_error("液面不能作为自身碰撞物");
    const auto &mesh=scene.meshes.at(v.mesh);
    CollisionMesh copy;copy.world=v.transform;
    if(mesh.subdivision.enabled&&mesh.subdivision.level>0){
      copy.mesh=mesh;
    }else{
      copy.mesh.positions=mesh.positions;
      for(const auto &t:mesh.triangles)if(mesh.draws(t))copy.mesh.triangles.push_back(t);
    }
    result.obstacles.push_back(std::move(copy));
  }
  return result;
}
Boundaries boundaries(const Inputs &input,bool ground,double height,double gravity) {
  Boundaries b;b.ground=ground;b.height=height;b.gravity=gravity;
  for(const auto &v:input.obstacles){
    if(v.mesh.subdivision.enabled&&v.mesh.subdivision.level>0){
      runtime::Subdivision sub(v.mesh);
      if(sub.active()){ir::Mesh refined;refined.positions=sub.evaluate(v.mesh.positions);refined.triangles=sub.triangles();refined.hidden_polygons=v.mesh.hidden_polygons;b.add(refined,v.world);continue;}
    }
    b.add(v.mesh,v.world);
  }
  b.build();return b;
}
}
