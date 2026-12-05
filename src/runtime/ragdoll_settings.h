#pragma once
#include <cmath>
#include <map>
#include <stdexcept>
#include <string>

namespace dfv::runtime {
enum class RagdollLock {free, position, orientation, world, local};
struct RagdollSettings {
  bool enabled=false;
  int frames=20;
  double mass=70,friction=.6,damping=.15;
  // 使用 G8 主骨名，追加和复制角色时场景节点 ID 可能改变。
  std::map<std::string,RagdollLock> locks;
  bool follow_weight=false,play_frames=false;
  bool operator==(const RagdollSettings &) const=default;
};
inline void validate_ragdoll(const RagdollSettings &s) {
  if(s.frames<1||!std::isfinite(s.mass)||s.mass<.001||s.mass>100000||
     !std::isfinite(s.friction)||s.friction<0||s.friction>2||!std::isfinite(s.damping)||s.damping<0||s.damping>1)
    throw std::runtime_error("布娃娃物理参数超出有效范围");
  for(const auto &[id,mode]:s.locks)if(id.empty()||mode<RagdollLock::position||mode>RagdollLock::local)
    throw std::runtime_error("无效的布娃娃部位约束");
}
}
