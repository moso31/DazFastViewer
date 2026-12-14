#pragma once
#include "runtime/growth_curve.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dfv::ir {struct Instance;}
namespace dfv::runtime {
enum class ExtensionKind {none,growth,density};
struct ObjectExtension {
  ExtensionKind kind=ExtensionKind::none;
  bool growth_disabled=false;
  double age=3,age_step=1,sensitivity=5,strength=.5,fatness=.5,density=1000;
  // 体格和胖瘦分别取值，腰、胸和肩的局部偏移叠加在这套底形上。
  double waist_offset=0,fullness_offset=0,shoulder_offset=0;
  // 勾选“不变更体型”时记录当前年龄，供手动体格编辑和局部骨骼比例使用。
  std::optional<double> fixed_shape_age;
  double scale_multiplier=1;
  double baby_begin=0,baby_end=7,baby_strength=.6;
  bool baby_enabled=false,baby_blend=true;
  // 首次启用婴儿期后隔离 Baby 的根缩放 ERC；关闭后保留隔离，避免重新触发负缩放。
  bool baby_scale_isolated=false;
  // G8M 首次应用生长或曲线后隔离 Youth Morph 的根缩放，整体尺寸交给生长模块。
  bool male_scale_isolated=false;
  bool scale_round=false;
  int scale_round_exponent=1;
  GrowthCurve curve;
  double shape_age() const {
    const double reference=fixed_shape_age.value_or(age);
    return curve.enabled?std::min(reference,curve.planned_age):reference;
  }
  bool same_body_controls(const ObjectExtension &other) const {
    return strength==other.strength&&fatness==other.fatness&&waist_offset==other.waist_offset&&
      fullness_offset==other.fullness_offset&&shoulder_offset==other.shoulder_offset;
  }
  bool operator==(const ObjectExtension &) const = default;
};
void validate_extension(const ObjectExtension &value);
bool legacy_extension_channel(const std::string &name);
struct GrowthValue {std::string label;double value;};
// 原单轴表保留用于旧规则对照；正式生长使用带肥胖参数的重载。
std::vector<GrowthValue> growth_values(double age,double strength);
std::vector<GrowthValue> growth_values(double age,double strength,double fatness);
double growth_baby_weight(const ObjectExtension &value);
struct Target;
// 由角色原生基型识别，不根据角色显示名或所安装的异性 Clone 推断。
bool growth_male(const Target &target);
inline constexpr std::string_view male_baby_prefix="dfv/g8m-baby#";
struct Morph;
const Morph *growth_baby_morph(const Target &target);
struct Skin;
using GenitaliaJoints=std::array<size_t,9>;
std::optional<GenitaliaJoints> growth_genitalia_joints(const Target &host,const ir::Instance &graft,const Skin &skin);
std::optional<std::array<float,9>> growth_genitalia_scales(const ObjectExtension &host,bool graft_enabled);
std::vector<GrowthValue> growth_values(const Target &target,double age,double strength,double fatness);
struct Properties;
struct GrowthEditScope {
  bool waist=false,chest=false,shoulder=false;
  bool whole_body() const {return !waist&&!chest&&!shoulder;}
};
GrowthEditScope growth_edit_scope(const ObjectExtension &before,const ObjectExtension &after);
std::vector<GrowthValue> growth_body_offsets(const Target &target,const Properties &values,GrowthEditScope scope={});
struct FormulaGraph;
class FormulaRuntime;
std::vector<uint32_t> growth_baby_scale_formulas(const Target &target,const FormulaGraph &graph);
std::vector<uint32_t> growth_male_scale_formulas(const Target &target,const FormulaGraph &graph);
void configure_growth_formulas(FormulaRuntime &runtime,const std::vector<uint32_t> &formulas,const ObjectExtension &value,const std::vector<uint32_t> &male_formulas={});
// 只写入本次编辑接管的通道，返回未提供或不可求值的参数名。
std::vector<std::string> apply_growth(const Target &target,Properties &values,GrowthEditScope scope={});
// 固定体型调龄和旧存档修正仅更新仍由衰减公式控制的输入。
bool refresh_baby_decay(const Target &target,Properties &values,double previous_weight);
}
