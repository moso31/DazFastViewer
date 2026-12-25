#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <numbers>

namespace dfv {
struct Vec3 {
  float x{}, y{}, z{};
  Vec3 operator+(Vec3 b) const { return {x+b.x,y+b.y,z+b.z}; }
  Vec3 operator-(Vec3 b) const { return {x-b.x,y-b.y,z-b.z}; }
  Vec3 operator*(float s) const { return {x*s,y*s,z*s}; }
};
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline Vec3 normalized(Vec3 a) {
  const float length=std::sqrt(a.x*a.x+a.y*a.y+a.z*a.z);
  return a*(1.0f/std::max(length,1e-8f));
}
struct CameraState {
  Vec3 target{0,0,1};
  float yaw=0.5f, pitch=0.28f, distance=12.0f;
  uint64_t epoch=1;
  double input_seconds=0;
  bool navigating=false;
  double preview_until=0;
  float roll=0;
  // 小于单精度位置分辨率的键盘位移保留到下一帧。
  Vec3 move_remainder{},last_move_target{};
  // 新视角至少先呈现一帧预览；持续输入期间不能提前恢复完整采样。
  bool needs_preview(uint64_t applied_epoch,double seconds) const {
    return navigating || seconds<preview_until || epoch!=applied_epoch;
  }
  Vec3 forward() const {return {-std::sin(yaw)*std::cos(pitch),std::cos(yaw)*std::cos(pitch),-std::sin(pitch)};}
  Vec3 eye() const {return target-forward()*distance;}
  Vec3 right_axis() const {
    const Vec3 r{std::cos(yaw),std::sin(yaw),0};
    return r*std::cos(roll)+cross(r,forward())*std::sin(roll);
  }
  // Cycles 相机局部 +Z 指向视线方向，局部 +Y 向上。
  std::array<float,12> matrix() const {
    const Vec3 origin=eye(),f=forward(),right=right_axis(),up=cross(right,f);
    return {right.x,up.x,f.x,origin.x,
            right.y,up.y,f.y,origin.y,
            right.z,up.z,f.z,origin.z};
  }
  // 聚焦时把倒置的角度换到同一视线的正立表示，兼容旧场景保存的滚转。
  void level() {
    constexpr float pi=std::numbers::pi_v<float>;
    roll=0;pitch=std::remainder(pitch,2*pi);
    if(std::abs(pitch)>pi*.5f){
      pitch=std::copysign(pi,pitch)-pitch;
      yaw=std::remainder(yaw+pi,2*pi);
    }
  }
  void orbit(float dx,float dy) {
    // 水平绕世界竖轴，俯仰绕水平右轴。保留越过极点后的俯仰角，
    // 在正上、正下附近逐渐消除只会让画面自转的水平输入。
    constexpr float turn=2*std::numbers::pi_v<float>;
    if(roll!=0)level();
    const float horizontal=std::cos(pitch);
    if(dx!=0&&std::abs(horizontal)>1.e-6f)
      yaw=std::remainder(yaw-dx*.005f*std::clamp(horizontal/.10f,-1.f,1.f),turn);
    pitch=std::remainder(pitch+dy*.005f,turn);
  }
  void look(float dx,float dy) {
    const Vec3 origin=eye();orbit(dx,dy);target=origin+forward()*distance;
  }
  void pan(float dx,float dy) {
    const Vec3 right=right_axis();
    target=target+right*(-dx*distance*0.001f)+cross(right,forward())*(dy*distance*0.001f);
  }
  void move(float ahead,float right,float up,float seconds,bool fast=false,float speed=1) {
    const float length=std::sqrt(ahead*ahead+right*right+up*up);
    if(length==0)return;
    if(target.x!=last_move_target.x||target.y!=last_move_target.y||target.z!=last_move_target.z)move_remainder={};
    const Vec3 delta=(forward()*ahead+right_axis()*right+Vec3{0,0,up})*
      (std::max(.05f,distance*.6f)*seconds*(fast?4.f:1.f)*speed/length)+move_remainder;
    const auto old=target;last_move_target=target=old+delta;move_remainder=delta-(target-old);
  }
  void dolly(float ticks,bool macro=false) {
    distance=float(std::clamp(double(distance)*std::exp(-double(ticks)*.12),macro?.00015:.01,1e12));
  }
};
class CameraMailbox {
  std::mutex mutex_;
  CameraState latest_;
public:
  void publish(CameraState state) { std::lock_guard lock(mutex_); latest_=state; }
  CameraState latest() { std::lock_guard lock(mutex_); return latest_; }
};
}
