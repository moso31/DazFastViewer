#pragma once
#include "editor/parameters.h"
#include "skin/profile.h"

namespace dfv::editor {
enum class SkinScope {figure,breast,genital};
inline void append_skin_controls(std::vector<ParameterControl> &controls,
    std::function<skin::Profile()> read,std::function<void(const skin::Profile &,const std::string &)> write,
    SkinScope scope=SkinScope::figure,bool female_graft=false,bool has_wall=false){
  const std::string prefix="/皮肤微观细节/";
  auto checkbox=[&](const char *key,const char *group,const char *label,bool skin::Profile::*member){
    ParameterControl c;c.id=std::string("micro_skin/")+key;c.group=prefix+group;c.label=label;
    c.format=ParameterControl::Format::checkbox;c.initial=skin::defaults.*member;
    c.read=[=]{return double(read().*member);};
    c.write=[=](double v){auto p=read();p.*member=v!=0;write(p,label);};
    if(member==&skin::Profile::hair){
      c.read_enabled=[=]{return read().enabled;};c.enabled=c.read_enabled();
      c.detail="关闭时保留毛囊口。掌跖、指趾和甲面不生成体毛。";
    }else c.detail="只影响这个角色和配套 GeoGraft。悬停在皮肤上，按 Shift+F 聚焦，镜头停稳后加载局部几何。";
    controls.push_back(std::move(c));
  };
  checkbox("enabled","整体",scope==SkinScope::genital?"启用所属角色的皮肤微观细节":"启用皮肤微观细节",&skin::Profile::enabled);
  for(const auto &field:skin::fields){
    const std::string_view group=field.group;
    const bool wall=group.starts_with("女性内壁结构");
    if(wall&&!has_wall)continue;
    const bool female=group=="女性外生殖结构"||wall;
    if(female&&!female_graft)continue;
    if(scope==SkinScope::breast&&group!="整体"&&group!="胸部与乳晕"&&group!="乳头与乳晕结构")continue;
    if(scope==SkinScope::genital&&group!="外生殖部位"&&group!="外生殖结构"&&!female)continue;
    if(field.value==&skin::Profile::hair_density)checkbox("hair","四肢细毛","显示细毛与毛鳞片",&skin::Profile::hair);
    ParameterControl c;c.id=std::string("micro_skin/")+field.key;c.group=prefix+field.group;c.label=field.label;
    c.slider_minimum=0;c.slider_maximum=field.high;c.step=field.step;
    double unit=1;
    if(field.value==&skin::Profile::wall_outer_mix){
      c.minimum=0;c.maximum=1;c.enforce_limits=true;
    }else if(field.value==&skin::Profile::hair_density){
      unit=85;c.label="毛囊生毛比例（%）";c.minimum=0;c.maximum=100;c.enforce_limits=true;c.slider_maximum=100;c.step=1;
    }else if(field.value==&skin::Profile::hair_length){
      unit=1.12;c.label="平均毛干长度（毫米）";c.slider_maximum=4;
    }else if(field.value==&skin::Profile::hair_diameter){
      unit=19;c.label="平均毛根直径（微米）";c.slider_maximum=80;c.step=1;
    }
    c.initial=(skin::defaults.*field.value)*unit;
    if(field.value==&skin::Profile::lod){
      c.choices={"0 · 轻量","1 · 标准","2 · 精细","3 · 超精细"};
      c.minimum=0;c.maximum=3;c.enforce_limits=true;
    }
    const bool breast=c.group==prefix+"乳头与乳晕结构",mode=field.value==&skin::Profile::breast_mode;
    const bool contour=field.value==&skin::Profile::nipple_tip||field.value==&skin::Profile::nipple_shoulder||
      field.value==&skin::Profile::nipple_base||field.value==&skin::Profile::nipple_indent||field.value==&skin::Profile::nipple_oval;
    if(contour)c.slider_minimum=-1;
    if(mode){
      c.choices={"关闭","自动适配","仅端面细节","完整结构"};
      c.minimum=0;c.maximum=3;c.enforce_limits=true;
    }
    const bool graft=c.group==prefix+"外生殖结构",graft_mode=field.value==&skin::Profile::genital_mode;
    if(graft_mode){
      c.choices={"仅表面纹理","自动适配"};
      c.minimum=0;c.maximum=1;c.enforce_limits=true;
    }
    const bool hair=c.group==prefix+"四肢细毛"||c.group==prefix+"毛鳞片";
    c.read_enabled=[=]{
      auto p=read();
      if(!p.enabled||(hair&&!p.hair))return false;
      if(graft||female)return graft_mode||p.genital_mode!=0;
      if(!breast||mode)return true;
      if(p.breast_mode==0)return false;
      if(p.breast_mode==2&&(contour||field.value==&skin::Profile::nipple_root_folds||
        field.value==&skin::Profile::nipple_height||field.value==&skin::Profile::areola_radius||
        field.value==&skin::Profile::gland_height||field.value==&skin::Profile::gland_width))return false;
      return true;
    };c.enabled=c.read_enabled();
    c.read=[=]{return (read().*field.value)*unit;};
    c.write=[=,label=c.label](double v){auto p=read();p.*field.value=v/unit;write(p,label);};
    c.detail="按当前部位的基础值乘以此倍率，1 为默认效果。改变纹路时毛囊根部保持在原处。";
    if(c.group==prefix+"胸部与乳晕")c.detail="仅调整胸部及对应 GeoGraft 的表面纹理。1 为默认效果，与四肢、腹部和外生殖部位独立。";
    if(breast)c.detail="在角色静止曲面上定位，随姿态变形。1 为默认倍率。自动模式在 HD Nipples 2.0 上只补端面细节。";
    if(mode)c.detail="自动适配在 G8 / G8.1 Female 本体生成完整结构，在 HD 附件上保留原造型和乳晕贴图。强制完整结构可能与原有置换叠加。关闭只保留原有皮肤纹路。";
    if(field.value==&skin::Profile::breast_seed)c.detail="仅更换乳管口、浅褶和腺体的局部布局。左右各自变化，按整数取样。";
    if(field.value==&skin::Profile::nipple_tip)c.detail="0 保持原轮廓。正值让顶部变宽圆，负值收尖。依赖附加高度。";
    if(field.value==&skin::Profile::nipple_shoulder)c.detail="0 保持原轮廓。正值让侧壁更饱满、接近直立，负值收窄。依赖附加高度。";
    if(field.value==&skin::Profile::nipple_base)c.detail="0 保持原轮廓。正值增加底部隆起，负值收紧根部。依赖附加高度。";
    if(field.value==&skin::Profile::nipple_indent)c.detail="0 保持原轮廓。正值压低端面中心，负值使其鼓起。1 约抵消中心的附加高度。";
    if(field.value==&skin::Profile::nipple_oval)c.detail="0 保持原比例。正值横向拉宽，负值纵向拉长。开口跟随端面，不拉伸外围乳晕。";
    if(field.value==&skin::Profile::nipple_folds)c.detail="只调节端面的大起伏与主沟。想增加细节时可单独调中型褶皱。";
    if(field.value==&skin::Profile::nipple_root_folds)c.detail="只调节侧壁纵褶和根部环褶，不加深端面的主沟。";
    if(field.value==&skin::Profile::nipple_mid_folds)c.detail="增加分布在主沟之间和根部的短褶。0 关闭这一层，不影响主褶与表皮细纹。";
    if(field.value==&skin::Profile::nipple_fold_density)c.detail="1 为默认疏密，2 将短褶间距减半。只缩放中型褶皱，不改变开口、主褶和皮肤贴图。0 关闭。";
    if(field.value==&skin::Profile::duct_count)c.detail="每侧端面生成的开口数，取非负整数。0 关闭。部分开口会因闭合、视距或采样精度而不明显。";
    if(field.value==&skin::Profile::duct_closure)c.detail="0 为完全打开，1 为默认的自然闭合差异，越大越浅窄。";
    if(field.value==&skin::Profile::areola_pigment||field.value==&skin::Profile::areola_roughness)
      c.detail="只修改原皮肤的局部着色。0 保留原材质，1 为默认效果。仅端面模式不改变外围乳晕。";
    if(c.group==prefix+"外生殖部位")c.detail="仅调整已识别的外部 GeoGraft 表面。1 为默认效果，不影响内层、躯干和胸部。";
    if(graft)c.detail="在附件静止曲面上定位，随局部缩放和姿态变形。1 为默认倍率，0 关闭该项。";
    if(graft_mode)c.detail="自动适配 Genesis 8 Male / Female Genitalia 和 Golden Palace 2254 的外表面。其他拓扑保留原有纹理。";
    if(field.value==&skin::Profile::genital_seed)c.detail="按整数更换当前角色附件的血管路径和褶皱布局，不改变原有皮肤纹路。";
    if(field.value==&skin::Profile::genital_fold_density)c.detail="2 将中型褶皱的间距减半，0 关闭中型褶皱。保留主褶和表皮纹理。";
    if(field.value==&skin::Profile::genital_pigment||field.value==&skin::Profile::genital_roughness)
      c.detail="沿附件局部结构调整原材质。0 保留原材质，不改变网格起伏。";
    if(female){
      const auto value=field.value;
      if(value==&skin::Profile::labia_majora_relief_um)c.detail="大阴唇外侧的宽缓起伏，受主褶起伏倍率控制。";
      if(value==&skin::Profile::labia_majora_furrows_um)c.detail="大阴唇表面的分散短沟，受中型褶皱深度和密度控制。";
      if(value==&skin::Profile::labia_minora_rim_um)c.detail="沿小阴唇游离缘改变局部轮廓，受主褶起伏倍率控制。";
      if(value==&skin::Profile::labia_minora_rim_width_mm)c.detail="从基型游离缘向两侧衰减的距离。0 关闭边缘起伏，保留短褶。";
      if(value==&skin::Profile::labia_minora_folds_um)c.detail="从小阴唇边缘向侧面延伸的短褶，受中型褶皱深度和密度控制。";
      if(value==&skin::Profile::clitoral_hood_folds_um)c.detail="仅沿包皮的原有弯折增加浅褶，受主褶起伏倍率控制。";
      if(value==&skin::Profile::clitoral_glans_relief_um)c.detail="阴蒂头表面细微起伏，受中型褶皱深度和密度控制，不改变包皮覆盖范围。";
      if(std::string_view(field.key).ends_with("_um"))c.detail+="数值为基型法向振幅，实际高度随局部缩放和细分精度变化。";
      if(value==&skin::Profile::labia_minora_pigment)c.detail="小阴唇的局部色素倍率，与局部色素变化相乘。0 保留原材质，不改变网格。";
      if(value==&skin::Profile::clitoral_glans_roughness)c.detail="阴蒂头的局部粗糙度变化倍率，与局部粗糙度变化相乘。0 保留原粗糙度，不改变网格。";
      if(value==&skin::Profile::labia_stretch_um)c.detail="大阴唇向小阴唇过渡区的拉皮纹理，沿皮肤张力方向生成不规则纤维与浅沟，受主褶起伏倍率控制。";
      if(value==&skin::Profile::labia_pebble_um)c.detail="阴唇表面的毛囊性鸡皮疙瘩起伏，成片分布并受个体差异影响，受中型褶皱深度和密度控制。";
      if(value==&skin::Profile::clitoral_junction_um)c.detail="阴蒂上方交叠支点的放射牵拉褶，仅作用于包皮交汇区，受主褶起伏倍率控制。";
    }
    if(wall){
      const auto value=field.value;
      const std::string_view key=field.key;
      c.detail="单独调整这一层中该形态的起伏。0 关闭，1 为标准强度。放大至能分辨该宽度时显示细节。";
      if(key.find("_width")!=std::string_view::npos)c.detail="静止曲面上的特征宽度。调小可加密，0 关闭这一层。低于当前网格分辨率时逐渐淡出。";
      if(key.ends_with("_height_um")||value==&skin::Profile::vaginal_folds_um||value==&skin::Profile::vaginal_wrinkles_um)
        c.detail="本层的基型法向振幅。1000 微米等于 1 毫米，0 关闭这一层。实际高度随局部形变和内壁起伏倍率变化。";
      if(value==&skin::Profile::wall_strength)c.detail="同时调节内壁和向外延伸的各层起伏，默认 0.8。黏液湿润度单独调节。";
      if(value==&skin::Profile::wall_outer_mix)c.detail="控制内壁纹理向中央过渡区、左右两侧及前端延伸的比例。0 保留外侧原有纹理。入口共边处的起伏始终平滑收低，最外缘保留原外观。";
      if(value==&skin::Profile::wall_pelvis_strength)c.detail="只调节 Pelvis 中央有效区内从管道延伸出的褶皱。1 为原强度，0 关闭这层起伏。共边处平滑衰减，外围皮肤、相邻部位和拉丝保持原设置。";
      if(value==&skin::Profile::wall_fade_mm)c.detail="沿基型曲面从外缘向内量取。宽度越大，越早过渡到原外皮。管口两侧各用一半宽度收平起伏，单侧范围 1.5 至 6 毫米。";
      if(value==&skin::Profile::wall_seed)c.detail="按整数更换内壁的混合分布和拉丝落点，不更改其他区域。";
      if(value==&skin::Profile::wall_variation)c.detail="0 均匀混合三种形态。调高后，网脊、层叠褶皱、囊状隆起各自成片，疏密和走向更不规则。";
      if(value==&skin::Profile::wall_wetness)c.detail="降低内壁材质的局部粗糙度。0 关闭额外湿润效果，保留原材质。";
      if(value==&skin::Profile::wall_strand_density)c.detail="控制管道内的跨壁长丝和褶间短丝，0 关闭全部拉丝。实际数量由取景、壁间距和遮挡决定。";
      if(value==&skin::Profile::wall_strand_diameter_um)c.detail="拉丝的基准直径。跨壁长丝稍粗，两端贴壁处逐渐加宽。0 关闭全部拉丝。";
      if(value==&skin::Profile::wall_strand_span_mm)c.detail="限制同侧相邻褶峰之间的短丝长度。0 只关闭短丝。";
      if(value==&skin::Profile::wall_bridge_span_mm)c.detail="限制管道内部相向壁面之间的跨度。只连接有净空的两点，0 只关闭跨壁长丝。";
      if(value==&skin::Profile::vaginal_introitus_um)c.detail="入口附近的局部收束褶幅度，向内逐渐过渡到混合结构。";
      if(value==&skin::Profile::cervical_folds_um)c.detail="深端的局部分瓣幅度，接近中心逐渐减弱。";
    }
    if(field.value==&skin::Profile::seed)c.detail="更换稳定的纹路、孔位和毛发分布，按整数取样。";
    if(field.value==&skin::Profile::fold_seed)c.detail="按整数取样。每只手、每根手指和每个关节分别生成褶线的数量、位置、长短和交错方式。只换手部褶皱，保留其他部位的纹路。";
    if(field.value==&skin::Profile::foot_fold_seed)c.detail="按整数取样。改变每只脚各趾的主褶、局部副褶和足底褶线的走向，保留手部布局。";
    if(field.value==&skin::Profile::foot_ridge_seed)c.detail="按整数取样。单独变化趾腹、前脚掌、足弓与足跟的纹流和强弱，保留主褶位置。";
    if(field.value==&skin::Profile::detail_range){
      c.slider_minimum=.5;
      c.detail="角色和父级的缩放已自动计入。设为 1 即沿用项目设置 → 渲染 → 微观皮肤 LOD 的全局距离。此值与全局倍率相乘，可手动输入超过 16 的值，计算下限为 0.25。视口性能统计显示合并倍率与网格预算状态。";
    }
    if(field.value==&skin::Profile::lod)c.detail="镜头停稳后按画幅和距离细分。越高越能保留沟壁、汗孔和高光细节，也需要更多内存与加载时间。";
    if(field.value==&skin::Profile::secondary)c.detail="控制主褶旁较短的支线和横向细褶。主褶经过时，中纹会逐渐让开。";
    if(field.value==&skin::Profile::ridge_seed)c.detail="按整数取样。单独更换指腹和掌面细纹的走向、疏密和各区强弱。保留手部大褶和脚部纹路。";
    if(field.value==&skin::Profile::ridge_mid)c.detail="中景用逐像素凹凸补足手指、手掌和脚趾上网格无法表现的纹脊。0 关闭，1 默认，调高不增加细分。像素不足时自动淡出。需在渲染设置中启用“凹凸与法线”。";
    if(field.value==&skin::Profile::ridge_breaks)c.detail="控制细脊在褶皱边缘的转向、分支和间断。0 为连续纹脊。";
    if(field.value==&skin::Profile::pore_depth)c.detail="同时调整毛囊开口和纹脊上汗孔的凹陷。0 抹平整个孔口，1 为默认深度。可直接输入超过 16 的倍率。加深时孔位、孔径和孔缘高度保持不变。";
    if(field.value==&skin::Profile::pore_rim)c.detail="单独调整毛孔与汗孔的外缘隆起。1 为默认高度，0 保留凹陷并去掉隆起。毛孔凹陷深度为 0 时整个孔口关闭。";
    if(field.value==&skin::Profile::pore_density)c.detail="改变孔口数量。四肢细毛从这些孔口生长，毛发数量也会随之变化。";
    if(field.value==&skin::Profile::hair_density)c.detail="只改变带毛的四肢毛囊占比。100% 时每个毛囊长一根，0% 时只保留孔口。";
    if(field.value==&skin::Profile::hair_length)c.detail="单位为毫米。按弯曲后的毛干中轴计量，每根毛发长短略有变化。";
    if(field.value==&skin::Profile::hair_diameter)c.detail="单位为微米。控制毛根的平均直径，沿毛干逐渐收细。";
    if(field.value==&skin::Profile::scale_spacing)c.detail="极近距离时改变相邻鳞片间距。增大间距会减少片数。";
    if(field.value==&skin::Profile::scale_jitter)c.detail="调节同一根毛干上各层间距的变化幅度，片数和总长度保持不变。0 为等距。";
    if(field.value==&skin::Profile::scale_warp)c.detail="调节每层翘边的倾斜、缺口与搭接变化。0 为平齐边缘。";
    controls.push_back(std::move(c));
  }
}
}
