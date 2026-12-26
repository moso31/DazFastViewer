#pragma once
#include "render_ir/scene.h"
#include <cmath>
#include <deque>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace dfv::runtime {
inline constexpr double default_view_cache_mb=1024;
inline constexpr size_t cache_bytes(double mb){
  if(!(mb>0)||mb>std::numeric_limits<double>::max())return 0;
  constexpr auto max_bytes=std::numeric_limits<size_t>::max();
  return mb*1.e6>=double(max_bytes)?max_bytes:size_t(mb*1.e6);
}
inline constexpr size_t default_view_cache_bytes=cache_bytes(default_view_cache_mb);
struct CacheUsage {
  size_t frame=0,bytes=0,limit=0,entries=0,hits=0,misses=0,evictions=0,shared=0;
  size_t active=0,skipped=0;
  CacheUsage &operator+=(const CacheUsage &u){
    frame+=u.frame;bytes+=u.bytes;limit=std::max(limit,u.limit);entries+=u.entries;
    hits+=u.hits;misses+=u.misses;evictions+=u.evictions;shared+=u.shared;
    skipped+=u.skipped;if(u.active)active=u.active;
    return *this;
  }
};
inline bool same_view(const ir::Camera &a,const ir::Camera &b){
  return a.width==b.width&&a.height==b.height&&a.fov==b.fov&&a.transform==b.transform;
}

struct CacheSummary {
  CacheUsage skin,crowd;
  std::string device;
  size_t vram=0,device_bytes=0,mapped_bytes=0,history_vertices=0,history_device_estimate=0;
  size_t requested=default_view_cache_bytes,ram=0;
  size_t bytes()const{return skin.bytes+crowd.bytes;}
  size_t ceiling()const{return (ram?std::min(ram,vram):vram)/2;}
  size_t limit()const{return std::min(requested,ceiling());}
};
struct CacheModel {
  std::string name;
  int lod=-1;
  size_t vertices=0,triangles=0,pages=0,reused=0,uv=0,seams=0;
  size_t detailed=0,medium=0,people=0;
};
struct CachePage {size_t id=0,bytes=0,refs=0;};
struct CachedView {
  size_t id=0,bytes=0,hits=0;
  bool active=false,crowd=false;
  ir::Camera camera;
  std::vector<CacheModel> models;
  std::vector<CachePage> pages;
};
struct CacheSnapshot {
  CacheSummary summary;
  std::vector<CachedView> views;
  std::deque<std::string> events;
  size_t revision=0;
};

// 皮肤和所有人群节点共用一条 LRU。所有者地址只用于区分类型和生命周期，
// 工作线程只借用不可变数据。淘汰不回收正在使用的渲染网格。
class ViewCachePool {
  template<class> friend class ViewCache;
  struct Owner {CacheUsage usage;std::string name;bool crowd=false;};
  struct Entry {
    Owner *owner;
    ir::Camera camera;
    std::shared_ptr<const void> data;
    size_t id,bytes,hits=0;
    std::vector<CacheModel> models;
    std::vector<const void*> pages;
  };
  mutable std::mutex mutex_;
  std::unordered_set<Owner*> owners_;
  std::list<Entry> views_;
  std::unordered_map<const void*,CachePage> pages_;
  std::deque<std::string> events_;
  size_t next_view_=0,next_page_=0,revision_=0;
  size_t bytes_=0,limit_=default_view_cache_bytes;
  CacheSummary config_;

  void log(std::string message){
    events_.push_front(std::move(message));++revision_;
    if(events_.size()>16)events_.pop_back();
  }
  void remove(std::list<Entry>::iterator it){
    auto &u=it->owner->usage;
    if(u.active==it->id)u.active=0;
    size_t release=it->bytes;
    for(auto id:it->pages){
      auto p=pages_.find(id);
      if(--p->second.refs==0)pages_.erase(p);
      else{release-=p->second.bytes;u.shared-=p->second.bytes;}
    }
    u.bytes-=release;bytes_-=release;--u.entries;
    views_.erase(it);
  }
  void trim(size_t reserve=0){
    limit_=config_.device.empty()&&!config_.vram?config_.requested:config_.limit();
    for(auto *o:owners_)o->usage.limit=limit_;
    while(bytes_>limit_-reserve){
      auto it=std::prev(views_.end());
      ++it->owner->usage.evictions;
      log(it->owner->name+"　淘汰 #"+std::to_string(it->id)+(!limit_?"　关闭缓存":"　超出总预算"));
      remove(it);
    }
  }
  void clear(Owner &owner,const char *reason){
    auto &u=owner.usage;
    if(u.entries)log(owner.name+"　清空 "+std::to_string(u.entries)+" 个视图　"+reason);
    for(auto it=views_.begin();it!=views_.end();)if(it->owner==&owner)remove(it++);else ++it;
    u.frame=u.active=0;
    owners_.erase(&owner);trim();
  }
public:
  void configure(std::string name,size_t vram,size_t bytes,size_t ram=0){
    std::lock_guard lock(mutex_);
    config_.device=std::move(name);config_.vram=vram;config_.ram=ram;
    config_.requested=bytes;trim();++revision_;
  }
  void resize(size_t bytes){
    std::lock_guard lock(mutex_);
    if(config_.requested==bytes)return;
    config_.requested=bytes;trim();++revision_;
  }
  bool enabled()const{std::lock_guard lock(mutex_);return limit_>0;}
  size_t limit()const{std::lock_guard lock(mutex_);return limit_;}
  // 只有开发者窗口请求结构时才复制页号。UI 不持有顶点、场景和设备引用。
  CacheSnapshot snapshot(bool details=true)const{
    std::lock_guard lock(mutex_);
    CacheSnapshot out;out.revision=revision_;
    auto &s=out.summary;s=config_;
    for(auto *o:owners_)(o->crowd?s.crowd:s.skin)+=o->usage;
    if(!details)return out;
    out.events=events_;out.views.reserve(views_.size());
    for(const auto &v:views_){
      auto &row=out.views.emplace_back();
      row.id=v.id;row.bytes=v.bytes;row.hits=v.hits;row.active=v.owner->usage.active==v.id;
      row.camera=v.camera;row.models=v.models;row.crowd=v.owner->crowd;
      row.pages.reserve(v.pages.size());
      for(auto id:v.pages)row.pages.push_back(pages_.at(id));
    }
    return out;
  }
};

