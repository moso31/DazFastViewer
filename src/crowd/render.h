#pragma once
#include "crowd/document.h"
#include "crowd/layout.h"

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

class Runtime {
  struct Entry {
    Config config;
    ir::Transform transform;
    FaceRanges ranges;
    bool built=false,hidden=false;
  };
  std::map<std::string,Entry> entries_;
public:
  Report report;
  bool install(const std::string &id,ir::Mesh &mesh,ir::Mesh &next,Stats stats,FaceRanges &ranges);
  int person_at(const std::string &id,int triangle) const;
  bool changed(const Groups &,const ir::Scene &,const ir::Delta &);
  Stats cached(const std::string &id,const Config &) const;
  void remember(const std::string &id,const Config &,const ir::Transform &);
  bool update(const Libraries &,const Groups &,ir::Scene &,bool camera_changed,ir::Delta *delta=nullptr,float ground_height=0);
};
}
