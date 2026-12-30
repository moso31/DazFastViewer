#pragma once
#include "editor/navigation_ray.h"
#include "editor/navigation_ray_types.h"
#include "runtime/conform.h"
#include <set>

namespace dfv::editor::navigation {
// 保留每个面的顶点对应关系。前后两次位置可以相差很远，空间相邻不代表属于同一块皮肤。
struct PoseSurface {
  using Cages=std::map<uint32_t,std::vector<ir::Vec3>>;
  using Groups=std::map<uint32_t,std::vector<uint32_t>>;
  std::vector<dfv_ray::PoseVertex> vertices;
  std::vector<dfv_ray::PoseTriangle> triangles;
  std::set<uint32_t> replaced;
  std::map<uint32_t,ir::Transform> follows,strands;

  bool build(const Pose &pose,const Cages &reference,const Groups &groups,
             std::span<const uint32_t> palette,ir::Vec3 origin){
    vertices.clear();triangles.clear();replaced.clear();follows.clear();strands.clear();
    const auto &scene=pose.scene;
    auto mesh=[&](uint32_t i)->const ir::Mesh &{return scene.meshes.at(scene.instances.at(i).mesh);};
    auto positions=[&](uint32_t i)->const std::vector<ir::Vec3> &{
      const auto p=pose.preview.points.find(i);
      return p==pose.preview.points.end()?mesh(i).positions:p->second;
    };
    auto local=[&](uint32_t i){
      auto world=scene.instances[i].transform;
      world.value[3]-=origin.x;world.value[7]-=origin.y;world.value[11]-=origin.z;
      return world;
    };
    // 与后台附件求值共用锚点。点集取自同一份快照，快速连续编辑不会重复累积增量。
    for(const auto &a:pose.attachments){
      if(std::find(pose.members.begin(),pose.members.end(),a.follower)==pose.members.end())continue;
      const auto ref=reference.find(a.source);
      if(ref==reference.end()||a.anchors.empty())continue;
      const auto &now=positions(a.source);const auto world=local(a.source);
      std::vector<ir::Vec3> before,after;
      for(auto v:a.anchors){
        if(v>=ref->second.size()||v>=now.size())return false;
        before.push_back(world.point(ref->second[v]));after.push_back(world.point(now[v]));
      }
      follows[a.follower]=before==after?ir::Transform{}:runtime::fit_rigid(before,after);
    }
    // 多个 GeoGraft 部件在 Cycles 中可以合成一个实例，遮挡和替换也必须以整组为单位。
    for(uint32_t owner:pose.members){
      const auto group=groups.find(owner);
      if(group==groups.end()||replaced.contains(owner)||follows.contains(owner))continue;
      bool changed=false;
      for(auto i:group->second){
        const auto ref=reference.find(i);
        if(ref==reference.end()||i>=scene.instances.size()||positions(i).size()!=ref->second.size())return false;
        const int shell=scene.instances[i].shell_source;
        changed|=positions(i)!=ref->second||(shell>=0&&pose.preview.points.contains(shell));
      }
      if(!changed)continue;
      const size_t first=triangles.size();
      for(uint32_t i:group->second){
        const auto &object=scene.instances[i];const auto &m=mesh(i);
        const auto &from=reference.at(i),&to=positions(i);
        const auto world=local(i);
        if(!m.curves.empty()){
          // 拖动期间用发根的刚性拟合移动共享曲线，不为每一帧重建整头发丝。
          std::vector<ir::Vec3> roots,moved;
          const size_t step=(m.curves.size()+127)/128;
          for(size_t c=0;c<m.curves.size();c+=step){
            const auto &keys=m.curves[c].vertices;
            if(keys.empty()||keys.front()>=to.size())continue;
            roots.push_back(world.point(from[keys.front()]));
            moved.push_back(world.point(to[keys.front()]));
          }
          if(roots!=moved)strands[i]=runtime::fit_rigid(roots,moved);
          if(m.triangles.empty())continue;
        }
        const unsigned offset=unsigned(vertices.size());
        vertices.resize(vertices.size()+to.size());
        auto put=[](float *p,ir::Vec3 v){p[0]=v.x;p[1]=v.y;p[2]=v.z;};
        const auto shell=pose.preview.points.find(uint32_t(object.shell_source));
        for(size_t v=0;v<to.size();++v){
          auto &vertex=vertices[offset+v];
          auto x=to[v];
          if(shell!=pose.preview.points.end()&&shell->second.size()==to.size()){
            const auto a=mesh(shell->first).positions[v],b=shell->second[v];
            x.x+=b.x-a.x;x.y+=b.y-a.y;x.z+=b.z-a.z;
          }
          put(vertex.position,world.point(x));put(vertex.reference,world.point(from[v]));
        }
        if(object.graft_source>=0&&!pose.preview.points.empty()){
          const auto &parent=positions(object.graft_source);
          const auto frame=local(object.graft_source);
          for(auto [a,b]:m.graft_vertex_pairs)if(a<to.size()&&b<parent.size())
            put(vertices[offset+a].position,frame.point(parent[b]));
        }
        for(const auto &t:m.triangles){
          if(!m.draws(t)||t.material_slot>=object.materials.size())continue;
          const auto material=object.materials[t.material_slot];
          if(material>=palette.size())return false;
          auto &f=triangles.emplace_back();f.material=palette[material];
          for(int k=0;k<3;++k){
            if(t.vertices[k]>=to.size())return false;
            f.vertices[k]=offset+t.vertices[k];
            f.uv[2*k]=t.uv[k].x;f.uv[2*k+1]=t.uv[k].y;
          }
          if(m.smooth){
            auto point=[&](int k){const auto *p=vertices[f.vertices[k]].position;return Vec3{p[0],p[1],p[2]};};
            const auto n=cross(point(1)-point(0),point(2)-point(0));
            for(auto j:f.vertices){
              auto *v=vertices[j].normal;v[0]+=n.x;v[1]+=n.y;v[2]+=n.z;
            }
          }
        }
      }
      if(triangles.size()>first)replaced.insert(owner);
    }
    return true;
  }
};
}
