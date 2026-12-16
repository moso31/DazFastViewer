#include "crowd/panel.h"
#include "editor/ground_panel.h"
#include "editor/parameter_widgets.h"
#include <QPainter>
#include <QScrollBar>
#include <QStyleOptionSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <iostream>

using namespace dfv;
static void check(bool v,const char *reason){if(!v)throw std::runtime_error(reason);}
static void wheel(QWidget *w,int delta=-120){
  QPointF p=w->rect().center();
  QWheelEvent e(p,w->mapToGlobal(p.toPoint()),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
  QApplication::sendEvent(w,&e);QApplication::processEvents();
}
static QImage arrows(QDoubleSpinBox *spin){
  QStyleOptionSpinBox o;o.initFrom(spin);o.rect={0,0,200,30};o.state=QStyle::State_Enabled|QStyle::State_Active;
  o.frame=true;o.buttonSymbols=spin->buttonSymbols();o.stepEnabled=QAbstractSpinBox::StepUpEnabled|QAbstractSpinBox::StepDownEnabled;
  QImage image(200,30,QImage::Format_ARGB32);image.fill(Qt::transparent);QPainter painter(&image);
  spin->style()->drawComplexControl(QStyle::CC_SpinBox,&o,&painter,spin);painter.end();return image.copy(170,0,30,30);
}
int main(int argc,char **argv)try{
  QApplication app(argc,argv);
  QScrollArea outer;outer.setWidgetResizable(true);auto *body=new QWidget;auto *layout=new QVBoxLayout(body);
  auto *panel=new crowd::Panel;layout->addWidget(panel);outer.setWidget(body);outer.resize(450,380);
  crowd::Config c;
  auto *context=editor::parameter_widgets::context(panel);context->bind("a");
  panel->changed=[&](auto value){c=value;panel->bind(&c,false);};
  panel->bind(&c,false);outer.show();app.processEvents();
  auto *x=panel->findChild<QDoubleSpinBox *>("CrowdWidth"),*y=panel->findChild<QDoubleSpinBox *>("CrowdDepth");
  auto *edit=x->findChild<QLineEdit *>();auto *bar=outer.verticalScrollBar();
  editor::GroundPanel ground;ground.bind(true,0,0,false);
  auto reference=arrows(ground.findChild<QDoubleSpinBox *>("GroundAlignmentOffset"));
  check(arrows(x)==reference&&panel->findChildren<QScrollArea *>().isEmpty(),"native arrows and single scroll");
  const auto width=c.width;
  wheel(edit);check(bar->value()>0&&c.width==width,"wheel without selection");
  bar->setValue(0);QTest::mouseClick(edit,Qt::LeftButton);wheel(edit,120);
  check(c.width>width&&arrows(x)==reference,"selected stepping and arrows");
  const double depth=c.depth;wheel(y);check(c.depth==depth,"wheel over other row");
  const auto previous=c.width;panel->bind(&c,false);wheel(edit,120);check(c.width>previous,"retained selection");
  context->bind("b");double value=c.width;wheel(edit,120);check(c.width==value,"switch object");
  QTest::mouseClick(edit,Qt::LeftButton);panel->hide();panel->show();app.processEvents();
  wheel(edit,120);check(value==c.width,"hidden selection");
  edit->selectAll();QTest::keyClicks(edit,"1234.125");QTest::keyClick(edit,Qt::Key_Return);
  check(c.width==1234.125,"fine input");
  context->local["b"]["crowd/Width"]={true,1,2000,.25,3};context->bind("b");
  check(x->maximum()==2000&&x->singleStep()==.25,"range and step");
  context->local["b"]["crowd/Width"].limited=false;context->bind("b");
  x->setValue(2500);check(c.width==2500,"disabled range");
  auto *scale=panel->findChild<QDoubleSpinBox *>("CrowdPersonScale");
  auto *specific=panel->findChild<QDoubleSpinBox *>("CrowdMemberScale");
  auto *number=panel->findChild<QDoubleSpinBox *>("CrowdMember");
  check(scale&&specific&&number,"scale controls");
  outer.ensureWidgetVisible(scale);app.processEvents();
  const auto quantity=crowd::count(c);
  auto *scale_input=scale->findChild<QLineEdit *>();
  QTest::mouseClick(scale_input,Qt::LeftButton);scale_input->selectAll();
  QTest::keyClicks(scale_input,"0.1");QTest::keyClick(scale_input,Qt::Key_Return);
  check(c.person_scale==.1&&specific->value()==.1&&arrows(scale)==reference,"small default scale");
  panel->select_person(3);check(number->value()==4,"viewport person selection");
  wheel(specific,120);check(c.scale_overrides.empty(),"unselected individual scale wheel");
  auto *person_input=specific->findChild<QLineEdit *>();
  QTest::mouseClick(person_input,Qt::LeftButton);person_input->selectAll();
  QTest::keyClicks(person_input,"10000");QTest::keyClick(person_input,Qt::Key_Return);
  check(c.scale(3)==10000&&c.scale(0)==.1&&quantity==crowd::count(c),"individual scale and density");
  wheel(person_input,-120);check(c.scale(3)<10000&&c.scale(3)>9999,"selected scale wheel");
  scale->setValue(10);panel->select_person(0);check(specific->value()==10,"scale following");
  panel->select_person(3);check(specific->value()>9999,"individual scale lost");
  panel->findChild<QPushButton *>("CrowdInheritScale")->click();
  check(c.scale_overrides.empty()&&c.scale(3)==10,"scale reset");
  auto *clusters=panel->findChild<QPushButton *>("CrowdMaskClusters");
  outer.ensureWidgetVisible(clusters);app.processEvents();
  for(const char *id:{"CrowdMaskCircle","CrowdMaskRounded","CrowdMaskNoise","CrowdMaskClusters"}){
    auto *preset=panel->findChild<QPushButton *>(id);
    check(preset&&!preset->icon().isNull(),"preset thumbnail");
    QTest::mouseClick(preset,Qt::LeftButton);
    check(preset->isChecked()&&c.mask&&c.mask->weight>0&&c.mask->weight<c.mask->pixels.size()*255,"preset not applied");
  }
  const auto first=c.mask;
  QTest::mouseClick(clusters,Qt::LeftButton);
  check(c.mask->variation==1&&c.mask->pixels!=first->pixels,"cluster reroll");
  QTemporaryDir temp;auto file=temp.filePath("mask.png");QImage mask(2,2,QImage::Format_ARGB32);
  mask.fill(Qt::black);mask.setPixelColor(0,0,Qt::white);mask.setPixelColor(1,1,Qt::transparent);
  check(mask.save(file),"mask fixture");panel->load_mask(file);
  check(QTest::qWaitFor([&]{return c.mask&&c.mask->preset==crowd::MaskPreset::image;},5000),"async mask timed out");
  check(!clusters->isChecked()&&c.mask&&c.mask->weight==255&&c.mask->pixels.front()==255,"mask input");
  const auto saved_mask=c.mask;
  auto *mode=panel->findChild<QComboBox *>("CrowdDistribution");
  auto *frequency=panel->findChild<QDoubleSpinBox *>("CrowdFrequency");
  auto *fade=panel->findChild<QDoubleSpinBox *>("CrowdEdgeFade");
  auto *projection=panel->findChild<QCheckBox *>("CrowdProjectGround");
  auto *height=panel->findChild<QDoubleSpinBox *>("CrowdHeight");
  auto *limit=panel->findChild<QDoubleSpinBox *>("CrowdLimit");
  check(mode&&frequency&&fade&&projection&&height&&limit,"crowd distribution widgets");
  outer.ensureWidgetVisible(mode);app.processEvents();
  const auto scroll=bar->value();wheel(mode);
  check(!c.procedural&&bar->value()!=scroll,"mode consumed unselected wheel");
  auto *mode_label=qobject_cast<QLabel *>(mode->property("numericLabel").value<QObject *>());
  QTest::mouseClick(mode_label,Qt::LeftButton);wheel(mode);app.processEvents();
  check(c.procedural&&frequency->isVisible()&&!clusters->isVisible()&&c.mask==saved_mask,"mode selection");
  const auto original_frequency=c.frequency;wheel(frequency,120);
  check(c.frequency==original_frequency,"noise field without click");
  auto *frequency_input=frequency->findChild<QLineEdit *>();
  QTest::mouseClick(frequency_input,Qt::LeftButton);wheel(frequency_input,120);
  check(c.frequency>original_frequency&&arrows(frequency)==reference,"noise field selected");
  context->local["b"]["crowd/Frequency"]={true,1,8,.5,2};context->bind("b");
  frequency->setValue(9);check(c.frequency==8,"noise range");
  context->local["b"]["crowd/Frequency"].limited=false;context->bind("b");
  frequency->setValue(31.25);check(c.frequency==31.25,"noise precision");
  outer.ensureWidgetVisible(fade);app.processEvents();
  const auto original_fade=c.edge_fade;wheel(fade,120);
  check(fade->isVisible()&&original_fade>0&&c.edge_fade==original_fade,"unselected edge fade");
  auto *fade_input=fade->findChild<QLineEdit *>();
  QTest::mouseClick(fade_input,Qt::LeftButton);wheel(fade_input,120);
  check(c.edge_fade>original_fade&&arrows(fade)==reference,"selected edge fade");
  fade->setValue(0);check(c.edge_fade==0,"disable fade");fade->setValue(.24);
  mode->setCurrentIndex(0);app.processEvents();
  check(c.mask==saved_mask&&!frequency->isVisible()&&!fade->isVisible()&&clusters->isVisible()&&
        crowd::from_json(crowd::json(c)).edge_fade==.24,"UV or fade lost after switch");
  panel->findChild<QPushButton *>("CrowdMaskClear")->click();check(!c.mask,"clear mask");
  panel->load_mask(file);context->bind("c");panel->bind(&c,false);QTest::qWait(50);
  check(!c.mask,"stale load modified another object");
  projection->click();
  check(c.project_ground&&!height->isEnabled()&&panel->findChild<QLabel *>("CrowdDensityLabel")->text().contains("平方米"),"ground mode");
  x->setValue(50000);y->setValue(20000);
  auto *input=limit->findChild<QLineEdit *>();
  outer.ensureWidgetVisible(input);QTest::mouseClick(input,Qt::LeftButton);input->selectAll();
  QTest::keyClicks(input,"1000000000");QTest::keyClick(input,Qt::Key_Return);
  check(c.limit==crowd::max_people&&crowd::count(c)==1000000000&&number->maximum()==1000000000,"billion input");
  check(!panel->findChild<QPushButton *>("CrowdStart")->isEnabled(),"oversized solver enabled");
  panel->select_person(999999999);specific->setValue(2);
  check(c.scale(999999999)==2&&crowd::from_json(crowd::json(c)).frequency==31.25,"last member and noise persistence");
  projection->click();check(height->isEnabled(),"volume mode");
  app.processEvents();
  bar->setValue(bar->maximum());app.processEvents();
  auto *last=panel->findChild<QLabel *>("CrowdStatus");
  check(outer.viewport()->rect().contains(last->mapTo(outer.viewport(),last->rect().center())),"last row unreachable");
  std::cout<<"crowd panel ok\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}
