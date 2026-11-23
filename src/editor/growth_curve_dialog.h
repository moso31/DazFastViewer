#pragma once
#include "runtime/growth.h"
#include "runtime/parameter_settings.h"
#include "runtime/weight.h"
#include <functional>
#include <memory>
#include <mutex>
class QWidget;
namespace dfv::editor {
using GrowthCurvePreview=std::function<runtime::WeightResult(const runtime::ObjectExtension &,bool force_shape)>;
struct GrowthCurveCalibration {
  std::mutex mutex;
  double planned_age=-1;
  std::map<double,double> samples;
  std::shared_ptr<const std::vector<runtime::CurveKnot>> complete;
};
struct GrowthCurveSource {
  GrowthCurvePreview measure;
  std::shared_ptr<GrowthCurveCalibration> calibration=std::make_shared<GrowthCurveCalibration>();
};
using GrowthCurveSettings=std::map<std::string,runtime::ParameterSettings>;
using GrowthCurveSettingsReader=std::function<runtime::ParameterSettings(const std::string &,const runtime::ParameterSettings &)>;
bool edit_growth_curve(QWidget *parent,runtime::ObjectExtension &value,const std::string &units,
  GrowthCurveSource source,GrowthCurveSettings &settings,bool has_genitalia,GrowthCurveSettingsReader read_settings={},const std::string &title="编辑生长曲线");
int growth_curve_preview();
}
