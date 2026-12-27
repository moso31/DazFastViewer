#pragma once
#include "bench/camera.h"

namespace dfv {
// 以第一次未响应的输入开始计时，后续鼠标消息不能延后截止时间。
// 预留一部分 60 Hz 帧预算给光栅和交换。接管后合并相机输入，避免交替显示两种照明。
struct NavigationSwitch {
  static constexpr double grace=.010,settle=.040,release=.150,retry=1.;
  double waiting=0,retry_after=0;
  bool active=false;
  // 短暂停顿后续拖沿用上一次的选择。长时间停稳后重试光追，
  // 以便从复杂的视角转向开阔地时恢复快速光追。
  bool coalesce(const CameraState &camera,double time,bool urgent=false) const {
    return (active||urgent||time<retry_after)&&(camera.navigating||time-camera.input_seconds<release);
  }
  bool settled(const CameraState &camera,double time) const {
    return active&&!camera.navigating&&time-camera.input_seconds>=release;
  }
  bool update(const CameraState &camera,double time,bool current,bool urgent=false){
    if(camera.input_seconds<=0){*this={};return false;}
    if(current&&(!active||settled(camera,time))){
      if(active)retry_after=time+retry;
      waiting=0;active=false;return false;
    }
    if(!waiting)waiting=camera.input_seconds;
    active=active||urgent||time<retry_after||time-waiting>=grace;
    return active;
  }
};

// 运动帧不叠加轮廓光。同一机位停稳后，按实际完成的采样次数补充，
// 光追先到则立即交接，卡顿后也不在一帧内追补多次。
struct NavigationRim {
  static constexpr int limit=4;
  int count=0;
  double last=0;
  bool advance(const CameraState &camera,double time){
    if(camera.navigating||time-camera.input_seconds<NavigationSwitch::settle||
       count>=limit||(count&&time-last<1./60))return false;
    ++count;last=time;return true;
  }
  // 运动帧占 8 份权重。四个方向都完成时只恢复三分之一，之后由 Cycles 继续采样。
  float weight()const{return 1.f/(8+count);}
};
}
