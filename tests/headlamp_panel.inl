#include "render_ir/default_options.h"
static void headlamp_panel(QApplication &app) {
  using namespace dfv;
  auto n=ir::default_options(true);
  QScrollArea outer;outer.resize(640,560);outer.setWidgetResizable(true);
  auto *body=new QWidget;auto *layout=new QVBoxLayout(body);auto *panel=new editor::ParameterPanel;
  panel->shared_scroll(&outer);layout->addWidget(panel);outer.setWidget(body);
  panel->bind_options(&n,[&](size_t i,size_t k,double value){ir::set_option(n,i,k,value);});
  outer.show();app.processEvents();QTest::qWait(180);
  auto *rows=panel->findChild<QTreeWidget *>("parameterRows");
  auto row=[&](int i,const char *id){
    auto *item=rows->topLevelItem(i);
    require(item&&item->data(0,Qt::UserRole+1).toString()==QString::fromStdString(n.id+"/"+id+"0"),"相机头灯未排在环境模式下方");
    auto *widget=rows->itemWidget(item,0);require(widget,"相机头灯参数未挂载");return widget;
  };
  auto wheel=[&](QWidget *w,int delta){
    const auto p=w->rect().center();QWheelEvent e(p,w->mapToGlobal(p),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
    QApplication::sendEvent(w,&e);app.processEvents();
  };
  auto *mode=row(0,"Environment Mode")->findChild<QComboBox *>("valueChoice");
  auto *lamp=row(1,"Auto Headlamp")->findChild<QComboBox *>("valueChoice");
  auto *spin=row(2,"DFV Headlamp Intensity")->findChild<QDoubleSpinBox *>("valueSpin");
  require(mode&&lamp&&spin&&lamp->currentIndex()==1&&spin->value()==1,"头灯控件或默认值不正确");
  mode->setCurrentIndex(1);require(!lamp->isEnabled()&&!spin->isEnabled(),"仅穹顶仍可编辑头灯");
  mode->setCurrentIndex(3);require(lamp->isEnabled()&&spin->isEnabled(),"仅场景未恢复头灯");
  wheel(lamp,-120);require(lamp->currentIndex()==1&&outer.verticalScrollBar()->value()>0,"未选中头灯时滚轮未翻页");
  outer.verticalScrollBar()->setValue(0);app.processEvents();
  QTest::mouseClick(row(1,"Auto Headlamp")->findChild<QLabel *>("valueLabel"),Qt::LeftButton);
  wheel(lamp,120);require(ir::number(n,"Auto Headlamp",9)==0&&!spin->isEnabled(),"选中头灯后未能关闭或强度没有禁用");
  wheel(lamp,-120);require(spin->isEnabled(),"自动头灯未恢复强度控件");
  auto arrows=[&]{
    QStyleOptionSpinBox o;o.initFrom(spin);o.rect=spin->rect();o.frame=spin->hasFrame();o.buttonSymbols=spin->buttonSymbols();
    return std::pair{spin->style()->subControlRect(QStyle::CC_SpinBox,&o,QStyle::SC_SpinBoxUp,spin),
                     spin->style()->subControlRect(QStyle::CC_SpinBox,&o,QStyle::SC_SpinBoxDown,spin)};
  };
  const auto normal=arrows();
  QTest::mouseClick(row(2,"DFV Headlamp Intensity")->findChild<QLabel *>("valueLabel"),Qt::LeftButton);
  wheel(spin,120);require(std::abs(ir::number(n,"DFV Headlamp Intensity",0)-1.1)<1e-6&&normal==arrows()&&spin->styleSheet().isEmpty(),"头灯强度滚轮或原生箭头布局错误");
  QTest::mouseClick(spin,Qt::LeftButton);spin->selectAll();QTest::keyClicks(spin,"25");QTest::keyClick(spin,Qt::Key_Return);
  require(ir::number(n,"DFV Headlamp Intensity",0)==25,"头灯强度输入被建议范围截断");
  auto *settings=dynamic_cast<editor::parameter_widgets::SettingsButtons *>(row(2,"DFV Headlamp Intensity")->findChild<QWidget *>("parameterSettings"));
  require(settings,"头灯缺少共享范围精度控件");settings->commit({true,0,30,.25});
  require(spin->maximum()==30&&spin->singleStep()==.25,"头灯自定义范围或步长未生效");
  settings->commit({false,0,30,.25});spin->setValue(40);
  require(ir::number(n,"DFV Headlamp Intensity",0)==40,"取消范围后仍限制头灯强度");
  panel->hide();wheel(spin,120);require(spin->value()==40,"隐藏后仍可滚轮改值");
}
