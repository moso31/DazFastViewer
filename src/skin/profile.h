#pragma once
#include <cstdint>
#include <map>

namespace dfv::skin {
// 数值用原始单位保存。Field::high 只决定滑条的建议范围，不限制渲染倍率。
struct Profile {
  bool enabled=false,hair=true;
  double strength=1,seed=0,lod=2,detail_range=1;
  double folds=1,fold_warp=1,fold_seed=0;
  double secondary=1,secondary_warp=1,ridge_breaks=1;
  double ridges=1,ridge_warp=1,ridge_spacing=1,ridge_mid=1,ridge_seed=0;
  double foot_fold_seed=0,foot_ridge_seed=0;
  double coarse=1,coarse_warp=1,fine=1,fine_warp=1,grain=1,grain_warp=1;
  double chest_depth=1,chest_warp=1,chest_fine=1,chest_fine_warp=1,chest_grain=1,chest_grain_warp=1;
  double breast_mode=1,breast_seed=0,nipple_height=1,nipple_radius=1,nipple_folds=1;
  double duct_count=7,duct_size=1,duct_depth=1,duct_closure=1;
  double areola_radius=1,gland_height=1,gland_width=1,areola_pigment=1,areola_roughness=1;
  double genital_depth=1,genital_warp=1,genital_fine=1,genital_fine_warp=1,genital_grain=1,genital_grain_warp=1;
  double pore_depth=1,pore_rim=1,pore_width=1,pore_density=1,pore_warp=1;
  double hair_density=1,hair_length=1,hair_diameter=1,hair_curl=1;
  double scale_lip=1,scale_spacing=1,scale_jitter=1,scale_warp=1;
  double nipple_tip=0,nipple_shoulder=0,nipple_base=0,nipple_indent=0,nipple_oval=0;
  double nipple_root_folds=1,nipple_mid_folds=1,nipple_fold_density=1;
  double genital_mode=1,genital_seed=0,genital_veins=1,genital_vein_width=1;
  double genital_folds=1,genital_mid_folds=1,genital_fold_density=1,genital_pigment=1,genital_roughness=1;
  // 基型法向振幅用微米，边缘作用半径用毫米。局部着色仍为独立倍率。
  double labia_majora_relief_um=40,labia_majora_furrows_um=32;
  double labia_minora_rim_um=100,labia_minora_rim_width_mm=1.6,labia_minora_folds_um=48,labia_minora_pigment=1;
  double clitoral_hood_folds_um=55,clitoral_glans_relief_um=8,clitoral_glans_roughness=1;
  double labia_stretch_um=34,labia_pebble_um=16,clitoral_junction_um=42;
  double wall_strength=.8,wall_seed=8327,wall_variation=.92,wall_wetness=1;
  double wall_outer_mix=.85,wall_fade_mm=8,wall_pelvis_strength=1;
  // 保留已有的四个场景键和振幅单位。前两项分别控制厘米和毫米层。
  double vaginal_folds_um=1200,vaginal_wrinkles_um=220,vaginal_introitus_um=200,cervical_folds_um=320;
  double wall_cm_width=1.05,wall_cm_net=1,wall_cm_pleat=.83,wall_cm_sac=.71;
  double wall_mm_width=1.6,wall_mm_net=1,wall_mm_pleat=.83,wall_mm_sac=.71;
  double wall_micro_width_um=145,wall_micro_height_um=22,wall_micro_net=1,wall_micro_pleat=.83,wall_micro_sac=.71;
  double wall_grain_width_um=24,wall_grain_height_um=3.2,wall_grain_net=1,wall_grain_pleat=.83,wall_grain_sac=.71;
  // 短丝跨越相邻褶峰，长丝跨越管腔。分别限制跨度，避免把同侧短丝拉成跨壁长度。
  double wall_strand_density=1,wall_strand_diameter_um=65,wall_strand_span_mm=5,wall_bridge_span_mm=34;
  bool operator==(const Profile &)const=default;
};
using Profiles=std::map<uint32_t,Profile>;
inline constexpr Profile defaults{};
// 距离是取景尺度，不是位移强度。仅保护分母，由各档网格预算约束实际开销。
inline double detail_range(const Profile &p){return p.detail_range>.25?p.detail_range:.25;}
struct Field {
  const char *key,*group,*label;
  double Profile::*value;
  double high=3,step=.05;
  // 旧 DUFEX 的分区曾共用身体纹路，第一次读取沿用原倍率。
  double Profile::*legacy=nullptr;
};
inline constexpr Field fields[]={
  {"lod","整体","微观细分精度（LOD）",&Profile::lod,3,1},
  {"detail_range","整体","细节距离倍率",&Profile::detail_range,16,.1},
  {"strength","整体","表面起伏倍率",&Profile::strength},
  {"seed","整体","纹理随机种子",&Profile::seed,1000,1},
  {"folds","掌跖与关节褶皱","大褶深度",&Profile::folds},
  {"fold_warp","掌跖与关节褶皱","大褶扭曲",&Profile::fold_warp},
  {"fold_seed","掌跖与关节褶皱","手部褶皱种子",&Profile::fold_seed,1000,1},
  {"foot_fold_seed","掌跖与关节褶皱","足部褶皱种子",&Profile::foot_fold_seed,1000,1},
  {"secondary","掌跖中纹","中纹深度",&Profile::secondary},
  {"secondary_warp","掌跖中纹","中纹扭曲",&Profile::secondary_warp},
  {"ridges","指纹与掌跖纹","纹脊深度",&Profile::ridges},
  {"ridge_mid","指纹与掌跖纹","中景纹脊强度",&Profile::ridge_mid,2},
  {"ridge_seed","指纹与掌跖纹","手部纹脊种子",&Profile::ridge_seed,1000,1},
  {"foot_ridge_seed","指纹与掌跖纹","足部纹脊种子",&Profile::foot_ridge_seed,1000,1},
  {"ridge_spacing","指纹与掌跖纹","纹脊间距",&Profile::ridge_spacing,2},
  {"ridge_warp","指纹与掌跖纹","纹脊扭曲",&Profile::ridge_warp},
  {"ridge_breaks","指纹与掌跖纹","纹脊分叉与中断",&Profile::ridge_breaks},
  {"coarse","粗纹","主沟深度",&Profile::coarse},
  {"coarse_warp","粗纹","主沟扭曲",&Profile::coarse_warp},
  {"fine","细纹","次沟深度",&Profile::fine},
  {"fine_warp","细纹","次沟扭曲",&Profile::fine_warp},
  {"grain","极细纹","表层细纹深度",&Profile::grain},
  {"grain_warp","极细纹","表层细纹扭曲",&Profile::grain_warp},
  {"chest_depth","胸部与乳晕","胸部沟槽深度",&Profile::chest_depth,3,.05,&Profile::coarse},
  {"chest_warp","胸部与乳晕","胸部沟槽扭曲",&Profile::chest_warp,3,.05,&Profile::coarse_warp},
  {"chest_fine","胸部与乳晕","胸部细纹深度",&Profile::chest_fine,3,.05,&Profile::fine},
  {"chest_fine_warp","胸部与乳晕","胸部细纹扭曲",&Profile::chest_fine_warp,3,.05,&Profile::fine_warp},
  {"chest_grain","胸部与乳晕","胸部极细纹深度",&Profile::chest_grain,3,.05,&Profile::grain},
  {"chest_grain_warp","胸部与乳晕","胸部极细纹扭曲",&Profile::chest_grain_warp,3,.05,&Profile::grain_warp},
  {"breast_mode","乳头与乳晕结构","结构模式",&Profile::breast_mode,3,1},
  {"breast_seed","乳头与乳晕结构","局部随机种子",&Profile::breast_seed,1000,1},
  {"nipple_height","乳头与乳晕结构","乳头附加高度",&Profile::nipple_height},
  {"nipple_radius","乳头与乳晕结构","乳头半径倍率",&Profile::nipple_radius},
  {"nipple_tip","乳头与乳晕结构","顶部饱满度",&Profile::nipple_tip,1},
  {"nipple_shoulder","乳头与乳晕结构","侧壁饱满度",&Profile::nipple_shoulder,1},
  {"nipple_base","乳头与乳晕结构","根部隆起",&Profile::nipple_base,1},
  {"nipple_indent","乳头与乳晕结构","中心凹陷",&Profile::nipple_indent,1},
  {"nipple_oval","乳头与乳晕结构","横纵拉伸",&Profile::nipple_oval,1},
  {"nipple_folds","乳头与乳晕结构","端面主褶深度",&Profile::nipple_folds},
  {"nipple_root_folds","乳头与乳晕结构","侧壁与根部褶皱深度",&Profile::nipple_root_folds,3,.05,&Profile::nipple_folds},
  {"nipple_mid_folds","乳头与乳晕结构","中型褶皱深度",&Profile::nipple_mid_folds},
  {"nipple_fold_density","乳头与乳晕结构","中型褶皱密度",&Profile::nipple_fold_density,4},
  {"duct_count","乳头与乳晕结构","每侧乳管口数量",&Profile::duct_count,15,1},
  {"duct_size","乳头与乳晕结构","乳管口宽度",&Profile::duct_size},
  {"duct_depth","乳头与乳晕结构","乳管口深度",&Profile::duct_depth},
  {"duct_closure","乳头与乳晕结构","乳管口闭合程度",&Profile::duct_closure},
  {"areola_radius","乳头与乳晕结构","乳晕半径倍率",&Profile::areola_radius},
  {"gland_height","乳头与乳晕结构","蒙哥马利腺隆起高度",&Profile::gland_height},
  {"gland_width","乳头与乳晕结构","蒙哥马利腺隆起宽度",&Profile::gland_width},
  {"areola_pigment","乳头与乳晕结构","局部色素变化",&Profile::areola_pigment},
  {"areola_roughness","乳头与乳晕结构","局部粗糙度变化",&Profile::areola_roughness},
  {"genital_depth","外生殖部位","外生殖部位沟槽深度",&Profile::genital_depth,3,.05,&Profile::coarse},
  {"genital_warp","外生殖部位","外生殖部位沟槽扭曲",&Profile::genital_warp,3,.05,&Profile::coarse_warp},
  {"genital_fine","外生殖部位","外生殖部位细纹深度",&Profile::genital_fine,3,.05,&Profile::fine},
  {"genital_fine_warp","外生殖部位","外生殖部位细纹扭曲",&Profile::genital_fine_warp,3,.05,&Profile::fine_warp},
  {"genital_grain","外生殖部位","外生殖部位极细纹深度",&Profile::genital_grain,3,.05,&Profile::grain},
  {"genital_grain_warp","外生殖部位","外生殖部位极细纹扭曲",&Profile::genital_grain_warp,3,.05,&Profile::grain_warp},
  {"genital_mode","外生殖结构","附件结构模式",&Profile::genital_mode,1,1},
  {"genital_seed","外生殖结构","附件随机种子",&Profile::genital_seed,1000,1},
  {"genital_veins","外生殖结构","浅表血管起伏",&Profile::genital_veins},
  {"genital_vein_width","外生殖结构","浅表血管宽度",&Profile::genital_vein_width},
  {"genital_folds","外生殖结构","主褶起伏",&Profile::genital_folds},
  {"genital_mid_folds","外生殖结构","中型褶皱深度",&Profile::genital_mid_folds},
  {"genital_fold_density","外生殖结构","中型褶皱密度",&Profile::genital_fold_density},
  {"genital_pigment","外生殖结构","局部色素变化",&Profile::genital_pigment},
  {"genital_roughness","外生殖结构","局部粗糙度变化",&Profile::genital_roughness},
  {"labia_majora_relief_um","女性外生殖结构","大阴唇表面起伏（微米）",&Profile::labia_majora_relief_um,160,1},
  {"labia_majora_furrows_um","女性外生殖结构","大阴唇短沟深度（微米）",&Profile::labia_majora_furrows_um,120,1},
  {"labia_minora_rim_um","女性外生殖结构","小阴唇游离缘起伏（微米）",&Profile::labia_minora_rim_um,300,2},
  {"labia_minora_rim_width_mm","女性外生殖结构","游离缘影响半径（毫米）",&Profile::labia_minora_rim_width_mm,4,.05},
  {"labia_minora_folds_um","女性外生殖结构","小阴唇短褶深度（微米）",&Profile::labia_minora_folds_um,180,1},
  {"labia_minora_pigment","女性外生殖结构","小阴唇色素变化",&Profile::labia_minora_pigment},
  {"clitoral_hood_folds_um","女性外生殖结构","阴蒂包皮褶皱（微米）",&Profile::clitoral_hood_folds_um,160,1},
  {"clitoral_glans_relief_um","女性外生殖结构","阴蒂头微起伏（微米）",&Profile::clitoral_glans_relief_um,40,.5},
  {"clitoral_glans_roughness","女性外生殖结构","阴蒂头粗糙度变化",&Profile::clitoral_glans_roughness},
  {"labia_stretch_um","女性外生殖结构","阴唇过渡拉伸纹理（微米）",&Profile::labia_stretch_um,220,1},
  {"labia_pebble_um","女性外生殖结构","阴唇鸡皮疙瘩起伏（微米）",&Profile::labia_pebble_um,120,1},
  {"clitoral_junction_um","女性外生殖结构","阴蒂上方交汇褶皱（微米）",&Profile::clitoral_junction_um,200,1},
  {"wall_strength","女性内壁结构","内壁起伏倍率",&Profile::wall_strength,2,.02},
  {"wall_seed","女性内壁结构","内壁随机种子",&Profile::wall_seed,10000,1},
  {"wall_variation","女性内壁结构","自然混合变化",&Profile::wall_variation,1.5,.02},
  {"wall_outer_mix","女性内壁结构","外侧混合比例",&Profile::wall_outer_mix,1,.01},
  {"wall_pelvis_strength","女性内壁结构","Pelvis 中央褶皱强度",&Profile::wall_pelvis_strength,3,.05},
  {"wall_fade_mm","女性内壁结构","边缘过渡宽度（毫米）",&Profile::wall_fade_mm,20,.1},
  {"wall_cm_width","女性内壁结构/厘米层","大褶宽度（厘米）",&Profile::wall_cm_width,2.5,.05},
  {"vaginal_folds_um","女性内壁结构/厘米层","大褶隆起（微米）",&Profile::vaginal_folds_um,6500,50},
  {"wall_cm_net","女性内壁结构/厘米层","厘米层 · 网状交错",&Profile::wall_cm_net},
  {"wall_cm_pleat","女性内壁结构/厘米层","厘米层 · 层叠褶皱",&Profile::wall_cm_pleat},
  {"wall_cm_sac","女性内壁结构/厘米层","厘米层 · 囊状隆起",&Profile::wall_cm_sac},
  {"wall_mm_width","女性内壁结构/毫米层","次褶宽度（毫米）",&Profile::wall_mm_width,5,.05},
  {"vaginal_wrinkles_um","女性内壁结构/毫米层","次褶隆起（微米）",&Profile::vaginal_wrinkles_um,900,5},
  {"wall_mm_net","女性内壁结构/毫米层","毫米层 · 网状交错",&Profile::wall_mm_net},
  {"wall_mm_pleat","女性内壁结构/毫米层","毫米层 · 层叠褶皱",&Profile::wall_mm_pleat},
  {"wall_mm_sac","女性内壁结构/毫米层","毫米层 · 囊状隆起",&Profile::wall_mm_sac},
  {"wall_micro_width_um","女性内壁结构/微米层","微褶宽度（微米）",&Profile::wall_micro_width_um,500,1},
  {"wall_micro_height_um","女性内壁结构/微米层","微褶隆起（微米）",&Profile::wall_micro_height_um,65,.5},
  {"wall_micro_net","女性内壁结构/微米层","微米层 · 网状交错",&Profile::wall_micro_net},
  {"wall_micro_pleat","女性内壁结构/微米层","微米层 · 层叠褶皱",&Profile::wall_micro_pleat},
  {"wall_micro_sac","女性内壁结构/微米层","微米层 · 囊状隆起",&Profile::wall_micro_sac},
  {"wall_grain_width_um","女性内壁结构/微米细纹","细纹宽度（微米）",&Profile::wall_grain_width_um,80,.5},
  {"wall_grain_height_um","女性内壁结构/微米细纹","细纹隆起（微米）",&Profile::wall_grain_height_um,12,.1},
  {"wall_grain_net","女性内壁结构/微米细纹","细纹 · 网状交错",&Profile::wall_grain_net},
  {"wall_grain_pleat","女性内壁结构/微米细纹","细纹 · 层叠褶皱",&Profile::wall_grain_pleat},
  {"wall_grain_sac","女性内壁结构/微米细纹","细纹 · 囊状隆起",&Profile::wall_grain_sac},
  {"wall_wetness","女性内壁结构/黏液","表面湿润度",&Profile::wall_wetness,2,.02},
  {"wall_strand_density","女性内壁结构/黏液","黏液拉丝密度",&Profile::wall_strand_density,4,.05},
  {"wall_strand_diameter_um","女性内壁结构/黏液","拉丝直径（微米）",&Profile::wall_strand_diameter_um,250,1},
  {"wall_strand_span_mm","女性内壁结构/黏液","褶间最大跨度（毫米）",&Profile::wall_strand_span_mm,12,.1},
  {"wall_bridge_span_mm","女性内壁结构/黏液","管道跨壁最大跨度（毫米）",&Profile::wall_bridge_span_mm,50,.5},
  {"vaginal_introitus_um","女性内壁结构/两端过渡","入口收束（微米）",&Profile::vaginal_introitus_um,500,2},
  {"cervical_folds_um","女性内壁结构/两端过渡","穹窿分瓣（微米）",&Profile::cervical_folds_um,900,2},
  {"pore_depth","毛孔与汗孔","毛孔凹陷深度",&Profile::pore_depth,16},
  {"pore_rim","毛孔与汗孔","孔缘隆起高度",&Profile::pore_rim},
  {"pore_width","毛孔与汗孔","孔口宽度",&Profile::pore_width},
  {"pore_density","毛孔与汗孔","孔口密度",&Profile::pore_density},
  {"pore_warp","毛孔与汗孔","孔口不规则度",&Profile::pore_warp},
  {"hair_density","四肢细毛","毛囊生毛比例倍率",&Profile::hair_density,1.5},
  {"hair_length","四肢细毛","毛干长度",&Profile::hair_length},
  {"hair_diameter","四肢细毛","毛干直径",&Profile::hair_diameter},
  {"hair_curl","四肢细毛","毛干弯曲",&Profile::hair_curl},
  {"scale_lip","毛鳞片","鳞片翘起高度",&Profile::scale_lip},
  {"scale_spacing","毛鳞片","鳞片间距",&Profile::scale_spacing},
  {"scale_jitter","毛鳞片","层距随机度",&Profile::scale_jitter,2},
  {"scale_warp","毛鳞片","鳞片边缘扭曲",&Profile::scale_warp,2}
};
}
