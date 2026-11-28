#include "extremity_fixture.h"
static void extremity_panel(QApplication &app){
  using namespace dfv;using namespace editor;
  auto d=extremity_fixture();auto s=initial_snapshot(d);auto &target=d.catalog.targets[0];
  QScrollArea outer;outer.resize(650,480);outer.setWidgetResizable(true);auto *page=new QWidget;auto *layout=new QVBoxLayout(page);auto *panel=new ParameterPanel;layout->addWidget(panel);panel->shared_scroll(&outer);outer.setWidget(page);
  panel->changed=[&](size_t m,double v){runtime::set_parameter(target,s.values[0],m,float(v));};panel->bind(&target,&s.values[0]);outer.show();
  auto settle=[&]{app.processEvents();QTest::qWait(180);};settle();
  auto *groups=panel->findChild<QTreeWidget *>("parameterGroups"),*rows=panel->findChild<QTreeWidget *>("parameterRows");QTreeWidgetItem *hand=nullptr,*foot=nullptr,*outline=nullptr,*left_second=nullptr,*medial=nullptr;
  for(QTreeWidgetItemIterator it(groups);*it;++it){
    const auto label=(*it)->text(0);
    if(label==QStringLiteral("手部形状"))hand=*it;
    if(label==QStringLiteral("脚部形状"))foot=*it;
    if(label==QStringLiteral("脚趾轮廓"))outline=*it;
    if(label==QStringLiteral("足内侧轮廓"))medial=*it;
    if(label==QStringLiteral("第二趾")&&(*it)->parent()->text(0)==QStringLiteral("左脚"))left_second=*it;
  }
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
  auto item_for=[&](const QString &id){
    for(int i=0;i<rows->topLevelItemCount();++i){
      auto *item=rows->topLevelItem(i);
      if(item->data(0,Qt::UserRole+1).toString().endsWith("/"+id))return item;
    }
    throw std::runtime_error("手足参数行缺失");
  };
  require(outline&&left_second&&medial,"缺少整体轮廓、左脚第二趾或足内侧分组");
  groups->setCurrentItem(outline);settle();bar->setValue(bar->maximum());settle();
  auto *tip=item_for("toe_tip_taper");auto *tip_row=rows->itemWidget(tip,0);
  require(!item_for("toe_root_width")->isHidden()&&tip_row,"趾根粗细或末行趾尖收尖无法通过外层滚动访问");
  QTest::mouseClick(tip_row->findChild<QLabel *>("valueLabel"),Qt::LeftButton);
  wheel(tip_row->findChild<QDoubleSpinBox *>("valueSpin"),120);
  require(std::abs(s.values[0].morphs[rows->indexOfTopLevelItem(tip)]-.1f)<1e-6f,"趾尖收尖未写入对应 Morph");
  panel->query(QStringLiteral("趾根收细"));settle();
  for(const QString id:{QStringLiteral("toe_root_position"),QStringLiteral("toe_root_span")}){
    auto *item=item_for(id);auto *widget=rows->itemWidget(item,0);
    require(widget,"收细位置或范围没有出现在脚部参数面板");
    auto *percent=widget->findChild<QDoubleSpinBox *>("valueSpin");const int i=rows->indexOfTopLevelItem(item);
    require(percent->value()==target.morphs[i].initial&&percent->singleStep()==1,"趾形覆盖区百分比初值或精度错误");
    QTest::mouseClick(widget->findChild<QLabel *>("valueLabel"),Qt::LeftButton);wheel(percent,120);
    require(s.values[0].morphs[i]==target.morphs[i].initial+1,"百分比调节未写入所选覆盖区参数");
  }
  panel->query({});settle();
  groups->setCurrentItem(left_second);panel->query(QStringLiteral("位置偏移"));settle();bar->setValue(bar->maximum());settle();
  auto *position=item_for("left_toe_2_root_position");auto *position_row=rows->itemWidget(position,0);
  require(position_row&&!position->isHidden()&&item_for("right_toe_2_root_position")->isHidden(),"单趾位置无法分组筛选");
  auto *offset=position_row->findChild<QDoubleSpinBox *>("valueSpin");
  QTest::mouseClick(position_row->findChild<QLabel *>("valueLabel"),Qt::LeftButton);wheel(offset,-120);
  require(s.values[0].morphs[rows->indexOfTopLevelItem(position)]==-1,"单趾位置无法输入负向偏移");
  panel->query({});groups->setCurrentItem(medial);panel->query(QStringLiteral("左脚内侧足腰"));settle();bar->setValue(bar->maximum());settle();
  auto *waist=item_for("left_medial_waist_fullness");auto *waist_row=rows->itemWidget(waist,0);
  require(waist_row&&!waist->isHidden()&&item_for("medial_waist_fullness")->isHidden(),"无法单独筛选左脚内侧足腰");
  auto *fullness=waist_row->findChild<QDoubleSpinBox *>("valueSpin");fullness->setValue(.65);
  require(std::abs(s.values[0].morphs[rows->indexOfTopLevelItem(waist)]-.65f)<1e-6f,"左脚内侧饱满度未写入");
  panel->query(QStringLiteral("左脚内侧前掌饱满位置"));settle();bar->setValue(bar->maximum());settle();
  auto *ball_pos=item_for("left_medial_ball_position");auto *ball_row=rows->itemWidget(ball_pos,0);
  require(ball_row&&item_for("right_medial_ball_position")->isHidden(),"前掌位置无法按侧筛选");
  auto *shift=ball_row->findChild<QDoubleSpinBox *>("valueSpin");const auto shift_index=rows->indexOfTopLevelItem(ball_pos);
  require(shift->value()==0&&shift->singleStep()==1,"前掌位置的初值或百分比步长错误");
  wheel(shift,-120);require(s.values[0].morphs[shift_index]==0,"未选中前掌位置就改写参数");
  QTest::mouseClick(ball_row->findChild<QLabel *>("valueLabel"),Qt::LeftButton);wheel(shift,120);
  require(s.values[0].morphs[shift_index]==1,"选中后滚轮没有后移前掌饱满位置");
  shift->selectAll();QTest::keyClicks(shift,"36.25");QTest::keyClick(shift,Qt::Key_Return);
  require(s.values[0].morphs[shift_index]==36.25f,"前掌位置的手动输入被建议范围截断");
  panel->query(QStringLiteral("内侧前掌饱满范围"));settle();bar->setValue(bar->maximum());settle();
  auto *span=item_for("medial_ball_span"),*left_span=item_for("left_medial_ball_span");
  panel->select_parameter(size_t(rows->indexOfTopLevelItem(span)));settle();
  auto *span_row=rows->itemWidget(span,0);require(span_row&&!span->isHidden(),"整体前掌范围未显示");
  auto *coverage=span_row->findChild<QDoubleSpinBox *>("valueSpin");
  require(coverage->value()==58&&coverage->singleStep()==1,"整体前掌范围的默认值或百分比步长错误");
  panel->select_parameter(size_t(rows->indexOfTopLevelItem(left_span)));settle();
  auto *local_row=rows->itemWidget(left_span,0);require(local_row&&!left_span->isHidden(),"单侧前掌范围未显示");
  auto *local_span=local_row->findChild<QDoubleSpinBox *>("valueSpin");
  require(local_span->value()==0,"单侧范围没有从整体值起步");
  local_span->selectAll();QTest::keyClicks(local_span,"-22.5");QTest::keyClick(local_span,Qt::Key_Return);
  require(s.values[0].morphs[rows->indexOfTopLevelItem(left_span)]==-22.5f&&s.values[0].morphs[shift_index]==36.25f,"输入单侧范围改动了位置或丢失精度");
  panel->query({});settle();
  groups->setCurrentItem(hand);bar->setValue(0);settle();const auto before=s.values[0].morphs[0];wheel(spin(),-120);require(s.values[0].morphs[0]==before,"切换分组保留滚轮权限");
  auto *search=panel->findChild<QLineEdit *>("parameterSearch");if(!search)for(auto *edit:panel->findChildren<QLineEdit *>())if(edit->isClearButtonEnabled()){search=edit;break;}require(search&&search->isClearButtonEnabled(),"形状搜索没有原生清空按钮");search->setText(QStringLiteral("不存在的形状"));settle();search->clear();settle();require(!rows->topLevelItem(0)->isHidden(),"清空搜索没有恢复参数");
  search->setText(QStringLiteral("左手食指长度"));settle();
  auto *left=item_for("left_index_length");auto *left_row=rows->itemWidget(left,0);
  require(left_row&&!left->isHidden()&&item_for("right_index_length")->isHidden(),"单侧指长无法独立筛选");
  auto *length=left_row->findChild<QDoubleSpinBox *>("valueSpin");
  length->selectAll();QTest::keyClicks(length,"-1.375");QTest::keyClick(length,Qt::Key_Return);
  require(s.values[0].morphs[rows->indexOfTopLevelItem(left)]==-1.375f&&s.values[0].morphs[rows->indexOfTopLevelItem(item_for("right_index_length"))]==0,"单侧指长输入被截断或串到对侧");
  search->clear();settle();
  outer.grab().save("extremity-panel.png");std::cout<<"Extremity groups / native arrows / click-wheel / outer scroll / precision / filter: PASS\n";
}
