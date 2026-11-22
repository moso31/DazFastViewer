#include "daz/male_baby.h"
#include "daz/documents.h"
#include "daz/loader.h"
#include "runtime/conform.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace dfv::daz {
namespace {
namespace fs=std::filesystem;
using J=nlohmann::json;
using V=ir::Vec3;
using Face=std::array<uint32_t,3>;
V add(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
V sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
V mul(V a,float k){return {a.x*k,a.y*k,a.z*k};}
float square(V v){return v.x*v.x+v.y*v.y+v.z*v.z;}
V vector(const J &row,size_t start){
  if(row.size()!=start+3)throw std::runtime_error("坐标维数错误");
  V v{row.at(start),row.at(start+1),row.at(start+2)};
  if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z))throw std::runtime_error("坐标非有限");
  return v;
}
const J &rows(const J &entry){
  const auto &values=entry.at("values");
  if(!values.is_array()||entry.at("count").get<size_t>()!=values.size())throw std::runtime_error("资产数组长度不符");
  return values;
}
struct Figure {
  std::vector<V> rest,clone;
  std::vector<uint64_t> regions,face_regions;
  std::vector<Face> faces;
  std::map<std::string,double> rig;
};
std::vector<V> deltas(const J &shape,size_t vertices){
  if(shape.at("vertex_count").get<size_t>()!=vertices)throw std::runtime_error("形变与基础网格顶点数不符");
  std::vector<V> result(vertices);
  std::vector<bool> used(vertices);
  for(const auto &row:rows(shape.at("deltas"))){
    const auto i=row.at(0).get<uint32_t>();
    if(used.at(i))throw std::runtime_error("形变顶点重复");
    used[i]=true;result[i]=vector(row,1);
  }
  return result;
}
const J &modifier(const J &doc,const std::string &id){
  const auto &mods=doc.at("modifier_library");
  const auto found=std::find_if(mods.begin(),mods.end(),[&](const J &m){return m.at("id")==id;});
  if(found==mods.end())throw std::runtime_error("找不到形变 "+id);
  return *found;
}
Figure figure(const fs::path &base,const fs::path &clone,const std::string &clone_id,std::map<std::string,unsigned> &materials){
  Figure f;
  const auto doc=read_document_file(base);
  const auto &g=doc.at("geometry_library").at(0);
  for(const auto &row:rows(g.at("vertices")))f.rest.push_back(vector(row,0));
  f.regions.resize(f.rest.size());
  std::vector<uint64_t> masks;
  for(const auto &name:rows(g.at("polygon_material_groups"))){
    auto [it,inserted]=materials.try_emplace(name.get<std::string>(),unsigned(materials.size()));
    if(it->second>=64)throw std::runtime_error("基型材质区域过多");
    masks.push_back(uint64_t(1)<<it->second);
  }
  for(const auto &poly:rows(g.at("polylist"))){
    const auto mask=masks.at(poly.at(1).get<size_t>());
    for(size_t i=2;i<poly.size();++i)f.regions.at(poly.at(i).get<uint32_t>())|=mask;
    for(size_t i=3;i+1<poly.size();++i){
      f.faces.push_back({poly.at(2),poly.at(i),poly.at(i+1)});f.face_regions.push_back(mask);
    }
  }
  for(const auto &node:doc.at("node_library"))for(const char *prop:{"center_point","end_point","orientation"}){
    for(const auto &axis:array_member(node,prop))
      f.rig[node.at("id").get<std::string>()+"?"+prop+"/"+axis.at("id").get<std::string>()]=axis.value("value",0.);
  }
  const auto clone_doc=document_view(clone,DocumentView::payload);
  f.clone=deltas(modifier(*clone_doc,clone_id).at("morph"),f.rest.size());
  for(size_t i=0;i<f.rest.size();++i)f.clone[i]=add(f.rest[i],f.clone[i]);
  return f;
}
struct Correspondence {
  Face face{};
  V weights{};
  V sample(const std::vector<V> &positions) const {
    return add(add(mul(positions[face[0]],weights.x),mul(positions[face[1]],weights.y)),mul(positions[face[2]],weights.z));
  }
};
std::vector<Correspondence> bind_figures(const Figure &female,const Figure &male){
  // DSON 坐标为厘米。两套 Clone 都吻合且同材质的唯一点保留原始顶点差值。
  constexpr float tolerance=.01f;
  std::vector<uint32_t> order(female.rest.size());
  std::iota(order.begin(),order.end(),0u);
  std::sort(order.begin(),order.end(),[&](auto a,auto b){return female.rest[a].x<female.rest[b].x;});
  std::vector<int> direct(male.rest.size(),-1);
  std::vector<unsigned> uses(female.rest.size());
  for(size_t i=0;i<male.rest.size();++i){
    const auto p=male.clone[i];size_t count=0;
    auto it=std::lower_bound(order.begin(),order.end(),p.x-tolerance,[&](auto j,float x){return female.rest[j].x<x;});
    for(;it!=order.end()&&female.rest[*it].x<=p.x+tolerance;++it){
      const auto j=*it;
      if((male.regions[i]&female.regions[j])&&square(sub(female.rest[j],p))<=tolerance*tolerance&&
         square(sub(female.clone[j],male.rest[i]))<=tolerance*tolerance){
        ++count;++uses[j];direct[i]=int(j);
      }
    }
    if(count!=1)direct[i]=-1;
  }
  std::vector<Correspondence> result(male.rest.size());
  for(size_t i=0;i<result.size();++i){
    if(direct[i]>=0&&uses[direct[i]]==1){
      const auto v=uint32_t(direct[i]);result[i]={{v,v,v},{1,0,0}};continue;
    }
    // 两套基型中的误差共同选择三角面，避免瞳孔、指甲等相邻表面错配。
    float best=std::numeric_limits<float>::infinity();
    for(size_t t=0;t<female.faces.size();++t){
      if(!(male.regions[i]&female.face_regions[t]))continue;
      const auto &face=female.faces[t];const auto &[a,b,c]=face;
      const auto &rest=female.rest;
      Correspondence candidate{face,runtime::closest_barycentric(male.clone[i],rest[a],rest[b],rest[c])};
      const float distance=square(sub(candidate.sample(rest),male.clone[i]))+square(sub(candidate.sample(female.clone),male.rest[i]));
      if(distance<best){best=distance;result[i]=candidate;}
    }
    if(!std::isfinite(best))throw std::runtime_error("男性基型存在无法对应的表面区域");
  }
  return result;
}
std::string fragment(const std::string &uri){
  const auto u=decode_uri(uri);const auto hash=u.find('#');
  if(hash==u.npos||u.find('?',hash)==u.npos)throw std::runtime_error("Baby 公式缺少通道地址");
  return u.substr(hash+1);
}
void retarget_rig(J &formulas,const Figure &female,const Figure &male){
  // 同名关节的静止中心、端点和朝向可能不同。权重 1 对齐婴儿骨架，权重 0 保留男性骨架。
  std::set<std::string> adjusted;
  for(auto &formula:formulas){
    const auto key=fragment(formula.at("output"));
    auto &ops=formula.at("operations");
    if(!adjusted.insert(key).second||ops.size()!=3||ops[0].at("op")!="push"||
       fragment(ops[0].at("url"))!="G8Baby_Shape?value"||ops[1].at("op")!="push"||ops[2].at("op")!="mult")
      throw std::runtime_error("无法识别 Baby 骨架修正："+key);
    double delta=female.rig.at(key)+ops[1].at("val").get<double>()-male.rig.at(key);
    if(key.find("?orientation/")!=key.npos)delta=std::remainder(delta,360.);
    ops[1]["val"]=delta;
  }
  for(const auto &[key,rest]:female.rig){
    if(adjusted.contains(key)||!male.rig.contains(key))continue;
    double delta=rest-male.rig.at(key);
    if(key.find("?orientation/")!=key.npos)delta=std::remainder(delta,360.);
    if(std::abs(delta)<1e-5)continue;
    formulas.push_back({{"output","#"+key},{"operations",J::array({J{{"op","push"},{"url","#G8Baby_Shape?value"}},J{{"op","push"},{"val",delta}},J{{"op","mult"}}})}});
  }
}
}

