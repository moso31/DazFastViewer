#pragma once
#include "editor/document.h"
#include "liquid/document.h"
#include <filesystem>
#include <functional>

namespace dfv::liquid::bench {
inline constexpr int sequence_frames=180;
struct Fixture {
  System system;
  ir::Scene scene;
  Vec3 camera_target{},elbow_low{};
  float distance=.5f,yaw=.2f,pitch=.15f;
  int shutoff=120;
  nlohmann::json setup;
};
using Capture=std::function<void(const Fixture &,const State &,const ir::Mesh &,bool recolor)>;
Fixture fixture(const std::string &name,const std::filesystem::path &actor,const std::vector<std::filesystem::path> &roots);
nlohmann::json measure(const std::string &name,Fixture f,const Capture &capture={});
}
