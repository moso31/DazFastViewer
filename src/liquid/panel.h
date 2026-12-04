#pragma once
#include "editor/parameter_widgets.h"
#include "liquid/presets.h"
#include <QGroupBox>
#include <QUuid>

namespace dfv::liquid {
namespace widgets=editor::parameter_widgets;
inline QDoubleSpinBox *field(QWidget *owner,QFormLayout *form,const QString &label,const QString &key,
                             double minimum,double maximum,double step,const std::function<void(double)> &edit,int decimals=9) {
  auto *spin=widgets::number(key);spin->set_input_decimals(decimals);spin->setDecimals(decimals);spin->setRange(minimum,maximum);spin->setSingleStep(step);
  auto *caption=new QLabel(label);
  auto *row=widgets::decorate_number(owner,spin,"liquid/"+key.toStdString(),caption,{false,minimum,maximum,step,decimals?decimals:-1});
  form->addRow(caption,row);
  QObject::connect(spin,&QDoubleSpinBox::valueChanged,spin,edit);return spin;
}
inline void select_combo_row(QComboBox *combo,QLabel *label) {
  combo->setProperty("numericRow",combo->objectName());
  if(label){
    combo->setProperty("numericLabel",QVariant::fromValue<QObject *>(label));
    label->setProperty("numericRow",combo->objectName());
    label->setProperty("numericLabel",QVariant::fromValue<QObject *>(label));
  }
}
struct PhysicalFields {
  using Update=std::function<void(System &)>;
  using Member=double System::*;
  QComboBox *preset;
  std::vector<std::pair<Member,QDoubleSpinBox *>> fields;
  static void show_preset(QComboBox *combo,const System &s) {
    QSignalBlocker block(combo);
    auto match=std::find_if(std::begin(material_presets),std::end(material_presets),[&](const auto &p){return p.matches(s);});
    combo->setCurrentIndex(match==std::end(material_presets)?-1:int(match-std::begin(material_presets)));
  }
  PhysicalFields(QWidget *owner,QFormLayout *form,std::function<void(const Update &)> edit) {
    preset=new QComboBox;
    preset->setObjectName("LiquidMaterialPreset");
    preset->setPlaceholderText(QStringLiteral("自定义"));
    preset->setToolTip(QStringLiteral("使用近似的密度、动力黏度、表面张力和接触附着强度，可继续逐项调整。"));
    for(const auto &p:material_presets)preset->addItem(QString::fromUtf8(p.name));
    auto *caption=new QLabel(QStringLiteral("液体预设"));
    form->addRow(caption,preset);
    select_combo_row(preset,caption);
    auto add=[&](const char *key,const char *label,Member m,double lo,double hi,double step) {
      fields.emplace_back(m,field(owner,form,QString::fromUtf8(label),key,lo,hi,step,[edit,m](double v){
        edit([m,v](System &s){s.*m=v;});
      }));
    };
    add("Density","密度（kg/m³）",&System::density,1,100000,10);
    add("Viscosity","动力黏度（Pa·s）",&System::viscosity,0,10000,.001);
    add("Tension","表面张力（N/m）",&System::tension,0,10,.005);
    add("Adhesion","接触附着强度",&System::adhesion,0,10000,.5);
    QObject::connect(preset,&QComboBox::currentIndexChanged,preset,[combo=preset,properties=fields,edit](int i){
      if(i<0)return;
      edit([&](System &s){
        material_presets[i].apply(s);
        // 和手动输入共用每项的范围和小数位数，四个值只提交一次。
        for(auto [member,spin]:properties){
          QSignalBlocker block(spin);spin->setValue(s.*member);s.*member=spin->value();
        }
        show_preset(combo,s);
      });
    });
    add("Turbulence","湍流加速度（m/s²）",&System::turbulence,0,1000,.1);
    add("TurbulenceScale","湍流尺度（m）",&System::turbulence_scale,.0001,100,.001);
  }
  void bind(const System &s){
    show_preset(preset,s);
    for(auto [m,spin]:fields){QSignalBlocker block(spin);spin->setValue(s.*m);}
  }
};
class Panel final:public QWidget {
  System value_;
  bool binding_=false;
  QComboBox *source_,*shape_,*mode_,*quality_;
  QCheckBox *enabled_,*smooth_surface_;
  QPushButton *remove_,*simulate_,*reset_;
  QLabel *status_;
  QWidget *source_fields_,*collision_fields_;
  QFormLayout *source_form_;
  QDoubleSpinBox *dimensions_[4][3]{},*speed_,*flow_,*spread_,*spacing_,*frames_,*seed_;
  std::unique_ptr<PhysicalFields> physical_;
  std::vector<std::pair<std::string,std::string>> choices_;
  Source *selected(){int i=source_->currentIndex();return i>=0&&size_t(i)<value_.sources.size()?&value_.sources[i]:nullptr;}
  void emit_edit(){if(!binding_&&changed)changed(value_);}
  void bind_source(){
    auto *s=selected();source_fields_->setVisible(s);remove_->setEnabled(s);
    if(!s)return;
    binding_=true;shape_->setCurrentIndex(int(s->shape));enabled_->setChecked(s->enabled);mode_->setCurrentIndex(s->use_flow);
    speed_->setValue(s->speed);flow_->setValue(s->flow_ml_s);spread_->setValue(s->spread_degrees);
    for(int row=0;row<4;++row){
      const auto v=row==0?s->size:row==1?s->center:row==2?s->rotation:s->velocity;
      const double scale=row<2?100:1;
      for(int a=0;a<3;++a){auto *spin=dimensions_[row][a];const auto stored=a==0?v.x:a==1?v.y:v.z;
        spin->setValue(runtime::decimal_derived_double(runtime::decimal_float(stored)*scale));
        source_form_->setRowVisible(spin->parentWidget(),!(s->emitter()&&((row==0&&a==2)||row==3)));}
    }
    source_form_->setRowVisible(mode_,s->emitter());source_form_->setRowVisible(speed_->parentWidget(),s->emitter()&&!s->use_flow);
    source_form_->setRowVisible(flow_->parentWidget(),s->emitter()&&s->use_flow);source_form_->setRowVisible(spread_->parentWidget(),s->emitter());binding_=false;
  }
  void bind_sources(int index){
    binding_=true;source_->clear();
    for(size_t i=0;i<value_.sources.size();++i)source_->addItem(QStringLiteral("%1 · %2").arg(i+1).arg(shape_->itemText(int(value_.sources[i].shape))));
    source_->setCurrentIndex(index);binding_=false;bind_source();
  }
public:
  std::function<void(const System &)> changed;
  std::function<void(bool)> run;
  Panel() {
    setObjectName("LiquidPanel");auto *layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
    auto *sim=new QGroupBox(QStringLiteral("液体模拟"));auto *form=new QFormLayout(sim);layout->addWidget(sim);
    quality_=new QComboBox;quality_->setObjectName("LiquidQuality");
    quality_->addItems({QStringLiteral("标准"),QStringLiteral("快速预演（2 倍粒距）")});
    quality_->setToolTip(QStringLiteral("快速预演用两倍粒子间距计算，适合检查流向和碰撞。切回标准并重置，可用原粒距重算飞溅和挂滴细节。"));
    auto *quality_label=new QLabel(QStringLiteral("模拟精度"));form->addRow(quality_label,quality_);select_combo_row(quality_,quality_label);
    connect(quality_,&QComboBox::currentIndexChanged,this,[this](int i){if(!binding_){value_.fast_preview=i==1;emit_edit();}});
    smooth_surface_=widgets::checkbox(QStringLiteral("柔和连接"),"LiquidSmoothSurface");
    smooth_surface_->setToolTip(QStringLiteral("在当前帧重建液面，连接相邻液片并柔化棱角。可随时切换查看原始液面。"));
    form->addRow(QStringLiteral("液面外观"),smooth_surface_);
    connect(smooth_surface_,&QCheckBox::toggled,this,[this](bool on){if(!binding_){value_.smooth_surface=on;emit_edit();}});
    frames_=field(this,form,QStringLiteral("每次推进（帧）"),"Frames",1,10000,1,[this](double v){if(!binding_){value_.frames=int(v);emit_edit();}},0);
    auto *commands=new QWidget;auto *bar=new QHBoxLayout(commands);bar->setContentsMargins(0,0,0,0);
    simulate_=new QPushButton(QStringLiteral("模拟 N 帧"));reset_=new QPushButton(QStringLiteral("重置"));simulate_->setObjectName("LiquidSimulate");reset_->setObjectName("LiquidReset");
    bar->addWidget(simulate_);bar->addWidget(reset_);form->addRow(commands);status_=new QLabel;status_->setWordWrap(true);form->addRow(status_);
    connect(simulate_,&QPushButton::clicked,this,[this]{if(run)run(false);});connect(reset_,&QPushButton::clicked,this,[this]{if(run)run(true);});
    auto *inputs=new QGroupBox(QStringLiteral("液体源"));layout->addWidget(inputs);auto *sources=new QVBoxLayout(inputs);
    source_=new QComboBox;source_->setObjectName("LiquidSource");sources->addWidget(source_);
    auto *buttons=new QHBoxLayout;sources->addLayout(buttons);
    for(bool emitter:{false,true}){auto *add=new QPushButton(emitter?QStringLiteral("添加喷口"):QStringLiteral("添加初始体"));buttons->addWidget(add);
      connect(add,&QPushButton::clicked,this,[this,emitter]{Source s;s.id=QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
        if(emitter){s.shape=Shape::disk;s.size={.01f,.01f,.01f};s.use_flow=true;}
        value_.sources.push_back(s);bind_sources(int(value_.sources.size()-1));emit_edit();});}
    remove_=new QPushButton(QStringLiteral("移除源"));buttons->addWidget(remove_);
    connect(remove_,&QPushButton::clicked,this,[this]{int i=source_->currentIndex();if(i<0)return;value_.sources.erase(value_.sources.begin()+i);bind_sources(std::min(i,int(value_.sources.size())-1));emit_edit();});
    source_fields_=new QWidget;sources->addWidget(source_fields_);source_form_=new QFormLayout(source_fields_);
    shape_=new QComboBox;shape_->setObjectName("LiquidShape");shape_->addItems({QStringLiteral("球体"),QStringLiteral("方盒"),QStringLiteral("圆形喷口"),QStringLiteral("矩形喷口")});source_form_->addRow(QStringLiteral("类型"),shape_);
    enabled_=new QCheckBox(QStringLiteral("启用此源"));source_form_->addRow(enabled_);
    connect(source_,&QComboBox::currentIndexChanged,this,[this]{if(!binding_)bind_source();});
    connect(shape_,&QComboBox::currentIndexChanged,this,[this](int i){if(binding_||!selected())return;selected()->shape=Shape(i);bind_sources(source_->currentIndex());emit_edit();});
    connect(enabled_,&QCheckBox::toggled,this,[this](bool on){if(!binding_&&selected()){selected()->enabled=on;emit_edit();}});
    const std::array<QString,4> labels={QStringLiteral("尺寸（cm）"),QStringLiteral("偏移（cm）"),QStringLiteral("旋转（°）"),QStringLiteral("初速度（m/s）")};
    for(int row=0;row<4;++row)for(int a=0;a<3;++a){
      const QString axis=QString("XYZ"[a]);
      dimensions_[row][a]=field(this,source_form_,labels[row]+" "+axis,QStringList{"Size","Offset","Rotation","Velocity"}[row]+axis,
        row==0?.001:-100000,100000,row==2?1:.1,[this,row,a](double v){
          if(binding_||!selected())return;auto &s=*selected();auto &vec=row==0?s.size:row==1?s.center:row==2?s.rotation:s.velocity;
          (a==0?vec.x:a==1?vec.y:vec.z)=float(v/(row<2?100:1));emit_edit();});
    }
    mode_=new QComboBox;mode_->setObjectName("LiquidEmissionMode");mode_->addItems({QStringLiteral("出口速度"),QStringLiteral("体积流量")});source_form_->addRow(QStringLiteral("喷射模式"),mode_);
    connect(mode_,&QComboBox::currentIndexChanged,this,[this](int i){if(!binding_&&selected()){selected()->use_flow=i==1;bind_source();emit_edit();}});
    auto jet=[&](const char *label,const char *key,double Source::*m,double hi,double step){
      return field(this,source_form_,QString::fromUtf8(label),key,0,hi,step,[this,m](double v){if(!binding_&&selected()){selected()->*m=v;emit_edit();}});
    };
    speed_=jet("出口速度（m/s）","Speed",&Source::speed,1000,.1);flow_=jet("流量（mL/s）","Flow",&Source::flow_ml_s,1000000,1);spread_=jet("扩散半角（°）","Spread",&Source::spread_degrees,89,1);
    auto *properties=new QGroupBox(QStringLiteral("液体物性"));layout->addWidget(properties);form=new QFormLayout(properties);
    physical_=std::make_unique<PhysicalFields>(this,form,[this](const PhysicalFields::Update &update){if(!binding_){update(value_);emit_edit();}});
    spacing_=field(this,form,QStringLiteral("粒子间距（mm）"),"Spacing",.1,100,1,[this](double v){if(!binding_){value_.spacing=runtime::decimal_derived_double(v/1000);emit_edit();}});
    seed_=field(this,form,QStringLiteral("随机种子"),"Seed",0,UINT32_MAX,1,[this](double v){if(!binding_){value_.seed=uint32_t(v);emit_edit();}},0);
    collision_fields_=new QGroupBox(QStringLiteral("参与碰撞的场景对象"));new QVBoxLayout(collision_fields_);layout->addWidget(collision_fields_);
    for(auto *cb:{source_,shape_,mode_})select_combo_row(cb,qobject_cast<QLabel *>(source_form_->labelForField(cb)));
    widgets::context(this)->wheel_selection();hide();
  }
  void bind(const System *s,const std::vector<std::pair<std::string,std::string>> &candidates){
    setVisible(s!=nullptr);if(!s)return;
    auto index=s->id==value_.id?source_->currentIndex():0;value_=*s;
    bind_sources(value_.sources.empty()?-1:std::clamp(index,0,int(value_.sources.size())-1));
    binding_=true;physical_->bind(*s);spacing_->setValue(runtime::decimal_derived_double(s->spacing*1000));frames_->setValue(s->frames);seed_->setValue(s->seed);
    quality_->setCurrentIndex(s->fast_preview?1:0);
    smooth_surface_->setChecked(s->smooth_surface);
    if(candidates!=choices_){choices_=candidates;auto *box=collision_fields_->layout();
      while(auto *item=box->takeAt(0)){item->widget()->hide();item->widget()->deleteLater();delete item;}
      for(auto &[id,label]:choices_){auto *cb=new QCheckBox(QString::fromStdString(label).replace('&',"&&"));
        const auto identity=QString::fromStdString(id);cb->setProperty("collider",identity);cb->setToolTip(identity);box->addWidget(cb);
        connect(cb,&QCheckBox::toggled,this,[this,id=id](bool on){if(binding_)return;std::erase(value_.colliders,id);if(on)value_.colliders.push_back(id);emit_edit();});}}
    for(int i=0;i<collision_fields_->layout()->count();++i){auto *cb=qobject_cast<QCheckBox *>(collision_fields_->layout()->itemAt(i)->widget());cb->setChecked(std::find(s->colliders.begin(),s->colliders.end(),cb->property("collider").toString().toStdString())!=s->colliders.end());}
    binding_=false;
  }
  void status(uint64_t frame,bool busy,bool dirty,const std::string &error){
    simulate_->setEnabled(!busy&&!dirty);reset_->setEnabled(true);
    status_->setText(QStringLiteral("第 %1 帧 · 60 fps").arg(frame)+(dirty?QStringLiteral(" · 输入已改变，请重置后重算"):busy?QStringLiteral(" · 模拟中"):QString{})+(error.empty()?QString{}:"\n"+QString::fromStdString(error)));
  }
};
}
