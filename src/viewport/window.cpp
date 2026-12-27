#include "viewport/window.h"
#include "bench/telemetry.h"
#include <windowsx.h>
#include <stdexcept>
#include <vector>
#include <iostream>
#include <algorithm>
#include <sstream>

// Prefer NVIDIA graphics on Optimus laptops. Windows per-app preferences take precedence.
extern "C" { __declspec(dllexport) DWORD NvOptimusEnablement = 1; }

namespace dfv {
std::string GLContext::failure(const char *operation,DWORD code) {
  std::ostringstream out;
  out<<"OpenGL "<<name_<<" "<<operation<<" 失败; win32="<<code<<" thread="<<GetCurrentThreadId()
     <<" owner="<<owner_<<" depth="<<depth_<<" context="<<context_<<" dc="<<dc_
     <<" current_context="<<wglGetCurrentContext()<<" current_dc="<<wglGetCurrentDC()
     <<" window_valid="<<bool(IsWindow(WindowFromDC(dc_)));
  auto message=out.str();
  {std::lock_guard lock(error_mutex_);if(!failed_) error_=message;failed_=true;}
  if(telemetry_) telemetry_->graphics("wgl_failure",message);
  return message;
}
void GLContext::initialize(HDC dc,HGLRC share) {
  std::lock_guard lock(mutex_);
  if(context_) throw GraphicsError(failure("initialize_existing_context",ERROR_BUSY));
#ifdef DFV_GL_RECOVERY_TEST
  if(fault_==Fault::context_lost) fault_=Fault::none;
  if(fault_==Fault::create_once) {fault_=Fault::none;throw GraphicsError(failure("injected_create",ERROR_NOT_ENOUGH_MEMORY));}
#endif
  dc_=dc;context_=wglCreateContext(dc_);
  if(!context_) throw GraphicsError(failure("wglCreateContext",GetLastError()));
  if(share&&!wglShareLists(share,context_)) {const auto code=GetLastError();auto message=failure("wglShareLists",code);destroy();throw GraphicsError(message);}
  {std::lock_guard error_lock(error_mutex_);error_.clear();failed_=false;}
}
void GLContext::activate() {
  std::unique_lock lock(mutex_);
#ifdef DFV_GL_RECOVERY_TEST
  const auto fault=fault_.load();
  if(fault==Fault::activate_once||fault==Fault::context_lost||fault==Fault::persistent) {
    if(fault==Fault::activate_once) fault_=Fault::none;
    throw GraphicsError(failure("injected_activate",ERROR_BUSY));
  }
#endif
  if(!context_) throw GraphicsError(failure("activate_null_context",ERROR_INVALID_HANDLE));
  if(depth_&&wglGetCurrentContext()!=context_) throw GraphicsError(failure("nested_context_changed",ERROR_INVALID_STATE));
  if(!depth_&&!wglMakeCurrent(dc_,context_)) {const auto code=GetLastError();throw GraphicsError(failure("wglMakeCurrent",code));}
  ++depth_;owner_=GetCurrentThreadId();lock.release();
}
void GLContext::deactivate() noexcept {
  // 调用者仍持有 activate 对应的递归锁；不允许下溢或跨线程解锁。
  if(!depth_||owner_!=GetCurrentThreadId()) {try {failure("unbalanced_release",ERROR_INVALID_STATE);} catch(...) {}return;}
  if(--depth_==0) {
    DWORD code=0;
    if(!wglMakeCurrent(nullptr,nullptr)) code=GetLastError();
#ifdef DFV_GL_RECOVERY_TEST
    if(fault_==Fault::release_once) {fault_=Fault::none;code=ERROR_BUSY;}
#endif
    if(code) {try {failure("wglMakeCurrent_release",code);} catch(...) {failed_=true;}}
    owner_=0;
  }
  mutex_.unlock();
}
bool GLContext::destroy() noexcept {
  try {
    std::lock_guard lock(mutex_);
    if(!context_) return true;
    if(depth_) {failure("destroy_bound_context",ERROR_BUSY);return false;}
    if(wglGetCurrentContext()==context_&&!wglMakeCurrent(nullptr,nullptr)) {failure("release_before_destroy",GetLastError());return false;}
    if(!wglDeleteContext(context_)) {failure("wglDeleteContext",GetLastError());return false;}
    context_=nullptr;dc_=nullptr;return true;
  } catch(...) {return false;}
}

static void pixel_format(HDC dc) {
  PIXELFORMATDESCRIPTOR pfd{};pfd.nSize=sizeof(pfd);pfd.nVersion=1;
  pfd.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;
  pfd.iPixelType=PFD_TYPE_RGBA;pfd.cColorBits=32;pfd.cAlphaBits=8;pfd.cDepthBits=24;pfd.cStencilBits=8;
  const int format=ChoosePixelFormat(dc,&pfd);
  if(!format || !SetPixelFormat(dc,format,&pfd)) throw std::runtime_error("设置 OpenGL pixel format 失败");
}
struct Monitor {HMONITOR handle;MONITORINFOEXW info;};
static BOOL CALLBACK enumerate_monitors(HMONITOR monitor,HDC,LPRECT,LPARAM data) {
  Monitor row{};row.handle=monitor;row.info.cbSize=sizeof(row.info);
  if(GetMonitorInfoW(monitor,&row.info)) reinterpret_cast<std::vector<Monitor> *>(data)->push_back(row);
  return TRUE;
}
Window::Window(int w,int h,bool fullscreen,Telemetry *telemetry,int monitor,HWND parent):telemetry_(telemetry),width(w),height(h),monitor_index(monitor),embedded(parent!=nullptr) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  std::vector<Monitor> monitors;EnumDisplayMonitors(nullptr,nullptr,enumerate_monitors,reinterpret_cast<LPARAM>(&monitors));
  std::sort(monitors.begin(),monitors.end(),[](const Monitor &a,const Monitor &b) {
    const bool ap=a.info.dwFlags&MONITORINFOF_PRIMARY,bp=b.info.dwFlags&MONITORINFOF_PRIMARY;
    return ap!=bp?ap>bp:std::wstring(a.info.szDevice)<std::wstring(b.info.szDevice);
  });
  if(parent || monitor==0) {
    const auto preferred=MonitorFromWindow(parent,MONITOR_DEFAULTTOPRIMARY);
    const auto found=std::find_if(monitors.begin(),monitors.end(),[&](const Monitor &row){return row.handle==preferred;});
    monitor=found==monitors.end()?1:int(found-monitors.begin())+1;
  }
  if(monitor<1 || size_t(monitor)>monitors.size()) throw std::runtime_error("请求的显示器不存在，请检查 --monitor 参数");
  monitor_index=monitor;
  const auto &selected=monitors[monitor-1];const auto area=fullscreen?selected.info.rcMonitor:selected.info.rcWork;
  for(const wchar_t *c=selected.info.szDevice;*c;++c) monitor_device+=char(*c);
  WNDCLASSW cls{};cls.style=CS_OWNDC;cls.lpfnWndProc=procedure;
  cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"DfvCyclesBench";
  cls.hCursor=LoadCursor(nullptr,IDC_ARROW);RegisterClassW(&cls);
  const DWORD style=parent?(WS_CHILD|WS_CLIPSIBLINGS|WS_CLIPCHILDREN):(fullscreen?WS_POPUP:(WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX));
  RECT rect{0,0,w,h};AdjustWindowRect(&rect,style,FALSE);
  const int outer_width=rect.right-rect.left,outer_height=rect.bottom-rect.top;
  if(!parent && (outer_width>area.right-area.left || outer_height>area.bottom-area.top)) throw std::runtime_error("窗口尺寸超出目标显示器，请减小 --width/--height");
  const int left=area.left+(area.right-area.left-outer_width)/2,top=area.top+(area.bottom-area.top-outer_height)/2;
  hwnd=CreateWindowW(cls.lpszClassName,L"DazFastViewer - Cycles",style,parent?0:left,parent?0:top,
                     rect.right-rect.left,rect.bottom-rect.top,parent,nullptr,cls.hInstance,this);
  hidden=CreateWindowW(cls.lpszClassName,L"Cycles render context",WS_POPUP,area.left,area.top,1,1,nullptr,nullptr,cls.hInstance,nullptr);
  prepare_hidden=CreateWindowW(cls.lpszClassName,L"Physics prepare context",WS_POPUP,area.left,area.top,1,1,nullptr,nullptr,cls.hInstance,nullptr);
  if(!hwnd || !hidden || !prepare_hidden) throw std::runtime_error("创建窗口失败");
  if(!parent && MonitorFromWindow(hwnd,MONITOR_DEFAULTTONULL)!=selected.handle) throw std::runtime_error("窗口未位于指定显示器，拒绝显示");
  dc=GetDC(hwnd);render_dc=GetDC(hidden);prepare_dc=GetDC(prepare_hidden);pixel_format(dc);pixel_format(render_dc);pixel_format(prepare_dc);
  present_context.diagnostics(telemetry_,"present");render_context.diagnostics(telemetry_,"upload");prepare_context.diagnostics(telemetry_,"prepare");
  recreate_contexts();
  ShowWindow(hwnd,SW_SHOWNOACTIVATE);
  SetWindowPos(hwnd,HWND_TOP,parent?0:left,parent?0:top,outer_width,outer_height,SWP_NOACTIVATE);
  std::cout<<"Window monitor "<<monitor<<" "<<monitor_device<<" at "<<left<<","<<top<<" client "<<w<<"x"<<h<<std::endl;
  SetTimer(hwnd,1,16,nullptr);moved_=GetTickCount64();publish();
}
Window::~Window() {
  prepare_context.destroy();render_context.destroy();present_context.destroy();
  if(prepare_hidden) {ReleaseDC(prepare_hidden,prepare_dc);DestroyWindow(prepare_hidden);}
  if(hidden) {ReleaseDC(hidden,render_dc);DestroyWindow(hidden);}
  if(hwnd) {ReleaseDC(hwnd,dc);DestroyWindow(hwnd);}
}
void Window::publish() {
  ++camera.epoch;camera.input_seconds=now();
  if(!camera.navigating||micro_skin.load()) camera.preview_until=camera.input_seconds+.15;
  if(telemetry_) {Frame frame;frame.epoch=camera.epoch;telemetry_->event("camera_input",frame);}
  mailbox.publish(camera);
  if(input_changed)input_changed();
}
void Window::recreate_contexts() {
  const bool prepare_destroyed=prepare_context.destroy(),render_destroyed=render_context.destroy(),present_destroyed=present_context.destroy();
  if(!prepare_destroyed||!render_destroyed||!present_destroyed) throw GraphicsError("旧 OpenGL 上下文未能安全释放；"+render_context.error()+" "+present_context.error()+" "+prepare_context.error());
  if(!IsWindow(hwnd)||!IsWindow(hidden)||!IsWindow(prepare_hidden)||WindowFromDC(dc)!=hwnd||WindowFromDC(render_dc)!=hidden||WindowFromDC(prepare_dc)!=prepare_hidden)
    throw GraphicsError("OpenGL 视口窗口或设备上下文已失效，需要重新打开窗口");
  try {
    // 在任一共享 context 被工作线程使用之前建立共享组，避免 wglShareLists 的忙碌错误。
    present_context.initialize(dc);render_context.initialize(render_dc,present_context.handle());prepare_context.initialize(prepare_dc,present_context.handle());
    {GLContext::Binding binding(present_context);}
    {GLContext::Binding binding(render_context);}
    {GLContext::Binding binding(prepare_context);}
    check_graphics();
  } catch(...) {prepare_context.destroy();render_context.destroy();present_context.destroy();throw;}
  if(telemetry_) telemetry_->graphics("contexts_created","present 与 upload 共享上下文已创建并验证");
}
void Window::check_graphics() const {
  if(present_context.failed()) throw GraphicsError(present_context.error());
  if(render_context.failed()) throw GraphicsError(render_context.error());
  if(prepare_context.failed()) throw GraphicsError(prepare_context.error());
}
void Window::swap() {
  if(!SwapBuffers(dc)) {
    const auto code=GetLastError();const auto message="SwapBuffers 失败; win32="+std::to_string(code)+" thread="+std::to_string(GetCurrentThreadId());
    if(telemetry_) telemetry_->graphics("swap_failure",message);throw GraphicsError(message);
  }
}
void Window::update_navigation() {
  const bool previous=camera.navigating;
  camera.navigating=dragging_||middle_dragging_||back_dragging_||std::any_of(std::begin(keys_),std::end(keys_),[](bool k){return k;});
  mailbox.publish(camera);
  if(previous!=camera.navigating&&input_changed)input_changed();
}
bool Window::inside(int x,int y) const {
  RECT rect{};GetClientRect(hwnd,&rect);return PtInRect(&rect,POINT{x,y})!=0;
}
bool Window::side_combo(WPARAM buttons) const {
  if((LOWORD(buttons)&~MK_XBUTTON1)||dragging_||middle_dragging_||std::any_of(std::begin(keys_),std::end(keys_),[](bool k){return k;})) return true;
  for(int key=VK_BACK;key<256;++key) if(GetKeyState(key)&0x8000) return true;
  return false;
}
void Window::capture_pointer(HWND owner) {
  if(!automated_pointer){SetFocus(owner);SetCapture(owner);}
}
void Window::release_navigation_capture() {
  update_navigation();
  if(!dragging_&&!middle_dragging_&&!back_pressed_&&GetCapture()==hwnd) ReleaseCapture();
}
void Window::cancel_pose() {
  {
    std::lock_guard lock(pose_mutex_);
    if(!pose_pointer_.held)return;
    pose_pointer_.held=false;pose_pointer_.cancelled=true;++pose_pointer_.revision;
  }
  if(input_changed)input_changed();
}
void Window::poll() {
  MSG msg{};
  while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {TranslateMessage(&msg);DispatchMessageW(&msg);}
}
LRESULT CALLBACK Window::procedure(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
  auto *self=reinterpret_cast<Window *>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
  if(msg==WM_NCCREATE) {
    self=static_cast<Window *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
    SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
  }
  if(!self) return DefWindowProcW(hwnd,msg,w,l);
  if(hwnd==self->hwnd&&self->overlay_input&&
     ((msg>=WM_MOUSEFIRST&&msg<=WM_MOUSELAST)||msg==WM_MOUSEHOVER||msg==WM_MOUSELEAVE||
      msg==WM_CAPTURECHANGED||msg==WM_CANCELMODE||msg==WM_KILLFOCUS)){
    if(self->overlay_input(hwnd,msg,w,l)){
      if(msg==WM_LBUTTONDOWN)self->capture_pointer(hwnd);
      return 0;
    }
  }
  switch(msg) {
    case WM_LBUTTONDOWN: {
      self->back_click_=false;self->capture_pointer(hwnd);
      {
        std::lock_guard lock(self->pose_mutex_);auto &p=self->pose_pointer_;++p.serial;++p.revision;p.selection=self->pose_selection;
        p.start_x=p.x=GET_X_LPARAM(l);p.start_y=p.y=GET_Y_LPARAM(l);p.held=true;p.moved=p.cancelled=false;
        p.depth_steps=0;
        p.input_seconds=now();
        p.modified=(w&(MK_CONTROL|MK_SHIFT|MK_RBUTTON|MK_MBUTTON))||(GetKeyState(VK_MENU)&0x8000);
      }
      if(self->input_changed)self->input_changed();
      return 0;
    }
    case WM_LBUTTONUP: {
      bool cancelled;{std::lock_guard lock(self->pose_mutex_);auto &p=self->pose_pointer_;p.x=GET_X_LPARAM(l);p.y=GET_Y_LPARAM(l);p.held=false;cancelled=p.cancelled;++p.revision;}
      self->click_x=GET_X_LPARAM(l);self->click_y=GET_Y_LPARAM(l);self->pointer_toggle=self->click_toggle=(w&MK_CONTROL)!=0;if(!cancelled) ++self->clicks;
      if(self->input_changed)self->input_changed();
      if(GetCapture()==hwnd) ReleaseCapture();return 0;
    }
    case WM_MOUSELEAVE:if(!self->automated_pointer) {self->back_click_=false;self->pointer_x=-1;self->pointer_y=-1;}return 0;
    case WM_CLOSE:self->close=true;return 0;
    case WM_KEYDOWN:
      if(w=='S'&&(self->pointer_toggle||(GetKeyState(VK_CONTROL)&0x8000))&&!(GetKeyState(VK_SHIFT)&0x8000)&&!(GetKeyState(VK_MENU)&0x8000)) {
        self->cancel_pose();self->keys_[2]=false;self->update_navigation();if(!(l&(1LL<<30))&&self->save_requested)self->save_requested();return 0;
      }
      if(w==VK_DELETE&&!(GetKeyState(VK_CONTROL)&0x8000)&&!(GetKeyState(VK_SHIFT)&0x8000)&&!(GetKeyState(VK_MENU)&0x8000)) {
        self->cancel_pose();if(!(l&(1LL<<30))&&self->delete_requested)self->delete_requested();return 0;
      }
      if((self->pointer_toggle||(GetKeyState(VK_CONTROL)&0x8000))&&!(GetKeyState(VK_MENU)&0x8000)&&(w=='Z'||w=='Y')) {
        self->cancel_pose();if(self->history_requested)self->history_requested(w=='Y'||(GetKeyState(VK_SHIFT)&0x8000));return 0;
      }
      if(w=='D'&&self->pointer_toggle&&!(GetKeyState(VK_SHIFT)&0x8000)&&!(GetKeyState(VK_MENU)&0x8000)) {
        self->cancel_pose();self->keys_[3]=false;self->update_navigation();if(!(l&(1LL<<30))) ++self->ground_requests;return 0;
      }
      if(w==VK_ESCAPE) self->cancel_pose();
      if(w==VK_CONTROL||w==VK_SHIFT||w==VK_MENU) self->cancel_pose();
      self->back_click_=false;
      if(w==VK_CONTROL) {self->pointer_toggle=true;std::fill(std::begin(self->keys_),std::end(self->keys_),false);}
      if(w==VK_ESCAPE&&!self->embedded) self->close=true;
      if(w=='F'&&!self->back_pressed_&&!(l&(1LL<<30))) {
        if(self->micro_skin&&self->micro_focus&&(GetKeyState(VK_SHIFT)&0x8000))self->micro_focus();
        else ++self->focus_requests;
      }
      for(int i=0;i<6;++i) if(w=="WASDQE"[i]) self->keys_[i]=!self->pointer_toggle&&!(GetKeyState(VK_CONTROL)&0x8000);
      self->update_navigation();return 0;
    case WM_KEYUP:
      if(w==VK_CONTROL) self->pointer_toggle=false;
      for(int i=0;i<6;++i) if(w=="WASDQE"[i]) self->keys_[i]=false;
      self->update_navigation();return 0;
    case WM_SYSKEYDOWN:self->cancel_pose();self->back_click_=false;break;
    case WM_MOUSEHWHEEL:self->back_click_=false;return 0;
    case WM_SETFOCUS:self->pointer_toggle=(GetKeyState(VK_CONTROL)&0x8000)!=0;return 0;
    case WM_KILLFOCUS:
    case WM_CANCELMODE:
      self->cancel_pose();
      if(self->telemetry_) self->telemetry_->event(msg==WM_KILLFOCUS?"viewport_focus_lost":"viewport_cancel_input");
      std::fill(std::begin(self->keys_),std::end(self->keys_),false);
      self->pointer_toggle=false;
      self->dragging_=self->middle_dragging_=self->back_pressed_=self->back_dragging_=self->back_click_=false;
      self->camera.preview_until=0;self->update_navigation();
      if(GetCapture()==hwnd) ReleaseCapture();return 0;
    case WM_CAPTURECHANGED:
      self->cancel_pose();
      if(self->telemetry_) self->telemetry_->event("viewport_capture_changed");
      self->dragging_=self->middle_dragging_=self->back_pressed_=self->back_dragging_=self->back_click_=false;
      self->update_navigation();return 0;
    case WM_TIMER: {
      const auto now=GetTickCount64();const float seconds=std::min(float(now-self->moved_)*.001f,.1f);self->moved_=now;
      if((self->automated_pointer||GetFocus()==hwnd)&&!self->pointer_toggle&&!(GetKeyState(VK_CONTROL)&0x8000)&&std::any_of(std::begin(self->keys_),std::end(self->keys_),[](bool k){return k;})) {
        self->camera.move(float(self->keys_[0])-self->keys_[2],float(self->keys_[3])-self->keys_[1],float(self->keys_[5])-self->keys_[4],seconds,(GetKeyState(VK_SHIFT)&0x8000)!=0,self->fly_speed);self->publish();
      }return 0;
    }
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
      self->cancel_pose();
      self->back_click_=false;
      if(!self->inside(GET_X_LPARAM(l),GET_Y_LPARAM(l))) return 0;
      self->capture_pointer(hwnd);if(msg==WM_RBUTTONDOWN) self->dragging_=true;else self->middle_dragging_=true;
      self->update_navigation();self->last_x_=GET_X_LPARAM(l);self->last_y_=GET_Y_LPARAM(l);return 0;
    case WM_RBUTTONUP:self->dragging_=false;self->release_navigation_capture();return 0;
    case WM_MBUTTONUP:self->middle_dragging_=false;self->release_navigation_capture();return 0;
    case WM_XBUTTONDOWN:
      if(GET_XBUTTON_WPARAM(w)!=XBUTTON1) {self->back_click_=false;return TRUE;}
      if(!self->inside(GET_X_LPARAM(l),GET_Y_LPARAM(l))) return TRUE;
      self->capture_pointer(hwnd);self->back_pressed_=true;self->back_dragging_=false;self->back_click_=!self->side_combo(w);
      if(self->telemetry_) self->telemetry_->event(self->back_click_?"side_press_candidate":"side_press_combination");
      self->back_x_=self->last_x_=GET_X_LPARAM(l);self->back_y_=self->last_y_=GET_Y_LPARAM(l);
      return TRUE;
    case WM_XBUTTONUP: {
      if(GET_XBUTTON_WPARAM(w)!=XBUTTON1) return TRUE;
      const int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
      if(self->telemetry_) self->telemetry_->event(!self->back_pressed_?"side_release_without_press":self->back_dragging_?"side_release_drag":!self->back_click_?"side_release_cancelled":self->side_combo(w)?"side_release_combination":!self->inside(x,y)?"side_release_outside":"side_release_click_candidate");
      const bool click=self->back_pressed_&&self->back_click_&&!self->back_dragging_&&!self->side_combo(w)&&self->inside(x,y)&&
        std::abs(x-self->back_x_)<GetSystemMetrics(SM_CXDRAG)&&std::abs(y-self->back_y_)<GetSystemMetrics(SM_CYDRAG);
      self->back_pressed_=self->back_dragging_=self->back_click_=false;self->release_navigation_capture();
      if(click) ++self->focus_requests;return TRUE;
    }
    case WM_MOUSEMOVE: {
      bool dragging_pose=false;
      {
        std::lock_guard lock(self->pose_mutex_);auto &p=self->pose_pointer_;
        if(p.held){
          p.x=GET_X_LPARAM(l);p.y=GET_Y_LPARAM(l);p.input_seconds=now();++p.revision;
          dragging_pose=true;
          p.moved|=std::abs(p.x-p.start_x)>=GetSystemMetrics(SM_CXDRAG)||std::abs(p.y-p.start_y)>=GetSystemMetrics(SM_CYDRAG);
        }
      }
      if(dragging_pose&&self->input_changed)self->input_changed();
      self->pointer_x=GET_X_LPARAM(l);self->pointer_y=GET_Y_LPARAM(l);
      self->pointer_toggle=(w&MK_CONTROL)!=0;
      {TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT),TME_LEAVE,hwnd,0};TrackMouseEvent(&track);}
      if(self->dragging_||self->middle_dragging_||self->back_pressed_) {
        const int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
        if(!self->inside(x,y)) {self->back_click_=false;self->last_x_=x;self->last_y_=y;return 0;}
        if(self->back_pressed_) {
          if(self->side_combo(w)) {if(self->back_click_&&self->telemetry_) self->telemetry_->event("side_move_combination");self->back_click_=false;}
          if(!self->back_dragging_&&(std::abs(x-self->back_x_)>=GetSystemMetrics(SM_CXDRAG)||std::abs(y-self->back_y_)>=GetSystemMetrics(SM_CYDRAG))) {
            self->back_dragging_=true;self->back_click_=false;self->update_navigation();
          }
        }
        const float dx=float(x-self->last_x_),dy=float(y-self->last_y_);
        if(self->back_dragging_||(self->dragging_&&(w&MK_CONTROL))) self->camera.look(dx,dy);
        else if(self->middle_dragging_||(self->dragging_&&(w&MK_SHIFT))) self->camera.pan(dx,dy);
        else if(self->dragging_) self->camera.orbit(dx,dy);
        else return 0;
        self->last_x_=x;self->last_y_=y;if(dx||dy) self->publish();
      }
      return 0;
    }
    case WM_MOUSEWHEEL: {
      self->back_click_=false;
      POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ScreenToClient(hwnd,&p);
      if(self->inside(p.x,p.y)) {
        {
          std::unique_lock lock(self->pose_mutex_);auto &pointer=self->pose_pointer_;
          // 和平面移动一样先记录输入，由渲染线程按按下时的选择身份决定是否启动 IK。
          // 不等待求解器确认，避免快速的按下+滚轮先移动相机并使这次拖动失效。
          if(pointer.held&&!pointer.cancelled&&!pointer.modified&&(w&MK_LBUTTON)&&
             !(w&(MK_CONTROL|MK_SHIFT|MK_RBUTTON|MK_MBUTTON))&&!(GetKeyState(VK_MENU)&0x8000)) {
            const auto delta=GET_WHEEL_DELTA_WPARAM(w);
            if(delta) {pointer.depth_steps+=double(delta)/WHEEL_DELTA;pointer.x=p.x;pointer.y=p.y;pointer.input_seconds=now();++pointer.revision;}
            lock.unlock();
            if(delta&&self->input_changed)self->input_changed();
            return 0;
          }
        }
        self->camera.dolly(float(GET_WHEEL_DELTA_WPARAM(w))/WHEEL_DELTA,self->micro_skin.load());self->publish();
      }return 0;
    }
    case WM_SIZE:
      self->minimized=w==SIZE_MINIMIZED;
      if(w!=SIZE_MINIMIZED && (LOWORD(l)!=self->width || HIWORD(l)!=self->height)) self->size_changed=true;
      return 0;
  }
  return DefWindowProcW(hwnd,msg,w,l);
}
}
