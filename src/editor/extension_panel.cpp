#include "editor/parameter_widgets.h"
#include "editor/extension_panel.h"
#include "editor/numeric_spinbox.h"
#include "editor/weight_inspection.h"
#include "runtime/measurement_units.h"
#include <QToolButton>
#include <QPushButton>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QSpinBox>
#include <QDesktopServices>
#include <QDir>
#include <QTemporaryFile>
#include <QUrl>

namespace dfv::editor {
namespace {
QString text(const std::string &s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
class RoundButton final:public QToolButton {
  QPointer<QWidget> popup_;
  bool entered_=false;
  void leave_later(){QTimer::singleShot(100,this,[this]{if(popup_&&!popup_->frameGeometry().contains(QCursor::pos())&&(entered_||!underMouse()))cancel();});}
  void show_editor(){
    if(popup_)return;entered_=false;
    auto *popup=new QFrame(this,Qt::Tool|Qt::FramelessWindowHint);popup_=popup;popup->setObjectName("GrowthRoundPopup");popup->setProperty("parameterSettingsPopup",true);popup->setFrameShape(QFrame::StyledPanel);popup->setAttribute(Qt::WA_ShowWithoutActivating);popup->setAutoFillBackground(true);
    auto *layout=new QVBoxLayout(popup);auto *row=new QHBoxLayout;auto *label=new QLabel(QStringLiteral("对齐到 10 的幂"));auto *exponent=new QSpinBox;exponent->setObjectName("GrowthRoundExponent");exponent->setRange(-9,std::numeric_limits<int>::max());exponent->setValue(digits);exponent->setKeyboardTracking(false);row->addWidget(label);row->addWidget(exponent);layout->addLayout(row);
    for(auto *w:std::vector<QWidget *>{label,exponent}){w->setProperty("numericRow","roundExponent");w->setProperty("numericLabel",QVariant::fromValue<QObject *>(label));}parameter_widgets::context(popup)->wheel_selection();
    auto *hint=new QLabel(QStringLiteral("1：十位（175 → 180）\n0：整数；−4：小数点后 4 位\n支持 −9 及以上整数，正方向不设业务上限。"));layout->addWidget(hint);
    auto *ok=new QPushButton(QStringLiteral("OK"));ok->setObjectName("GrowthRoundOK");layout->addWidget(ok);
    connect(ok,&QPushButton::clicked,this,[this,exponent]{exponent->interpretText();digits=exponent->value();if(edited)edited(digits);cancel();});
    popup->installEventFilter(this);popup->adjustSize();const auto area=screen()->availableGeometry();const auto top=mapToGlobal(QPoint());int x=std::clamp(top.x()+width()-popup->width(),area.left(),std::max(area.left(),area.right()-popup->width()+1));int y=top.y()+height()-1;if(y+popup->height()>area.bottom()+1)y=top.y()-popup->height()+1;popup->move(x,std::clamp(y,area.top(),std::max(area.top(),area.bottom()-popup->height()+1)));popup->show();
  }
protected:
  bool eventFilter(QObject *o,QEvent *e) override {
    if(o==this&&e->type()==QEvent::Enter)QTimer::singleShot(260,this,[this]{if(underMouse()&&isEnabled())show_editor();});
    if((o==this||o==popup_)&&e->type()==QEvent::Leave)leave_later();
    if(o==popup_&&e->type()==QEvent::Enter)entered_=true;
    if(o==popup_&&e->type()==QEvent::WindowDeactivate)cancel();
    return QToolButton::eventFilter(o,e);
  }
  void hideEvent(QHideEvent *e) override {cancel();QToolButton::hideEvent(e);}
public:
  int digits=1;std::function<void(int)> edited;
  RoundButton(){setObjectName("GrowthRound");setText("round");setCheckable(true);setAutoRaise(true);setToolTip(QStringLiteral("点击启用／禁用 Scale 四舍五入；悬停设置取整位数"));installEventFilter(this);}
  void cancel(){auto p=popup_;popup_.clear();if(p){p->setObjectName({});p->hide();p->deleteLater();}}
};
}
ExtensionPanel::ExtensionPanel(QWidget *parent):QWidget(parent){
  setObjectName("ObjectExtensionPanel");setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);auto *layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(4);
  header_=new QToolButton;header_->setObjectName("ExtensionCollapse");header_->setCheckable(true);header_->setChecked(true);header_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);header_->setArrowType(Qt::DownArrow);layout->addWidget(header_);
  body_=new QWidget;layout->addWidget(body_);auto *body=new QVBoxLayout(body_);body->setContentsMargins(4,0,0,0);body->setSpacing(5);
  connect(header_,&QToolButton::toggled,this,[this](bool on){body_->setVisible(on);header_->setArrowType(on?Qt::DownArrow:Qt::RightArrow);});
  growth_=new QWidget;growth_->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);body->addWidget(growth_);auto *form=new QVBoxLayout(growth_);form->setContentsMargins(0,0,0,0);form->setSpacing(4);
  growth_disabled_=parameter_widgets::checkbox(QStringLiteral("禁用生长"),"GrowthDisabled");
  growth_disabled_->setToolTip(QStringLiteral("勾选后禁用此角色的生长功能，锁定下方生长参数并跳过顶部全局年龄调节；保留当前外形和已有参数设置。"));
  form->addWidget(growth_disabled_);
  growth_controls_=new QWidget;growth_controls_->setObjectName("GrowthControls");growth_controls_->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);form->addWidget(growth_controls_);
  auto *controls=new QVBoxLayout(growth_controls_);controls->setContentsMargins(0,0,0,0);controls->setSpacing(4);
  auto spin=[&](const char *name,double lo,double hi,double step){auto *s=parameter_widgets::number(name);s->setDecimals(9);s->setRange(lo,hi);s->setSingleStep(step);s->setKeyboardTracking(false);s->setFocusPolicy(Qt::StrongFocus);s->setMinimumWidth(48);s->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);return s;};
  const auto unlimited=std::numeric_limits<float>::max();
  age_=spin("GrowthAge",0,unlimited,1);step_=spin("GrowthAgeStep",-unlimited,unlimited,.25);sense_=spin("GrowthSensitivity",-unlimited,unlimited,2.5);strength_=spin("GrowthStrength",-unlimited,unlimited,.125);density_=spin("ObjectDensity",0,100000,100);
  fatness_=spin("GrowthFatness",-unlimited,unlimited,.125);
  waist_offset_=spin("GrowthWaistWidth",-unlimited,unlimited,.125);
  fullness_=spin("GrowthFullness",-unlimited,unlimited,.125);
  shoulder_offset_=spin("GrowthShoulderWidth",-unlimited,unlimited,.125);
  for(auto *s:{age_,step_,sense_,strength_,fatness_,waist_offset_,fullness_,shoulder_offset_})s->setProperty("fixedParameterSettings",true);
  fatness_->setToolTip(QStringLiteral("调整全身胖瘦，0.5 为中档。降低时偏瘦，升高时偏胖。"));
  strength_->setToolTip(QStringLiteral("沿用原体格配方，调整身架和手脚比例。男性还会调整肌肉量。0.5 为中档，胖瘦由肥胖单独调节。"));
  waist_offset_->setToolTip(QStringLiteral("在当前整体体型上调腰线。0 使用当前体型的腰宽，负值收腰，正值放宽。"));
  fullness_->setToolTip(QStringLiteral("0 使用当前体型的胸部形状。负值趋于平坦，正值更丰满。强度随形体年龄在 8 至 16 岁逐步生效。"));
  shoulder_offset_->setToolTip(QStringLiteral("在当前肩宽上调整。负值收肩，正值放宽，0 恢复原有肩宽。"));
  auto *age_row=new QHBoxLayout;age_row->setSpacing(4);age_row->addWidget(new QLabel(QStringLiteral("年龄")));age_row->addWidget(age_,1);age_row->addSpacing(6);age_row->addWidget(new QLabel(QStringLiteral("步长")));age_row->addWidget(step_,1);controls->addLayout(age_row);
  auto *shape_row=new QHBoxLayout;shape_row->setSpacing(4);shape_row->addWidget(new QLabel(QStringLiteral("整体体型")));shape_row->addWidget(strength_,1);shape_row->addSpacing(6);shape_row->addWidget(new QLabel(QStringLiteral("每年增长")));shape_row->addWidget(sense_,1);
  sense_->setToolTip(QStringLiteral("每增加一岁，实际等比缩放增加的百分点"));
  auto *smaller=new QPushButton(QStringLiteral("−"));auto *larger=new QPushButton(QStringLiteral("+"));smaller->setObjectName("GrowthScaleDown");larger->setObjectName("GrowthScaleUp");
  for(auto *button:{smaller,larger}){button->setFixedWidth(24);shape_row->addWidget(button);button->setToolTip(QStringLiteral("按步长 × 每年增长调整缩放，年龄保持当前值"));}controls->addLayout(shape_row);
  multiplier_=spin("GrowthMultiplier",1e-9,unlimited,.05);multiplier_->setProperty("fixedParameterSettings",true);multiplier_->setToolTip(QStringLiteral("仅在点击 ×／÷ 时乘除当前 Scale；不随其他参数联动"));
  auto *multiplier_row=new QHBoxLayout;multiplier_row->setSpacing(4);multiplier_row->addWidget(new QLabel(QStringLiteral("肥胖")));multiplier_row->addWidget(fatness_,1);multiplier_row->addSpacing(6);multiplier_row->addWidget(new QLabel(QStringLiteral("倍率")));multiplier_row->addWidget(multiplier_,1);
  auto *round=new RoundButton;round_=round;multiplier_row->addWidget(round_);auto *times=new QPushButton(QStringLiteral("×"));auto *divide=new QPushButton(QStringLiteral("÷"));times->setObjectName("GrowthMultiply");divide->setObjectName("GrowthDivide");for(auto *b:{times,divide}){b->setFixedWidth(24);multiplier_row->addWidget(b);}controls->addLayout(multiplier_row);
  auto *offsets_row=new QHBoxLayout;offsets_row->setSpacing(4);
  auto add_offset=[&](const QString &label,QDoubleSpinBox *control){
    auto *column=new QVBoxLayout;column->setSpacing(0);
    auto *caption=new QLabel(label);caption->setBuddy(control);
    column->addWidget(caption);column->addWidget(control);offsets_row->addLayout(column,1);
  };
  add_offset(QStringLiteral("腰宽偏移"),waist_offset_);
  add_offset(QStringLiteral("胸部丰满偏移"),fullness_);
  add_offset(QStringLiteral("肩宽偏移"),shoulder_offset_);
  controls->addLayout(offsets_row);
  auto notify=[this](bool shape,double scale=0){if(changed)changed(value_,shape,scale);};
  connect(growth_disabled_,&QCheckBox::clicked,this,[this,notify,round](bool on){value_.growth_disabled=on;growth_controls_->setEnabled(!on);if(on)round->cancel();notify(false);});
  auto *curve_row=new QHBoxLayout;curve_row->setSpacing(1);
  curve_enabled_=parameter_widgets::checkbox(QStringLiteral("使用生长曲线"),"GrowthCurveEnabled");curve_row->addWidget(curve_enabled_);
  curve_enabled_->setToolTip(QStringLiteral("按当前年龄直接应用曲线 Scale，成年边界以后保持成年值。手工 Scale 或倍率仍可使用；下次调整年龄时重新应用曲线。"));
  keep_shape_=parameter_widgets::checkbox(QStringLiteral("不变更体型"),"GrowthKeepShape");curve_row->addWidget(keep_shape_);
  keep_shape_->setToolTip(QStringLiteral("调整年龄时固定常规体型和局部比例。整体缩放和已启用的婴儿期衰减仍按当前年龄计算。"));
  baby_enabled_=parameter_widgets::checkbox(QStringLiteral("启用婴儿期衰减"),"GrowthBabyEnabled");curve_row->addWidget(baby_enabled_);
  for(auto *box:{curve_enabled_,keep_shape_,baby_enabled_})box->setStyleSheet(QStringLiteral("QCheckBox { spacing: 2px; }"));
  auto *curve_edit=new QPushButton(QStringLiteral("编辑生长曲线"));curve_edit->setObjectName("GrowthCurveEdit");curve_row->addWidget(curve_edit);controls->addLayout(curve_row);
  connect(curve_enabled_,&QCheckBox::clicked,this,[this,notify](bool on){value_.curve.enabled=on;notify(false);});
  connect(keep_shape_,&QCheckBox::clicked,this,[this,notify](bool on){
    if(on)value_.fixed_shape_age=value_.age;else value_.fixed_shape_age.reset();
    notify(false);
  });
  connect(curve_edit,&QPushButton::clicked,this,[this,notify]{
    auto draft=value_;GrowthCurveSettings settings;auto *binding=parameter_widgets::context(this);
    const auto preview=prepare_curve_preview?prepare_curve_preview():GrowthCurveSource{};
    if(edit_growth_curve(this,draft,measurement_scale_,preview,settings,has_active_genitalia&&has_active_genitalia(),
        [binding](const auto &key,const auto &defaults){return binding->get(key,defaults);})){
      value_.curve=draft.curve;if(curve_edited)curve_edited(value_,settings);else{for(const auto &[key,s]:settings)binding->commit(key,s,[]{});notify(false);}
    }
  });
  baby_details_=new QWidget;baby_details_->setObjectName("GrowthBabyDetails");controls->addWidget(baby_details_);auto *baby_layout=new QVBoxLayout(baby_details_);baby_layout->setContentsMargins(0,0,0,0);baby_layout->setSpacing(4);baby_details_->hide();
  baby_begin_=parameter_widgets::number("GrowthBabyBegin");baby_end_=parameter_widgets::number("GrowthBabyEnd");baby_strength_=parameter_widgets::number("GrowthBabyStrength");
  for(auto *s:{baby_begin_,baby_end_}){s->setRange(0,20);s->setMinimumWidth(48);s->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);}
  baby_strength_->setRange(0,1);baby_strength_->setMinimumWidth(48);baby_strength_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
  baby_strength_->setToolTip(QStringLiteral("起始年龄及以下的 Genesis 8 Baby 强度，默认 0.6。范围 0～1，随后线性衰减至 0；开启混合时，原生长形变占剩余权重。"));
  baby_begin_->setToolTip(QStringLiteral("此年龄及以下，Genesis 8 Baby 使用起始强度。必须小于结束年龄。"));
  baby_end_->setToolTip(QStringLiteral("当前年龄达到或超过此值时，婴儿强度为 0。勾选“不变更体型”时也按当前年龄衰减。"));
  auto *baby_form=new QFormLayout;baby_form->setContentsMargins(0,0,0,0);baby_form->addRow(QStringLiteral("起始强度"),baby_strength_);baby_form->addRow(QStringLiteral("衰减起始年龄"),baby_begin_);baby_form->addRow(QStringLiteral("衰减结束年龄"),baby_end_);baby_layout->addLayout(baby_form);
  baby_blend_=parameter_widgets::checkbox(QStringLiteral("与原生长参数混合（lerp）"),"GrowthBabyBlend");baby_layout->addWidget(baby_blend_);
  baby_blend_->setToolTip(QStringLiteral("勾选后，Baby 越强，当前角色的其他生长形变越弱。取消勾选可叠加两套形变。整体大小由生长缩放控制。"));
  connect(baby_begin_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.baby_begin=v;notify(true);});
  connect(baby_end_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.baby_end=v;notify(true);});
  connect(baby_strength_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.baby_strength=v;notify(true);});
  connect(baby_blend_,&QCheckBox::clicked,this,[this,notify](bool on){value_.baby_blend=on;notify(true);});
  connect(baby_enabled_,&QCheckBox::clicked,this,[this,notify](bool on){value_.baby_enabled=on;baby_details_->setVisible(on);notify(true);});
  connect(multiplier_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.scale_multiplier=v;notify(false);});
  connect(round_,&QToolButton::clicked,this,[this,notify](bool on){value_.scale_round=on;notify(false);});round->edited=[this,notify](int digits){value_.scale_round_exponent=digits;notify(false);};
  connect(times,&QPushButton::clicked,this,[this]{if(multiply_scale)multiply_scale(false);});connect(divide,&QPushButton::clicked,this,[this]{if(multiply_scale)multiply_scale(true);});
  connect(age_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.age=v;notify(true);});
  connect(step_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.age_step=v;age_->setSingleStep(std::abs(v));notify(false);});
  connect(sense_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.sensitivity=v;notify(false);});
  connect(strength_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.strength=v;notify(true);});
  connect(fatness_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.fatness=v;notify(true);});
  connect(waist_offset_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.waist_offset=v;notify(true);});
  connect(fullness_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.fullness_offset=v;notify(true);});
  connect(shoulder_offset_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.shoulder_offset=v;notify(true);});
  connect(smaller,&QPushButton::clicked,this,[this,notify]{notify(false,-value_.age_step);});connect(larger,&QPushButton::clicked,this,[this,notify]{notify(false,value_.age_step);});
  density_row_=new QWidget;auto *df=new QFormLayout(density_row_);df->setContentsMargins(0,0,0,0);df->addRow(QStringLiteral("密度（kg/m³）"),density_);body->addWidget(density_row_);
  connect(density_,&QDoubleSpinBox::valueChanged,this,[this,notify](double v){value_.density=v;notify(false);});
  summary_=new QLabel(QStringLiteral("等待测量…"));summary_->setObjectName("WeightSummary");summary_->setWordWrap(true);summary_->setTextFormat(Qt::RichText);auto font=summary_->font();font.setPointSizeF(font.pointSizeF()+1);summary_->setFont(font);body->addWidget(summary_);
  status_=new QLabel;status_->setWordWrap(true);status_->setObjectName("WeightStatus");status_->hide();body->addWidget(status_);
  details_=new QToolButton;details_->setObjectName("WeightDetails");details_->setText(QStringLiteral("部位重量详情"));details_->setCheckable(true);details_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);details_->setArrowType(Qt::RightArrow);body->addWidget(details_);
  parts_=new QLabel;parts_->setObjectName("WeightParts");parts_->setTextFormat(Qt::RichText);parts_->setWordWrap(true);parts_->setFont(font);parts_->setAlignment(Qt::AlignTop|Qt::AlignLeft);
  parts_->hide();parts_scroll_=parts_;body->addWidget(parts_);
  inspect_=new QToolButton;inspect_->setObjectName("WeightInspectFaces");inspect_->setText(QStringLiteral("查看统计面片…"));inspect_->setToolTip(QStringLiteral("在浏览器中打开当前测量网格，按部位查看分色面片与体积封口；详情固定统计左侧。"));inspect_->setEnabled(false);inspect_->hide();body->addWidget(inspect_);
  connect(inspect_,&QToolButton::clicked,this,[this]{
    if(!has_result_||measurement_pending_||!error_.empty()||!measured_.inspection)return;
    if(inspect_requested){inspect_requested(measured_,measurement_scale_);return;}
    try{const auto html=weight_inspection_html(measured_,measurement_scale_);QTemporaryFile file(QDir::tempPath()+"/dfv-weight-XXXXXX.html");
      if(!file.open()||file.write(html.data(),qint64(html.size()))!=qint64(html.size())||!file.flush())throw std::runtime_error("无法生成统计面片预览");
      file.close();if(!QDesktopServices::openUrl(QUrl::fromLocalFile(file.fileName())))throw std::runtime_error("无法打开浏览器预览");file.setAutoRemove(false);
    }catch(const std::exception &e){status_->setText(text(e.what()));status_->show();}
  });
  connect(details_,&QToolButton::toggled,this,[this](bool on){parts_scroll_->setVisible(on);inspect_->setVisible(on);details_->setArrowType(on?Qt::DownArrow:Qt::RightArrow);});parameter_widgets::decorate(this,"extension/");hide();
}
void ExtensionPanel::bind(const runtime::ObjectExtension &v,bool selection,const runtime::Target *target){
  const bool male=target&&runtime::growth_male(*target);
  const bool baby_available=!male||runtime::growth_baby_morph(*target);
  const bool reset=selection||v.kind!=value_.kind;value_=v;
  if(reset){has_result_=false;measurement_pending_=true;measured_={};inspect_->setEnabled(false);summary_->setText(QStringLiteral("等待测量…"));summary_->setToolTip({});status_->clear();status_->hide();parts_->clear();}
  setVisible(v.kind!=runtime::ExtensionKind::none);if(v.kind==runtime::ExtensionKind::none)return;
  const bool character=v.kind==runtime::ExtensionKind::growth;header_->setText(character?QStringLiteral("生长与体重"):QStringLiteral("密度与重量"));growth_->setVisible(character);density_row_->setVisible(!character);details_->setVisible(character);
  {QSignalBlocker block(growth_disabled_);growth_disabled_->setChecked(v.growth_disabled);}
  growth_controls_->setEnabled(!v.growth_disabled);
  for(const auto &[s,x]:std::vector<std::pair<QDoubleSpinBox *,double>>{{age_,v.age},{step_,v.age_step},{sense_,v.sensitivity},{strength_,v.strength},{fatness_,v.fatness},{waist_offset_,v.waist_offset},{fullness_,v.fullness_offset},{shoulder_offset_,v.shoulder_offset},{density_,v.density},{multiplier_,v.scale_multiplier},{baby_begin_,v.baby_begin},{baby_end_,v.baby_end},{baby_strength_,v.baby_strength}}){QSignalBlocker block(s);s->setValue(x);}
  baby_enabled_->setEnabled(baby_available);baby_enabled_->setChecked(baby_available&&v.baby_enabled);baby_details_->setVisible(baby_available&&v.baby_enabled);baby_blend_->setChecked(v.baby_blend);
  baby_enabled_->setToolTip(!baby_available?QStringLiteral("缺少可用的 G8M 婴儿形态。请检查内容库中的 Sixus1 Genesis 8 Baby、Genesis 8 男女基础资产及其 Clone 和表情通道。"):
    male?QStringLiteral("使用从本机 Sixus1 Baby 转换到男性骨架的形体和姿势修正，按年龄衰减。"):
    QStringLiteral("启用后按年龄应用 Baby 并显示衰减参数；关闭后恢复原生长形变，保留衰减设置。"));
  curve_enabled_->setChecked(v.curve.enabled);keep_shape_->setChecked(v.fixed_shape_age.has_value());sense_->setEnabled(!v.curve.enabled);
  findChild<QPushButton *>("GrowthScaleDown")->setEnabled(!v.curve.enabled);findChild<QPushButton *>("GrowthScaleUp")->setEnabled(!v.curve.enabled);
  round_->setChecked(v.scale_round);auto *round=static_cast<RoundButton *>(round_);if(reset||v.growth_disabled||round->digits!=v.scale_round_exponent)round->cancel();round->digits=v.scale_round_exponent;
  age_->setSingleStep(std::abs(v.age_step));
  parts_scroll_->setVisible(character&&details_->isChecked());
  inspect_->setVisible(character&&details_->isChecked());
}
void ExtensionPanel::expand(){header_->setChecked(true);}
void ExtensionPanel::pending(){measurement_pending_=true;status_->clear();status_->hide();inspect_->setEnabled(false);}
void ExtensionPanel::measurement_scale(const std::string &s){measurement_scale_=runtime::measurement_scale(s);if(has_result_)render_result();}
void ExtensionPanel::result(const runtime::WeightResult &v,const std::string &error){measured_=v;error_=error;has_result_=true;measurement_pending_=false;render_result();}
void ExtensionPanel::render_result(){
  inspect_->setEnabled(!measurement_pending_&&value_.kind==runtime::ExtensionKind::growth&&error_.empty()&&bool(measured_.inspection));
  if(!error_.empty()){summary_->setText(QStringLiteral("测量未完成"));status_->setText(text(error_));status_->show();parts_->clear();return;}
  const auto &v=measured_;const bool character=value_.kind==runtime::ExtensionKind::growth;
  auto mass=[&](double kg){return text(runtime::measurement_mass(kg,measurement_scale_));};
  summary_->setText((character?QStringLiteral("<b>身高：</b>%1　").arg(text(runtime::measurement_height(v.height_cm,measurement_scale_))):QString{})+QStringLiteral("<b>体重：</b>%1").arg(mass(v.kg)));
  status_->clear();status_->hide();QStringList missing;for(const auto &name:v.missing_morphs)missing<<text(name);summary_->setToolTip(missing.isEmpty()?QString{}:QStringLiteral("未提供的生长参数：\n")+missing.join('\n'));
  QStringList lines;if(v.parts.size()>=13){
    auto part=[&](size_t index,const QString &label,bool bold=false){const auto &p=v.parts[index];return (bold?QStringLiteral("<b>%1：</b>"):QStringLiteral("%1：")).arg(label)+(p.triangles?mass(p.kg):QStringLiteral("—"));};
    lines<<part(3,QStringLiteral("手臂"),true)+QStringLiteral("，")+part(2,QStringLiteral("上臂"))+QStringLiteral("，")+part(1,QStringLiteral("前臂"));
    lines<<part(7,QStringLiteral("腿"),true)+QStringLiteral("，")+part(6,QStringLiteral("大腿"))+QStringLiteral("，")+part(5,QStringLiteral("小腿"));
    lines<<part(0,QStringLiteral("手"),true)+QStringLiteral("，")+part(8,QStringLiteral("拇指"))+QStringLiteral("，")+part(9,QStringLiteral("食指"));
    lines<<part(10,QStringLiteral("中指"))+QStringLiteral("，")+part(11,QStringLiteral("无名指"))+QStringLiteral("，")+part(12,QStringLiteral("小指"));
    lines<<part(4,QStringLiteral("脚"),true);
  }parts_->setText(lines.join(QStringLiteral("<br>")));
}
bool edit_measurement_scale(QWidget *parent,std::string &scale){
  QDialog dialog(parent);dialog.setObjectName("MeasurementUnitsDialog");dialog.setWindowTitle(QStringLiteral("测量单位"));auto *layout=new QVBoxLayout(&dialog);auto *form=new QFormLayout;auto *input=new QLineEdit(text(scale));input->setObjectName("MeasurementScale");input->setMaxLength(128);auto *row=new QHBoxLayout;row->addWidget(input);row->addWidget(new QLabel(QStringLiteral("×")));form->addRow(QStringLiteral("全局缩放倍率"),row);layout->addLayout(form);
  auto *description=new QLabel(QStringLiteral("身高按倍率缩放，体重按倍率的立方缩放。\n支持小数和科学计数法，例如 0.1、10、1e6。"));layout->addWidget(description);auto *error=new QLabel;error->setWordWrap(true);layout->addWidget(error);
  auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel|QDialogButtonBox::RestoreDefaults);layout->addWidget(buttons);std::string next;
  QObject::connect(buttons->button(QDialogButtonBox::RestoreDefaults),&QPushButton::clicked,&dialog,[&]{input->setText("1");});QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
  QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{try{next=runtime::measurement_scale(input->text().trimmed().toStdString());dialog.accept();}catch(const std::exception &e){error->setText(text(e.what()));}});
  if(dialog.exec()!=QDialog::Accepted)return false;scale=next;return true;
}
}
