#pragma once
#include "editor/ragdoll_markers.h"
#include "editor/ragdoll_panel.h"
#include <QGridLayout>
#include <QMenu>
#include <QPointer>
#include <QTimer>
#include <QToolTip>
#include <windows.h>
#include <windowsx.h>

namespace dfv::editor {
// 白模与圆点已在同一帧绘制。Qt 只处理菜单、提示和固定的退出按钮。
class RagdollViewport final:public QObject {
  using Lock=runtime::RagdollLock;
  using Frame=std::shared_ptr<const RagdollMarkerFrame>;
  struct Hit {
    Frame frame;
    const RagdollMarker *marker=nullptr;
    explicit operator bool()const{return marker!=nullptr;}
  };
  QWidget *host_;
  QToolButton *exit_;
  bool active_=false,left_owned_=false;
  QPoint press_,tip_position_;
  Hit down_,tip_;
  QPointer<QMenu> menu_;
  Frame menu_frame_;

  Hit hit(QPoint p) const {
    auto f=active_&&presented?presented():nullptr;
    return {f,f?f->hit(p.x(),p.y()):nullptr};
  }
  static bool same_actor(const Frame &a,const Frame &b){
    return a&&b&&a->generation==b->generation&&a->target==b->target&&a->skin==b->skin;
  }
  static bool same_marker(const Hit &a,const Hit &b){
    if(!a||!b||!same_actor(a.frame,b.frame))return false;
    return std::ranges::equal(a.marker->nodes,b.marker->nodes,{},&RagdollMarker::Node::joint,&RagdollMarker::Node::joint);
  }
  QPoint global(QPoint p) const {return host_->mapToGlobal((QPointF(p)/host_->devicePixelRatioF()).toPoint());}
  static QString name(const Frame &frame,int joint){
    const auto &bone=frame->skin->joints.at(joint);
    auto label=QString::fromStdString(bone.label.empty()?bone.name:bone.label);
    if(!bone.label.empty()&&bone.name!=bone.label)label+=" ("+QString::fromStdString(bone.name)+")";
    return label;
  }
  void hide_tip(){if(tip_){tip_={};QToolTip::hideText();}}
  void menu(const Hit &h,QPoint position){
    if(!active_||!same_actor(h.frame,presented()))return;
    if(menu_)menu_->close();
    auto *popup=new QMenu(host_);menu_=popup;menu_frame_=h.frame;popup->setAttribute(Qt::WA_DeleteOnClose);
    connect(popup,&QMenu::aboutToHide,this,[this]{menu_frame_.reset();});
    for(const auto &node:h.marker->nodes){
      auto *choices=h.marker->nodes.size()==1?popup:popup->addMenu(name(h.frame,node.joint)+" · "+ragdoll_lock_label(node.mode));
      for(auto mode:{Lock::free,Lock::position,Lock::orientation,Lock::world,Lock::local}){
        auto *a=choices->addAction(ragdoll_lock_label(mode));a->setCheckable(true);a->setChecked(mode==node.mode);
        connect(a,&QAction::triggered,this,[this,frame=h.frame,j=node.joint,mode]{
          if(active_&&same_actor(frame,presented())&&edited)edited(j,mode);
        });
      }
    }
    popup->popup(global(position));
  }
public:
  std::function<Frame()> presented;
  std::function<void(int,std::optional<Lock>)> edited;
  std::function<void()> closed;
  RagdollViewport(QWidget *host,QGridLayout *viewport):QObject(host),host_(host){
    // 按钮与承载 OpenGL 的控件同级，OpenGL 子窗口重排时也不会遮住它。
    exit_=new QToolButton(viewport->parentWidget());exit_->setObjectName("RagdollViewportExit");
    exit_->setText(QStringLiteral("返回渲染模式"));exit_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    exit_->setToolTip(QStringLiteral("关闭布娃娃固定点编辑并恢复光线追踪"));
    exit_->setAttribute(Qt::WA_DontCreateNativeAncestors);exit_->setAttribute(Qt::WA_NativeWindow);
    auto *corner=new QVBoxLayout;corner->setContentsMargins(6,6,0,0);corner->addWidget(exit_);
    viewport->addLayout(corner,0,0,Qt::AlignLeft|Qt::AlignTop);exit_->hide();
    connect(exit_,&QToolButton::clicked,this,[this]{if(closed)closed();});
  }
  void editing(bool on){
    if(active_==on)return;
    active_=on;exit_->setVisible(on);
    if(on)exit_->raise();
    else {down_={};hide_tip();if(menu_)menu_->close();}
  }
  void refresh(){
    if(menu_frame_&&menu_&&!same_actor(menu_frame_,presented()))menu_->close();
    if(tip_&&!same_marker(tip_,hit(tip_position_)))hide_tip();
  }
  bool input(HWND hwnd,UINT msg,WPARAM buttons,LPARAM coords){
    if(!active_&&!left_owned_)return false;
    const QPoint p(GET_X_LPARAM(coords),GET_Y_LPARAM(coords));
    switch(msg){
      case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:
        hide_tip();down_={};press_=p;
        if(msg==WM_LBUTTONDOWN)left_owned_=false;
        if(buttons&(MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2|(msg==WM_LBUTTONDOWN?MK_RBUTTON:MK_LBUTTON)))return false;
        down_=hit(p);
        if(down_&&msg==WM_LBUTTONDOWN){
          left_owned_=true;return true;
        }
        // 右键始终交给导航。只在原地松开时弹出菜单，从节点上起拖也能旋转。
        return false;
      case WM_LBUTTONUP:case WM_RBUTTONUP:{
        const bool left=msg==WM_LBUTTONUP,consume=left&&left_owned_;
        if((left&&!consume)||(!left&&left_owned_))return false;
        auto pressed=std::exchange(down_,{});
        if(left){left_owned_=false;if(GetCapture()==hwnd)ReleaseCapture();}
        if(pressed&&same_marker(pressed,hit(p))){
          if(!left)QTimer::singleShot(0,this,[this,pressed,p]{menu(pressed,p);});
          else if(pressed.marker->nodes.size()>1)menu(pressed,p);
          else if(edited)edited(pressed.marker->nodes.front().joint,std::nullopt);
        }
        return consume;
      }
      case WM_MOUSEMOVE:
        if(down_&&(std::abs(p.x()-press_.x())>=GetSystemMetrics(SM_CXDRAG)||std::abs(p.y()-press_.y())>=GetSystemMetrics(SM_CYDRAG)))down_={};
        if(tip_&&p!=tip_position_)hide_tip();
        if(active_&&!(buttons&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2))){
          TRACKMOUSEEVENT tracking{sizeof(tracking),TME_HOVER,hwnd,HOVER_DEFAULT};TrackMouseEvent(&tracking);
        }
        return false;
      case WM_MOUSEHOVER:{
        auto h=hit(p);if(!h)return false;
        QStringList labels;for(auto node:h.marker->nodes)labels<<name(h.frame,node.joint)+" · "+ragdoll_lock_label(node.mode);
        tip_=h;tip_position_=p;QToolTip::showText(global(p),labels.join('\n'),host_);return true;
      }
      case WM_KILLFOCUS:case WM_CANCELMODE:case WM_CAPTURECHANGED:left_owned_=false;down_={};hide_tip();return false;
      case WM_MOUSELEAVE:case WM_MOUSEWHEEL:hide_tip();return false;
      default:return false;
    }
  }
};
}
