#pragma once
#include "editor/parameter_widgets.h"
#include "runtime/ragdoll.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTreeWidget>

namespace dfv::editor {
inline QString ragdoll_lock_label(runtime::RagdollLock mode) {
  using Lock=runtime::RagdollLock;
  switch(mode){
    case Lock::free:return QStringLiteral("自由");
    case Lock::position:return QStringLiteral("固定位置");
    case Lock::orientation:return QStringLiteral("固定朝向");
    case Lock::world:return QStringLiteral("固定位置和朝向");
    case Lock::local:return QStringLiteral("保持局部角度");
  }
  return {};
}
class RagdollPartsDialog final:public QDialog {
  std::map<std::string,runtime::RagdollLock> locks_;
public:
  const auto &locks() const{return locks_;}
  RagdollPartsDialog(const runtime::Skin &skin,const runtime::RagdollLayout &rig,const runtime::RagdollSettings &settings,QWidget *parent)
    :QDialog(parent),locks_(settings.locks) {
    setObjectName("RagdollPartsDialog");setWindowTitle(QStringLiteral("固定布娃娃部位"));resize(800,600);
    auto *layout=new QVBoxLayout(this);
    auto *search=new QLineEdit;search->setObjectName("RagdollPartFilter");search->setPlaceholderText(QStringLiteral("搜索部位或骨骼名称"));search->setClearButtonEnabled(true);layout->addWidget(search);
    auto *tree=new QTreeWidget;tree->setObjectName("RagdollPartTree");tree->setColumnCount(3);
    tree->setHeaderLabels({QStringLiteral("部位 / 骨骼"),QStringLiteral("参与解算"),QStringLiteral("固定方式")});
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);tree->setUniformRowHeights(true);
    tree->setIndentation(12);layout->addWidget(tree,1);
    std::vector<QTreeWidgetItem *> rows;
    for(size_t i=0;i<skin.joints.size();++i){
      const auto &j=skin.joints[i];auto *item=j.parent<0?new QTreeWidgetItem(tree):new QTreeWidgetItem(rows.at(j.parent));rows.push_back(item);
      const int owner=rig.owner[i];const bool mapped=owner>=0&&rig.unavailable.empty();
      const bool primary=mapped&&rig.parts[owner].joint==int(i),twist=mapped&&rig.parts[owner].twist==int(i);
      QString title=QString::fromStdString(j.label.empty()?j.name:j.label);
      if(primary)title=QString::fromStdString(rig.parts[owner].label)+"  "+title;
      item->setText(0,title);item->setToolTip(0,QString::fromStdString(j.id+" / "+j.name));
      item->setData(0,Qt::UserRole,mapped?int(i):-1);
      item->setData(0,Qt::UserRole+2,primary||twist);
      item->setText(1,primary?QStringLiteral("独立刚体"):twist?QStringLiteral("与%1共同解算").arg(QString::fromStdString(rig.parts[owner].label)):
        mapped?QStringLiteral("随%1运动").arg(QString::fromStdString(rig.parts[owner].label)):QStringLiteral("不独立解算"));
      if(mapped)item->setText(2,ragdoll_lock_label(runtime::ragdoll_node_mode(skin,rig,locks_,int(i))));
      else item->setText(2,QStringLiteral("不可固定"));
      item->setData(0,Qt::UserRole+1,title+" "+item->toolTip(0)+" "+item->text(1));
    }
    auto *header=tree->header();header->setStretchLastSection(false);
    header->setSectionResizeMode(0,QHeaderView::Stretch);
    header->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    header->setSectionResizeMode(2,QHeaderView::ResizeToContents);
    auto expand_bodies=[tree,rows]{
      tree->collapseAll();
      for(auto *row:rows)if(row->data(0,Qt::UserRole+2).toBool())
        for(auto *p=row->parent();p;p=p->parent())p->setExpanded(true);
      if(tree->topLevelItemCount())tree->topLevelItem(0)->setExpanded(true);
    };
    expand_bodies();
    connect(search,&QLineEdit::textChanged,this,[rows,tree,expand_bodies](const QString &query){
      const auto value=query.trimmed();
      for(auto it=rows.rbegin();it!=rows.rend();++it){auto *row=*it;bool show=row->data(0,Qt::UserRole+1).toString().contains(value,Qt::CaseInsensitive);
        for(int i=0;i<row->childCount()&&!show;++i)show=!row->child(i)->isHidden();row->setHidden(!show);}
      if(value.isEmpty())expand_bodies();else tree->expandAll();
    });
    auto *help=new QLabel(QStringLiteral("可多选部位。固定位置会锁住骨骼末端，固定朝向使用场景坐标。保持局部角度时，部位随父骨骼移动。"));help->setWordWrap(true);layout->addWidget(help);
    auto *buttons=new QHBoxLayout;layout->addLayout(buttons);
    for(auto mode:{runtime::RagdollLock::free,runtime::RagdollLock::position,runtime::RagdollLock::orientation,runtime::RagdollLock::world,runtime::RagdollLock::local}){
      auto *button=new QPushButton(ragdoll_lock_label(mode));button->setObjectName(QStringLiteral("RagdollLock%1").arg(int(mode)));button->setEnabled(false);buttons->addWidget(button);
      connect(tree,&QTreeWidget::itemSelectionChanged,this,[tree,button]{auto selected=tree->selectedItems();button->setEnabled(std::any_of(selected.begin(),selected.end(),[](auto *item){return item->data(0,Qt::UserRole).toInt()>=0;}));});
      connect(button,&QPushButton::clicked,this,[this,tree,rows,&rig,&skin,mode]{
        std::set<int> parts;for(auto *item:tree->selectedItems()){int index=item->data(0,Qt::UserRole).toInt();if(index>=0)parts.insert(index);}
        for(int index:parts)runtime::set_ragdoll_node_mode(skin,rig,locks_,index,mode);
        for(auto *item:rows)if(parts.contains(item->data(0,Qt::UserRole).toInt()))item->setText(2,ragdoll_lock_label(mode));
      });
    }
    auto *confirm=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addWidget(confirm);
    connect(confirm,&QDialogButtonBox::accepted,this,&QDialog::accept);connect(confirm,&QDialogButtonBox::rejected,this,&QDialog::reject);
  }
};
enum class RagdollAction {one,batch,pause,reset,adopt};
class RagdollPanel final:public QWidget {
  std::shared_ptr<const runtime::Skin> skin_;
  runtime::RagdollLayout layout_;
  runtime::RagdollSettings value_;
  QToolButton *header_;
  QVBoxLayout *sections_;
  QWidget *controls_;
  bool has_attachment_=false;
  QCheckBox *enabled_,*follow_,*play_;
  QPushButton *viewport_;
  QStackedWidget *mass_row_;
  QLabel *measured_;
  bool mass_ready_=true;
  QDoubleSpinBox *frames_,*mass_,*friction_,*damping_;
  QPushButton *parts_,*one_,*batch_,*pause_,*reset_,*adopt_;
  QLabel *status_;
  void publish(){if(changed)changed(value_);}
public:
  std::function<void(const runtime::RagdollSettings &)> changed;
  std::function<void(RagdollAction)> action;
  std::function<void(bool)> viewport_edit;
  explicit RagdollPanel(QWidget *parent=nullptr):QWidget(parent){
    setObjectName("RagdollPanel");setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
    auto *outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);
    header_=new QToolButton;header_->setObjectName("RagdollCollapse");header_->setText(QStringLiteral("物理"));header_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    header_->setCheckable(true);header_->setArrowType(Qt::RightArrow);outer->addWidget(header_);
    auto *body=new QWidget;body->setVisible(false);outer->addWidget(body);
    sections_=new QVBoxLayout(body);sections_->setContentsMargins(4,0,4,4);
    controls_=new QWidget;sections_->addWidget(controls_);auto *box=new QVBoxLayout(controls_);box->setContentsMargins(0,0,0,0);
    connect(header_,&QToolButton::toggled,this,[this,body](bool on){body->setVisible(on);header_->setArrowType(on?Qt::DownArrow:Qt::RightArrow);});
    enabled_=parameter_widgets::checkbox(QStringLiteral("启用角色布娃娃"),"RagdollEnabled");box->addWidget(enabled_);
    connect(enabled_,&QCheckBox::toggled,this,[this](bool on){value_.enabled=on;publish();});
    auto row=[box]{auto *line=new QHBoxLayout;line->setSpacing(4);box->addLayout(line);return line;};
    auto *pins=row();
    parts_=new QPushButton(QStringLiteral("固定部位…"));parts_->setObjectName("RagdollParts");pins->addWidget(parts_);
    viewport_=new QPushButton(QStringLiteral("在视口编辑固定点"));viewport_->setObjectName("RagdollViewportEdit");
    viewport_->setCheckable(true);viewport_->setToolTip(QStringLiteral("在白模视口中点击骨骼末端切换固定方式，右键可直接选择。点击视口左上角的“返回渲染模式”可退出编辑。"));pins->addWidget(viewport_);
    connect(viewport_,&QPushButton::clicked,this,[this](bool on){if(viewport_edit)viewport_edit(on);});
    connect(parts_,&QPushButton::clicked,this,[this]{
      auto skin=skin_;if(!skin)return;const auto rig=layout_;
      RagdollPartsDialog dialog(*skin,rig,value_,window());
      if(dialog.exec()==QDialog::Accepted&&skin==skin_&&value_.locks!=dialog.locks()){value_.locks=dialog.locks();publish();}
    });
    auto field=[&](QHBoxLayout *line,const char *id,const QString &name,double lo,double hi,double step,int decimals,std::optional<double> suggested_max={}){
      auto *spin=parameter_widgets::number(id);spin->set_input_decimals(decimals);spin->setDecimals(decimals);spin->setRange(lo,hi);spin->setSingleStep(step);
      auto *caption=new QLabel(name);caption->setBuddy(spin);line->addWidget(caption);
      auto *editor=parameter_widgets::decorate_number(controls_,spin,std::string("ragdoll/")+id,caption,{false,lo,suggested_max.value_or(hi),step,decimals?decimals:-1});
      spin->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);spin->setMinimumWidth(spin->fontMetrics().horizontalAdvance("0.00")+20);
      line->addWidget(editor,1);return spin;
    };
    auto *frames=row();frames_=field(frames,"RagdollFrames",QStringLiteral("每次运行帧数"),1,std::numeric_limits<int>::max(),1,0);
    play_=parameter_widgets::checkbox(QStringLiteral("播放每帧动画"),"RagdollPlayFrames");frames->addWidget(play_);
    connect(play_,&QCheckBox::toggled,this,[this](bool on){value_.play_frames=on;publish();});
    auto *weight=row();mass_=field(weight,"RagdollMass",QStringLiteral("全身质量 (kg)"),runtime::minimum_body_mass_kg,std::numeric_limits<double>::max(),1,6,1);
    mass_->setToolTip(QStringLiteral("胸部附件也使用角色的全身质量。回弹频率以 70 kg 标定，提高质量可增加组织下坠和回摆惯性。"));
    auto *manual=mass_->parentWidget();mass_row_=new QStackedWidget;delete weight->replaceWidget(manual,mass_row_);
    mass_row_->addWidget(manual);measured_=new QLabel;measured_->setObjectName("RagdollMeasuredMass");mass_row_->addWidget(measured_);
    follow_=parameter_widgets::checkbox(QStringLiteral("跟随角色身高与体重系数"),"RagdollFollowWeight");weight->addWidget(follow_);
    connect(follow_,&QCheckBox::toggled,this,[this](bool on){value_.follow_weight=on;publish();});
    auto *contact=row();
    friction_=field(contact,"RagdollFriction",QStringLiteral("接触摩擦"),0,2,.05,6);
    damping_=field(contact,"RagdollDamping",QStringLiteral("滑动阻尼"),0,1,.01,6);
    connect(frames_,&QDoubleSpinBox::valueChanged,this,[this](double x){value_.frames=int(x);publish();});
    connect(mass_,&QDoubleSpinBox::valueChanged,this,[this](double x){value_.mass=x;publish();});
    connect(friction_,&QDoubleSpinBox::valueChanged,this,[this](double x){value_.friction=x;publish();});
    connect(damping_,&QDoubleSpinBox::valueChanged,this,[this](double x){value_.damping=x;publish();});
    auto *commands=row();
    auto button=[this,commands](const char *id,const QString &title,RagdollAction cmd){
      auto *b=new QPushButton(title);b->setObjectName(id);b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
      b->setMinimumWidth(b->fontMetrics().horizontalAdvance(title)+12);commands->addWidget(b,title.size()>2?2:1);
      connect(b,&QPushButton::clicked,this,[this,cmd]{if(action)action(cmd);});return b;
    };
    one_=button("RagdollStep",QStringLiteral("单帧"),RagdollAction::one);batch_=button("RagdollRun",QStringLiteral("运行"),RagdollAction::batch);pause_=button("RagdollPause",QStringLiteral("暂停"),RagdollAction::pause);
    reset_=button("RagdollReset",QStringLiteral("重置"),RagdollAction::reset);adopt_=button("RagdollAdopt",QStringLiteral("采用当前姿势"),RagdollAction::adopt);
    one_->setToolTip(QStringLiteral("从当前姿势推进 1/60 秒"));batch_->setToolTip(QStringLiteral("连续演算指定帧数。勾选播放每帧动画可逐帧查看结果。"));
    status_=new QLabel;status_->setObjectName("RagdollStatus");status_->setWordWrap(true);box->addWidget(status_);
    parameter_widgets::context(controls_)->wheel_selection();setVisible(false);
  }
  QWidget *controls()const{return controls_;}
  bool has_actor()const{return bool(skin_);}
  void add_section(QWidget *panel){sections_->addWidget(panel);}
  void show_attachment(bool available){has_attachment_=available;setVisible(bool(skin_)||has_attachment_);}
  void bind(std::shared_ptr<const runtime::Skin> skin,const runtime::RagdollSettings &s,bool editing){
    if(skin_!=skin){skin_=std::move(skin);layout_=skin_?runtime::ragdoll_layout(*skin_):runtime::RagdollLayout{};}
    viewport_->setChecked(editing);
    controls_->setVisible(bool(skin_));setVisible(bool(skin_)||has_attachment_);if(!skin_)return;
    value_=s;QSignalBlocker a(enabled_),b(frames_),c(mass_),d(friction_),e(damping_),f(follow_),g(play_);
    play_->setChecked(s.play_frames);
    follow_->setChecked(s.follow_weight);mass_->setEnabled(!s.follow_weight);mass_row_->setCurrentIndex(s.follow_weight?1:0);
    enabled_->setEnabled(layout_.unavailable.empty());enabled_->setChecked(s.enabled);frames_->setValue(s.frames);
    mass_->setValue(s.mass);friction_->setValue(s.friction);damping_->setValue(s.damping);
    parts_->setText(s.locks.empty()?QStringLiteral("固定部位…"):QStringLiteral("固定部位…（%1）").arg(s.locks.size()));
  }
  bool viewport_active() const {return viewport_->isChecked();}
  bool editing_nodes() const {return viewport_active()&&skin_&&value_.enabled&&layout_.unavailable.empty();}
  const runtime::RagdollLayout &rig() const {return layout_;}
  void mass_result(std::optional<double> kg){
    mass_ready_=!value_.follow_weight||kg.has_value();
    if(value_.follow_weight)measured_->setText(kg?QLocale().toString(*kg,'f',3):QStringLiteral("等待测量"));
  }
  void status(uint64_t frame,bool busy,bool paused,const QString &detail={}){
    const bool can=value_.enabled&&layout_.unavailable.empty();
    viewport_->setEnabled(can||viewport_->isChecked());parts_->setEnabled(!busy);play_->setEnabled(!busy);
    one_->setEnabled(can&&mass_ready_&&!busy&&!paused);batch_->setEnabled(one_->isEnabled());pause_->setEnabled(busy);reset_->setEnabled(busy||frame>0);adopt_->setEnabled(frame>0&&!busy);
    const auto state=paused?QStringLiteral("项目物理已暂停"):busy?QStringLiteral("解算中"):QStringLiteral("就绪");
    status_->setText(layout_.unavailable.empty()?QStringLiteral("第 %1 帧 · %2%3").arg(frame).arg(state,detail.isEmpty()?QString{}:" · "+detail):QString::fromStdString(layout_.unavailable));
  }
};
}
