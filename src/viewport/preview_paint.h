#pragma once
#include "viewport/quality.h"
#include <cstdint>
#include <span>

namespace dfv {
// 仅在当前呈现调用中借用导航已有的着色资源。
struct PreviewPaint {
  unsigned program=0,maps=0,paints=0;
  std::span<const uint32_t> palette;
  PreviewHair hair;
};
}
