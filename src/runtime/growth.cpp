#include "runtime/growth.h"
#include "runtime/deformation.h"
#include "runtime/growth_tables.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <string_view>

namespace dfv::runtime {
void validate_extension(const ObjectExtension &v) {
  if(v.kind!=ExtensionKind::none&&v.kind!=ExtensionKind::growth&&v.kind!=ExtensionKind::density) throw std::runtime_error("未知对象扩展类型");
  if(!std::isfinite(v.age)||v.age<0||!std::isfinite(v.age_step)||
     (v.fixed_shape_age&&(!std::isfinite(*v.fixed_shape_age)||*v.fixed_shape_age<0))||
     !std::isfinite(v.baby_begin)||!std::isfinite(v.baby_end)||v.baby_begin<0||v.baby_end>20||v.baby_begin>=v.baby_end||
     !std::isfinite(v.baby_strength)||v.baby_strength<0||v.baby_strength>1||
     !std::isfinite(v.sensitivity)||!std::isfinite(v.strength)||!std::isfinite(v.fatness)||
     !std::isfinite(v.waist_offset)||!std::isfinite(v.fullness_offset)||!std::isfinite(v.shoulder_offset)||
     !std::isfinite(v.scale_multiplier)||v.scale_multiplier<=0||v.scale_round_exponent < -9||
     !std::isfinite(v.density)||v.density<0||v.density>100000) throw std::runtime_error("生长或密度参数超出范围");
  validate_growth_curve(v.curve);
}
bool legacy_extension_channel(const std::string &name) {
  return name=="Age"||name=="Age Step"||name=="Age Sensitivity"||name=="Body Strength"||name=="Density";
}
std::vector<GrowthValue> growth_values(double age,double strength) {
  ObjectExtension v;v.age=age;v.strength=strength;validate_extension(v);
  // 婴儿形体由 Baby 提供，旧表在 0～1 岁保持第一列，禁止负索引。
  const double a=std::clamp(age,1.0,20.0)-1;const auto a0=size_t(std::floor(a)),a1=size_t(std::ceil(a));
  // 表格外沿最近一段线性延伸，先限制索引再计算权重，负体格也不会越界。
  const auto s0=size_t(std::floor(std::clamp(strength,0.0,.75)*4)),s1=s0+1;
  std::vector<GrowthValue> result;
  for(const auto &table:growth_tables) {
    const auto at=[&](size_t row){return std::lerp(table.values[row][a0],table.values[row][a1],a-a0);};
    const double lo=at(s0)*.01,hi=at(s1)*.01;
    const double value=lo+(strength-double(s0)*.25)*((hi-lo)*4);
    if(!std::isfinite(value))throw std::runtime_error("体格计算结果超出有效数值范围");
    result.push_back({table.label,value});
  }
  return result;
}
std::vector<GrowthValue> growth_values(double age,double strength,double fatness) {
  auto result=growth_values(age,.5);
  const auto skeleton=growth_values(age,strength),soft=growth_values(age,fatness);
  for(size_t i=0;i<result.size();++i) {
    const std::string_view name=result[i].label;
    const bool extremity=name=="Foot Propagating Scale"||name=="Hand Propagating Scale"||name=="Foot Length"||name=="All Toes Length";
    if(name=="GHD Width"||(extremity&&strength>.5))result[i].value=skeleton[i].value;
    else if(name=="Body Size"||name=="Voluptuous"||name=="Glutes Size"||name=="BGM Big Girl Pear Shape")result[i].value=soft[i].value;
    // 原年龄基线叠加胖瘦偏移；Weight 的 ERC 正向驱动 Heavy、负向驱动 Thin。
    // 中性值不做加减，避免快速浮点优化改变旧表的精确值。
    else if(name=="Weight"&&fatness!=.5)result[i].value+=fatness-.5;
    if(!std::isfinite(result[i].value))throw std::runtime_error("体格或肥胖计算结果超出有效数值范围");
  }
  return result;
}
bool growth_male(const Target &target) {
  auto base=target.auto_fit_base;
  std::transform(base.begin(),base.end(),base.begin(),[](unsigned char c){return char(std::tolower(c));});
  return base=="/genesis 8/male"||base=="/genesis 8.1/male";
}
namespace {
constexpr std::array<std::string_view,9> genitalia_bones={"Gen1","Gen2","Gen3","Gen4","Gen5","Gen6","Testes","rTeste","lTeste"};
}
std::optional<GenitaliaJoints> growth_genitalia_joints(const Target &host,const ir::Instance &graft,const Skin &skin){
  if(graft.shell_source>=0||graft.graft_source!=int(host.instance)||!growth_male(host)||
     skin.joints.empty()||skin.joints.front().id!="G8MGenitalia")return std::nullopt;
  GenitaliaJoints result;
  for(size_t i=0;i<genitalia_bones.size();++i){
    const auto joint=std::find_if(skin.joints.begin(),skin.joints.end(),[&](const auto &j){return j.id==genitalia_bones[i];});
    if(joint==skin.joints.end())return std::nullopt;
    result[i]=size_t(joint-skin.joints.begin());
  }
  return result;
}
std::optional<std::array<float,9>> growth_genitalia_scales(const ObjectExtension &host,bool graft_enabled){
  const auto &c=host.curve;
  if(!graft_enabled||host.kind!=ExtensionKind::growth||!c.enabled)return std::nullopt;
  const double progress=growth_puberty_progress(c,host.shape_age());
  std::array<float,9> scales;
  for(size_t i=0;i<scales.size();++i){
    const double adult=genitalia_bones[i]=="Gen3"?c.genitalia_adult_scale*GrowthCurve::genitalia_adult_gen3_ratio:c.genitalia_adult_scale;
    scales[i]=float(std::lerp(c.genitalia_child_scale,adult,progress)/100.);
  }
  return scales;
}
std::vector<GrowthValue> growth_values(const Target &target,double age,double strength,double fatness) {
  auto result=growth_values(age,strength,fatness);
  if(!growth_male(target))return result;
  // test7 的壮实端使用 Stocky + Bodybuilder；纤细端用正向 Lithe 近似
  // 原场景的负 Stocky + Lithe，避免依赖场景解除 Stocky 的资产限位。
  const double mature=std::clamp((age-8)/8,0.0,1.0);
  const double frame=.35+.65*mature;
  double width=0,portly=0,youth=0;
  for(auto &v:result) {
    if(v.label=="GHD Width")width=v.value-.25*mature;
    else if(v.label=="BGM Big Girl Pear Shape")portly=v.value;
    else if(v.label=="Hand Propagating Scale"||v.label=="Foot Propagating Scale")
      v.value=std::lerp(v.value,.2*std::max(0.0,strength-.5),mature);
    // 幼年减少缩头修正，保留男性 Growing Up 自身的头身比例变化。
    else if(v.label=="Head Propagating Scale")v.value=std::lerp(v.value*.3,v.value+.1*(strength-1),mature);
    else if(v.label=="Fingers Length")v.value*=.25;
    else if(v.label=="Foot Length")v.value*=5.0/12;
    // 男性 Growing Up 只提供非负 Youth Morph，成年不反向外推幼态。
    else if(v.label=="Youth Morph")youth=v.value=std::max(0.0,v.value);
  }
  std::erase_if(result,[](const auto &v){return v.label=="Breasts Size"||v.label=="Voluptuous"||
    v.label=="GHD Width"||v.label=="BGM Big Girl Pear Shape"||v.label=="All Toes Length";});
  // 全身体架由 Stocky / Lithe 承担，肩胸仅保留局部修正，避免重复增宽。
  result.push_back({"Shoulders Width",width*.3});
  result.push_back({"Chest Width",width*.2});
  result.push_back({"Stocky",std::max(0.0,strength-.5)*frame});
  result.push_back({"Lithe",std::max(0.0,.5-strength)*2*frame});
  result.push_back({"Bodybuilder",std::max(0.0,strength-.5)*mature});
  // 与 Youth Morph 同步退出；幼态不能成为成年体型的场景隐含偏置。
  result.push_back({"Youth Head Proportion",youth});
  result.push_back({"Youth Shape Narrow",youth*.625});
  result.push_back({"Youth Shape Adjust",youth*.25});
  // 用男性腰腹丰满度承接缺失的软组织体积；Weight 仍是唯一胖瘦总控。
  result.push_back({"Portly",portly});
  // 归零的是子通道的直接输入，实际形变仍由总控 ERC 驱动。
  // 每次绝对写入，清除旧场景和上次编辑的残留，不能把总控值再写给子项。
  for(const auto *label:{"Heavy","Thin","Bodybuilder Size","Bodybuilder Details"})result.push_back({label,0});
  for(const auto &v:result)if(!std::isfinite(v.value))throw std::runtime_error("男性生长计算结果超出有效数值范围");
  return result;
}
double growth_baby_weight(const ObjectExtension &v) {
  validate_extension(v);
  // 固定体型和曲线规划年龄只限制常规形体，婴儿期始终按当前年龄衰减。
  if(!v.baby_enabled||v.age>=v.baby_end)return 0;
  if(v.age<=v.baby_begin)return v.baby_strength;
  return v.baby_strength*(1-(v.age-v.baby_begin)/(v.baby_end-v.baby_begin));
}
std::vector<uint32_t> growth_baby_scale_formulas(const Target &target,const FormulaGraph &graph) {
  std::vector<uint32_t> result;
  const bool male=growth_male(target);
  for(uint32_t f=0;f<graph.expressions.size();++f){const auto &e=graph.expressions[f];
    if(!e.enabled||e.owner>=target.morphs.size())continue;
    const auto &b=graph.channels.at(e.output).binding;
    const auto &owner=target.morphs[e.owner];
    if(b.property==Property::general_scale&&b.index==0&&owner.label=="G8Baby_Scale"&&(!male||owner.id.starts_with(male_baby_prefix)))result.push_back(f);
  }
  return result;
}
std::vector<uint32_t> growth_male_scale_formulas(const Target &target,const FormulaGraph &graph) {
  std::vector<uint32_t> result;if(!growth_male(target))return result;
  for(uint32_t f=0;f<graph.expressions.size();++f){const auto &e=graph.expressions[f];
    if(!e.enabled||e.owner>=target.morphs.size())continue;
    const auto &b=graph.channels.at(e.output).binding;
    if(b.property==Property::general_scale&&b.index==0&&target.morphs[e.owner].label=="Youth Morph")result.push_back(f);
  }
  return result;
}
void configure_growth_formulas(FormulaRuntime &runtime,const std::vector<uint32_t> &formulas,const ObjectExtension &value,const std::vector<uint32_t> &male_formulas) {
  for(auto f:formulas)runtime.set_enabled(f,!value.baby_scale_isolated);
  for(auto f:male_formulas)runtime.set_enabled(f,!value.male_scale_isolated);
}
namespace {
constexpr char shoulder_width[]="Shoulders Width";
// 旧版整体体型用 Morph 标签记录自己的肩宽增量，新偏移要能单独撤回。
constexpr char shoulder_offset_key[]="shoulder_offset";
bool usable(const Morph *m){return m&&m->evaluable&&m->unsupported.empty()&&!m->locked;}
const Morph *growth_channel(const Target &target,std::string_view label,bool writable=false){
  // 同名控制器优先使用该实例实际引用的根通道，避免与 DUF 中的 ERC 重复叠加。
  const Morph *found=nullptr;int best=-1;
  for(const auto &m:target.morphs)if(m.label==label&&m.alias_morph<0&&(!writable||usable(&m))){
    const int rank=(m.scene_channel?4:0)+(m.owner.find('/')==std::string::npos?2:0);
    if(rank>best){best=rank;found=&m;}
  }
  return found;
}
}
const Morph *growth_baby_morph(const Target &target){
  if(!growth_male(target)){
    const auto *m=growth_channel(target,"Genesis 8 Baby");return usable(m)?m:nullptr;
  }
  const Morph *control=nullptr;
  for(const auto &m:target.morphs)if(m.id.starts_with(male_baby_prefix)){
    if(!usable(&m)||!m.limitation.empty())return nullptr;
    if(m.channel_id=="Genesis 8 Baby")control=&m;
  }
  return control;
}
GrowthEditScope growth_edit_scope(const ObjectExtension &before,const ObjectExtension &after){
  const GrowthEditScope scope{before.waist_offset!=after.waist_offset,before.fullness_offset!=after.fullness_offset,
                              before.shoulder_offset!=after.shoulder_offset};
  auto local=before;
  local.waist_offset=after.waist_offset;local.fullness_offset=after.fullness_offset;local.shoulder_offset=after.shoulder_offset;
  return local==after?scope:GrowthEditScope{};
}
std::vector<GrowthValue> growth_body_offsets(const Target &target,const Properties &values,GrowthEditScope scope){
  const auto &ext=values.extension;
  const double waist=2*ext.waist_offset;
  const bool male=growth_male(target);
  std::vector<GrowthValue> result;
  if(scope.shoulder||(scope.whole_body()&&ext.shoulder_offset!=0))result.push_back({shoulder_width,ext.shoulder_offset});
  if(scope.whole_body()||scope.waist){
    if(growth_channel(target,male?"Thin Waist":"Waist Slim",true)||growth_channel(target,"Love Handles",true)||
       growth_channel(target,male?"Ribcage Shape 01":"GHD Waist Thin",true)){
      result.push_back({"Love Handles",.60*waist});
      if(male)result.insert(result.end(),{{"Thin Waist",-waist},{"Ribcage Shape 01",.85*waist}});
      else result.insert(result.end(),{{"Waist Slim",-.80*waist},{"GHD Waist Thin",-(waist<0?.75:.40)*waist}});
    }else result.push_back({"Waist Width",ext.waist_offset});
  }
  if(!scope.whole_body()&&!scope.chest)return result;
  // 与原有肌肉生长使用同一成熟区间，成年形体采用已预览的完整配方。
  const double volume=2*ext.fullness_offset*std::clamp((ext.shape_age()-8.)/8.,0.,1.);
  if(male){
    result.insert(result.end(),{{"Pectorals Under Curve",volume*(volume<0?.25:.85)},
      {"Pectorals Diameter",.80*std::max(0.,volume)},{"Pectorals Cleavage",.70*std::max(0.,volume)}});
  }else{
    const auto *breasts=growth_channel(target,"Breasts Size",true);
    const double base=breasts?values.morphs.at(size_t(breasts-target.morphs.data())):0.;
    result.insert(result.end(),{{"Breasts Size",volume*(volume<0?base:1.-base)},{"Breasts Gone",std::max(0.,-volume)}});
  }
  return result;
}
static std::vector<std::string> apply_growth_impl(const Target &target,Properties &values,GrowthEditScope scope,
                                                  std::optional<double> previous_blend) {
  validate_extension(values.extension);std::vector<std::string> missing;
  const auto *baby=growth_baby_morph(target);
  const bool male=growth_male(target),whole=scope.whole_body();
  if(whole&&male&&!previous_blend)values.extension.male_scale_isolated=true;
  const double weight=growth_baby_weight(values.extension);
  const double blend=baby&&values.extension.baby_blend?1-weight:1;
  // 局部编辑只撤回同一区域上次的增量，旧存档中其他部位及后续手工编辑的差值照常保留。
  const auto selected=whole&&!previous_blend?std::vector<GrowthValue>{}:growth_body_offsets(target,values,scope);
  auto restore=[&](std::string_view label,const GrowthMorphInput &previous){
    const auto *m=growth_channel(target,label,true);
    if(!m)return false;
    auto &input=values.morphs.at(size_t(m-target.morphs.data()));
    input=float(double(previous.base)+(double(input)-previous.applied));
    if(!std::isfinite(input))throw std::runtime_error("局部形变底值超出有效范围");
    return true;
  };
  auto &inputs=values.growth_morph_inputs;
  if(whole||scope.shoulder){
    auto previous=inputs.find(shoulder_offset_key);
    if(previous!=inputs.end()&&restore(shoulder_width,previous->second))inputs.erase(previous);
  }
  std::erase_if(inputs,[&](const auto &entry){
    if(entry.first==shoulder_offset_key)return false;
    if((!whole||previous_blend)&&(entry.first==shoulder_width||std::none_of(selected.begin(),selected.end(),[&](const auto &v){return v.label==entry.first;})))return false;
    return restore(entry.first,entry.second);
  });
  auto limited=[](const Morph *m,double value){
    return float(m->clamped?std::clamp(value,double(m->minimum),double(m->maximum)):value);
  };
  auto write=[&](const Morph *found,double value){
    set_parameter(target,values,size_t(found-target.morphs.data()),limited(found,value));
  };
  const auto &ext=values.extension;
  if(whole)for(const auto &v:growth_values(target,ext.shape_age(),ext.strength,ext.fatness)) {
    const auto *found=growth_channel(target,v.label);
    if(!usable(found)){missing.push_back(v.label);continue;}
    // 固定体型时只重新混合上次自动写入的通道，保留后续手调的值和限位。
    if(previous_blend&&values.morphs.at(size_t(found-target.morphs.data()))!=limited(found,v.value * *previous_blend))continue;
    write(found,v.value*blend);
    // set_parameter 会为直接编辑解除限位；子项由 ERC 驱动时必须恢复资产限位，
    // 否则 Weight > 0 会同时得到负 Thin，Weight < 0 会同时得到负 Heavy。
    if(male&&(v.label=="Heavy"||v.label=="Thin"||v.label=="Bodybuilder Size"||v.label=="Bodybuilder Details"))values.unlimited_morphs.erase(found->id);
  }
  for(const auto &[label,offset]:growth_body_offsets(target,values,scope)){
    const double delta=offset*blend;
    if(delta==0)continue;
    const auto *m=growth_channel(target,label,true);
    if(!m){if(std::find(missing.begin(),missing.end(),label)==missing.end())missing.push_back(label);continue;}
    auto &input=values.morphs.at(size_t(m-target.morphs.data()));
    const float base=input;
    double next=base+delta;
    if(m->clamped)next=std::clamp(next,double(std::min(base,m->minimum)),double(std::max(base,m->maximum)));
    if(!std::isfinite(float(next)))throw std::runtime_error("局部形变超出有效范围："+label);
    input=float(next);
    if(input!=base)inputs[label==shoulder_width?shoulder_offset_key:label]={base,input};
  }
  sync_aliases(target,values);
  if(!whole)return missing;
  // 未启用过的角色不接管手工 Baby；关闭已启用的衰减时清零其权重并保留缩放隔离。
  if(baby&&(values.extension.baby_enabled||values.extension.baby_scale_isolated)){write(baby,weight);values.extension.baby_scale_isolated=true;}
  else if(weight>0)missing.push_back(male?"Genesis 8 Baby (G8M)":"Genesis 8 Baby");
  return missing;
}
std::vector<std::string> apply_growth(const Target &target,Properties &values,GrowthEditScope scope){
  return apply_growth_impl(target,values,scope,std::nullopt);
}
bool refresh_baby_decay(const Target &target,Properties &values,double previous_weight){
  const auto &ext=values.extension;
  const auto weight=growth_baby_weight(ext);
  if(!ext.baby_enabled||previous_weight==weight)return false;
  const auto *baby=growth_baby_morph(target);
  if(!baby)return false;
  const size_t index=size_t(baby-target.morphs.data());
  if(values.morphs.at(index)!=float(previous_weight))return false;
  if(ext.baby_blend)apply_growth_impl(target,values,{},1-previous_weight);
  else{
    set_parameter(target,values,index,float(weight));
    values.extension.baby_scale_isolated=true;
  }
  return true;
}
}
