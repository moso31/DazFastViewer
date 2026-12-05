#pragma once

namespace dfv::runtime {
struct HdNippleSettings {
  int frames=20;
  double frequency_hz=8,damping_ratio=.55;
  bool play_frames=false;
  bool operator==(const HdNippleSettings &) const=default;
};
void validate_hd_nipples(const HdNippleSettings &settings);
}
