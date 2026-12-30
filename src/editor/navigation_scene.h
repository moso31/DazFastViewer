#pragma once
#include "editor/navigation_brdf.h"
#include "editor/navigation_lighting.h"
#include "cycles/adapter.h"
#include "render_ir/emission.h"
#include <QImageReader>
#include <bit>
#include <cstring>
#include <map>

namespace dfv::editor::navigation {
// 每个原型只准备一次，散布变换与相机分开。工作线程不访问活动的场景或适配器。
struct Part {
  runtime::Subdivision subdivision;
  std::optional<runtime::GraftSurface> graft;
  size_t member=0;
  std::vector<ir::Transform> worlds;
  std::vector<ir::Vec3> points;
  std::vector<ir::Triangle> cage;
  std::vector<uint32_t> hidden,materials;
  bool smooth=true,floor=false;
  const auto &faces() const {
    return graft?graft->triangles(member):subdivision.active()?subdivision.triangles():cage;
  }
};
struct Paint {
  std::array<float,4> color,properties,emission;
  ir::Vec2 scale,offset;
  bool operator==(const Paint &)const=default;
};
struct Input {
  std::vector<Part> parts,crowds;
  std::vector<Paint> materials;
  std::vector<uint32_t> palette;
  std::vector<std::filesystem::path> files;
  ir::RenderOptions options;
  ir::Vec3 ambient;
  Lighting lighting;
  size_t faces=0,crowd_faces=0;
};

// 人群在相机停稳后重新选人，普通模型、材质槽和贴图没有变化。
// 独立收集可见批次，空批次也可替换上一次的几何。
inline void snapshot_crowds(Input &in,const ir::Scene &scene){
  for(const auto &o:scene.instances){
    const auto &m=scene.meshes[o.mesh];
    if(!o.visible||!m.dynamic_palette||m.triangles.empty())continue;
    auto &part=in.crowds.emplace_back();
    part.worlds.push_back(o.transform);
    for(auto id:o.materials)part.materials.push_back(in.palette.at(id));
    part.points=m.positions;part.cage=m.triangles;
    part.smooth=m.smooth;part.hidden=m.hidden_polygons;
    in.crowd_faces+=m.triangles.size();
  }
}

inline Input material_input(const ir::Scene &scene) {
  Input in;
  // DUF 散布可给相同的绘制参数分配独立材质编号。只用预览真正读取的参数区分批次。
  std::map<std::array<uint32_t,16>,uint32_t> paints;
  for(const auto &m:scene.materials){
    const float alpha=m.cloud||(!m.water&&m.transmission>.8f)?0.f:std::clamp(m.opacity,0.f,1.f);
    const auto c=m.water?ir::Vec3{.028f,.12f,.15f}:m.base_color;
    const float e=ir::emission_strength(m);
    const auto gloss=specular(m);
    const Paint paint{{c.x,c.y,c.z,alpha},
      {gloss.roughness,m.metallic,float(m.color_texture),float(m.opacity_texture)},
      {e*m.emission_color.x,e*m.emission_color.y,e*m.emission_color.z,std::sqrt(gloss.f0)},
      m.uv_scale,m.uv_offset};
    const auto [it,fresh]=paints.try_emplace(std::bit_cast<std::array<uint32_t,16>>(paint),uint32_t(in.materials.size()));
    if(fresh)in.materials.push_back(paint);
    in.palette.push_back(it->second);
  }
  for(const auto &t:scene.textures)in.files.push_back(t.file);
  in.options=scene.options;in.ambient=scene.environment;in.lighting.lights=scene.lights;
  return in;
}
inline Input snapshot(const ir::Scene &scene,const CyclesAdapter &adapter) {
  constexpr size_t refined_limit=1'500'000;
  Input in=material_input(scene);
  snapshot_crowds(in,scene);
  size_t joined=in.crowd_faces,regular=in.crowd_faces;
  std::map<std::pair<size_t,std::vector<uint32_t>>,std::vector<size_t>> prototypes;
  std::vector<size_t> sources;
  for(size_t i=0;i<scene.instances.size();++i){
    const auto &o=scene.instances[i];const auto &m=scene.meshes[o.mesh];
    if(!o.visible||m.dynamic_palette||m.triangles.empty())continue;
    auto materials=o.materials;
    for(auto &id:materials)id=in.palette.at(id);
    size_t member=0;
    const auto *g=adapter.graft_surface(i,member);
    if(!g){
      // Morph 导入会给每个可编辑对象复制网格。只有位置、拓扑、UV 和遮罩都一致时才复用。
      auto &list=prototypes[{m.triangles.size(),materials}];
      const auto match=std::find_if(list.begin(),list.end(),[&](size_t k){
        const auto index=scene.instances[sources[k]].mesh;
        if(index==o.mesh)return true;
        const auto &other=scene.meshes[index];
        return !adapter.subdivision(index).active()&&!adapter.subdivision(o.mesh).active()&&
          m.smooth==other.smooth&&m.hidden_polygons==other.hidden_polygons&&m.positions.size()==other.positions.size()&&
          !std::memcmp(m.positions.data(),other.positions.data(),m.positions.size()*sizeof(ir::Vec3))&&
          !std::memcmp(m.triangles.data(),other.triangles.data(),m.triangles.size()*sizeof(ir::Triangle));
      });
      if(match!=list.end()){in.parts[*match].worlds.push_back(o.transform);continue;}
      list.push_back(in.parts.size());
    }
    sources.push_back(i);
    auto &part=in.parts.emplace_back();part.worlds.push_back(o.transform);
    part.materials=std::move(materials);part.floor=m.id=="preview-floor";
    if(g){
      joined+=g->triangles(member).size();regular+=g->triangles(member).size();
    }
    else {
      joined+=m.triangles.size();
      const auto &sub=adapter.subdivision(o.mesh);
      regular+=sub.active()?sub.triangles().size():m.triangles.size();
    }
  }
  for(size_t k=0;k<sources.size();++k){
    const auto i=sources[k];
    const auto &o=scene.instances[i];const auto &m=scene.meshes[o.mesh];
    auto &part=in.parts[k];
    part.hidden=m.hidden_polygons;part.smooth=m.smooth;
    if(const auto *g=adapter.graft_surface(i,part.member);g&&std::min(regular,joined)<=refined_limit){
      part.graft=*g;part.worlds.front()=g->transform(scene,uint32_t(i));
    }else{
      if(regular<=refined_limit)part.subdivision=adapter.subdivision(o.mesh);
      if(!part.subdivision.active())part.cage=m.triangles;
      part.points=m.positions;
    }
    in.faces+=part.faces().size();
  }
  return in;
}

struct Vertex {Vec3 position;std::array<int8_t,4> normal;ir::Vec2 uv;uint32_t material;};
struct Batch {int first,count,transform,instances;};
struct Sphere {Vec3 center;float radius;};
struct Geometry {
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<Sphere> spheres;
  std::vector<ir::Transform> transforms;
  std::vector<Batch> batches;
  ir::Bounds bounds;
  size_t triangles=0;
};
struct Prepared {
  static constexpr int side=512,max_images=80;
  Geometry scene,crowds;
  std::vector<QImage> textures;
  std::vector<Paint> materials;
  Lighting lighting;
};
inline Geometry prepare_geometry(std::vector<Part> &parts,size_t faces,const std::vector<Paint> &materials,
                                 std::stop_token stop,std::vector<size_t> *uses=nullptr) {
  Geometry out;
  // 平面着色的人群每个三角形独占三个顶点，避免后台准备时反复扩容和复制。
  const bool flat=std::all_of(parts.begin(),parts.end(),[](const auto &p){return !p.smooth;});
  out.vertices.reserve(std::min<size_t>(flat?3*faces:faces,2'500'000));
  out.indices.reserve(3*std::min<size_t>(faces,2'500'000));
  for(auto &part:parts){
    if(stop.stop_requested())return {};
    if(part.subdivision.active())part.points=part.subdivision.evaluate(part.points);
    const auto &points=part.graft?part.graft->positions():part.points;
    const auto *ids=part.graft?&part.graft->vertices(part.member):nullptr;
    auto pos=[&](uint32_t i){const auto p=points[i];return Vec3{p.x,p.y,p.z};};
    auto indices=[&](const ir::Triangle &face){
      auto f=face.vertices;if(ids)for(auto &i:f)i=(*ids)[i];return f;
    };
    auto normal=[&](const auto &f){
      const auto a=pos(f[0]);return cross(pos(f[1])-a,pos(f[2])-a);
    };
    std::vector<Vec3> normals;
    if(part.smooth){
      normals.resize(points.size());
      for(const auto &face:part.faces()){
        const auto f=indices(face);const auto n=normal(f);
        for(auto i:f)normals[i]=normals[i]+n;
      }
      for(auto &n:normals)n=normalized(n);
    }
    // 对平滑面复用最近一个相同 UV 和材质的顶点，接缝两侧保持独立。
    std::vector<uint32_t> last(points.size(),UINT32_MAX);
    const int first=int(out.indices.size());
    for(const auto &face:part.faces()){
      if(stop.stop_requested())return {};
      if(std::binary_search(part.hidden.begin(),part.hidden.end(),face.source_polygon)||
         face.material_slot>=part.materials.size())continue;
      const auto id=part.materials[face.material_slot];
      if(id>=materials.size())continue;
      const auto &m=materials[id];
      if(m.color[3]<.1f)continue;
      if(uses)(*uses)[id]+=part.worlds.size();
      const auto f=indices(face);
      const auto flat=part.smooth?Vec3{}:normalized(normal(f));
      for(int j=0;j<3;++j){
        const auto uv=face.uv[j];const auto n=part.smooth?normals[f[j]]:flat;
        const ir::Vec2 texcoord{uv.x*m.scale.x+m.offset.x,uv.y*m.scale.y+m.offset.y};
        auto &index=last[f[j]];
        if(!part.smooth||index==UINT32_MAX||out.vertices[index].material!=id||out.vertices[index].uv!=texcoord){
          index=uint32_t(out.vertices.size());
          out.vertices.push_back({pos(f[j]),{int8_t(n.x*127),int8_t(n.y*127),int8_t(n.z*127),0},texcoord,id});
        }
        out.indices.push_back(index);
      }
    }
    const int count=int(out.indices.size())-first;
    if(!count)continue;
    ir::Bounds b;for(const auto p:points)b.add(p);
    for(const auto &world:part.worlds){
      ir::Bounds box;
      for(int i=0;i<8;++i)
        box.add(world.point({i&1?b.maximum.x:b.minimum.x,i&2?b.maximum.y:b.minimum.y,i&4?b.maximum.z:b.minimum.z}));
      if(!part.floor){out.bounds.add(box.minimum);out.bounds.add(box.maximum);}
      const auto c=box.center();
      out.spheres.push_back({{c.x,c.y,c.z},.867f*box.extent()});
    }
    out.batches.push_back({first,count,int(out.transforms.size()),int(part.worlds.size())});
    out.triangles+=size_t(count/3)*part.worlds.size();
    out.transforms.insert(out.transforms.end(),part.worlds.begin(),part.worlds.end());
    part={};
  }
  return out;
}
inline Prepared prepare_flat(Input in,std::stop_token stop){
  // 先发布同一份几何上的基础色，不等待 HDRI 解码和贴图缩放。
  Prepared out;
  out.materials=std::move(in.materials);
  for(auto &m:out.materials)m.properties[2]=m.properties[3]=-1;
  out.lighting=std::move(in.lighting);
  out.lighting.prepare(in.options,in.ambient,stop,true);
  return out;
}
inline Prepared prepare(Input in,std::stop_token stop,std::vector<size_t> uses={}) {
  Prepared out;
  uses.resize(in.materials.size());
  out.scene=prepare_geometry(in.parts,in.faces,in.materials,stop,&uses);
  out.crowds=prepare_geometry(in.crowds,in.crowd_faces,in.materials,stop,&uses);
  if(stop.stop_requested())return {};
  out.lighting=std::move(in.lighting);out.lighting.prepare(in.options,in.ambient,stop);
  // 按实际引用次数分配纹理层。片元采样 UV 与透明遮罩，保留树叶和发片的镂空。
  std::map<int,size_t> frequency;
  for(size_t i=0;i<uses.size();++i)if(uses[i])for(int k:{2,3}){
    const int id=int(in.materials[i].properties[k]);
    if(id>=0&&size_t(id)<in.files.size())frequency[id]+=uses[i];
  }
  std::vector<std::pair<int,size_t>> order(frequency.begin(),frequency.end());
  std::stable_sort(order.begin(),order.end(),[](auto a,auto b){return a.second>b.second;});
  std::vector<int> layers(in.files.size(),-1);
  for(const auto [id,weight]:order){
    if(stop.stop_requested())return {};
    if(out.textures.size()>=Prepared::max_images)break;
    if(in.files[id].empty())continue;
    QImageReader reader(QString::fromStdWString(in.files[id].wstring()));
    constexpr auto side=Prepared::side;
    reader.setScaledSize({side,side});
    auto image=reader.read().convertToFormat(QImage::Format_RGBA8888);
    if(image.isNull())continue;
    if(image.width()!=side||image.height()!=side)image=image.scaled(side,side);
    layers[id]=int(out.textures.size());out.textures.push_back(std::move(image));
  }
  for(auto &m:in.materials)for(int k:{2,3}){
    const auto id=int(m.properties[k]);
    m.properties[k]=id>=0&&size_t(id)<layers.size()?float(layers[id]):-1.f;
  }
  out.materials=std::move(in.materials);
  return out;
}
}
