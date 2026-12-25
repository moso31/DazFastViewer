#pragma once
#include "editor/parameter_widgets.h"
#include <QSettings>

namespace dfv::editor {
// 属于视口偏好。与场景缩放、聚焦距离和渲染设置互相独立。
class FlySpeed final:public QWidget {
  QDoubleSpinBox *speed_;
public:
  explicit FlySpeed(QWidget *parent,bool persist):QWidget(parent){
    setObjectName("FlySpeedBar");
    auto *row=new QHBoxLayout(this);row->setContentsMargins(0,0,0,0);row->setSpacing(4);
    auto *caption=new QLabel(QStringLiteral("第一人称移速"));row->addWidget(caption);
    speed_=new QDoubleSpinBox(this);speed_->setObjectName("FlySpeed");
    speed_->setDecimals(4);speed_->setRange(.0001,1.e6);speed_->setSuffix(QStringLiteral(" ×"));
    speed_->setKeyboardTracking(false);speed_->setValue(persist?QSettings().value("viewport/flySpeed",1.).toDouble():1.);
    speed_->setToolTip(QStringLiteral("只影响 W A S D Q E。1 为原速，极近处可输入 0.0001。Shift 仍可临时加速。"));
    auto *binding=parameter_widgets::context(this);binding->wheel_selection();
    const std::string key="viewport/flySpeed";
    if(persist){
      const auto saved=QSettings().value("viewport/flySpeedRule").toByteArray();
      if(!saved.isEmpty())try{binding->local[""][key]=nlohmann::json::parse(saved.toStdString()).get<runtime::ParameterSettings>();}
        catch(const std::exception &){/* 无效的旧偏好沿用默认值 */ }
      binding->edit=[binding](const std::string &id,const runtime::ParameterSettings &value,const auto &apply){
        binding->local[""][id]=value;QSettings().setValue("viewport/flySpeedRule",QByteArray::fromStdString(nlohmann::json(value).dump()));apply();
      };
      connect(speed_,&QDoubleSpinBox::valueChanged,this,[](double v){QSettings().setValue("viewport/flySpeed",v);});
    }
    auto *field=parameter_widgets::decorate_number(this,speed_,key,caption,{false,.0001,1,.0001,4});
    field->setMaximumWidth(264);row->addWidget(field,1);row->addStretch();
  }
  void bind(std::function<void(float)> change){
    change(float(speed_->value()));
    connect(speed_,&QDoubleSpinBox::valueChanged,this,[change](double v){change(float(v));});
  }
};
}
