#pragma once
#include "editor/geograft_materials.h"
#include "editor/geograft_visibility.h"
#include "runtime/picking.h"
#include "skin/micro_surface.h"
#include <QTreeWidget>
#include <algorithm>

namespace dfv::editor {
// 只用于组织场景树。角色、睫毛、衣服和附件都可能有名称相同的骨骼，按宿主实例各自记录。
struct SurfaceBranch {
  QTreeWidgetItem *root=nullptr,*left=nullptr,*right=nullptr,*chest=nullptr,*upper=nullptr,*pelvis=nullptr,*hip=nullptr;

  void remember(const runtime::Joint &joint,QTreeWidgetItem *item){
    if(joint.parent<0)return;
    auto named=[&](std::string_view id){return joint.id==id||joint.name==id;};
    if(named("lPectoral"))left=item;
    else if(named("rPectoral"))right=item;
    else if(named("chestLower")||named("chest"))chest=item;
    else if(named("chestUpper"))upper=item;
    else if(named("pelvis"))pelvis=item;
    else if(named("hip"))hip=item;
  }

  // 无骨架的网格也不把局部选区平铺在角色下。分组仅用于展开，不提供对象操作。
  QTreeWidgetItem *heading(const QString &name)const{
    auto *item=new QTreeWidgetItem(root,{name});
    item->setFlags(Qt::ItemIsEnabled);
    for(int i=0;i<3;++i)item->setData(0,Qt::UserRole+i,-1);
    return item;
  }
  QTreeWidgetItem *breast(int side=-1){
    if(side==runtime::left_areola&&left)return left;
    if(side==runtime::right_areola&&right)return right;
    if(left&&right&&left->parent()==right->parent()&&left->parent()!=root)return left->parent();
    if(!chest)chest=upper?upper:heading(QStringLiteral("胸部"));
    return chest;
  }
  QTreeWidgetItem *pelvic_parent(){
    if(!pelvis)pelvis=hip?hip:heading(QStringLiteral("骨盆"));
    return pelvis;
  }

  void add_local_surfaces(const Document &d,size_t target){
    const auto &scene=d.loaded.scene;
    const auto &host=scene.instances.at(d.catalog.targets.at(target).instance);
    if(host.shell_source>=0||host.graft_source>=0)return;
    runtime::JointRegions local;
    runtime::local_surfaces(local,scene.meshes.at(host.mesh));
    if(local.surfaces.empty())return;
    QVariantList replacements;
    for(auto t:geograft_targets(d,target))if(hd_nipple_graft(d,t))replacements.push_back(int(t));
    for(int key:{runtime::left_areola,runtime::right_areola}){
      if(std::find(local.surfaces.begin(),local.surfaces.end(),key)==local.surfaces.end())continue;
      auto *part=new QTreeWidgetItem(breast(key),{key==runtime::left_areola?QStringLiteral("左乳头与乳晕"):QStringLiteral("右乳头与乳晕")});
      part->setData(0,Qt::UserRole,int(target));part->setData(0,Qt::UserRole+1,key);part->setData(0,Qt::UserRole+2,-1);
      part->setFlags(part->flags()&~Qt::ItemIsUserCheckable);
      part->setData(0,local_replacements_role,replacements);
      part->setToolTip(0,QStringLiteral("本体局部选区。按 F 聚焦此侧，微观参数由两侧共用。"));
    }
  }
};

enum class GraftLocation {other,breast,pelvis};
inline GraftLocation graft_location(const Document &d,size_t target){
  const auto &scene=d.loaded.scene;
  const auto &instance=scene.instances.at(d.catalog.targets.at(target).instance);
  if(instance.shell_source>=0||instance.graft_source<0)return GraftLocation::other;
  const auto &mesh=scene.meshes.at(instance.mesh);
  if(mesh.graft_vertex_pairs.empty())return GraftLocation::other;
  const auto strategy=geograft_material_strategy(d,target);
  if(strategy==GeograftMaterialStrategy::hd_nipples)return GraftLocation::breast;
  if(strategy==GeograftMaterialStrategy::golden_palace)return GraftLocation::pelvis;
  for(uint32_t i=0;i<mesh.material_slots.size();++i){
    const auto zone=skin::region(mesh,i,UINT32_MAX);
    if(zone==skin::Zone::genital)return GraftLocation::pelvis;
    if(zone==skin::Zone::areola)return GraftLocation::breast;
  }
  return GraftLocation::other;
}

// 只细分直接挂在宿主上的附件。保留文件中已有的具体骨骼、场景组和嵌套附件层级。
inline QTreeWidgetItem *graft_tree_parent(const Document &d,size_t target,QTreeWidgetItem *parent,
                                          std::vector<SurfaceBranch> &branches){
  const auto &instance=d.loaded.scene.instances.at(d.catalog.targets.at(target).instance);
  if(instance.graft_source<0||instance.shell_source>=0)return parent;
  auto &host=branches.at(size_t(instance.graft_source));
  if(!host.root||(parent&&parent!=host.root))return parent;
  switch(graft_location(d,target)){
    case GraftLocation::breast:return host.breast();
    case GraftLocation::pelvis:return host.pelvic_parent();
    default:return parent;
  }
}
}
