#pragma once
#include "crowd/model.h"
#include <atomic>
#include <mutex>

namespace dfv::editor {struct Document;}
namespace dfv::crowd {
struct Library {
  explicit Library(std::vector<std::filesystem::path> paths={}):roots(std::move(paths)){}
  using Models=std::array<ir::Mesh,4>;
  const Models &models() const;
  bool available()const{return available_.load();}
private:
  std::vector<std::filesystem::path> roots;
  mutable std::once_flag request_;
  mutable std::atomic_bool available_{false};
  mutable Models models_;
};
void install(editor::Document &,const std::string &id,float base_z,const std::vector<std::filesystem::path> &roots,bool record=true);
ir::Bounds bounds(const Config &,const ir::Transform &,float ground_height=0);
}
