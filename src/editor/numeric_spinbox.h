#pragma once
#include <QDoubleSpinBox>
#include <QDoubleValidator>
#include "runtime/decimal_float.h"
#include <QLocale>
#include <charconv>
#include <cmath>
#include <limits>

namespace dfv::editor {
// 以 float 的最短可往返十进制显示，避免先提升到 double 后暴露二进制尾数。
using runtime::decimal_float;
class NumericSpinBox final:public QDoubleSpinBox {
  bool float_backed_;
  int input_decimals_=0;
public:
  explicit NumericSpinBox(bool float_backed,QWidget *parent=nullptr):QDoubleSpinBox(parent),float_backed_(float_backed) {setProperty("historyInput",true);}
  void set_input_decimals(int places){input_decimals_=places;}
  void sync(double value) {
    // 百分比换算等可能再引入一个 ULP；保留用户刚提交的等价十进制输入。
    if(float_backed_&&std::abs(value-this->value())<=2*std::numeric_limits<float>::epsilon()*std::abs(value)) return;
    setValue(float_backed_?decimal_float(value):value);
  }
protected:
  QValidator::State validate(QString &text,int &pos) const override {
    if(decimals()>=input_decimals_)return QDoubleSpinBox::validate(text,pos);
    // 允许完整键入或粘贴数值，在提交时按用户设置的小数位数舍入。
    QDoubleValidator validator(minimum(),maximum(),input_decimals_);
    validator.setNotation(QDoubleValidator::StandardNotation);
    validator.setLocale(locale());
    return validator.validate(text,pos);
  }
  double valueFromText(const QString &text) const override {
    if(decimals()<input_decimals_){
      bool ok=false;
      double v=locale().toDouble(text,&ok);
      if(ok)return QString::number(v,'f',decimals()).toDouble();
    }
    return QDoubleSpinBox::valueFromText(text);
  }
  QString textFromValue(double value) const override {
    auto format=locale();format.setNumberOptions(format.numberOptions()|QLocale::OmitGroupSeparator);
    auto text=format.toString(float_backed_?decimal_float(value):value,'f',decimals());
    const auto dot=locale().decimalPoint();
    if(text.contains(dot)) {while(text.endsWith('0')) text.chop(1);if(text.endsWith(dot)) text.chop(dot.size());}
    return text;
  }
};
}
