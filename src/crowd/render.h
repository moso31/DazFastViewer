#pragma once
#include "crowd/document.h"
#include "crowd/layout.h"
#include "runtime/view_cache.h"

namespace dfv::crowd {
struct Stats {
  size_t total=0,drawn=0,detailed=0,medium=0,triangles=0;
  std::shared_ptr<const Frame> frame;
  std::shared_ptr<const Layout> layout;
  Person person(const Config &,const Placement &,uint32_t)const;
  size_t sampled=0,marks=0;
  float subpixel_tolerance=0;
  bool partial_view=false,preview=false;
};
using Report=std::map<std::string,Stats>;
// 每个绘制代表在批次中的首个三角形和原始人物编号。
using FaceRanges=std::vector<std::pair<uint32_t,uint32_t>>;
Stats draw(const Library &,const Config &,const Frame &,const ir::Camera &,const ir::Transform &,ir::Mesh &,FaceRanges *ranges=nullptr);
Stats build(const Library &,const Config &,const ir::Camera &,const ir::Transform &,float ground_height,
            ir::Mesh &,FaceRanges &,const Stats &cached={},bool preview=false);

// 仅保存停稳后的最终批次。三角面和原人物编号表必须一起恢复。
struct ViewBatch {
  std::vector<ir::Vec3> positions;
  std::vector<ir::Triangle> triangles;
  FaceRanges ranges;
  Stats stats;
  void describe(std::vector<runtime::CacheModel> &models,const std::string &name)const{
    auto &m=models.emplace_back();
    m.name=name;m.vertices=positions.size();m.triangles=triangles.size();
    m.people=stats.drawn;m.detailed=stats.detailed;m.medium=stats.medium;
  }
};
struct ViewRequest {
  std::shared_ptr<const ViewBatch> batch;
  size_t limit=0;
  bool hit=false;
  size_t bytes=0;
  Stats evaluate(const Library &,const Config &,const ir::Camera &,const ir::Transform &,float,
                 ir::Mesh &,FaceRanges &,const Stats &);
};
class Runtime {
  struct Entry {
    Config config;
    ir::Transform transform;
    FaceRanges ranges;
    bool built=false,hidden=false;
    float ground=0;
    std::shared_ptr<const Library> library;
    runtime::ViewCache<ViewBatch> cache;
  };
  std::map<std::string,Entry> entries_;
  std::shared_ptr<runtime::ViewCachePool> pool_=std::make_shared<runtime::ViewCachePool>();
public:
  Report report;
  bool install(const std::string &id,ir::Mesh &mesh,ir::Mesh &next,Stats stats,FaceRanges &ranges);
  int person_at(const std::string &id,int triangle) const;
  bool changed(const Groups &,const ir::Scene &,const ir::Delta &);
  Stats cached(const std::string &id,const Config &) const;
  void cache_pool(const std::shared_ptr<runtime::ViewCachePool> &pool){pool_=pool;}
  void cache_limit(size_t value){pool_->resize(value);}
  runtime::CacheUsage cache_usage()const;
  ViewRequest request(const std::string &,const Config &,const ir::Transform &,const Library &,float,const ir::Camera &)const;
  void remember(const std::string &,const Config &,const ir::Transform &,std::shared_ptr<const Library>,float,
                const ir::Camera &,const ViewRequest &);
  bool update(const Libraries &,const Groups &,ir::Scene &,bool camera_changed,ir::Delta *delta=nullptr,float ground_height=0);
};
}
