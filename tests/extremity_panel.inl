#include "extremity_fixture.h"
static void extremity_panel(QApplication &app){
  using namespace dfv;using namespace editor;
  auto d=extremity_fixture();auto s=initial_snapshot(d);auto &target=d.catalog.targets[0];
  QScrollArea outer;outer.resize(650,480);outer.setWidgetResizable(true);auto *page=new QWidget;auto *layout=new QVBoxLayout(page);auto *panel=new ParameterPanel;layout->addWidget(panel);panel->shared_scroll(&outer);outer.setWidget(page);
  panel->changed=[&](size_t m,double v){runtime::set_parameter(target,s.values[0],m,float(v));};panel->bind(&target,&s.values[0]);outer.show();
  auto settle=[&]{app.processEvents();QTest::qWait(180);};settle();
  auto *groups=panel->findChild<QTreeWidget *>("parameterGroups"),*rows=panel->findChild<QTreeWidget *>("parameterRows");QTreeWidgetItem *hand=nullptr,*foot=nullptr;
  for(QTreeWidgetItemIterator it(groups);*it;++it){if((*it)->text(0)==QStringLiteral("手部形状"))hand=*it;if((*it)->text(0)==QStringLiteral("脚部形状"))foot=*it;}
  require(hand&&foot&&hand->parent()==foot->parent()&&hand->parent()->text(0)==QStringLiteral("特殊处理"),"手脚形状分组层级错误");groups->setCurrentItem(hand);settle();
  auto *bar=outer.verticalScrollBar();bar->setValue(0);settle();
  auto row=[&]{auto *w=rows->itemWidget(rows->topLevelItem(0),0);require(w,"手掌行未挂载");return w;};
  auto spin=[&]{auto *w=row()->findChild<QDoubleSpinBox *>("valueSpin");require(w,"手掌数值框缺失");return w;};
  auto wheel=[&](QWidget *w,int delta){const QPointF p(w->rect().center());QWheelEvent e(p,w->mapToGlobal(p.toPoint()),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(w,&e);settle();};
  require(rows->verticalScrollBar()->maximum()==0&&bar->maximum()>0,"手形嵌套滚动或内容被截断");wheel(spin()->findChild<QLineEdit *>(),-120);require(s.values[0].morphs[0]==0&&bar->value()>0,"未选中手形抢占滚轮");bar->setValue(0);settle();
  auto arrow=[&](QStyle::SubControl control){QStyleOptionSpinBox o;o.initFrom(spin());o.rect=spin()->rect();o.buttonSymbols=spin()->buttonSymbols();return spin()->style()->subControlRect(QStyle::CC_SpinBox,&o,control,spin());};const auto up=arrow(QStyle::SC_SpinBoxUp),down=arrow(QStyle::SC_SpinBoxDown);const auto style=spin()->styleSheet();
  QTest::mouseClick(row()->findChild<QLabel *>("valueLabel"),Qt::LeftButton);wheel(spin(),120);require(std::abs(s.values[0].morphs[0]-.1f)<1e-6f,"选中手形无法滚轮调节");require(arrow(QStyle::SC_SpinBoxUp)==up&&arrow(QStyle::SC_SpinBoxDown)==down&&spin()->styleSheet()==style,"手形选中改变原生箭头");
  spin()->selectAll();QTest::keyClicks(spin(),"1.625");QTest::keyClick(spin(),Qt::Key_Return);require(s.values[0].morphs[0]==1.625f,"手形超范围或精细输入被截断");
  panel->refresh(0);require(spin()->value()==1.625,"刷新丢失超范围值");
  auto *range=row()->findChild<QToolButton *>("rangeButton");require(range&&!range->isChecked(),"手形默认开启范围限制");QTest::mouseClick(range,Qt::LeftButton);settle();require(spin()->minimum()==-1&&spin()->maximum()==1,"手形自定义范围开关失效");QTest::mouseClick(range,Qt::LeftButton);spin()->setValue(1.625);require(s.values[0].morphs[0]==1.625f,"关闭范围后仍截断手形数值");
  groups->setCurrentItem(foot);settle();bar->setValue(bar->maximum());settle();require(rows->itemWidget(rows->topLevelItem(26),0),"脚形末行无法通过外层滚动访问");
  groups->setCurrentItem(hand);bar->setValue(0);settle();const auto before=s.values[0].morphs[0];wheel(spin(),-120);require(s.values[0].morphs[0]==before,"切换分组保留滚轮权限");
  auto *search=panel->findChild<QLineEdit *>("parameterSearch");if(!search)for(auto *edit:panel->findChildren<QLineEdit *>())if(edit->isClearButtonEnabled()){search=edit;break;}require(search&&search->isClearButtonEnabled(),"形状搜索没有原生清空按钮");search->setText(QStringLiteral("不存在的形状"));settle();search->clear();settle();require(!rows->topLevelItem(0)->isHidden(),"清空搜索没有恢复参数");
  outer.grab().save("extremity-panel.png");std::cout<<"Extremity groups / native arrows / click-wheel / outer scroll / precision / filter: PASS\n";
}
