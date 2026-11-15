#pragma once
#include "runtime/weight.h"
#include <nlohmann/json.hpp>

namespace dfv::editor {
nlohmann::json weight_inspection_json(const runtime::WeightResult &,const std::string &measurement_scale="1");
std::string weight_inspection_html(const runtime::WeightResult &,const std::string &measurement_scale="1");
}
