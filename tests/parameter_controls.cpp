#include "editor/parameters.h"
#include "editor/selection.h"
#include "runtime/picking.h"
#include <QApplication>
#include <QDoubleSpinBox>
#include <QSlider>
#include <QDateEdit>
#include <QTimeEdit>
#include <QComboBox>
#include <QStandardItemModel>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidgetItemIterator>
#include <QScrollBar>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QWheelEvent>
#include <QFile>
#include <QFileDialog>
#include <QPointer>
#include <QTimer>
#include "daz/morphs.h"
#include <fstream>
#include "render_ir/options.h"
#include <QTest>
#include <iostream>
#include <stdexcept>
static void require(bool value,const char *message) {if(!value) throw std::runtime_error(message);}
#include "parameter_favorites.inl"
#include "parameter_wheel.inl"
#include "liquid_controls.inl"
#include "extension_panel.inl"
#include "growth_curve_panel.inl"
#include "geograft_panel.inl"
#include "garment_panel.inl"
#include "special_panel.inl"
#include "extremity_panel.inl"
#include "matte_fog_panel.inl"
#include "night_sky_panel.inl"
#include "headlamp_panel.inl"
#include "parameter_settings.inl"
#include "editor/micro_skin_controls.h"
#include "editor/fly_speed.h"
static void skin_controls(QApplication &app){
  using namespace dfv::editor;
  {
    FlySpeed bar(nullptr,false);float speed=0;bar.bind([&](float v){speed=v;});
    bar.resize(410,40);bar.show();app.processEvents();
    auto *spin=bar.findChild<QDoubleSpinBox *>("FlySpeed");
    auto wheel=[&]{auto pos=spin->rect().center();QWheelEvent e(pos,spin->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(spin,&e);};
    wheel();require(speed==1,"移速未点击时截获滚轮");
    const auto style=spin->styleSheet();QTest::mouseClick(spin,Qt::LeftButton);
    spin->setValue(.0001);require(speed==.0001f&&style==spin->styleSheet(),"万分位移速或数值框样式错误");
    wheel();require(speed>.0001f,"移速点击后滚轮无效");
    const float saved=speed;bar.hide();wheel();require(speed==saved,"隐藏后仍修改移速");
  }
  ParameterPanel panel;panel.resize(540,620);
  dfv::skin::Profile first,second;
  auto bind=[&](dfv::skin::Profile &profile,const std::string &id){
    std::vector<ParameterControl> controls;
    append_skin_controls(controls,[&profile]{return profile;},[&profile](const auto &p,const auto &){profile=p;});
    parameter_widgets::context(&panel)->bind(id);panel.bind_controls(std::move(controls));
    panel.show();app.processEvents();
  };
  bind(first,"A");
  require(panel.edit_control("micro_skin/enabled",1)&&first.enabled,"微观主开关不可用");
  require(panel.edit_control("micro_skin/lod",3)&&first.lod==3,"细分档位没有写入");
  require(panel.edit_control("micro_skin/detail_range",16)&&first.detail_range==16&&first.lod==3,"距离倍率与 LOD 耦合或被建议范围截断");
  {
    auto *rows=panel.findChild<QTreeWidget *>("parameterRows");
    auto *spin=rows->itemWidget(rows->currentItem(),0)->findChild<QDoubleSpinBox *>("valueSpin");
    require(spin&&spin->value()==16,"16 倍参数行显示错误");
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"32");QTest::keyClick(spin,Qt::Key_Return);
    require(first.detail_range==32&&spin->value()==32,"超出建议区间的距离倍率被截断");
  }
  require(panel.edit_control("micro_skin/foot_fold_seed",12879)&&first.foot_fold_seed==12879&&
          panel.edit_control("micro_skin/foot_ridge_seed",3940)&&first.foot_ridge_seed==3940&&first.fold_seed==0&&first.ridge_seed==0,
          "足部种子未独立保存");
  require(panel.edit_control("micro_skin/fold_seed",0),"缺少手部褶皱种子");
  {
    auto *rows=panel.findChild<QTreeWidget *>("parameterRows");
    auto *row=rows->itemWidget(rows->currentItem(),0);
    auto *spin=row->findChild<QDoubleSpinBox *>("valueSpin");
    auto *limit=row->findChild<QToolButton *>("rangeButton");
    require(spin&&limit&&spin->singleStep()==1,"褶皱种子没有使用共享参数行和整数步长");
    const auto style=spin->styleSheet();
    auto wheel=[&]{
      auto pos=spin->rect().center();
      QWheelEvent e(pos,spin->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
      QApplication::sendEvent(spin,&e);
    };
    wheel();require(first.fold_seed==0,"未点击就改变了褶皱种子");
    QTest::mouseClick(spin,Qt::LeftButton);wheel();
    require(first.fold_seed==1&&spin->styleSheet()==style,"选中后种子步进或数值框样式异常");
    QTest::mouseClick(limit,Qt::LeftButton);spin->setValue(17);
    require(first.fold_seed==1,"种子的范围限制未生效");
    QTest::mouseClick(limit,Qt::LeftButton);
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"28019");QTest::keyClick(spin,Qt::Key_Return);
    require(first.fold_seed==28019&&first.seed==0,"手部褶皱种子被截断或改变了全局随机种子");
  }
  require(panel.edit_control("micro_skin/ridge_seed",94)&&first.ridge_seed==94&&first.fold_seed==28019&&first.seed==0,
          "手部纹脊种子未独立保存");
  require(panel.edit_control("micro_skin/chest_depth",4.25)&&panel.edit_control("micro_skin/genital_warp",1.65)&&
          first.chest_depth==4.25&&first.genital_warp==1.65&&first.coarse==1&&first.chest_warp==1&&first.genital_depth==1,
          "胸部和外生殖部位的深度、扭曲未独立保存");
  require(panel.edit_control("micro_skin/genital_mode",0)&&!panel.edit_control("micro_skin/genital_veins",2)&&
          panel.edit_control("micro_skin/genital_fine",1.75)&&panel.edit_control("micro_skin/genital_mode",1)&&
          panel.edit_control("micro_skin/genital_veins",12.5)&&panel.edit_control("micro_skin/genital_seed",4256)&&
          panel.edit_control("micro_skin/genital_mid_folds",4.75)&&panel.edit_control("micro_skin/genital_fold_density",2.5)&&
          first.genital_veins==12.5&&first.genital_seed==4256&&first.genital_mid_folds==4.75&&first.genital_fold_density==2.5&&
          first.genital_fine==1.75&&first.seed==0&&first.breast_seed==0,"附件模式未联动或倍率被建议范围截断");
  require(panel.edit_control("micro_skin/breast_mode",0)&&!panel.edit_control("micro_skin/duct_depth",2)&&
          panel.edit_control("micro_skin/breast_mode",2)&&!panel.edit_control("micro_skin/gland_height",2)&&
          !panel.edit_control("micro_skin/nipple_tip",1)&&!panel.edit_control("micro_skin/nipple_root_folds",2)&&
          panel.edit_control("micro_skin/nipple_mid_folds",1.25)&&panel.edit_control("micro_skin/nipple_fold_density",1.5)&&
          panel.edit_control("micro_skin/duct_depth",1),"端面与乳晕的模式联动错误");
  {
    auto *rows=panel.findChild<QTreeWidget *>("parameterRows");
    auto *row=rows->itemWidget(rows->currentItem(),0);
    auto *spin=row->findChild<QDoubleSpinBox *>("valueSpin");
    auto *limit=row->findChild<QToolButton *>("rangeButton");
    require(spin&&limit&&!limit->isChecked(),"乳管口参数应沿用共享控件并默认不限幅");
    const auto style=spin->styleSheet();
    auto wheel=[&]{
      auto pos=spin->rect().center();
      QWheelEvent e(pos,spin->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
      QApplication::sendEvent(spin,&e);
    };
    wheel();require(first.duct_depth==1,"未点击时滚轮误调了乳管口深度");
    QTest::mouseClick(spin,Qt::LeftButton);wheel();
    require(first.duct_depth>1&&spin->styleSheet()==style,"乳管口选中后的滚轮或样式异常");
    QTest::mouseClick(limit,Qt::LeftButton);spin->setValue(8);
    require(first.duct_depth==1,"乳管口自定义范围未启用");
    QTest::mouseClick(limit,Qt::LeftButton);
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"12.75");QTest::keyClick(spin,Qt::Key_Return);
    require(first.duct_depth==12.75&&spin->value()==12.75,"关闭范围后仍截断乳管口深度");
  }
  require(panel.edit_control("micro_skin/breast_mode",1)&&panel.edit_control("micro_skin/gland_height",6.5)&&
          first.gland_height==6.5&&first.duct_depth==12.75&&first.pore_depth==1,"乳管口、隆起和汗孔参数串值");
  require(panel.edit_control("micro_skin/nipple_root_folds",6.25)&&panel.edit_control("micro_skin/nipple_tip",-.65)&&
          first.nipple_root_folds==6.25&&first.nipple_folds==1&&first.nipple_mid_folds==1.25&&first.nipple_fold_density==1.5,
          "主褶与中型褶皱没有独立调节");
  {
    auto *rows=panel.findChild<QTreeWidget *>("parameterRows");
    auto *row=rows->itemWidget(rows->currentItem(),0);
    auto *spin=row->findChild<QDoubleSpinBox *>("valueSpin");
    auto *limit=row->findChild<QToolButton *>("rangeButton");
    require(spin&&limit&&!limit->isChecked()&&first.nipple_tip<0,"形状参数无法设置负值");
    auto wheel=[&]{
      const auto pos=spin->rect().center();
      QWheelEvent e(pos,spin->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
      QApplication::sendEvent(spin,&e);
    };
    const auto initial=first.nipple_tip;wheel();require(first.nipple_tip==initial,"未选中时滚轮修改了顶部饱满度");
    QTest::mouseClick(spin,Qt::LeftButton);wheel();require(first.nipple_tip>initial,"选中后滚轮未修改顶部饱满度");
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"-2.35");QTest::keyClick(spin,Qt::Key_Return);
    require(first.nipple_tip==-2.35&&first.nipple_shoulder==0,"形状参数被滑条范围截断或互相影响");
  }
  require(panel.edit_control("micro_skin/pore_depth",16)&&first.pore_depth==16,"毛孔深度滑条范围错误");
  {
    auto *rows=panel.findChild<QTreeWidget *>("parameterRows");
    auto *row=rows->itemWidget(rows->currentItem(),0);
    auto *spin=row->findChild<QDoubleSpinBox *>("valueSpin");
    auto *limit=row->findChild<QToolButton *>("rangeButton");
    require(spin&&limit&&!limit->isChecked(),"毛孔深度默认限幅");
    QTest::mouseClick(limit,Qt::LeftButton);spin->setValue(32.25);
    require(first.pore_depth==1,"主动启用的范围未生效");
    QTest::mouseClick(limit,Qt::LeftButton);
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"32.25");QTest::keyClick(spin,Qt::Key_Return);
    require(first.pore_depth==32.25&&spin->value()==32.25,"关闭范围后仍截断毛孔深度");
  }
  require(first.pore_rim==1&&panel.edit_control("micro_skin/pore_rim",8.5)&&first.pore_rim==8.5&&first.pore_depth==32.25,
          "孔缘高度未独立生效或被建议范围截断");
  require(panel.edit_control("micro_skin/hair_density",100)&&std::abs(first.hair_density*85-100)<1.e-5,"100% 生毛比例换算错误");
  require(panel.edit_control("micro_skin/hair_diameter",38)&&first.hair_diameter==2,"毛根直径单位换算错误");
  require(panel.edit_control("micro_skin/hair_length",2.24)&&first.hair_length==2,"毛发长度单位换算错误");
  require(panel.edit_control("micro_skin/scale_jitter",1.65)&&first.scale_jitter==1.65&&first.scale_warp==1,"层距随机度与边缘扭曲串值");
  require(panel.edit_control("micro_skin/hair",0)&&!first.hair&&!panel.edit_control("micro_skin/scale_warp",2),"细毛开关没有联动鳞片参数");
  bind(second,"B");
  require(second.nipple_tip==0&&second.nipple_root_folds==1&&second.nipple_mid_folds==1,"轮廓与褶皱参数串到了其他角色");
  require(second.breast_mode==1&&second.gland_height==1&&second.duct_depth==1,"乳晕结构参数影响到其他角色");
  require(second.foot_fold_seed==0&&second.foot_ridge_seed==0,"足部种子影响到其他角色");
  require(second.detail_range==1&&first.detail_range==32,"细节距离倍率没有按角色独立保存");
  require(second.fold_seed==0&&first.fold_seed==28019&&second.ridge_seed==0&&first.ridge_seed==94,"手部种子影响到其他角色");
  require(second.chest_depth==1&&second.genital_warp==1,"局部沟槽参数影响到其他角色");
  require(second.genital_mode==1&&second.genital_seed==0&&second.genital_veins==1&&second.genital_mid_folds==1,
          "附件结构设置影响到其他角色");
  require(!second.enabled&&panel.edit_control("micro_skin/enabled",1)&&panel.edit_control("micro_skin/ridge_warp",1.75)&&panel.edit_control("micro_skin/ridge_mid",1.3),"第二个角色参数不可用");
  require(second.ridge_mid==1.3&&first.ridge_mid==1&&second.ridge_warp==1.75&&first.ridge_warp==1&&second.pore_depth==1&&second.hair,"皮肤参数串到了其他角色");
  bind(first,"A");
  require(first.pore_depth==32.25&&first.pore_rim==8.5&&second.pore_rim==1&&!first.hair&&first.scale_jitter==1.65&&second.scale_jitter==1,"切换角色后皮肤参数丢失");
  dfv::runtime::Target target;dfv::runtime::Properties values;
  std::vector<ParameterControl> controls;
  append_skin_controls(controls,[&]{return first;},[&](const auto &p,const auto &){first=p;},SkinScope::breast);
  require(std::none_of(controls.begin(),controls.end(),[](const auto &c){return c.id=="micro_skin/pore_depth";}),"局部选区混入手掌参数");
  panel.bind_controls(std::move(controls));app.processEvents();
  require(panel.edit_control("micro_skin/nipple_indent",.25)&&first.nipple_indent==.25&&first.nipple_tip==-2.35,"局部选区未读写同一角色的参数");
  controls.clear();
  append_skin_controls(controls,[&]{return first;},[&](const auto &p,const auto &){first=p;},SkinScope::genital);
  require(std::all_of(controls.begin(),controls.end(),[](const auto &c){return c.id=="micro_skin/enabled"||c.id.starts_with("micro_skin/genital_");}),
          "附件局部混入其他区域的微观参数");
  panel.bind_controls(std::move(controls));app.processEvents();
  require(panel.edit_control("micro_skin/genital_vein_width",1.85)&&first.genital_vein_width==1.85&&first.genital_veins==12.5&&
          second.genital_vein_width==1,"附件没有读写所属角色的参数");
  require(!panel.edit_control("micro_skin/labia_minora_rim_um",88),"男性附件混入女性分区");
  controls.clear();
  append_skin_controls(controls,[&]{return first;},[&](const auto &p,const auto &){first=p;},SkinScope::genital,true);
  require(std::none_of(controls.begin(),controls.end(),[](const auto &c){return c.id=="micro_skin/wall_strength";}),"普通附件混入内壁设置");
  controls.clear();
  append_skin_controls(controls,[&]{return first;},[&](const auto &p,const auto &){first=p;},SkinScope::genital,true,true);
  panel.bind_controls(std::move(controls));app.processEvents();
  require(panel.edit_control("micro_skin/genital_mode",0)&&!panel.edit_control("micro_skin/clitoral_hood_folds_um",12)&&
          !panel.edit_control("micro_skin/wall_micro_net",2)&&!panel.edit_control("micro_skin/wall_strand_density",2)&&
          !panel.edit_control("micro_skin/wall_outer_mix",.2)&&!panel.edit_control("micro_skin/wall_fade_mm",3)&&
          !panel.edit_control("micro_skin/wall_bridge_span_mm",22)&&!panel.edit_control("micro_skin/wall_pelvis_strength",.5)&&
          !panel.edit_control("micro_skin/vaginal_folds_um",400)&&
          panel.edit_control("micro_skin/genital_mode",1)&&panel.edit_control("micro_skin/labia_majora_relief_um",83)&&
          panel.edit_control("micro_skin/labia_minora_rim_width_mm",.85)&&
          panel.edit_control("micro_skin/clitoral_hood_folds_um",24)&&first.labia_majora_relief_um==83&&
          first.labia_minora_rim_width_mm==.85&&first.clitoral_hood_folds_um==24&&first.clitoral_glans_relief_um==8,
          "女性附件开关联动或分区独立性错误");
  require(panel.edit_control("micro_skin/labia_stretch_um",51)&&panel.edit_control("micro_skin/labia_pebble_um",23)&&
          panel.edit_control("micro_skin/clitoral_junction_um",64)&&
          panel.edit_control("micro_skin/vaginal_folds_um",420)&&panel.edit_control("micro_skin/vaginal_wrinkles_um",120)&&
          panel.edit_control("micro_skin/vaginal_introitus_um",300)&&panel.edit_control("micro_skin/cervical_folds_um",480)&&
          first.labia_stretch_um==51&&first.labia_pebble_um==23&&first.clitoral_junction_um==64&&
          first.vaginal_folds_um==420&&first.vaginal_wrinkles_um==120&&first.vaginal_introitus_um==300&&first.cervical_folds_um==480,
          "女性拉伸、鸡皮与内壁参数未独立生效");
  require(panel.edit_control("micro_skin/wall_outer_mix",.63)&&panel.edit_control("micro_skin/wall_fade_mm",11.8)&&
          panel.edit_control("micro_skin/wall_bridge_span_mm",29.5)&&first.wall_bridge_span_mm==29.5&&
          first.wall_strand_span_mm==5&&second.wall_bridge_span_mm==34&&
          first.wall_outer_mix==.63&&first.wall_fade_mm==11.8&&second.wall_outer_mix==.85&&second.wall_fade_mm==8&&
          panel.edit_control("micro_skin/wall_cm_net",3.75)&&panel.edit_control("micro_skin/wall_mm_sac",.25)&&
          panel.edit_control("micro_skin/wall_micro_pleat",1.27)&&panel.edit_control("micro_skin/wall_strand_density",.4)&&
          panel.edit_control("micro_skin/wall_grain_width_um",19.5)&&first.wall_cm_net==3.75&&first.wall_mm_sac==.25&&
          first.wall_micro_pleat==1.27&&first.wall_strand_density==.4&&second.wall_grain_width_um==24,
          "内壁各层强度、跨度或角色的设置串值");
  {
    auto *rows=panel.findChild<QTreeWidget *>("parameterRows");
    auto *row=rows->itemWidget(rows->currentItem(),0);
    auto *spin=row->findChild<QDoubleSpinBox *>("valueSpin");
    require(spin&&spin->singleStep()==.5,"内壁微米步进错误");
    auto wheel=[&]{
      const auto pos=spin->rect().center();
      QWheelEvent e(pos,spin->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
      QApplication::sendEvent(spin,&e);
    };
    wheel();require(first.wall_grain_width_um==19.5,"未选中时滚轮改变内壁宽度");
    QTest::mouseClick(spin,Qt::LeftButton);wheel();
    require(first.wall_grain_width_um==20&&first.wall_micro_width_um==145,"内壁宽度选中或微米层联动错误");
    require(panel.edit_control("micro_skin/wall_outer_mix",.63),"未找到内外过渡参数");
    spin=rows->itemWidget(rows->currentItem(),0)->findChild<QDoubleSpinBox *>("valueSpin");
    require(spin&&spin->singleStep()==.01&&spin->minimum()==0&&spin->maximum()==1,"外侧混合比例范围错误");
    wheel();require(first.wall_outer_mix==.63,"未点击时滚轮改变了外侧混合比例");
    QTest::mouseClick(spin,Qt::LeftButton);wheel();
    require(first.wall_outer_mix==.64&&second.wall_outer_mix==.85,"外侧混合比例滚轮或角色绑定错误");
    require(panel.edit_control("micro_skin/wall_pelvis_strength",4.25)&&first.wall_pelvis_strength==4.25,
            "未启用范围时中央褶皱强度被建议范围截断");
    require(panel.edit_control("micro_skin/wall_pelvis_strength",.5),"未找到 Pelvis 中央褶皱强度");
    spin=rows->itemWidget(rows->currentItem(),0)->findChild<QDoubleSpinBox *>("valueSpin");
    require(spin&&spin->singleStep()==.05,"中央褶皱强度步进错误");
    wheel();require(first.wall_pelvis_strength==.5,"未选中时滚轮改变中央褶皱强度");
    QTest::mouseClick(spin,Qt::LeftButton);wheel();
    require(first.wall_pelvis_strength==.55&&second.wall_pelvis_strength==1&&first.wall_outer_mix==.64,
            "中央褶皱强度滚轮、角色绑定或独立性错误");
    auto *limit=rows->itemWidget(rows->currentItem(),0)->findChild<QToolButton *>("rangeButton");
    require(limit,"中央褶皱强度缺少范围开关");
    QTest::mouseClick(limit,Qt::LeftButton);spin->setValue(6);
    require(first.wall_pelvis_strength<6,"开启范围后中央强度不受约束");
    QTest::mouseClick(limit,Qt::LeftButton);spin->setFocus();spin->selectAll();
    QTest::keyClicks(spin,"4.25");QTest::keyClick(spin,Qt::Key_Return);
    require(first.wall_pelvis_strength==4.25&&second.wall_pelvis_strength==1,"键入强度超出建议范围后被截断或串值");
  }
  require(panel.edit_control("micro_skin/clitoral_glans_relief_um",8),"没有找到独立的阴蒂头微起伏");
  {
    auto *rows=panel.findChild<QTreeWidget *>("parameterRows");
    auto *row=rows->itemWidget(rows->currentItem(),0);
    auto *spin=row->findChild<QDoubleSpinBox *>("valueSpin");
    auto *limit=row->findChild<QToolButton *>("rangeButton");
    require(spin&&limit&&spin->singleStep()==.5,"微米参数未使用共享设置或步进不正确");
    const auto style=spin->styleSheet();
    auto wheel=[&]{
      auto pos=spin->rect().center();
      QWheelEvent e(pos,spin->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
      QApplication::sendEvent(spin,&e);
    };
    wheel();require(first.clitoral_glans_relief_um==8,"未点击时滚轮改变了局部起伏");
    QTest::mouseClick(spin,Qt::LeftButton);wheel();
    require(first.clitoral_glans_relief_um==8.5&&spin->styleSheet()==style,"选中后微米步进或数值框样式异常");
    QTest::mouseClick(limit,Qt::LeftButton);spin->setValue(125);
    require(first.clitoral_glans_relief_um<125,"开启范围后未约束新参数");
    QTest::mouseClick(limit,Qt::LeftButton);spin->setFocus();spin->selectAll();
    QTest::keyClicks(spin,"125.5");QTest::keyClick(spin,Qt::Key_Return);
    require(first.clitoral_glans_relief_um==125.5&&second.clitoral_glans_relief_um==8,"关闭范围后数值被截断或跨角色修改");
  }
  controls.clear();
  append_skin_controls(controls,[&]{return first;},[&](const auto &p,const auto &){first=p;},SkinScope::figure,true);
  panel.bind_controls(std::move(controls));app.processEvents();
  require(panel.edit_control("micro_skin/labia_minora_pigment",3.5)&&first.labia_minora_pigment==3.5&&
          first.clitoral_glans_relief_um==125.5,"宿主和附件没有共用一份女性分区参数");
  controls.clear();
  append_skin_controls(controls,[&]{return first;},[&](const auto &p,const auto &){first=p;});
  for(const auto *id:{"node","transform/general_scale","transform/0","transform/3","transform/6"}){
    ParameterControl c;c.id=c.label=id;c.read=[](){return 0.;};c.write=[](double){};controls.push_back(c);
  }
  target.morphs.resize(1);target.morphs.front().id="demo";values.morphs.resize(1);
  panel.set_extra(std::move(controls));panel.bind(&target,&values,{});app.processEvents();
  auto *tree=panel.findChild<QTreeWidget *>("parameterRows");
  int i=0;for(const auto *id:{"transform/0","transform/3","transform/6","transform/general_scale","micro_skin/enabled","node","#demo","micro_skin/lod"}){
    const auto *item=tree->topLevelItem(i++);require(item&&item->data(0,Qt::UserRole+1).toString()==id,"变换或皮肤参数顺序错误");
  }
  auto *groups=panel.findChild<QTreeWidget *>("parameterGroups");
  auto group=[&](const QString &path)->QTreeWidgetItem*{
    for(QTreeWidgetItemIterator it(groups);*it;++it)if((*it)->data(0,Qt::UserRole).toString()==path)return *it;
    throw std::runtime_error("找不到参数分组 "+path.toStdString());
  };
  groups->setCurrentItem(group("/皮肤微观细节"));
  dfv::runtime::Target attachment;auto &m=attachment.morphs.emplace_back();
  m.group="/Actor";m.id=m.label="Longer";m.owner="attachment";
  dfv::runtime::Properties local;local.morphs={0};
  panel.changed=[&](size_t k,double v){local.morphs.at(k)=float(v);};
  first.enabled=false;
  controls.clear();append_skin_controls(controls,[&]{return first;},[&](const auto &p,const auto &){first=p;},SkinScope::genital,true);
  panel.set_extra(std::move(controls));panel.bind(&attachment,&local,{},true);app.processEvents();
  auto *row=tree->topLevelItem(1);
  require(groups->currentItem()==group("@graft")&&tree->topLevelItem(0)->isHidden()&&!row->isHidden()&&
          row->data(0,Qt::UserRole+1).toString()=="#Longer","附件沿用了宿主的微观筛选或混入皮肤行");
  auto *widget=tree->itemWidget(row,0);auto *native=widget?widget->findChild<QDoubleSpinBox *>("valueSpin"):nullptr;
  require(native&&native->isEnabled(),"关闭微观细节后原生参数不可编辑");
  native->setValue(.6);require(local.morphs[0]==.6f&&values.morphs[0]==0,"原生形变未写回附件或误写了宿主");
  groups->setCurrentItem(group("/Actor"));require(!row->isHidden(),"插件原始分组不可用");
  groups->setCurrentItem(group("/皮肤微观细节"));panel.bind(&attachment,&local,{},true);
  require(groups->currentItem()==group("/皮肤微观细节"),"同一附件刷新时丢失用户选择的分组");
  panel.bind(nullptr,nullptr);
}
#include "environment_texture_panel.inl"
int main(int argc,char **argv) {
  std::cout<<std::unitbuf;
  QApplication app(argc,argv);
  QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  try {
    QTemporaryDir settings;require(settings.isValid(),"测试设置目录创建失败");
    QCoreApplication::setOrganizationName("DazFastViewerTests");QCoreApplication::setApplicationName("ParameterControls");
    QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    if(argc>1&&std::string(argv[1])=="--night-only"){night_sky_panel(app);return 0;}
    liquid_controls(app);if(argc>1&&std::string(argv[1])=="--liquid-only")return 0;
    if(argc>1&&std::string(argv[1])=="--environment-only"){environment_texture_panel(app);return 0;}
    if(argc>1&&std::string(argv[1])=="--extension-only"){extension_panel(app);return 0;}
    if(argc>1&&std::string(argv[1])=="--curve-only"){growth_curve_panel(app);return 0;}
    if(argc>1&&std::string(argv[1])=="--special-only"){special_panel(app);return 0;}
    if(argc>1&&std::string(argv[1])=="--extremity-only"){extremity_panel(app);return 0;}
    double value=.5;dfv::editor::ParameterControl c;c.id="test";c.label="数值";c.minimum=0;c.maximum=1;c.read=[&]{return value;};c.write=[&](double v){value=v;};
    dfv::editor::ParameterPanel panel;panel.resize(380,480);panel.bind_controls({c});panel.show();app.processEvents();QTest::qWait(180);
    auto *spin=panel.findChild<QDoubleSpinBox *>("valueSpin");auto *slider=panel.findChild<QSlider *>("valueSlider");require(spin&&slider,"参数行未创建");
    require(slider->width()>=32,"无限数值范围的文本框挤占了滑轨");
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"12345.");panel.evaluated({});QTest::qWait(200);panel.evaluated({});QTest::keyClicks(spin,"678");QTest::keyClick(spin,Qt::Key_Return);require(std::abs(value-12345.678)<1e-6,"右侧输入被范围限制或被后台刷新覆盖");
    spin->selectAll();QTest::keyClicks(spin,"-8.25");QTest::keyClick(spin,Qt::Key_Tab);require(value==-8.25,"失焦未提交负数文本");
    bool interacting=false;int released=0;panel.interaction_changed=[&](bool active){interacting=active;if(!active) ++released;};
    const auto center=slider->rect().center();QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,center);require(interacting,"拖动没有进入交互状态");
    const QPoint beyond(slider->width()*3,center.y());QMouseEvent move(QEvent::MouseMove,beyond,slider->mapToGlobal(beyond),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(slider,&move);
    QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,beyond);require(value>1,"拖动越过标尺后被截断");
    require(!interacting&&released==1,"释放没有结束交互状态");
    QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,center);QEvent lost(QEvent::UngrabMouse);QApplication::sendEvent(slider,&lost);require(!interacting,"捕获丢失未结束交互状态");
    QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,center);QFocusEvent unfocus(QEvent::FocusOut);QApplication::sendEvent(slider,&unfocus);require(!interacting,"失焦未结束交互状态");
    float stored=0;c.float_backed=true;c.read=[&]{return double(stored);};c.write=[&](double v){stored=float(v);};
    panel.bind_controls({c});app.processEvents();spin=panel.findChild<QDoubleSpinBox *>("valueSpin");
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"100.01");QTest::keyClick(spin,Qt::Key_Return);panel.evaluated({});
    require(spin->text()=="100.01"&&stored==100.01f,"Enter 后暴露 float 尾数");
    panel.bind_controls({c});app.processEvents();spin=panel.findChild<QDoubleSpinBox *>("valueSpin");require(spin->text()=="100.01","切换对象后尾数重新出现");
    spin->setFocus();spin->selectAll();QTest::keyClicks(spin,"0.123456");QTest::keyClick(spin,Qt::Key_Tab);panel.evaluated({});require(spin->text()=="0.123456","精细输入被过度舍入");
    QTreeWidget hierarchy;hierarchy.setSelectionMode(QAbstractItemView::ExtendedSelection);hierarchy.resize(300,250);
    auto item=[&](int key) {auto *i=new QTreeWidgetItem(&hierarchy,{QString::number(key)});i->setData(0,Qt::UserRole,key);i->setData(0,Qt::UserRole+1,-1);i->setData(0,Qt::UserRole+2,-1);return i;};
    auto *first=item(0),*second=item(1);hierarchy.show();app.processEvents();
    auto click=[&](QTreeWidgetItem *i,Qt::KeyboardModifiers modifiers) {QTest::mouseClick(hierarchy.viewport(),Qt::LeftButton,modifiers,hierarchy.visualItemRect(i).center());};
    click(first,Qt::NoModifier);click(second,Qt::ControlModifier);require(dfv::editor::tree_selection(&hierarchy).size()==2,"树 Ctrl 左键未增选");
    require(dfv::editor::tree_deletion_selection(&hierarchy).targets==std::vector<size_t>{0,1},"多选删除没有收集所有对象");
    click(second,Qt::ControlModifier);require(dfv::editor::tree_selection(&hierarchy).size()==1&&dfv::editor::active_selection(&hierarchy)==first,"取消当前项后主选项失效");
    dfv::editor::choose_item(&hierarchy,second,true);require(dfv::editor::tree_selection(&hierarchy).size()==2,"视口增选没有同步树");
    dfv::editor::choose_item(&hierarchy,nullptr,true);require(dfv::editor::tree_selection(&hierarchy).size()==2,"Ctrl 空白误清除多选");
    dfv::editor::choose_item(&hierarchy,first);require(dfv::editor::tree_selection(&hierarchy).size()==1,"普通单击没有替换选择");
    auto *group=item(-4);auto *child=item(-7);hierarchy.takeTopLevelItem(hierarchy.indexOfTopLevelItem(child));group->addChild(child);
    dfv::editor::choose_item(&hierarchy,group);dfv::editor::choose_item(&hierarchy,first,true);
    const auto keys=dfv::editor::tree_selection(&hierarchy);require(keys.size()==2&&keys[0][0]==-7&&keys[1][0]==0,"组和实例混选丢失聚焦目标");
    group->setData(0,Qt::UserRole+3,"outer");child->setData(0,Qt::UserRole+3,"instance");child->setSelected(true);
    const auto deletion=dfv::editor::tree_deletion_selection(&hierarchy);require(deletion.targets==std::vector<size_t>{0}&&deletion.nodes==std::vector<std::string>{"instance","outer"},"父组和实例混选删除身份错误");
    auto bone=[&](int joint) {auto *i=new QTreeWidgetItem(first,{QString::number(joint)});i->setData(0,Qt::UserRole,0);i->setData(0,Qt::UserRole+1,joint);i->setData(0,Qt::UserRole+2,-1);return i;};
    auto *left=bone(1),*right=bone(2);first->setExpanded(true);app.processEvents();
    click(left,Qt::NoModifier);click(right,Qt::ControlModifier);
    const std::vector<dfv::editor::Selection> fingers={{0,1,-1},{0,2,-1}};
    require(dfv::editor::tree_selection(&hierarchy)==fingers,"同一角色的不同骨骼被合并成整体选择");
    dfv::editor::choose_item(&hierarchy,second,true);dfv::editor::choose_item(&hierarchy,second,true);
    require(dfv::editor::tree_selection(&hierarchy)==fingers,"跨角色切换丢失同一角色的骨骼多选");
    dfv::editor::choose_item(&hierarchy,left,true);
    require(dfv::editor::tree_selection(&hierarchy)==std::vector<dfv::editor::Selection>{{0,2,-1}}&&dfv::editor::active_selection(&hierarchy)==right,"取消左手指尖没有保留右手指尖和活动项");
    auto *a=bone(dfv::runtime::left_areola),*b=bone(dfv::runtime::right_areola);
    dfv::editor::choose_item(&hierarchy,a);dfv::editor::choose_item(&hierarchy,b,true);
    require(dfv::editor::tree_selection(&hierarchy)==std::vector<dfv::editor::Selection>{{0,dfv::runtime::right_areola,-1},{0,dfv::runtime::left_areola,-1}}
            &&dfv::editor::tree_deletion_selection(&hierarchy).empty(),"左右选区混合或允许误删整个角色");
    std::cout<<"Numeric / hierarchy controls: PASS\n";
    dfv::ir::OptionNode options;options.id="environment";
    dfv::ir::Option mode;mode.id=mode.label="Environment Mode";mode.type="enum";mode.value={2};mode.maximum=3;mode.supported=true;mode.choices={"Dome and Scene","Dome Only","Sun-Sky Only","Scene Only"};
    auto day=mode;day.id=day.label="SS Day";day.type="float";day.value={double(QDate(2024,2,29).toJulianDay())};day.choices.clear();
    auto time=day;time.id=time.label="SS Time";time.value={13*3600+24*60+56};options.parameters={mode,day,time};
    panel.bind_options(&options,[&](size_t p,size_t k,double value){dfv::ir::set_option(options,p,k,value);});app.processEvents();QTest::qWait(50);
    auto *choice=panel.findChild<QComboBox *>("valueChoice");auto *date=panel.findChild<QDateEdit *>("valueDate");auto *clock=panel.findChild<QTimeEdit *>("valueTime");
    require(choice&&date&&clock,"太阳天空没有建立日期 / 时间控件");
    require(qobject_cast<QStandardItemModel *>(choice->model())->item(2)->isEnabled()&&!choice->itemText(2).contains(QStringLiteral("待支持")),"Sun-Sky Only 仍被禁用");
    require(date->date()==QDate(2024,2,29)&&clock->time()==QTime(13,24)&&clock->displayFormat()=="HH:mm"&&options.parameters[2].value[0]==13*3600+24*60+56,"日期/时分显示错误或打开面板改写了旧秒值");
    date->setDate(QDate(2026,9,23));clock->setTime(QTime(23,30));QTest::keyClick(clock,Qt::Key_Up);require(options.parameters[2].value[0]==0&&clock->time()==QTime(0,0),"半小时步进未从 23:30 循环到 00:00");
    QTest::keyClick(clock,Qt::Key_Down);require(clock->time()==QTime(23,30)&&options.parameters[2].value[0]==84600,"00:00 反向循环未回到 23:30");
    clock->setCurrentSection(QDateTimeEdit::HourSection);clock->setTime(QTime(13,0));QTest::keyClick(clock,Qt::Key_Up);require(clock->time()==QTime(13,30),"选择小时段后步长不再是半小时");
    QStyleOptionSpinBox time_style;time_style.initFrom(clock);time_style.rect=clock->rect();time_style.buttonSymbols=clock->buttonSymbols();const auto up=clock->style()->subControlRect(QStyle::CC_SpinBox,&time_style,QStyle::SC_SpinBoxUp,clock);
    QTest::mouseClick(clock,Qt::LeftButton,Qt::NoModifier,up.center());require(clock->time()==QTime(14,0),"原生时间箭头没有按半小时调参");
    require(options.parameters[1].value[0]==QDate(2026,9,23).toJulianDay(),"时间循环误改日期");
    std::cout<<"Solar date / half-hour arrows / midnight wrap: PASS\n";
    {
      QScrollArea outer;outer.resize(520,400);outer.setWidgetResizable(true);auto *body=new QWidget;auto *layout=new QVBoxLayout(body);auto *header=new QLabel("shared scroll");layout->addWidget(header);auto *parameters=new dfv::editor::ParameterPanel;parameters->shared_scroll(&outer);layout->addWidget(parameters);outer.setWidget(body);
      std::vector<dfv::editor::ParameterControl> many(2000);for(size_t i=0;i<many.size();++i){many[i].id=std::to_string(i);many[i].label="Parameter "+many[i].id;many[i].group="/Group";many[i].read=[]{return 0.;};many[i].write=[](double){};}
      parameters->bind_controls(many);outer.show();app.processEvents();QTest::qWait(180);
      auto *rows=parameters->findChild<QTreeWidget *>("parameterRows");require(rows->verticalScrollBarPolicy()==Qt::ScrollBarAlwaysOff&&outer.verticalScrollBar()->maximum()>10000,"属性组没有使用公共滚动条");
      require(parameters->findChildren<QDoubleSpinBox *>("valueSpin").size()<20,"公共滚动区一次创建了全部 Morph 控件");
      outer.verticalScrollBar()->setValue(50000);app.processEvents();QTest::qWait(180);auto spins=parameters->findChildren<QDoubleSpinBox *>("valueSpin");require(!spins.empty()&&spins.size()<20&&spins[0]->property("parameterId").toString().toInt()>500,"公共滚动后 Morph 控件未按可见范围挂载");
      parameters->query("Parameter 1999");app.processEvents();QTest::qWait(180);require(outer.verticalScrollBar()->maximum()<500,"过滤后公共页面保留了空白固定高度");
    }
    {
      // 模拟重建前已挂载控件在 FocusOut / 延迟销毁期间收到点击、滚轮或失焦提交，不能触发越界访问。
      int writes=0;
      std::vector<dfv::editor::ParameterControl> rows(4);
      for(size_t i=0;i<rows.size();++i){rows[i].id="stale_"+std::to_string(i);rows[i].label="Stale "+std::to_string(i);rows[i].read=[]{return 1.;};rows[i].write=[&](double){++writes;};}
      panel.bind_controls(rows);app.processEvents();QTest::qWait(60);
      auto spins=panel.findChildren<QDoubleSpinBox *>("valueSpin");require(spins.size()>=4,"待测参数行未完整挂载");
      QPointer<QDoubleSpinBox> last_spin=spins.back();
      last_spin->setFocus();last_spin->selectAll();QTest::keyClicks(last_spin,"42");
      panel.bind(nullptr,nullptr);
      if(last_spin){
        const QPoint p=last_spin->rect().center();
        QMouseEvent click(QEvent::MouseButtonPress,p,last_spin->mapToGlobal(p),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(last_spin,&click);
        QWheelEvent wheel(p,last_spin->mapToGlobal(p),QPoint{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(last_spin,&wheel);
      }
      app.processEvents();
      require(writes==0,"解绑期间旧参数控件误写入已清空的控件列表");
    }
    parameter_favorites(app);
    parameter_settings(app);
    skin_controls(app);
    parameter_wheel(app);
    matte_fog_panel(app);
    night_sky_panel(app);
    headlamp_panel(app);
    environment_texture_panel(app);
    extension_panel(app);
    geograft_panel(app);
    garment_panel(app);
    special_panel(app);
    std::cout<<"Numeric text / focus commit / unbounded slider / sun-sky date-time / DUF favorites: PASS\n";return 0;
  }catch(const std::exception &e){std::cerr<<e.what()<<std::endl;return 1;}
}
