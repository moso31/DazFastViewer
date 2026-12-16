#pragma once
#include "crowd/render.h"
#include <QWidget>
#include <functional>
class QLabel;
class QPushButton;
class QCheckBox;
class QDoubleSpinBox;
namespace dfv::crowd {
class Panel final:public QWidget {
  Config value_;
  bool binding_=false;
  std::vector<std::function<void()>> readers_;
  QLabel *summary_,*preview_,*mask_name_,*progress_,*templates_;
  QPushButton *clear_,*start_,*stop_,*reset_;
  QDoubleSpinBox *member_,*member_scale_;
  QPushButton *inherit_,*focus_;
  QLabel *dimensions_;
  std::string owner_;
  uint64_t mask_ticket_=0;
  std::weak_ptr<const Mask> preview_mask_;
  void refresh_person();
  void submit();
  void refresh_summary();
public:
  std::function<void(const Config &)> changed;
  std::function<void()> start,stop,reset;
  std::function<void(uint32_t)> focus_person;
  void select_person(uint32_t index);
  Panel();
  void bind(const Config *,bool library);
  void status(const Stats *,bool busy,uint32_t frame);
  void load_mask(const QString &path);
};
}
