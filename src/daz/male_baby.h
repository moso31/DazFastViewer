#pragma once
#include "daz/formulas.h"
#include "runtime/morph.h"
#include <filesystem>

namespace dfv::daz {
// 只从已安装的基础角色、Clone 和 Sixus1 资产派生。同一资产族的实例共用转换结果。
struct MaleBabyAsset {
  size_t vertices=0;
  std::vector<std::array<uint32_t,3>> topology;
  std::vector<runtime::Morph> morphs;
  FormulaSource formulas;
};
MaleBabyAsset load_male_baby(const std::vector<std::filesystem::path> &roots);
void append_male_baby(const MaleBabyAsset &asset,const ir::Mesh &mesh,runtime::Target &target,
                      FormulaSource &formulas,nlohmann::json &items);
}
