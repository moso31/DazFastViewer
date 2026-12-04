#include "liquid/panel.h"
#include "liquid/document.h"
#include "editor/document.h"
#include "editor/ground_panel.h"
#include <QPainter>
#include <QStyleOptionSpinBox>
static void liquid_controls(QApplication &app){
  using namespace dfv;QScrollArea outer;outer.setWidgetResizable(true);auto *panel=new liquid::Panel;outer.setWidget(panel);outer.resize(500,390);
  liquid::System config;config.id="liquid-ui";
  editor::Document document;
  auto &scene=document.loaded.scene;
  scene.meshes.emplace_back().triangles.emplace_back();
  for(int i=0;i<50;++i) {
    auto &instance=scene.instances.emplace_back();
    instance.id=std::to_string(i);
    if(i==2||i==3) {
      instance.prototype=0;instance.instance_node="lamp";
      instance.instance_group=i==2?"lamp":"lamp-copy";
      instance.instance_label=i==2?"technical-name":"台灯副本";
    }else{
      auto &target=document.catalog.targets.emplace_back();
      target.instance=i;target.id=instance.id;
      target.label=i==0?"主角":i==1||i==49?"外套 & 围巾":"Object "+instance.id;
    }
  }
  auto &lamp=document.loaded.nodes.emplace_back();lamp.id="lamp";lamp.label="台灯";
  editor::Snapshot snapshot;
  auto objects=liquid::collision_candidates(document,snapshot);
  require(objects.size()==50&&objects[0].second=="主角"&&objects[2].second=="台灯"&&objects[3].second=="台灯副本","碰撞候选没有使用角色、实例或散布条目的场景名称");
  int edits=0;
  liquid::PhysicalFields *material_fields=nullptr;
  auto refresh=[&]{panel->bind(&config,objects);if(material_fields)material_fields->bind(config);};
  panel->changed=[&](const auto &s){++edits;config=s;refresh();};refresh();outer.show();app.processEvents();
  auto *spin=panel->findChild<QDoubleSpinBox *>("Frames");auto *bar=outer.verticalScrollBar();
  auto wheel=[&](QWidget *w,int delta){QPointF p=w->rect().center();QWheelEvent event(p,w->mapToGlobal(p.toPoint()),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);app.sendEvent(w,&event);app.processEvents();};
  auto arrows=[](QDoubleSpinBox *box){QStyleOptionSpinBox option;option.initFrom(box);option.rect={0,0,200,30};option.state=QStyle::State_Enabled|QStyle::State_Active;option.frame=true;option.buttonSymbols=box->buttonSymbols();option.stepEnabled=QAbstractSpinBox::StepUpEnabled|QAbstractSpinBox::StepDownEnabled;
    QImage image(200,30,QImage::Format_ARGB32);image.fill(Qt::transparent);QPainter painter(&image);box->style()->drawComplexControl(QStyle::CC_SpinBox,&option,&painter,box);painter.end();return image.copy(170,0,30,30);};
  editor::GroundPanel ground;auto *reference=ground.findChild<QDoubleSpinBox *>("GroundAlignmentOffset");require(spin&&reference&&arrows(spin)==arrows(reference),"液体数值框原生箭头不一致");
  spin->setFocus();wheel(spin,-120);require(config.frames==20&&bar->value()>0,"液体未点选时没有向外滚动");
  bar->setValue(0);QTest::mouseClick(spin,Qt::LeftButton);wheel(spin,120);require(config.frames==21&&arrows(spin)==arrows(reference),"点选后液体调值或箭头错误");
  auto *quality=panel->findChild<QComboBox *>("LiquidQuality");
  require(quality&&quality->currentIndex()==0,"新液体未使用标准精度");
  auto *surface_box=panel->findChild<QCheckBox *>("LiquidSmoothSurface");
  require(surface_box&&surface_box->isChecked(),"液体缺少柔和连接默认外观");
  outer.ensureWidgetVisible(surface_box);QTest::mouseClick(surface_box,Qt::LeftButton,Qt::NoModifier,QPoint(8,surface_box->height()/2));
  require(!config.smooth_surface&&!config.fast_preview&&config.spacing==.005,"液面外观没有独立写入");
  wheel(quality,-120);require(!config.fast_preview,"未点选模拟精度时滚轮开启了预演");
  auto *quality_label=qobject_cast<QLabel *>(quality->property("numericLabel").value<QObject *>());
  outer.ensureWidgetVisible(quality_label);QTest::mouseClick(quality_label,Qt::LeftButton);wheel(quality,-120);
  require(config.fast_preview&&config.spacing==.005&&config.particle_spacing()==.01,"点选快速预演未生效或覆盖了原粒距");
  quality->setCurrentIndex(0);require(!config.fast_preview&&config.spacing==.005,"切回标准没有恢复原粒距");
  auto *viscosity=panel->findChild<QDoubleSpinBox *>("Viscosity");viscosity->setValue(.078);require(config.viscosity==.078,"液体对象物性没有写入");
  QWidget material;auto *form=new QFormLayout(&material);
  liquid::PhysicalFields physical(&material,form,[&](const auto &update){++edits;update(config);refresh();});
  material_fields=&physical;refresh();
  auto *mat=material.findChild<QDoubleSpinBox *>("Viscosity");require(mat&&mat->value()==.078,"液面槽没有读取对象物性");mat->setValue(.12);require(viscosity->value()==.12,"材质物性未同步对象控件");
  auto *presets=panel->findChild<QComboBox *>("LiquidMaterialPreset");
  auto *material_presets=material.findChild<QComboBox *>("LiquidMaterialPreset");
  require(presets&&material_presets&&presets->count()>=10&&presets->count()==std::size(liquid::material_presets),"缺少常见液体预设");
  require(presets->currentIndex()==-1&&presets->placeholderText()==QStringLiteral("自定义"),"手调物性没有显示自定义");
  config.seed=419;config.turbulence=.8;config.turbulence_scale=.042;refresh();
  for(int i=0;i<presets->count();++i){
    auto expected=config;const auto &p=liquid::material_presets[i];p.apply(expected);
    int before=edits;(i%2?presets:material_presets)->setCurrentIndex(i);
    require(edits==before+1&&config==expected,"预设未一次性应用四项物性或改变了场景输入");
    require(presets->currentIndex()==i&&material_presets->currentIndex()==i&&viscosity->value()==p.viscosity&&mat->value()==p.viscosity,"两处物性预设未同步");
  }
  const int honey=presets->findText(QStringLiteral("蜂蜜"));
  require(honey>0,"缺少蜂蜜预设");presets->setCurrentIndex(honey);
  require(config.viscosity==8&&config.adhesion==5,"蜂蜜预设缺少高黏度或附着强度");
  panel->findChild<QDoubleSpinBox *>("Turbulence")->setValue(.7);require(presets->currentIndex()==honey,"场景湍流影响预设识别");
  wheel(presets,120);require(presets->currentIndex()==honey,"未点选液体预设时滚轮改变了物性");
  auto *preset_label=qobject_cast<QLabel *>(presets->property("numericLabel").value<QObject *>());
  outer.ensureWidgetVisible(preset_label);QTest::mouseClick(preset_label,Qt::LeftButton);wheel(presets,120);
  require(presets->currentIndex()==honey-1,"点选预设后滚轮不能切换液体");
  mat->setValue(.000012345);require(config.viscosity==.000012345&&presets->currentIndex()==-1&&material_presets->currentIndex()==-1,"细小黏度或自定义状态丢失");

  auto *size=panel->findChild<QDoubleSpinBox *>("SizeX");auto *offset=panel->findChild<QDoubleSpinBox *>("OffsetY");
  auto enter=[&](QDoubleSpinBox *box,const char *v){outer.ensureWidgetVisible(box);box->setFocus();box->selectAll();QTest::keyClicks(box,v);QTest::keyClick(box,Qt::Key_Return);};
  require(size->cleanText()=="10","单精度米换算为 10 厘米时出现尾数");
  enter(size,"10.01234");enter(offset,"-1.23456");
  auto reopened=liquid::from_json(liquid::json(config));panel->bind(&reopened,objects);
  require(size->cleanText()=="10.01234"&&offset->cleanText()=="-1.23456","厘米小数在重绑时丢失或出现尾数");
  enter(size,"10");refresh();require(size->cleanText()=="10"&&liquid::json(config)["sources"][0]["size"][0]==.1,"10 厘米提交后未保存为 0.1 米");
  auto *spacing=panel->findChild<QDoubleSpinBox *>("Spacing");enter(spacing,"9.95");
  require(config.spacing==.00995&&spacing->cleanText()=="9.95","毫米换算或回显产生额外小数");
  auto *precision=size->parentWidget()->findChild<QToolButton *>("precisionButton");
  auto *settings=editor::parameter_widgets::context(panel);settings->bind(config.id);
  outer.ensureWidgetVisible(precision);QTest::mouseClick(precision,Qt::LeftButton);app.processEvents();
  auto *popup=panel->findChild<QWidget *>("ParameterSettingsPopup");require(popup,"液体行未打开精度设置");
  auto *places=popup->findChild<QSpinBox *>("precisionDecimalPlaces");require(places&&places->value()==9,"液体行缺少小数位数设置");
  places->setValue(2);require(size->decimals()==9,"小数位草稿提前生效");
  QTest::mouseClick(popup->findChild<QPushButton *>("ParameterSettingsOK"),Qt::LeftButton);
  require(size->decimals()==2&&settings->local.at(config.id).at("liquid/SizeX").decimal_places==2,"小数位设置未提交");
  enter(size,"10.127");require(size->cleanText()=="10.13"&&liquid::json(config)["sources"][0]["size"][0]==.1013,"手动输入未按指定小数位舍入并保存");
  settings->bind("other");require(size->decimals()==9,"对象间的小数位设置串用");
  settings->bind(config.id);require(size->decimals()==2,"切回对象未恢复小数位数");
  auto *viscosity_rules=dynamic_cast<editor::parameter_widgets::SettingsButtons *>(viscosity->parentWidget()->findChild<QWidget *>("parameterSettings"));
  require(viscosity_rules,"黏度缺少精度设置");viscosity_rules->commit({true,0,.5,.001,2});
  const int before=edits;presets->setCurrentIndex(honey);
  require(config.viscosity==.5&&config.adhesion==5&&presets->currentIndex()==-1&&edits==before+1,"预设未遵守已有范围或未反映实际物性");
  require(panel->findChildren<QScrollArea *>().empty(),"液体面板含嵌套滚动区");
  QCheckBox *last=nullptr;for(auto *c:panel->findChildren<QCheckBox *>())if(c->property("collider").toString()=="49")last=c;
  require(last&&last->isVisible()&&last->text()==QStringLiteral("外套 && 围巾")&&last->toolTip()=="49","液体碰撞列表未显示实际对象名或内部标识缺失");outer.ensureWidgetVisible(last);app.processEvents();require(bar->value()>0,"末个碰撞对象不可达");
  QTest::mouseClick(last,Qt::LeftButton,Qt::NoModifier,QPoint(8,last->height()/2));require(config.colliders==std::vector<std::string>{"49"},"碰撞对象选择失效");
  document.catalog.targets.back().label="主角的外套";objects=liquid::collision_candidates(document,snapshot);refresh();
  QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
  int matched=0;
  for(auto *cb:panel->findChildren<QCheckBox *>()){
    const auto id=cb->property("collider").toString();
    if(id=="49"){++matched;require(cb->isChecked()&&cb->text()==QStringLiteral("主角的外套"),"对象改名后勾选或名称丢失");}
    if(id=="1"){++matched;require(!cb->isChecked()&&cb->text()==QStringLiteral("外套 && 围巾"),"同名对象共享勾选");}
  }
  require(matched==2,"重绑后碰撞对象条目缺失或重复");
}