template<class T> class ViewCache {
  std::shared_ptr<ViewCachePool> pool_=std::make_shared<ViewCachePool>();
  ViewCachePool::Owner owner_{{},"皮肤",false};
public:
  ViewCache()=default;
  ViewCache(const ViewCache&)=delete;
  ViewCache& operator=(const ViewCache&)=delete;
  ~ViewCache(){clear("释放场景");}
  void bind(const std::shared_ptr<ViewCachePool> &pool,std::string name,bool crowd){
    if(pool_==pool)return;
    clear("切换缓存");pool_=pool;owner_.name=std::move(name);owner_.crowd=crowd;
  }
  void resize(size_t bytes){pool_->resize(bytes);}
  size_t limit()const{return pool_->limit();}
  void clear(const char *reason="几何或材质变化"){
    std::lock_guard lock(pool_->mutex_);pool_->clear(owner_,reason);
  }
  CacheUsage usage()const{std::lock_guard lock(pool_->mutex_);return owner_.usage;}
  bool enabled()const{return pool_->enabled();}
  // 只在停稳时借用最近使用的不可变页。几何合并在锁外执行。
  std::vector<std::shared_ptr<const T>> recent()const{
    std::lock_guard lock(pool_->mutex_);
    std::vector<std::shared_ptr<const T>> out;
    for(const auto &e:pool_->views_)if(e.owner==&owner_)
      out.push_back(std::static_pointer_cast<const T>(e.data));
    return out;
  }
  std::shared_ptr<const T> find(const ir::Camera &camera)const{
    std::lock_guard lock(pool_->mutex_);
    for(const auto &e:pool_->views_)if(e.owner==&owner_&&same_view(e.camera,camera))
      return std::static_pointer_cast<const T>(e.data);
    return {};
  }
  // 先筛出可用视图再比较距离，避免一个不能复用的较近机位遮住另一个候选。
  template<class Score> std::shared_ptr<const T> nearest(Score score)const{
    std::lock_guard lock(pool_->mutex_);
    double best=std::numeric_limits<double>::infinity();
    std::shared_ptr<const T> result;
    for(const auto &e:pool_->views_)if(e.owner==&owner_){
      const auto data=std::static_pointer_cast<const T>(e.data);
      const double d=score(*data);
      if(d<best){best=d;result=data;}
    }
    return result;
  }
  void commit(const ir::Camera &camera,std::shared_ptr<const T> data,size_t bytes,bool hit){
    auto &p=*pool_;
    std::lock_guard lock(p.mutex_);
    auto &u=owner_.usage;
    p.owners_.insert(&owner_);
    if(hit)++u.hits;else ++u.misses;
    u.active=0;
    // 空视野和小视野均不改变容量上限。
    if(!bytes){p.log(owner_.name+"　视野内无细节，保留历史");return;}
    u.frame=bytes;u.limit=p.limit_;
    if(!data||bytes>p.limit_){
      ++u.skipped;
      p.log(owner_.name+(p.limit_?"　单帧超出预算或未留存，保留旧视图":"　缓存关闭"));
      return;
    }
    for(auto it=p.views_.begin();it!=p.views_.end();++it)if(it->owner==&owner_&&same_view(it->camera,camera)){
      if(it->data==data){
        ++it->hits;u.active=it->id;
        p.views_.splice(p.views_.begin(),p.views_,it);
        p.log(owner_.name+"　命中 #"+std::to_string(u.active)+"　复用完整网格");return;
      }
      p.remove(it);break;
    }
    ViewCachePool::Entry entry{&owner_,camera,data,++p.next_view_,bytes};
    size_t charge=bytes;
    data->describe(entry.models,owner_.name);
    auto page=[&](const void *id,size_t size){
      entry.pages.push_back(id);
      auto &record=p.pages_[id];
      if(!record.refs)record={++p.next_page_,size,0};
      else{charge-=size;u.shared+=size;}
      ++record.refs;
    };
    if constexpr(requires{data->for_pages(page);})data->for_pages(page);
    // 先登记共享引用，淘汰旧视图时仍被新视图引用的页就不会被重复释放。
    // 必须先腾出空间再记账，不能先写入再等下一帧回收。
    p.trim(charge);
    u.active=entry.id;++u.entries;u.bytes+=charge;p.bytes_+=charge;
    size_t reused=0;for(const auto &model:entry.models)reused+=model.reused;
    p.log(owner_.name+"　写入 #"+std::to_string(entry.id)+(reused?"　复用 "+std::to_string(reused)+" 个高度样本":"　新计算"));
    p.views_.push_front(std::move(entry));
  }
};
}
