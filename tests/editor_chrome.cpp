#include "editor/chrome.h"
#include <QApplication>
#include <QTest>
#include <QToolButton>
#include <QMenu>
#include <QScreen>
#include <QMouseEvent>
#include <QLineEdit>
#include <QDockWidget>
#include <thread>
#include <windows.h>
#include <iostream>
using namespace dfv::editor;
static void check(bool ok,const char *message) {if(!ok) throw std::runtime_error(message);}
static QPoint toolbar_blank(QToolBar *bar) {
  for(int x=bar->width()-12;x>20;--x) {QPoint p(x,bar->height()/2);if(!bar->childAt(p)&&!bar->actionAt(p)) return p;}
  throw std::runtime_error("测试工具栏没有可用空白区域");
}
static void native_drag(EditorWindow &window,QWidget *area,QPoint position) {
  const auto hwnd=HWND(window.winId());const auto foreground=GetForegroundWindow();SetForegroundWindow(hwnd);QTest::qWait(80);
  const bool maximized=IsZoomed(hwnd);RECT before;GetWindowRect(hwnd,&before);
  const auto local=area->mapTo(&window,position);POINT start{qRound(local.x()*window.devicePixelRatioF()),qRound(local.y()*window.devicePixelRatioF())};ClientToScreen(hwnd,&start);
  POINT cursor;GetCursorPos(&cursor);
  // 使用系统鼠标输入验证真实移动，释放消息由另一个线程发送以退出 Windows 的移动循环。
  std::jthread input([start]{Sleep(60);SetCursorPos(start.x,start.y);INPUT mouse{};mouse.type=INPUT_MOUSE;mouse.mi.dwFlags=MOUSEEVENTF_LEFTDOWN;SendInput(1,&mouse,sizeof(mouse));Sleep(100);
    for(int step=1;step<=5;++step) {SetCursorPos(start.x+step*12,start.y+step*8);Sleep(30);}
    mouse.mi.dwFlags=MOUSEEVENTF_LEFTUP;SendInput(1,&mouse,sizeof(mouse));});
  QTest::qWait(500);input.join();QTest::qWait(80);SetCursorPos(cursor.x,cursor.y);if(foreground) SetForegroundWindow(foreground);
  RECT after;GetWindowRect(hwnd,&after);
  if(maximized) check(!IsZoomed(hwnd)&&after.right-after.left<before.right-before.left,"最大化后拖动空白区域没有恢复窗口");
  else {if(std::abs(after.left-before.left-60)>2||std::abs(after.top-before.top-40)>2) std::cerr<<"drag delta="<<after.left-before.left<<','<<after.top-before.top<<" before="<<before.left<<','<<before.top<<','<<before.right<<','<<before.bottom<<" after="<<after.left<<','<<after.top<<','<<after.right<<','<<after.bottom<<" dpi="<<window.devicePixelRatioF()<<'\n';check(std::abs(after.left-before.left-60)<=2&&std::abs(after.top-before.top-40)<=2,"真实鼠标拖动顶部空白没有移动窗口");}
}
int main(int argc,char **argv) {
  QApplication app(argc,argv);
  try {
    const bool native=QGuiApplication::platformName()=="windows";
    EditorWindow window;window.resize(1000,600);
    auto *dock=new QDockWidget(QStringLiteral("测试视口"),&window);auto *viewport=new QWidget(dock);viewport->setAttribute(Qt::WA_NativeWindow);viewport->setAttribute(Qt::WA_DontCreateNativeAncestors);dock->setWidget(viewport);window.addDockWidget(Qt::LeftDockWidgetArea,dock);
    window.install_chrome();auto *chrome=window.chrome;chrome->menus()->addMenu(QStringLiteral("文件"));chrome->menus()->addMenu(QStringLiteral("视图"));
    if(native) {QScreen *secondary=nullptr;for(auto *screen:QGuiApplication::screens()) if(screen!=QGuiApplication::primaryScreen()) secondary=screen;check(secondary,"原生窗口验证需要副屏");window.move(secondary->availableGeometry().topLeft()+QPoint(60,80));window.setAttribute(Qt::WA_ShowWithoutActivating);}
    window.show();QTest::qWait(80);
    // 后台启动测试进程时，消耗 STARTUPINFO 的隐藏状态，再显式显示副屏测试窗口。
    if(native) {ShowWindow(HWND(window.winId()),SW_SHOWNOACTIVATE);ShowWindow(HWND(window.winId()),SW_SHOWNOACTIVATE);QTest::qWait(80);}
    auto *menu=chrome->findChild<QToolBar *>("MenuModule"),*tools=chrome->findChild<QToolBar *>("TransformModule");check(menu&&tools,"模块没有独立身份");check(std::abs(menu->y()-tools->y())<3&&chrome->height()<50,"默认不是同一行");
    auto *history=chrome->findChild<QToolBar *>("HistoryModule");check(history&&history->actions()==QList<QAction *>{chrome->undo_action(),chrome->redo_action()},"撤销重做没有独立工具组");check(history->x()>menu->x()&&history->x()<tools->x()&&history->y()==tools->y(),"撤销重做组默认位置错误");
    check(!chrome->undo_action()->icon().isNull()&&!chrome->redo_action()->icon().isNull()&&!chrome->undo_action()->isEnabled()&&!chrome->redo_action()->isEnabled(),"撤销重做初始图标或禁用状态错误");
    check(chrome->settings().space==GizmoSpace::world,"初始坐标系不是 World");for(auto *action:tools->actions())if(action->text()=="World")check(action->isChecked(),"默认没有选中 World");
    GizmoSettings last;int calls=0;chrome->changed=[&](auto settings){last=settings;++calls;};chrome->findChild<QAction *>("GizmoTool2")->trigger();check(calls==1&&last.tool==GizmoTool::rotate&&last.space==GizmoSpace::world,"旋转默认不是 World");
    auto tool=[&](int i){chrome->findChild<QAction *>("GizmoTool"+QString::number(i))->trigger();};auto space=[&](const char *name){for(auto *a:tools->actions()) if(a->text()==name) a->trigger();};
    tool(1);check(last.space==GizmoSpace::world,"平移默认不是 World");tool(3);check(last.space==GizmoSpace::local,"缩放没有使用本地轴");tool(2);check(last.space==GizmoSpace::world,"R 切换回来丢失世界模式");
    space("Local");tool(1);space("World");tool(0);tool(2);check(last.space==GizmoSpace::local,"R 没有独立记住本地模式");tool(1);check(last.space==GizmoSpace::world,"T 没有独立记住世界模式");
    auto *move=tools->widgetForAction(chrome->findChild<QAction *>("GizmoTool1"));
    check(move&&last.rotation_arcs,"首次平移未显示旋转弧");
    for(bool arcs:{false,true}){
      QTest::mouseClick(move,Qt::LeftButton);
      check(last.tool==GizmoTool::translate&&last.space==GizmoSpace::world&&last.rotation_arcs==arcs,"点击平移按钮没有循环切换旋转弧");
    }
    auto *functions=chrome->findChild<QToolBar *>("FunctionModule");auto *ratio=chrome->findChild<QDoubleSpinBox *>("GroundAlignmentRatio");check(functions&&!ratio&&functions->x()>tools->x()&&functions->y()==tools->y(),"角色功能组没有默认位于 Local / World 右侧");
    auto caption=[&](QWidget *widget,QPoint p){return chrome->caption_at(widget->mapTo(chrome,p));};
    check(caption(functions,toolbar_blank(functions)),"工具栏尾部空白不能拖动窗口");
    check(!caption(tools,{5,17}),"模块拖动把手被当作窗口标题栏");
    check(!caption(history,{5,17})&&!caption(history,history->actionGeometry(chrome->undo_action()).center()),"撤销重做的把手或按钮被当作窗口标题栏");
    check(!caption(tools,tools->actionGeometry(tools->actions().front()).center()),"工具按钮或输入框被当作窗口标题栏");
    check(!caption(chrome->menus(),chrome->menus()->actionGeometry(chrome->menus()->actions().front()).center()),"菜单按钮被当作窗口标题栏");
    for(const char *name:{"ApplicationIcon","WindowControl0","WindowControl1","WindowControl2"}) {auto *b=chrome->findChild<QToolButton *>(name);check(!caption(b,b->rect().center()),"应用图标或窗口按钮被当作窗口标题栏");}
    check(!chrome->ground_action()->isEnabled(),"没有对象时仍可对齐");chrome->bind_ground(true);check(chrome->ground_action()->isEnabled(),"选中对象后不能对齐");
    check(chrome->ground_action()->shortcut()==QKeySequence(Qt::CTRL|Qt::Key_D)&&!chrome->ground_action()->icon().isNull(),"对齐图标或快捷键缺失");
    auto *age_control=functions->findChild<QWidget *>("GlobalAgeControl");
    auto *age_icon=functions->findChild<QWidget *>("GlobalAgeIcon");
    auto *age_up_btn=functions->findChild<QToolButton *>("GlobalAgeUpButton");
    auto *age_down_btn=functions->findChild<QToolButton *>("GlobalAgeDownButton");
    check(age_control&&age_icon&&age_up_btn&&age_down_btn,"顶部栏缺少全局年龄控件或上下按钮");
    const auto weight_rect=functions->actionGeometry(chrome->weight_action());
    check(age_control->x()>=weight_rect.right()&&std::abs(age_control->geometry().center().y()-weight_rect.center().y())<=4,"全局年龄控件未位于 kg 图标右侧同级");
    check(age_up_btn->y()<age_down_btn->y(),"全局年龄上下箭头位置错误");
    check(!chrome->age_up_action()->isEnabled()&&!chrome->age_down_action()->isEnabled()&&!age_icon->isEnabled(),"全局年龄初始状态应禁用");
    check(!chrome->age_up_action()->icon().isNull()&&!chrome->age_down_action()->icon().isNull(),"全局年龄上下箭头图标缺失");
    check(!caption(age_icon,age_icon->rect().center())&&!caption(age_up_btn,age_up_btn->rect().center())&&!caption(age_down_btn,age_down_btn->rect().center()),"全局年龄控件被当作窗口标题栏");
    int age_up_count=0,age_down_count=0;
    QObject::connect(chrome->age_up_action(),&QAction::triggered,[&]{++age_up_count;});
    QObject::connect(chrome->age_down_action(),&QAction::triggered,[&]{++age_down_count;});
    QTest::mouseClick(age_up_btn,Qt::LeftButton);QTest::mouseClick(age_down_btn,Qt::LeftButton);
    check(age_up_count==0&&age_down_count==0,"禁用状态下点击全局年龄按钮触发了动作");
    chrome->bind_global_age(true,false);
    check(chrome->age_up_action()->isEnabled()&&!chrome->age_down_action()->isEnabled()&&age_icon->isEnabled(),"全局年龄仅允许 +1 时的启用状态错误");
    QTest::mouseClick(age_up_btn,Qt::LeftButton);QTest::mouseClick(age_down_btn,Qt::LeftButton);
    check(age_up_count==1&&age_down_count==0,"仅启用 +1 时上下按钮触发错误");
    chrome->bind_global_age(true,true);
    QTest::mouseClick(age_down_btn,Qt::LeftButton);
    check(age_down_count==1&&age_icon->isEnabled(),"全局年龄 -1 按钮未触发动作");
    chrome->bind_global_age(false,false);
    check(!age_icon->isEnabled()&&!chrome->age_up_action()->isEnabled()&&!chrome->age_down_action()->isEnabled(),"禁用全局年龄未同步禁用图标与按钮");

    functions->hide();auto function_state=chrome->save_modules();chrome->reset_modules();chrome->restore_modules(function_state);QTest::qWait(50);check(functions->isHidden(),"功能组显隐未保存");chrome->reset_modules();
    history->hide();auto history_state=chrome->save_modules();chrome->reset_modules();check(history->isVisible(),"恢复布局没有显示撤销重做组");chrome->restore_modules(history_state);QTest::qWait(50);check(history->isHidden(),"撤销重做组显隐未保存");chrome->reset_modules();
    auto *host=chrome->findChild<QMainWindow *>("ToolbarModules");host->insertToolBarBreak(tools);QTest::qWait(100);check(tools->y()>menu->y()&&chrome->height()>50,"模块不能分行");auto saved=chrome->save_modules();chrome->reset_modules();QTest::qWait(50);check(tools->y()==menu->y(),"重置未合并行");check(chrome->restore_modules(saved),"模块布局未恢复");QTest::qWait(50);check(tools->y()>menu->y(),"模块顺序／换行未保存");
    check(chrome->findChild<QToolButton *>("ApplicationIcon")->y()==0&&chrome->findChild<QToolButton *>("WindowControl2")->y()==0,"分行后应用图标或窗口按钮离开顶部");
    check(caption(functions,toolbar_blank(functions)),"换行后的工具栏空白不能拖动窗口");
    tools->hide();saved=chrome->save_modules();chrome->reset_modules();chrome->restore_modules(saved);QTest::qWait(50);check(tools->isHidden()&&menu->isVisible(),"模块显隐未保存");chrome->reset_modules();
    check(chrome->findChild<QToolButton *>("ApplicationIcon")->x()<menu->mapTo(chrome,QPoint()).x(),"应用图标没有固定在左上角");
    // 通过实际鼠标事件拖出工具栏；状态序列化须保存浮动窗口，而非仅记下显隐。
    auto mouse=[&](QEvent::Type type,QPoint point,Qt::MouseButton button,Qt::MouseButtons buttons) {QMouseEvent event(type,point,tools->mapToGlobal(point),button,buttons,{});QApplication::sendEvent(tools,&event);};
    QTest::qWait(60);mouse(QEvent::MouseButtonPress,{5,17},Qt::LeftButton,Qt::LeftButton);mouse(QEvent::MouseMove,{80,150},Qt::NoButton,Qt::LeftButton);mouse(QEvent::MouseButtonRelease,{80,150},Qt::LeftButton,{});QTest::qWait(60);check(tools->isFloating(),"拖出模块没有成为浮动工具栏");saved=chrome->save_modules();chrome->reset_modules();QTest::qWait(50);check(!tools->isFloating(),"重置没有重新停靠");chrome->restore_modules(saved);QTest::qWait(50);check(tools->isFloating(),"浮动状态未恢复");chrome->reset_modules();QTest::qWait(50);
    if(native) {
      const auto hwnd=HWND(window.winId());auto *grip=chrome->findChild<QWidget *>("WindowDragArea");const auto point=grip->mapTo(&window,grip->rect().center());POINT physical{qRound(point.x()*window.devicePixelRatioF()),qRound(point.y()*window.devicePixelRatioF())};ClientToScreen(hwnd,&physical);
      check(SendMessageW(hwnd,WM_NCHITTEST,0,MAKELPARAM(physical.x,physical.y))==HTCAPTION,"顶部空白没有保留系统拖动");RECT rect;GetWindowRect(hwnd,&rect);check(SendMessageW(hwnd,WM_NCHITTEST,0,MAKELPARAM(rect.left+1,rect.top+1))==HTTOPLEFT,"窗口边缘无法缩放");
      native_drag(window,functions,toolbar_blank(functions));
      QTest::mouseDClick(functions,Qt::LeftButton,{},toolbar_blank(functions));QTest::qWait(80);check(window.isMaximized(),"双击工具栏空白没有最大化");MONITORINFO info{sizeof(info)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&info);GetClientRect(hwnd,&rect);
      if(rect.right!=info.rcWork.right-info.rcWork.left||rect.bottom!=info.rcWork.bottom-info.rcWork.top) std::cerr<<"client="<<rect.right<<'x'<<rect.bottom<<" work="<<info.rcWork.right-info.rcWork.left<<'x'<<info.rcWork.bottom-info.rcWork.top<<" max="<<window.maximumWidth()<<'x'<<window.maximumHeight()<<" dpi="<<window.devicePixelRatioF()<<'\n';
      check(rect.right==info.rcWork.right-info.rcWork.left&&rect.bottom==info.rcWork.bottom-info.rcWork.top,"最大化覆盖任务栏或裁切客户区");
      native_drag(window,functions,toolbar_blank(functions));
      QTest::mouseClick(chrome->findChild<QToolButton *>("WindowControl1"),Qt::LeftButton);QTest::qWait(80);check(window.isMaximized(),"最大化按钮失败");
      QTest::mouseClick(chrome->findChild<QToolButton *>("WindowControl1"),Qt::LeftButton);QTest::qWait(80);check(!window.isMaximized(),"还原按钮失败");
      QTest::mouseClick(chrome->findChild<QToolButton *>("WindowControl0"),Qt::LeftButton);QTest::qWait(60);check(window.isMinimized(),"最小化按钮失败");window.showNormal();QTest::qWait(60);
      window.screen()->grabWindow(window.winId()).save(argc>1?QString::fromLocal8Bit(argv[1]):QStringLiteral("editor-chrome.png"));
      QTest::mouseClick(chrome->findChild<QToolButton *>("WindowControl2"),Qt::LeftButton);QTest::qWait(40);check(!window.isVisible(),"关闭按钮失败");
    }
    std::cout<<"editor chrome: blank-area drag, controls, module handles, split rows, persistence and native window actions passed\n";return 0;
  } catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
