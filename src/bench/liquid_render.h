#pragma once
#include <filesystem>
#include <vector>

namespace dfv::liquid::bench {
int render_batch(const std::filesystem::path &output,const std::filesystem::path &actor,const std::vector<std::filesystem::path> &roots);
}
