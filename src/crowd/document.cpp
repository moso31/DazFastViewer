#include "crowd/document.h"
#include "editor/document.h"
#include "daz/documents.h"
#include <cmath>

namespace dfv::crowd {
namespace {
using namespace dfv::ir;
using Path=std::filesystem::path;
// 与 test5 的实例目标共用 DSF。只读取本机内容库，缺少资源时由内置低模接替。
Mesh load_stand(const Path &path){
  // document_view 的轻量视图会略过 geometry_library。
  const auto d=nlohmann::json::parse(daz::document_bytes(path));
  const auto &g=d.at("geometry_library").at(0);
  const std::vector<std::string> expected={"Feet","Arms_and_Face","Legs","Torso","Hair"};
  if(g.at("polygon_material_groups").at("values")!=expected)throw std::runtime_error("LoRez 材质槽变化");
  Mesh m;Bounds box;
  for(const auto &v:g.at("vertices").at("values")){
    ir::Vec3 p={v.at(0),-v.at(2).get<float>(),v.at(1)};
    box.add(p);m.positions.push_back(p);
  }
  const float height=box.maximum.z-box.minimum.z;
  if(!(height>0)||m.positions.size()>8192)throw std::runtime_error("LoRez 网格无效");
  for(auto &p:m.positions)p={p.x/height,p.y/height,(p.z-box.center().z)/height};
  for(const auto &face:g.at("polylist").at("values")){
    if(face.size()!=5||face.at(1).get<unsigned>()>=5)throw std::runtime_error("LoRez 面组无效");
    Triangle t;t.material_slot=face.at(1);
    for(int k=0;k<3;++k){t.vertices[k]=face.at(k+2);if(t.vertices[k]>=m.positions.size())throw std::runtime_error("LoRez 索引无效");}
    m.triangles.push_back(t);
  }
  if(m.triangles.empty()||m.triangles.size()>8192)throw std::runtime_error("LoRez 面数无效");
  return m;
}
Library::Models load_models(const std::vector<Path> &roots){
  const std::array<std::string,4> names={"LRC Male Stand","LRC Female Stand","LRC Male Child Stand","LRC Female Child Stand"};
  for(const auto &root:roots){
    const auto base=root/"data/Marshian/LoRez Crowds";
    std::error_code ec;if(!std::filesystem::is_directory(base,ec))continue;
    Library::Models result;
    try{
      for(int i=0;i<4;++i)result[i]=load_stand(base/names[i]/(names[i]+".dsf"));
      return result;
    }catch(const std::exception &){continue;}
  }
  return {};
}
}
const Library::Models &Library::models()const{
  // 创建对象时只记录内容库路径，第一次需要近景站姿时由网格工作线程读取。
  std::call_once(request_,[this]{models_=load_models(roots);available_=!models_.front().triangles.empty();});
  return models_;
}
ir::Bounds bounds(const Config &c,const ir::Transform &world,float ground_height){
  ir::Bounds b;
  double scale=c.person_scale;
  const auto n=count(c);
  for(const auto &[index,value]:c.scale_overrides)if(index<n)scale=std::max(scale,value);
  // 体积仅限制脚底位置。巨型人物的头顶、肩宽也需要纳入打开场景时的取景范围。
  const float pad=float(.4*scale);
  if(c.project_ground){
    const auto &m=world.value;
    const float top=ground_height+float(1.87*scale)*std::max({std::hypot(m[0],m[4],m[8]),
        std::hypot(m[1],m[5],m[9]),std::hypot(m[2],m[6],m[10])});
    for(int k=0;k<8;++k){
      auto p=world.point({float(c.width*.5+pad)*(k&1?1.f:-1.f),float(c.depth*.5+pad)*(k&2?1.f:-1.f),0});
      p.z=k&4?top:ground_height;b.add(p);
    }
    return b;
  }
  const float top=float(c.height+std::max(0.,1.87*scale-std::min(1.1,c.height)));
  for(int k=0;k<8;++k)b.add(world.point({float(c.width*.5+pad)*(k&1?1.f:-1.f),
      float(c.depth*.5+pad)*(k&2?1.f:-1.f),k&4?top:0.f}));
  return b;
}
void install(editor::Document &d,const std::string &id,float z,const std::vector<Path> &roots,bool record){
  auto &s=d.loaded.scene;
  if(id.empty()||!std::isfinite(z)||d.crowds.contains(id)||
     std::any_of(d.loaded.nodes.begin(),d.loaded.nodes.end(),[&](const auto &v){return v.id==id;})||
     std::any_of(s.instances.begin(),s.instances.end(),[&](const auto &v){return v.id==id;}))
    throw std::runtime_error("人群对象标识或位置无效");
  const auto assets=d.crowds.empty()?std::make_shared<const Library>(roots):d.crowds.begin()->second;
  d.crowds.emplace(id,assets);
  ir::Instance instance;instance.id=instance.instance_node=id;instance.instance_label="人群";
  instance.transform=ir::Transform::translate({0,0,z});instance.mesh=uint32_t(s.meshes.size());
  ir::Mesh mesh;mesh.id=id+"/geometry";mesh.smooth=false;mesh.dynamic_palette=true;
  const auto box=bounds(Config{},{});
  mesh.positions={box.minimum,box.maximum};
  auto palette=[&](const char *group,std::initializer_list<ir::Vec3> colors){
    int index=0;
    for(auto rgb:colors){
      std::string slot=std::string(group)+" "+std::to_string(++index);
      mesh.material_slots.push_back(slot);
      ir::Material m;m.id=id+"/"+slot;m.base_color=rgb;m.roughness=.72f;
      instance.materials.push_back(uint32_t(s.materials.size()));s.materials.push_back(std::move(m));
    }
  };
  palette("鞋",{{.027f,.019f,.025f}});
  palette("肤色",{{.76f,.44f,.29f},{.47f,.24f,.13f},{.28f,.12f,.065f},{.12f,.052f,.029f}});
  palette("下装",{{.028f,.043f,.086f},{.056f,.11f,.18f},{.21f,.15f,.099f},{.038f,.034f,.039f}});
  palette("上装",{{.055f,.107f,.21f},{.43f,.055f,.045f},{.86f,.75f,.61f},{.055f,.18f,.145f},
                  {.75f,.33f,.047f},{.035f,.032f,.036f},{.17f,.30f,.47f},{.31f,.145f,.25f},
                  {.54f,.32f,.22f},{.21f,.235f,.236f},{.16f,.19f,.086f},{.80f,.82f,.79f}});
  palette("头发",{{.021f,.012f,.01f},{.089f,.044f,.024f},{.34f,.215f,.089f},{.25f,.21f,.18f}});
  runtime::Target t;t.id=id;t.label=instance.instance_label;t.instance=uint32_t(s.instances.size());
  daz::AssetNode node;node.id=id;node.label=t.label;
  d.loaded.nodes.push_back(node);d.catalog.targets.push_back(t);d.formulas.graphs.emplace_back();
  s.meshes.push_back(std::move(mesh));s.instances.push_back(std::move(instance));++d.asset_revision;
  if(record)d.operations.push_back({{"op","crowd"},{"id",id},{"base_z",z}});
}
}
