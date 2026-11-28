#pragma once
#include "editor/gizmo.h"
#include <QMainWindow>
#include <QMenuBar>
#include <QToolBar>
#include <QDoubleSpinBox>
#include <functional>
class QSettings;

namespace dfv::editor {
// 应用标识和系统按钮固定，菜单／工具由独立 QToolBar 承载，可移动、浮动、隐藏。
class EditorChrome final:public QWidget {
  QMainWindow *owner_,*modules_;
  QToolBar *menus_,*history_,*tools_,*functions_;
  QMenuBar *menu_;
  QWidget *grip_,*age_icon_=nullptr;
  QAction *undo_,*redo_,*local_,*world_,*ground_,*weight_,*age_up_,*age_down_;
  GizmoSettings settings_;
  GizmoSpace translation_space_=GizmoSpace::world,rotation_space_=GizmoSpace::world;
  QByteArray defaults_;
  bool fit_pending_=false;
  void fit_height();
  void schedule_fit();
  void emit_settings();
protected:
  bool eventFilter(QObject *,QEvent *) override;
public:
  explicit EditorChrome(QMainWindow *owner);
  std::function<void(GizmoSettings)> changed;
  QAction *undo_action() const {return undo_;}
  QAction *redo_action() const {return redo_;}
  QAction *ground_action() const {return ground_;}
  QAction *weight_action() const {return weight_;}
  QAction *age_up_action() const {return age_up_;}
  QAction *age_down_action() const {return age_down_;}
  void bind_ground(bool enabled);
  void bind_global_age(bool up_enabled,bool down_enabled);
  QMenuBar *menus() const {return menu_;}
  GizmoSettings settings() const {return settings_;}
  bool caption_at(QPoint position) const;
  QByteArray save_modules() const;
  bool restore_modules(const QByteArray &state);
  void reset_modules();
  void add_layout_actions(QMenu *menu);
};
class EditorWindow:public QMainWindow {
  std::function<void()> pending_layout_;
  void finish_layout_restore();
protected:
  bool nativeEvent(const QByteArray &,void *,qintptr *) override;
  void resizeEvent(QResizeEvent *) override;
public:
  EditorChrome *chrome=nullptr;
  void install_chrome();
  void restore_layout(QSettings &settings);
  void save_layout(QSettings &settings) const;
};
}
