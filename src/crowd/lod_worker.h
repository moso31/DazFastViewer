#pragma once
#include "bench/fixtures.h"
#include "crowd/render.h"
#include "crowd/math.h"
#include "viewport/overlay.h"
#include <future>

namespace dfv::crowd {
// 只保留一份计算任务。输入由不可变人群帧和相机快照组成，不读写正在显示的场景。
class LodWorker {
public:
  struct Key {
    uint64_t generation,revision,epoch;
    int width,height;
    float ground_height;
    bool preview;
    uint64_t base_epoch=0;
    bool operator==(const Key &) const=default;
  };
  struct Item {
    std::string id;
    uint32_t mesh;
    ir::Transform world;
    std::shared_ptr<const Library> library;
    Config config;
    Stats stats;
    FaceRanges ranges;
    std::vector<ir::Vec3> palette;
    bool empty=false;
    ViewRequest request;
  };
  struct Result {
    Key key;
    CameraState view;
    std::vector<Item> items;
    runtime::PickingScene picking;
    HoverOverlay overlay;
    ir::Scene geometry;
    std::vector<HoverOverlay::CrowdVertex> supplement;
    double ms=0;
    std::string error;
  };
private:
  std::future<std::unique_ptr<Result>> job_;
  std::unique_ptr<Result> ready_;
  // 保留原来已经在光追场景里的几何。移动期间只光栅化预留区之外的成员，
  // 以及推近后需要从远景轮廓升级为立体模型的前排，避免同一地块叠两层人。
  static void supplement(Result &result,const Item &item,const ir::Camera &base){
    const auto &mesh=result.geometry.meshes[item.mesh];
    const auto old=ir::inverse(base.transform),current=ir::inverse(result.geometry.camera.transform);
    const float unit=std::tan(base.fov*.5f)/std::min(base.width,base.height);
    const auto inside=[&](ir::Vec3 p,float extent){
      const float k=p.z*unit*extent;
      return p.z>0&&std::abs(p.x)<=k*base.width&&std::abs(p.y)<=k*base.height;
    };
    const auto channel=[](float v){return uint8_t(std::sqrt(std::clamp(v,0.f,1.f))*255.f+.5f);};
    for(size_t i=0;i<item.ranges.size();++i){
      const auto begin=item.ranges[i].first;
      const auto end=i+1<item.ranges.size()?item.ranges[i+1].first:mesh.triangles.size();
      const auto point=item.world.point(mesh.positions[mesh.triangles[begin].vertices[0]]);
      const auto before=old.point(point),after=current.point(point);
      const bool model=end-begin>5;
      if(!model&&!inside(after,near_extent))continue;
      if(!item.empty&&inside(before,preview_extent)){
        if(!model||(inside(before,detail_extent)&&before.z<after.z*1.5f))continue;
      }
      for(size_t face=begin;face<end;++face){
        const auto &t=mesh.triangles[face];
        const auto a=item.world.point(mesh.positions[t.vertices[0]]),b=item.world.point(mesh.positions[t.vertices[1]]),
                   c=item.world.point(mesh.positions[t.vertices[2]]);
        const auto normal=unit_vector(cross(b-a,c-a));
        const auto rgb=item.palette.at(t.material_slot)*(.36f+.54f*std::abs(dot(normal,{0,-.6f,.8f})));
        const std::array<uint8_t,4> color={channel(rgb.x),channel(rgb.y),channel(rgb.z),255};
        for(auto p:{a,b,c})result.supplement.push_back({p,color});
      }
    }
  }
public:
  // 小幅操作直接显示预留区，在外圈用尽前才需要另取一批人。
  static bool moved(const CameraState &from,const CameraState &to,float factor=1){
    const auto d=to.target-from.target;
    const float pan=.18f*from.distance*factor;
    return d.x*d.x+d.y*d.y+d.z*d.z>pan*pan||
           std::abs(to.distance-from.distance)>.32f*from.distance*factor||
           std::abs(to.pitch-from.pitch)>.21f*factor||std::abs(to.yaw-from.yaw)>.21f*factor;
  }
  // 连续移动时允许采用仍覆盖当前视野的上一批预览。停稳后的网格和拾取须严格匹配相机。
  bool prepare(Key key,const CameraState &view,const CameraState &previous,const Libraries &libraries,const Groups &groups,const Runtime &runtime,
               const ir::Scene &scene,const std::vector<uint8_t> &pickable){
    if(key.preview)key.base_epoch=previous.epoch;
    if(job_.valid()){
      if(job_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
      ready_=job_.get();
    }
    if(ready_){
      auto match=key;
      if(key.preview&&!moved(ready_->view,view,1.75f))match.epoch=ready_->key.epoch;
      if(match==ready_->key)return true;
    }
    ready_.reset();
    auto input=std::make_unique<Result>();
    input->key=key;input->view=view;
    for(const auto &instance:scene.instances){
      if(!instance.visible)continue;
      const auto lib=libraries.find(instance.id);
      if(lib==libraries.end())continue;
      if(key.preview){
        const auto old=runtime.report.find(instance.id);
        if(old==runtime.report.end()||!old->second.total)continue;
        // 上帧能装下整群也可能从全景直接推到近景，此时要及时升级前排人物。
        if(!old->second.partial_view&&view.distance>=previous.distance)continue;
      }
      const auto &c=groups.at(instance.id);
      input->items.push_back({instance.id,instance.mesh,instance.transform,lib->second,c,runtime.cached(instance.id,c),{}});
      if(key.preview){
        auto &item=input->items.back();
        item.empty=scene.meshes[item.mesh].triangles.empty();
        for(auto m:instance.materials)item.palette.push_back(scene.materials.at(m).base_color);
      }
    }
    if(input->items.empty()){ready_=std::move(input);return true;}
    // 保留索引以便直接交换拾取树，不复制其他角色的几何、骨骼、贴图和材质。
    auto &copy=input->geometry;
    const auto base=render_camera(previous,key.width,key.height);
    copy.camera=render_camera(view,key.width,key.height);copy.meshes.resize(scene.meshes.size());
    if(!key.preview)for(auto &item:input->items)
      item.request=runtime.request(item.id,item.config,item.world,*item.library,key.ground_height,copy.camera);
    if(!key.preview)copy.instances.resize(scene.instances.size());
    for(size_t i=0;i<copy.instances.size();++i){
      const auto &a=scene.instances[i];auto &b=copy.instances[i];
      b.mesh=a.mesh;b.transform=a.transform;b.visible=a.visible;
    }
    job_=std::async(std::launch::async,[result=std::move(input),pickable,base]()mutable{
      const auto start=std::chrono::steady_clock::now();
      try{
        auto &scene=result->geometry;
        ir::Delta dirty;
        for(auto &item:result->items){
          if(result->key.preview){
            item.stats=build(*item.library,item.config,scene.camera,item.world,result->key.ground_height,
                             scene.meshes[item.mesh],item.ranges,item.stats,true);
            supplement(*result,item,base);
          }else{
            item.stats=item.request.evaluate(*item.library,item.config,scene.camera,item.world,result->key.ground_height,
                                              scene.meshes[item.mesh],item.ranges,item.stats);
            dirty.meshes.push_back({item.mesh,{}});
          }
        }
        if(!result->key.preview){
          result->picking.prepare_delta(scene,dirty,pickable);
          result->overlay.prepare_indices(scene,{},dirty);
        }
      }catch(const std::exception &e){result->error=e.what();}
      result->ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
      return std::move(result);
    });
    return false;
  }
  std::unique_ptr<Result> take(){return std::move(ready_);}
};
}
