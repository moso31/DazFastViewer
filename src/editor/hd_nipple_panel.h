#pragma once
#include "editor/ragdoll_panel.h"
#include "runtime/hd_nipple_physics.h"
#include <QMenu>

namespace dfv::editor {
class HdNipplePanel final:public QWidget {
  QToolButton *picker_;
  QDoubleSpinBox *frames_,*frequency_,*damping_;
  QCheckBox *play_;
  QPushButton *one_,*run_,*pause_,*reset_,*adopt_;
  QLabel *status_;
  runtime::HdNippleSettings value_;
  void publish(){if(changed)changed(value_);}
public:
  std::function<void(const runtime::HdNippleSettings &)> changed;
  std::function<void(RagdollAction)> action;
  std::function<void(int)> picked;
  explicit HdNipplePanel(QWidget *parent=nullptr):QWidget(parent){
    setObjectName("HdNipplePanel");setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
    auto *outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);
    auto *header=new QToolButton;header->setObjectName("HdNippleCollapse");header->setText(QStringLiteral("HD nipples 物理计算"));
    header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);header->setCheckable(true);header->setArrowType(Qt::RightArrow);outer->addWidget(header);
    auto *body=new QWidget;outer->addWidget(body);body->hide();
    connect(header,&QToolButton::toggled,this,[body,header](bool open){body->setVisible(open);header->setArrowType(open?Qt::DownArrow:Qt::RightArrow);});
    auto *box=new QVBoxLayout(body);box->setContentsMargins(4,0,4,4);
    picker_=new QToolButton;picker_->setMenu(new QMenu(picker_));picker_->setPopupMode(QToolButton::InstantPopup);box->addWidget(picker_);
    auto row=[box]{auto *r=new QHBoxLayout;r->setSpacing(4);box->addLayout(r);return r;};
    auto field=[this](QHBoxLayout *r,const char *id,const QString &title,double lo,double hi,double step,int places){
      auto *spin=parameter_widgets::number(id,false);spin->set_input_decimals(places);spin->setDecimals(places);spin->setRange(lo,hi);spin->setSingleStep(step);
      auto *label=new QLabel(title);label->setBuddy(spin);r->addWidget(label);
      spin->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);spin->setMinimumWidth(spin->fontMetrics().horizontalAdvance("0.00")+20);
      r->addWidget(parameter_widgets::decorate_number(this,spin,std::string("hd_nipples/")+id,label,{false,0,1,step,places?places:-1}),1);
      return spin;
    };
    auto *frame_row=row();frames_=field(frame_row,"HdNippleFrames",QStringLiteral("每次运行帧数"),1,std::numeric_limits<int>::max(),1,0);
    play_=parameter_widgets::checkbox(QStringLiteral("播放每帧动画"),"HdNipplePlay");frame_row->addWidget(play_);
    auto *material=row();frequency_=field(material,"HdNippleFrequency",QStringLiteral("回弹频率 (Hz)"),.000001,std::numeric_limits<float>::max(),.5,6);
    damping_=field(material,"HdNippleDamping",QStringLiteral("阻尼比"),0,std::numeric_limits<float>::max(),.05,6);
    frequency_->setToolTip(QStringLiteral("降低频率会增加重力下垂。低于 2 Hz 时，组织也更容易拉伸、向侧面摊开，胸壁根部仍有支撑。"));
    damping_->setToolTip(QStringLiteral("控制晃动的衰减。调高可减少来回摆动，调低会让回弹更明显。"));
    connect(frames_,&QDoubleSpinBox::valueChanged,this,[this](double x){value_.frames=int(x);publish();});
    connect(frequency_,&QDoubleSpinBox::valueChanged,this,[this](double x){value_.frequency_hz=x;publish();});
    connect(damping_,&QDoubleSpinBox::valueChanged,this,[this](double x){value_.damping_ratio=x;publish();});
    connect(play_,&QCheckBox::toggled,this,[this](bool x){value_.play_frames=x;publish();});
    auto *commands=row();auto button=[this,commands](const char *id,const QString &title,RagdollAction command){
      auto *b=new QPushButton(title);b->setObjectName(id);b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
      b->setMinimumWidth(b->fontMetrics().horizontalAdvance(title)+12);commands->addWidget(b,title.size()>2?2:1);
      connect(b,&QPushButton::clicked,this,[this,command]{if(action)action(command);});return b;
    };
    one_=button("HdNippleStep",QStringLiteral("单帧"),RagdollAction::one);
    run_=button("HdNippleRun",QStringLiteral("仅运行附件"),RagdollAction::batch);
    run_->setToolTip(QStringLiteral("G8 胸壁跟随当前姿势。从胸壁到乳房，重力形变随胸肌蒙皮权重平滑增加。降低回弹频率可增加下垂。"));
    pause_=button("HdNipplePause",QStringLiteral("暂停"),RagdollAction::pause);
    reset_=button("HdNippleReset",QStringLiteral("重置"),RagdollAction::reset);
    adopt_=button("HdNippleAdopt",QStringLiteral("采用当前姿势"),RagdollAction::adopt);
    status_=new QLabel;status_->setObjectName("HdNippleStatus");status_->setWordWrap(true);box->addWidget(status_);
    parameter_widgets::context(this)->wheel_selection();hide();
  }
  void bind(const std::vector<std::pair<int,QString>> &choices,int target,const runtime::HdNippleSettings &settings){
    setVisible(target>=0);if(target<0)return;
    picker_->setVisible(choices.size()>1);picker_->menu()->clear();
    if(choices.size()>1)for(const auto &[id,label]:choices){
      if(id==target)picker_->setText(label);auto *entry=picker_->menu()->addAction(label);
      connect(entry,&QAction::triggered,this,[this,id]{if(picked)picked(id);});
    }
    value_=settings;QSignalBlocker a(frames_),b(frequency_),c(damping_),d(play_);
    frames_->setValue(settings.frames);frequency_->setValue(settings.frequency_hz);damping_->setValue(settings.damping_ratio);play_->setChecked(settings.play_frames);
  }
  void status(uint64_t frame,bool busy,bool available,bool paused,const QString &error){
    one_->setEnabled(available&&!paused&&!busy);run_->setEnabled(one_->isEnabled());
    pause_->setEnabled(busy);reset_->setEnabled(busy||frame!=0);adopt_->setEnabled(available&&frame!=0&&!busy);
    frames_->setEnabled(!busy);play_->setEnabled(!busy);frequency_->setEnabled(!busy);damping_->setEnabled(!busy);
    const auto state=!error.isEmpty()?error:!available?QStringLiteral("附件已停用"):paused?QStringLiteral("项目物理已暂停"):busy?QStringLiteral("解算中"):QStringLiteral("就绪");
    status_->setText(QStringLiteral("第 %1 帧 · %2").arg(frame).arg(state));
  }
};
}
