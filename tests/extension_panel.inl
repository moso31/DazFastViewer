#include "editor/extension_panel.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QTimer>
#include "editor/ground_panel.h"
#include <QPainter>
#include <QStyleOptionSpinBox>
#include <QSpinBox>
#include <QCheckBox>
static void extension_panel(QApplication &app){
  dfv::editor::ExtensionPanel panel;panel.resize(380,540);dfv::runtime::ObjectExtension value;value.kind=dfv::runtime::ExtensionKind::growth;panel.bind(value,true);panel.show();
  bool shape_changed=false;panel.changed=[&](auto v,bool shape,double){value=v;shape_changed=shape;panel.bind(value);};app.processEvents();
  auto capture=[&](const char *suffix,QWidget *widget){const auto prefix=qEnvironmentVariable("DFV_EXTENSION_CAPTURE");if(!prefix.isEmpty())require(widget->grab().save(prefix+suffix),"无法保存面板截图");};capture("-initial.png",&panel);
  auto *growth_disabled=panel.findChild<QCheckBox *>("GrowthDisabled");
  auto *age=panel.findChild<QDoubleSpinBox *>("GrowthAge");auto *step=panel.findChild<QDoubleSpinBox *>("GrowthAgeStep");
  require(growth_disabled&&!growth_disabled->isChecked()&&growth_disabled->isVisible()&&growth_disabled->mapTo(&panel,QPoint{}).y()<age->mapTo(&panel,QPoint{}).y(),"禁用生长复选框缺失、默认状态错误或未位于年龄上方");
  QWheelEvent unselected(age->rect().center(),age->mapToGlobal(age->rect().center()),QPoint{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(age,&unselected);require(age->value()==3,"未点击选中的年龄被滚轮修改");
  require(age->minimum()==0&&age->maximum()>=50&&age->singleStep()==1,"年龄范围仍限制到 20 或默认步进错误");
  auto arrows=[](QDoubleSpinBox *s){QStyleOptionSpinBox option;option.initFrom(s);option.rect={0,0,200,30};option.state=QStyle::State_Enabled|QStyle::State_Active;option.frame=true;option.buttonSymbols=s->buttonSymbols();option.stepEnabled=QAbstractSpinBox::StepUpEnabled|QAbstractSpinBox::StepDownEnabled;QImage image(200,30,QImage::Format_ARGB32);image.fill(Qt::transparent);QPainter painter(&image);s->style()->drawComplexControl(QStyle::CC_SpinBox,&option,&painter,s);painter.end();return image.copy(170,0,30,30);};
  dfv::editor::GroundPanel ground;ground.bind(true,0,0,false);const auto reference=arrows(ground.findChild<QDoubleSpinBox *>("GroundAlignmentOffset"));require(arrows(age)==reference,"年龄未选中时的箭头不同于地面对齐");
  for(const char *name:{"GrowthAge","GrowthAgeStep","GrowthStrength","GrowthFatness","GrowthWaistWidth","GrowthFullness","GrowthShoulderWidth","GrowthSensitivity"})require(!panel.findChild<QWidget *>(QString(name)+"Row")->findChild<QToolButton *>("rangeButton")&&!panel.findChild<QWidget *>(QString(name)+"Row")->findChild<QToolButton *>("precisionButton"),"生长参数仍显示限／精");
  step->stepUp();require(step->value()==1.25,"步长控件的按钮增量不是 0.25");
  QTest::mouseClick(step,Qt::LeftButton);QWheelEvent step_wheel(step->rect().center(),step->mapToGlobal(step->rect().center()),QPoint{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(step,&step_wheel);require(step->value()==1,"步长控件的滚轮增量不是 0.25");
  step->setValue(.25);age->stepUp();require(age->value()==3.25,"年龄上下按钮不遵循步长");
  QTest::mouseClick(age,Qt::LeftButton);QWheelEvent wheel(age->rect().center(),age->mapToGlobal(age->rect().center()),QPoint{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(age,&wheel);require(age->value()==3.5,"年龄滚轮不遵循步长");
  require(arrows(age)==reference,"年龄选中后改变了原生箭头样式");
  step->setValue(2);age->stepDown();require(age->value()==1.5,"步长变更未立即生效");age->stepDown();require(age->value()==0,"年龄步进越过下界");
  auto *strength=panel.findChild<QDoubleSpinBox *>("GrowthStrength");auto *sense=panel.findChild<QDoubleSpinBox *>("GrowthSensitivity");app.processEvents();
  const double physique=strength->value(),sensitivity=sense->value();strength->stepUp();sense->stepUp();require(strength->value()==physique+.125&&sense->value()==sensitivity+2.5,"体格或每年增长的固定精度错误");
  strength->setValue(1.5);step->setValue(25);sense->setValue(200000);require(strength->value()==1.5&&step->value()==25&&sense->value()==200000,"生长参数仍被旧范围截断");
  require(age->mapTo(&panel,QPoint{}).y()==step->mapTo(&panel,QPoint{}).y()&&strength->mapTo(&panel,QPoint{}).y()==sense->mapTo(&panel,QPoint{}).y()&&strength->mapTo(&panel,QPoint{}).x()<sense->mapTo(&panel,QPoint{}).x(),"两行布局顺序错误");
  require(!panel.findChild<QPushButton *>("GrowthApply"),"应用当前年龄按钮未移除");
  auto *multiplier=panel.findChild<QDoubleSpinBox *>("GrowthMultiplier");auto *round=panel.findChild<QToolButton *>("GrowthRound");require(multiplier&&multiplier->value()==1&&multiplier->singleStep()==.05&&!round->isChecked(),"倍率初始设置错误");
  require(multiplier->mapTo(&panel,QPoint{}).y()>sense->mapTo(&panel,QPoint{}).y(),"倍率没有另起一行");
  QWheelEvent unused(multiplier->rect().center(),multiplier->mapToGlobal(multiplier->rect().center()),QPoint{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(multiplier,&unused);require(multiplier->value()==1,"倍率未选中就接受滚轮");
  QTest::mouseClick(multiplier,Qt::LeftButton);QWheelEvent selected(multiplier->rect().center(),multiplier->mapToGlobal(multiplier->rect().center()),QPoint{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(multiplier,&selected);require(multiplier->value()==1.05&&arrows(multiplier)==reference,"倍率步进或原生箭头错误");
  int multiply=0,divide=0;panel.multiply_scale=[&](bool divided){divided?++divide:++multiply;};panel.findChild<QPushButton *>("GrowthMultiply")->click();panel.findChild<QPushButton *>("GrowthDivide")->click();require(multiply==1&&divide==1,"乘除按钮未独立派发");
  capture("-selected.png",&panel);
  auto wheel_on=[&](QWidget *w,int delta){QWheelEvent e(w->rect().center(),w->mapToGlobal(w->rect().center()),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(w,&e);};
  auto *fat=panel.findChild<QDoubleSpinBox *>("GrowthFatness");
  auto *waist=panel.findChild<QDoubleSpinBox *>("GrowthWaistWidth"),*full=panel.findChild<QDoubleSpinBox *>("GrowthFullness");
  auto *shoulder=panel.findChild<QDoubleSpinBox *>("GrowthShoulderWidth");
  require(waist&&full&&shoulder,"缺少腰、胸或肩宽偏移控件");
  const auto waist_pos=waist->mapTo(&panel,QPoint{}),chest_pos=full->mapTo(&panel,QPoint{}),shoulder_pos=shoulder->mapTo(&panel,QPoint{});
  require(waist_pos.y()==chest_pos.y()&&chest_pos.y()==shoulder_pos.y()&&waist_pos.x()+waist->width()<chest_pos.x()&&
          chest_pos.x()+full->width()<shoulder_pos.x()&&shoulder_pos.x()+shoulder->width()<=panel.width(),"腰、胸和肩宽偏移未按顺序排入同一行");
  for(auto *control:{waist,full,shoulder}){
    auto *input=control->findChild<QLineEdit *>();
    require(input->contentsRect().width()>=input->fontMetrics().horizontalAdvance("-0.125")+4,"局部偏移数值框显示不下一个负向步进");
  }
  require(fat&&fat->isVisible()&&fat->value()==.5,"缺少独立肥胖参数或初始值错误");
  strength->setValue(.5);fat->setValue(.25);strength->setValue(.75);
  require(fat->value()==.25&&value.fatness==.25&&value.strength==.75,"调整整体体型串改了独立肥胖值");
  fat->setValue(.5);const auto before_strength=value.strength;
  for(auto *control:{fat,waist,full,shoulder}){
    const double neutral=control==fat?.5:0.;
    require(control&&control->value()==neutral&&control->singleStep()==.125&&arrows(control)==reference,"体型参数默认值、步进或箭头布局错误");
    auto *input=control->findChild<QLineEdit *>();input->setFocus(Qt::TabFocusReason);wheel_on(input,120);
    require(control->value()==neutral,"未点击体型参数时滚轮改值");
    QTest::mouseClick(input,Qt::LeftButton);shape_changed=false;wheel_on(input,120);
    require(control->value()==neutral+.125&&shape_changed&&arrows(control)==reference,"选中体型参数后滚轮或箭头错误");
    wheel_on(strength,120);require(value.strength==before_strength,"选中其他参数后滚轮串改整体体型");
    for(const char *text:{"1.375","-0.25"}){
      input->selectAll();QTest::keyClicks(input,text);QTest::keyClick(input,Qt::Key_Return);require(control->value()==QString(text).toDouble(),"体型参数精细输入被截断");
    }
  }
  require(value.fatness==-.25&&value.waist_offset==-.25&&value.fullness_offset==-.25&&value.shoulder_offset==-.25&&value.strength==.75,"体型与腰胸肩偏移绑定错误");
  QTest::mouseClick(full->findChild<QLineEdit *>(),Qt::LeftButton);panel.bind(value);wheel_on(full,120);require(value.fullness_offset==-.125,"同一对象刷新丢失丰满偏移滚轮选择");
  capture("-fullness-selected.png",&panel);
  dfv::editor::parameter_widgets::context(&panel)->bind("another-figure");panel.bind(value,true);wheel_on(full,120);require(value.fullness_offset==-.125,"切换对象后保留旧滚轮选择");
  QTest::mouseClick(full,Qt::LeftButton);panel.hide();panel.show();wheel_on(full,120);require(value.fullness_offset==-.125,"隐藏后保留旧滚轮选择");
  waist->setValue(0);full->setValue(0);shoulder->setValue(0);
  auto *baby_end=panel.findChild<QDoubleSpinBox *>("GrowthBabyEnd");auto *baby_begin=panel.findChild<QDoubleSpinBox *>("GrowthBabyBegin");auto *baby_strength=panel.findChild<QDoubleSpinBox *>("GrowthBabyStrength");auto *blend=panel.findChild<QCheckBox *>("GrowthBabyBlend");
  auto *baby_enabled=panel.findChild<QCheckBox *>("GrowthBabyEnabled");auto *baby_details=panel.findChild<QWidget *>("GrowthBabyDetails");
  auto *curve=panel.findChild<QCheckBox *>("GrowthCurveEnabled");auto *keep_shape=panel.findChild<QCheckBox *>("GrowthKeepShape");auto *edit_curve=panel.findChild<QPushButton *>("GrowthCurveEdit");
  require(curve&&keep_shape&&baby_enabled&&edit_curve&&!keep_shape->isChecked()&&!value.fixed_shape_age,"不变更体型控件或默认值错误");
  const int center_y=curve->mapTo(&panel,curve->rect().center()).y();
  int right=-1;
  for(auto *control:std::array<QWidget *,4>{curve,keep_shape,baby_enabled,edit_curve}){
    const auto left=control->mapTo(&panel,QPoint{});
    require(control->isVisible()&&left.x()>right&&std::abs(control->mapTo(&panel,control->rect().center()).y()-center_y)<=1,"生长开关和编辑按钮没有按顺序排在同一行");
    if(auto *box=qobject_cast<QCheckBox *>(control)){
      QStyleOptionButton option;option.initFrom(box);option.text=box->text();
      const auto room=box->style()->subElementRect(QStyle::SE_CheckBoxContents,&option,box);
      require(room.width()>=box->fontMetrics().horizontalAdvance(box->text()),"生长选项文字被裁切");
    }
    right=left.x()+control->width()-1;
  }
  shape_changed=true;QTest::mouseClick(keep_shape,Qt::LeftButton);
  require(value.fixed_shape_age==value.age&&!shape_changed,"勾选不变更体型未记录年龄或触发了形变");
  const auto held=value;panel.bind({},true);panel.bind(held,true);
  require(keep_shape->isChecked(),"重新绑定角色丢失了不变更体型状态");
  QTest::mouseClick(keep_shape,Qt::LeftButton);require(!value.fixed_shape_age&&!shape_changed,"取消不变更体型触发了形变或未恢复");
  require(baby_enabled&&baby_details&&baby_end&&baby_begin&&baby_strength&&blend&&baby_end->value()==7&&baby_begin->value()==0&&baby_strength->value()==.6&&blend->isChecked(),"婴儿期默认设置错误");
  require(!baby_enabled->isChecked()&&!baby_details->isVisible()&&!baby_end->isVisible()&&!baby_begin->isVisible()&&!baby_strength->isVisible()&&!blend->isVisible(),"默认禁用时未隐藏婴儿期详情");
  shape_changed=false;QTest::mouseClick(baby_enabled,Qt::LeftButton,Qt::NoModifier,QPoint(8,baby_enabled->height()/2));app.processEvents();require(value.baby_enabled&&shape_changed&&baby_details->isVisible()&&baby_end->isVisible()&&baby_begin->isVisible()&&baby_strength->isVisible()&&blend->isVisible(),"启用婴儿期未显示详情或应用形变");capture("-baby-enabled.png",&panel);
  auto baby_wheel=[&](QDoubleSpinBox *spin,int direction){QWheelEvent e(spin->rect().center(),spin->mapToGlobal(spin->rect().center()),{},QPoint(0,direction),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(spin,&e);};
  baby_wheel(baby_strength,120);require(value.baby_strength==.6&&arrows(baby_strength)==reference,"起始强度未选中时改值或改变原生箭头样式");
  QTest::mouseClick(baby_strength,Qt::LeftButton);baby_wheel(baby_strength,120);require(std::abs(value.baby_strength-.7)<1e-9&&shape_changed&&arrows(baby_strength)==reference,"起始强度选中滚轮未更新形体或改变箭头样式");
  auto *strength_input=baby_strength->findChild<QLineEdit *>();strength_input->setFocus();strength_input->selectAll();QTest::keyClicks(strength_input,"0.65");QTest::keyClick(strength_input,Qt::Key_Return);require(value.baby_strength==.65&&shape_changed,"起始强度精细输入未派发形体更新");
  capture("-baby-strength.png",&panel);
  baby_wheel(baby_end,120);require(value.baby_end==7,"未选中婴儿期控件就接受滚轮");
  QTest::mouseClick(baby_end,Qt::LeftButton);baby_wheel(baby_end,120);require(value.baby_end==7.1&&arrows(baby_end)==reference,"婴儿期选中步进或箭头样式错误");
  baby_wheel(baby_begin,120);baby_wheel(baby_strength,120);require(value.baby_begin==0&&value.baby_strength==.65,"滚动其他婴儿期参数行改值");
  auto *baby_input=baby_end->findChild<QLineEdit *>();baby_input->setFocus();baby_input->selectAll();QTest::keyClicks(baby_input,"7");QTest::keyClick(baby_input,Qt::Key_Return);require(value.baby_end==7,"衰减终点无法输入 7 岁");
  shape_changed=false;QTest::mouseClick(baby_enabled,Qt::LeftButton,Qt::NoModifier,QPoint(8,baby_enabled->height()/2));require(!value.baby_enabled&&shape_changed&&!baby_details->isVisible()&&value.baby_strength==.65&&value.baby_end==7,"禁用未隐藏详情或丢失参数");
  QTest::mouseClick(baby_enabled,Qt::LeftButton,Qt::NoModifier,QPoint(8,baby_enabled->height()/2));app.processEvents();baby_wheel(baby_end,120);require(value.baby_enabled&&baby_details->isVisible()&&value.baby_end==7&&value.baby_strength==.65,"重新启用未保留参数或旧滚轮选择");
  // 撤销／重做通过 bind 切换开关，同样须清除已隐藏行的选择。
  QTest::mouseClick(baby_end,Qt::LeftButton);value.baby_enabled=false;panel.bind(value);value.baby_enabled=true;panel.bind(value);app.processEvents();baby_wheel(baby_end,120);require(value.baby_end==7,"绑定开关未清除隐藏行的滚轮选择");
  blend->click();require(!value.baby_blend,"婴儿期混合开关未派发");panel.hide();panel.show();baby_wheel(baby_end,120);require(value.baby_end==7,"隐藏面板未清除婴儿期滚轮选择");
  {QScrollArea outer;outer.resize(410,160);outer.setWidgetResizable(true);auto *inner=new dfv::editor::ExtensionPanel;outer.setWidget(inner);inner->bind(value,true);outer.show();app.processEvents();
    auto *chest=inner->findChild<QDoubleSpinBox *>("GrowthFullness");wheel_on(chest,-120);require(outer.verticalScrollBar()->value()>0&&chest->value()==0&&inner->findChildren<QScrollArea *>().empty(),"丰满偏移滚轮未交给最外层页面");outer.verticalScrollBar()->setValue(0);
    auto *width=inner->findChild<QDoubleSpinBox *>("GrowthShoulderWidth");wheel_on(width,-120);require(outer.verticalScrollBar()->value()>0&&width->value()==0,"肩宽偏移滚轮未交给最外层页面");outer.verticalScrollBar()->setValue(0);
    auto *end=inner->findChild<QDoubleSpinBox *>("GrowthBabyEnd");baby_wheel(end,-120);require(outer.verticalScrollBar()->value()>0&&end->value()==7&&inner->findChildren<QScrollArea *>().empty(),"婴儿期滚轮未交给最外层页面");
    outer.verticalScrollBar()->setValue(outer.verticalScrollBar()->maximum());require(outer.verticalScrollBar()->value()>0,"婴儿期参数内容不能由外层滚动访问");}
  round->click();require(value.scale_round,"round 未启用");QTest::mouseMove(round,round->rect().center());QCursor::setPos(round->mapToGlobal(round->rect().center()));QEnterEvent enter_round(round->rect().center(),round->rect().center(),round->mapToGlobal(round->rect().center()));QApplication::sendEvent(round,&enter_round);QTest::qWait(350);auto *popup=panel.findChild<QWidget *>("GrowthRoundPopup");require(popup&&popup->isVisible(),"round 悬停未显示弹窗");auto *digits=popup->findChild<QSpinBox *>("GrowthRoundExponent");require(digits->value()==1&&digits->minimum()<=-4&&digits->maximum()==std::numeric_limits<int>::max(),"round 位数范围错误");capture("-round.png",popup);digits->setValue(-4);require(value.scale_round_exponent==1,"round 草稿提前生效");popup->findChild<QPushButton *>("GrowthRoundOK")->click();require(value.scale_round_exponent==-4,"round OK 未保存");round->click();require(!value.scale_round,"round 未关闭");
  dfv::runtime::WeightResult result;result.height_cm=175;result.kg=70;for(int i=0;i<13;++i){dfv::runtime::PartWeight part;part.kg=.5;part.triangles=1;result.parts.push_back(part);}panel.result(result);
  auto *summary=panel.findChild<QLabel *>("WeightSummary");auto *parts=panel.findChild<QLabel *>("WeightParts");auto *details=panel.findChild<QToolButton *>("WeightDetails");
  require(!details->isChecked()&&!parts->isVisible(),"部位详情未默认收回");details->click();require(parts->isVisible()&&parts->text().contains(QStringLiteral("<b>手臂：</b>"))&&parts->text().contains(QStringLiteral("<b>脚：</b>"))&&!parts->text().contains(QStringLiteral("左"))&&!parts->text().contains(QStringLiteral("右")),"部位粗体或单侧文字错误");
  panel.measurement_scale("2");require(summary->text().contains("350 cm")&&summary->text().contains("560 kg")&&parts->text().contains("4 kg"),"全局倍率未同步部位与汇总");
  auto *inspect=panel.findChild<QToolButton *>("WeightInspectFaces");require(inspect&&inspect->isVisible()&&!inspect->isEnabled(),"未有面片数据时允许打开旧预览");
  result.inspection=std::make_shared<dfv::runtime::WeightInspection>();panel.result(result);int previews=0;panel.inspect_requested=[&](const auto &r,const auto &scale){require(r.inspection==result.inspection&&scale=="2","预览没有使用当前测量或显示倍率");++previews;};
  QTest::mouseClick(inspect,Qt::LeftButton);require(previews==1,"面片预览按钮未派发");panel.pending();panel.measurement_scale("2");QTest::mouseClick(inspect,Qt::LeftButton);require(!inspect->isEnabled()&&previews==1,"重新测量期间打开了旧角色面片");panel.result(result);
  require(!summary->text().contains(QStringLiteral("体积"))&&!panel.findChild<QLabel *>("WeightStatus")->isVisible(),"旧说明未移除");
  std::string scale="1";QTimer::singleShot(0,[&]{auto *dialog=qobject_cast<QDialog *>(app.activeModalWidget());if(!dialog)return;dialog->findChild<QLineEdit *>("MeasurementScale")->setText("1e2000");dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();});
  require(dfv::editor::edit_measurement_scale(&panel,scale)&&scale=="1e2000","测量倍率对话框未接收大数");panel.measurement_scale(scale);require(summary->text().contains("1.75e1997 km"),"大数倍率未显示");
  panel.bind({},true);panel.bind(value);
  require(details->isChecked()&&parts->isVisible(),"切换对象后部位重量详情没有保持展开");
  require(summary->text()==QStringLiteral("等待测量…")&&parts->text().isEmpty()&&!inspect->isEnabled(),"新注册对象继承了上一对象的测量显示");
  dfv::runtime::Target male;male.auto_fit_base="/Genesis 8/Male";
  const auto before_male=value;panel.bind(value,true,&male);app.processEvents();
  require(!baby_enabled->isEnabled()&&!baby_enabled->isChecked()&&!baby_details->isVisible()&&baby_enabled->toolTip().contains("G8M"),"缺少移植资产时未禁用并说明原因");
  QTest::mouseClick(baby_enabled,Qt::LeftButton);require(value==before_male,"绑定男性或点击禁用 Baby 改写了扩展");
  require(panel.findChild<QCheckBox *>("GrowthCurveEnabled")->isEnabled()&&strength->isEnabled()&&fat->isEnabled()&&waist->isEnabled()&&full->isEnabled()&&shoulder->isEnabled(),"男性体型参数或曲线被禁用");
  require(fat->value()==-.25&&arrows(strength)==reference&&arrows(fat)==reference&&arrows(waist)==reference&&arrows(full)==reference,"男性面板改变了肥胖数值或箭头样式");capture("-male.png",&panel);
  dfv::runtime::Morph m;m.channel_id="Genesis 8 Baby";m.id=std::string(dfv::runtime::male_baby_prefix)+m.channel_id;m.evaluable=true;male.morphs.push_back(m);
  value.baby_enabled=false;panel.bind(value,true,&male);require(baby_enabled->isEnabled(),"有移植形态的男性未启用衰减控件");
  QTest::mouseClick(baby_enabled,Qt::LeftButton,Qt::NoModifier,QPoint(8,baby_enabled->height()/2));app.processEvents();
  require(value.baby_enabled&&baby_details->isVisible(),"男性 Baby 开关未派发生长编辑");
  const auto initial_strength=value.baby_strength;baby_wheel(baby_strength,120);require(value.baby_strength==initial_strength,"切换男性后未点击就滚轮修改起始强度");
  QTest::mouseClick(baby_strength,Qt::LeftButton);baby_wheel(baby_strength,120);require(value.baby_strength>initial_strength&&arrows(baby_strength)==reference,"男性起始强度未响应选中行滚轮或箭头样式改变");
  panel.bind(value,true);require(baby_enabled->isEnabled()&&baby_enabled->isChecked()==value.baby_enabled,"切回女性未恢复婴儿期控件");
  // 验证总禁用开关：禁用下方全部生长控件、不改外形、清除滚轮选择并放行外层滚动。
  value.growth_disabled=false;value.curve.enabled=true;value.baby_enabled=true;panel.bind(value,true);app.processEvents();
  QTest::mouseClick(age,Qt::LeftButton);
  shape_changed=false;QTest::mouseClick(growth_disabled,Qt::LeftButton,Qt::NoModifier,QPoint(8,growth_disabled->height()/2));app.processEvents();
  require(value.growth_disabled&&!shape_changed&&growth_disabled->isEnabled(),"勾选禁用生长未提交或触发了外形改写");
  for(const char *name:{"GrowthAge","GrowthAgeStep","GrowthStrength","GrowthFatness","GrowthWaistWidth","GrowthFullness","GrowthShoulderWidth","GrowthSensitivity","GrowthScaleDown","GrowthScaleUp","GrowthMultiplier","GrowthRound","GrowthMultiply","GrowthDivide","GrowthCurveEnabled","GrowthKeepShape","GrowthCurveEdit","GrowthBabyEnabled","GrowthBabyStrength","GrowthBabyBegin","GrowthBabyEnd","GrowthBabyBlend"})
    require(!panel.findChild<QWidget *>(name)->isEnabled(),(std::string("禁用生长后控件仍可用：")+name).c_str());
  require(summary->isVisible(),"禁用生长隐藏了体重汇总显示");
  capture("-disabled.png",&panel);
  const double frozen_age=value.age;wheel_on(age,120);require(value.age==frozen_age,"禁用生长后滚轮仍修改了年龄");
  QTest::mouseClick(growth_disabled,Qt::LeftButton,Qt::NoModifier,QPoint(8,growth_disabled->height()/2));app.processEvents();
  require(!value.growth_disabled&&age->isEnabled()&&!sense->isEnabled()&&baby_enabled->isEnabled()&&arrows(age)==reference,"取消禁用未按原状态恢复控件或改变了箭头样式");
  wheel_on(age,120);require(value.age==frozen_age,"取消禁用后残留了旧的年龄滚轮选择");
  // 通过 bind（撤销／重做）禁用并恢复，同样必须清除旧的滚轮选择。
  QTest::mouseClick(age,Qt::LeftButton);value.growth_disabled=true;panel.bind(value);value.growth_disabled=false;panel.bind(value);app.processEvents();
  wheel_on(age,120);require(value.age==frozen_age,"绑定切换禁用生长未清除旧滚轮选择");
  {QScrollArea outer;outer.resize(410,160);outer.setWidgetResizable(true);auto *inner=new dfv::editor::ExtensionPanel;outer.setWidget(inner);value.growth_disabled=true;inner->bind(value,true);outer.show();app.processEvents();
    auto *inner_age=inner->findChild<QDoubleSpinBox *>("GrowthAge");wheel_on(inner_age,-120);require(outer.verticalScrollBar()->value()>0&&inner_age->value()==value.age,"禁用生长后的年龄控件吞掉了外层滚动");}
}
