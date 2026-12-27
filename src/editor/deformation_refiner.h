#pragma once
#include "editor/document.h"
#include "editor/node_properties.h"
#include "diagnostics/load_profile.h"
#include "runtime/evaluation_cancel.h"
#include <atomic>
#include <condition_variable>
#include <thread>

namespace dfv::editor {
// One bounded worker: one running snapshot, one replaceable latest request and
// one result. It owns its scene/runtime; the viewport never shares mutable caches.
class DeformationRefiner {
public:
  struct Result {
    uint64_t ticket=0;
    ir::Delta geometry;
    runtime::CollisionStats collision;
    diagnostics::LoadProfile profile;
    std::string error;
    double seconds=0;
  };
private:
  struct Seed {std::unique_ptr<ir::Scene> scene;std::unique_ptr<runtime::DeformationRuntime> runtime;};
  struct Request {
    uint64_t ticket=0;
    std::shared_ptr<const Document> document;
    std::vector<runtime::Properties> values;
    std::vector<std::vector<runtime::JointPose>> poses;
    std::vector<ir::Transform> frames;
    std::unique_ptr<Seed> seed;
    bool abdomen_compression=true;
    bool all_meshes=true;
    std::set<uint32_t> foreground;
    std::chrono::steady_clock::time_point not_before{};
    bool wait_for_clay=false;
  };
  std::mutex mutex_;
  std::condition_variable_any wake_;
  std::atomic<uint64_t> ticket_{0};
  std::optional<Request> pending_;
  std::unique_ptr<Result> result_;
  bool outstanding_=false;
  // Last member: join before destroying the mailbox and its synchronization.
  std::jthread worker_;
  void run(std::stop_token stop) {
    std::shared_ptr<const Document> document;
    std::unique_ptr<ir::Scene> scene;
    std::unique_ptr<runtime::DeformationRuntime> runtime;
    while(!stop.stop_requested()) {
      Request request;
      {std::unique_lock lock(mutex_);if(!wake_.wait(lock,stop,[&]{return pending_&&!pending_->wait_for_clay;}))break;
        const auto ticket=pending_->ticket;
        if(pending_->not_before>std::chrono::steady_clock::now()){
          const auto deadline=pending_->not_before;
          wake_.wait_until(lock,stop,deadline,[&]{return pending_->ticket!=ticket;});
          if(stop.stop_requested())break;
          if(!pending_||pending_->ticket!=ticket)continue;
        }
        request=std::move(*pending_);pending_.reset();}
      if(!request.document){runtime.reset();scene.reset();document.reset();continue;}
      if(request.seed) {
        runtime.reset();scene=std::move(request.seed->scene);document=request.document;runtime=std::move(request.seed->runtime);
        if(request.values.empty())continue;
      }
      auto result=std::make_unique<Result>();result->ticket=request.ticket;
      const auto begin=std::chrono::steady_clock::now();diagnostics::active=&result->profile;
      try {
        if(document!=request.document) {
          request.all_meshes=true;
          runtime.reset();document=request.document;scene=std::make_unique<ir::Scene>(document->loaded.scene);
          runtime=std::make_unique<runtime::DeformationRuntime>(*scene,document->catalog.targets,document->skeletons.skins,document->formulas.graphs);
        }
        if(!request.frames.empty()&&!runtime->reframe(request.frames))throw std::runtime_error("后台形变的组参考框架不一致");
        runtime::EvaluationCancellation cancellation([&]{return stop.stop_requested()||request.ticket!=ticket_.load(std::memory_order_relaxed);});
        auto changed=std::move(request.foreground);
        for(const auto &edit:runtime->evaluate(request.values,request.poses,request.abdomen_compression).meshes)changed.insert(edit.index);
        // 前台和后台变化的并集覆盖普通编辑。被取代的请求可能已经部分求值，须恢复全部绝对坐标。
        std::set<uint32_t> meshes;
        for(const auto &target:document->catalog.targets) {
          if(water::find(document->waters,target.id))continue;
          const auto &instance=scene->instances.at(target.instance);
          if(request.all_meshes||changed.contains(instance.mesh))meshes.insert(instance.mesh);
          result->geometry.instances.push_back({target.instance,instance.transform});
        }
        for(const auto &instance:scene->instances)if(instance.shell_source>=0&&(request.all_meshes||changed.contains(instance.mesh)))meshes.insert(instance.mesh);
        for(auto mesh:meshes){
          const auto &source=scene->meshes[mesh];
          // 人群的几何由当前机位的 LOD 批次管理。精修副本里可能只有包围盒的
          // 两个占位顶点，不能覆盖视口中整批网格。节点的变换仍按上方逻辑返回。
          if(source.dynamic_palette)continue;
          result->geometry.meshes.push_back({mesh,source.positions});
        }
        result->collision=runtime->collision_stats();
      }catch(const runtime::EvaluationCancelled &){diagnostics::active=nullptr;continue;}
      catch(const std::exception &e){result->error=e.what();runtime.reset();document.reset();}
      diagnostics::active=nullptr;
      result->seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
      {std::lock_guard lock(mutex_);if(request.ticket==ticket_)result_=std::move(result);}
    }
  }
public:
  void seed(std::shared_ptr<const Document> document,const ir::Scene &scene,const runtime::DeformationRuntime &runtime) {
    auto seed=std::make_unique<Seed>();seed->scene=std::make_unique<ir::Scene>(scene);seed->runtime=std::make_unique<runtime::DeformationRuntime>(runtime,*seed->scene);
    std::lock_guard lock(mutex_);pending_=Request{++ticket_,std::move(document),{},{},{},std::move(seed)};result_.reset();outstanding_=false;
    if(!worker_.joinable())worker_=std::jthread([this](std::stop_token stop){run(stop);});wake_.notify_one();
  }
  uint64_t request(std::shared_ptr<const Document> document,const Snapshot &snapshot,const std::vector<ir::Transform> &frames,const ir::Delta *foreground=nullptr,bool editing=false,std::vector<runtime::Properties> values={},bool wait_for_clay=false) {
    std::lock_guard lock(mutex_);const auto ticket=++ticket_;
    auto seed=pending_&&pending_->document==document?std::move(pending_->seed):nullptr;
    if(values.empty())values=scene_properties(*document,snapshot);
    pending_=Request{ticket,std::move(document),std::move(values),snapshot.poses,frames,std::move(seed)};result_.reset();
    pending_->abdomen_compression=snapshot.abdomen_compression;
    pending_->all_meshes=outstanding_||!foreground;
    pending_->wait_for_clay=wait_for_clay;
    if(editing||outstanding_)pending_->not_before=std::chrono::steady_clock::now()+std::chrono::milliseconds(60);
    outstanding_=true;
    if(foreground)for(const auto &edit:foreground->meshes)pending_->foreground.insert(edit.index);
    if(!worker_.joinable())worker_=std::jthread([this](std::stop_token stop){run(stop);});
    wake_.notify_one();return ticket;
  }
  void clay_presented(uint64_t ticket){
    std::lock_guard lock(mutex_);if(pending_&&pending_->ticket==ticket){pending_->wait_for_clay=false;wake_.notify_one();}
  }
  void cancel() {std::lock_guard lock(mutex_);++ticket_;pending_=Request{};result_.reset();outstanding_=false;wake_.notify_one();}
  std::unique_ptr<Result> take() {std::lock_guard lock(mutex_);if(result_)outstanding_=false;return std::move(result_);}
};
}