MaleBabyAsset load_male_baby(const std::vector<std::filesystem::path> &roots){
  const fs::path base="data/DAZ 3D/Genesis 8",kit=base/"Female/Morphs/Sixus1/Genesis 8 Baby";
  auto locate=[&](const fs::path &relative){
    for(const auto &root:roots)if(document_exists(root/relative))return root/relative;
    return fs::path{};
  };
  auto required=[&](const fs::path &relative){
    auto file=locate(relative);if(file.empty())throw std::runtime_error("缺少 "+relative.generic_string());return file;
  };
  MaleBabyAsset asset;
  if(locate(kit/"Genesis 8 Baby.dsf").empty())return asset;
  std::map<std::string,unsigned> materials;
  const auto female=figure(required(base/"Female/Genesis8Female.dsf"),required(base/"Female/Morphs/DAZ 3D/Clones/CloneGenesis8Male.dsf"),"CloneGenesis8Male",materials);
  const auto male=figure(required(base/"Male/Genesis8Male.dsf"),required(base/"Male/Morphs/DAZ 3D/Clones/CloneGenesis8Female.dsf"),"CloneGenesis8Female",materials);
  const auto bindings=bind_figures(female,male);
  asset.vertices=male.rest.size();asset.topology=male.faces;
  std::vector<std::string> ids={"Genesis 8 Baby","G8Baby_Shape","G8Baby_Scale"};
  for(const char *part:{"EyesClosed_ADJ","FrArmBend_135_JCM","pJCMFootDwn_75","pJCMFootUp_40","pJCMHandDwn_70","pJCMHandUp_80","pJCMShldrFwd_110","ShinBend_130_JCM","ShldrBend_40_JCM","ShldrBend_90_JCM"})
    for(const char *side:{"_L","_R"})ids.push_back(std::string("G8BABY_")+part+side);
  for(const char *part:{"pJCMAbdomen2BK_50","pJCMAbdomen2Fwd_40","pJCMAbdomenFwd_35","pJCMChestFwd_35"})ids.push_back(std::string("G8BABY_")+part);
  const std::string prefix(runtime::male_baby_prefix);
  auto address=[&](const std::string &uri){
    auto key=fragment(uri);const auto pos=key.find('?');const auto name=key.substr(0,pos);
    if(key.substr(pos)!="?value")return "$node/"+(name=="Genesis8Female"?"Genesis8Male":name)+key.substr(pos);
    if(std::find(ids.begin(),ids.end(),name)!=ids.end())return prefix+key;
    return "$local/#"+key;
  };
  for(const auto &id:ids){
    const auto file=required(kit/(id+".dsf"));
    const auto document=document_view(file,DocumentView::payload);const auto &m=modifier(*document,id),&channel=m.at("channel");
    runtime::Morph item;item.id=prefix+id;item.channel_id=id;item.channel_name=channel.value("name",id);
    item.label=id=="Genesis 8 Baby"?"Genesis 8 Baby (G8M)":id;item.owner="Genesis8Male";
    const auto path=file.generic_u8string();item.source.assign(path.begin(),path.end());
    item.group=m.value("group","");item.visible=channel.value("visible",true);
    item.minimum=channel.value("min",0.f);item.maximum=channel.value("max",1.f);item.step=channel.value("step_size",.01f);
    item.clamped=channel.value("clamped",true);item.auto_follow=channel.value("auto_follow",false);
    item.kind=m.contains("morph")?"sparse":"control";item.geometry_validation="g8m_baby_clone_transfer";
    if(m.contains("morph")){
      const auto original=deltas(m.at("morph"),female.rest.size());
      for(uint32_t v=0;v<bindings.size();++v){
        V delta=bindings[v].sample(original);
        if(id=="G8Baby_Shape")delta=add(delta,sub(male.clone[v],male.rest[v]));
        if(delta!=V{})item.offsets.push_back({v,{delta.x*.01f,-delta.z*.01f,delta.y*.01f}});
      }
      item.source_vertex_count=male.rest.size();item.source_offset_count=item.offsets.size();
    }
    auto formulas=m.at("formulas");
    if(id=="G8Baby_Shape")retarget_rig(formulas,female,male);
    item.formula_count=formulas.size();
    append_formulas(asset.formulas,uint32_t(asset.morphs.size()),formulas,address);
    asset.morphs.push_back(std::move(item));
  }
  return asset;
}
void append_male_baby(const MaleBabyAsset &asset,const ir::Mesh &mesh,runtime::Target &target,FormulaSource &source,J &items){
  if(asset.morphs.empty())return;
  if(mesh.positions.size()!=asset.vertices||mesh.triangles.size()!=asset.topology.size()||
     !std::equal(mesh.triangles.begin(),mesh.triangles.end(),asset.topology.begin(),[](const auto &tri,const auto &face){return tri.vertices==face;}))
    throw std::runtime_error("角色网格与 Genesis 8 Male 基础拓扑不一致");
  const auto first=uint32_t(target.morphs.size());
  std::vector<uint32_t> symbols;
  for(const auto &key:asset.formulas.symbols)symbols.push_back(source.symbol(key));
  for(auto e:asset.formulas.expressions){
    e.owner+=first;e.output=symbols.at(e.output);
    if(e.linear_input>=0)e.linear_input=int(symbols.at(size_t(e.linear_input)));
    for(auto &op:e.code)if(op.code==runtime::Op::channel)op.index=symbols.at(op.index);
    source.expressions.push_back(std::move(e));
  }
  for(const auto &m:asset.morphs){
    target.morphs.push_back(m);
    items.push_back({{"id",m.id},{"channel_id",m.channel_id},{"label",m.label},{"group",m.group},{"source",m.source},{"kind",m.kind},
      {"geometry_validation",m.geometry_validation},{"offsets",m.offset_count()},{"formula_count",m.formula_count},{"visible",m.visible},{"auto_follow",m.auto_follow}});
  }
  source.alias_symbols.resize(target.morphs.size());
}
}
