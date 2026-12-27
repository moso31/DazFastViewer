#include "bench/camera.h"
#include "viewport/navigation.h"
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>
#include <stdexcept>

static void require(bool value,const char *message) {if(!value) throw std::runtime_error(message);}
int main() {
  try {
    {
      dfv::NavigationSwitch mode;
      dfv::CameraState v;v.input_seconds=2;
      require(!mode.update(v,2.004,false)&&!mode.update(v,2.008,true),"光追及时响应时不应切换");
      v.input_seconds=3;
      require(!mode.update(v,3.001,false),"首条输入没有留出光追时间");
      v.input_seconds=3.009;
      require(mode.update(v,3.011,false),"连续输入重置了首帧截止时间");
      require(mode.update(v,3.016,true),"移动中短暂追上时照明闪烁");
      require(mode.update(v,3.1,false),"停稳但尚未追上时丢弃实时画面");
        require(!mode.update(v,3.17,true)&&!mode.waiting,"光追接回后状态没有清空");
        v.input_seconds=3.45;v.navigating=true;
        require(mode.coalesce(v,3.451)&&mode.update(v,3.451,false),"短暂停顿后续拖重新等待光追");
        require(mode.update(v,3.7,true),"鼠标尚未松开时提前交回光追");
        v.navigating=false;
        require(!mode.update(v,3.71,true)&&!mode.update(v,3.8,true),"静止期间反复接管");
        v.input_seconds=4.8;
        require(!mode.coalesce(v,4.801)&&!mode.update(v,4.801,false),"停稳后没有重新尝试快速光追");
        require(mode.coalesce(v,4.801,true)&&mode.update(v,4.802,false,true),"已知场景同步阻塞时仍在等待");
        require(!mode.coalesce(v,4.96,true)&&mode.settled(v,4.96),"实时接管阻止了停稳后的光追提交");
        require(!mode.update(v,4.96,true),"人群停稳后没有交回光追");
      dfv::NavigationRim rim;
      v.navigating=true;
      require(!rim.advance(v,4.1),"连续移动时不应累积轮廓光");
      v.navigating=false;v.input_seconds=5;
      require(!rim.advance(v,5.035)&&rim.advance(v,5.042)&&!rim.advance(v,5.044),"停稳窗口或采样间隔错误");
      float energy=rim.weight();
      for(int i=1;i<dfv::NavigationRim::limit;++i){
        require(rim.advance(v,5.042+i*.020),"停稳后没有继续采样");
        const float next=energy*(1-rim.weight())+rim.weight();
        require(next>energy&&next<=.334f,"轮廓光累积超出交接亮度");energy=next;
      }
      require(!rim.advance(v,6)&&std::abs(energy-1.f/3)<1.e-5f,"等待光追期间轮廓光没有停止累积");
    }
    dfv::CameraMailbox mailbox;
    std::atomic<bool> finished=false;
    std::jthread producer([&] {
      for(uint64_t i=2;i<=1001;++i) {dfv::CameraState s;s.epoch=i;s.target.x=float(i);mailbox.publish(s);}
      finished=true;
    });
    uint64_t previous=0;
    do {
      const auto s=mailbox.latest();
      require(s.epoch>=previous,"相机版本倒退");previous=s.epoch;
      if(s.epoch>1) require(s.target.x==float(s.epoch),"读到了撕裂的相机快照");
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } while(!finished.load());
    producer.join();
    require(mailbox.latest().epoch==1001,"消费者停顿后没有取得最新状态");
    dfv::CameraState camera;
    camera.navigating=true;
    require(camera.needs_preview(camera.epoch,1000),"持续按键或右键不能因超时恢复完整渲染");
    camera.navigating=false;camera.preview_until=.15;
    require(camera.needs_preview(camera.epoch,.1),"滚轮静止窗口内应保持预览");
    require(!camera.needs_preview(camera.epoch,.2),"输入停止后应恢复完整渲染");
    require(camera.needs_preview(camera.epoch-1,1000),"延迟处理的滚轮或聚焦也必须先输出预览");
    const auto origin=camera.eye();const auto target=camera.target;
    camera.look(40,-20);
    const auto moved=camera.eye()-origin;
    require(std::abs(moved.x)+std::abs(moved.y)+std::abs(moved.z)<.00001f,"第一人称转头改变了相机位置");
    require(std::abs(camera.target.x-target.x)>.01f,"第一人称转头没有改变观察方向");
    camera.look(0,10000);
    const auto rotated=camera.eye()-origin;
    require(std::abs(rotated.x)+std::abs(rotated.y)+std::abs(rotated.z)<.00001f,"连续俯仰改变了第一人称位置");
    for(bool head:{false,true})for(float direction:{-1.f,1.f}){
      dfv::CameraState c;c.pitch=c.yaw=0;c.distance=.0002f;
      const auto eye=c.eye(),centre=c.target;
      auto turn=[&](float dx,float dy){if(head)c.look(dx,dy);else c.orbit(dx,dy);};
      const float quarter=direction*std::numbers::pi_v<float>/.01f;
      turn(0,quarter);require(c.forward().z*direction<-.99999f,"俯仰未能到达极点");
      const auto pole=c.matrix();turn(0,direction);const auto beyond=c.matrix();
      require(c.forward().y<0&&pole[0]*beyond[0]>.99f,"经过极点时翻转或锁住");
      turn(0,3*quarter-direction);
      require(c.forward().y>.99999f&&c.right_axis().x>.99999f,"完整一圈未回到原方位");
      const auto drift=head?c.eye()-eye:c.target-centre;
      require(std::abs(drift.x)+std::abs(drift.y)+std::abs(drift.z)<2.e-6f,"转动中心漂移");
      turn(0,quarter);const auto right=c.right_axis();turn(20,0);
      require(std::abs(c.right_axis().x-right.x)<1.e-6f,"极点横拖引入侧滚");
      turn(0,.25f*quarter);turn(20,0);
      require(c.forward().x>.03f&&c.right_axis().z==0,"过顶后横拖反向或引入侧滚");
      const auto f=c.forward();c.roll=.8f;c.level();
      const auto change=c.forward()-f;
      require(c.roll==0&&std::cos(c.pitch)>0&&std::abs(change.x)+std::abs(change.y)+std::abs(change.z)<1.e-6f,
              "回正改变了视线方向或仍然倒置");
    }
    dfv::CameraState tiny;tiny.target={0,0,1.5f};tiny.distance=.0002f;
    for(int i=0;i<200;++i)tiny.move(0,0,1,.005f,false,.0001f);
    require(std::abs(tiny.target.z-1.500005f)<1.3e-7f,"极慢移动未累计亚像素位移");
    const auto before_move=camera.eye();camera.move(1,1,0,.1f);
    const auto after_move=camera.eye()-before_move;
    require(std::abs(after_move.x)+std::abs(after_move.y)+std::abs(after_move.z)>.01f,"第一人称转头后 WASD 未移动");
    for(int i=0;i<10000;++i) {camera.orbit(0.3f,1);camera.dolly(i%2?2:-2);
      require(camera.roll==0&&camera.right_axis().z==0,"连续斜拖累积了侧滚");}
    const auto m=camera.matrix();
    for(float v:m) require(std::isfinite(v),"相机矩阵出现非有限值");
    for(int i=0;i<3;++i) for(int j=0;j<3;++j) {
      float dot=0;for(int k=0;k<3;++k) dot+=m[k*4+i]*m[k*4+j];
      require(std::abs(dot-(i==j?1.0f:0.0f))<0.0001f,"相机坐标系不正交");
    }
    std::cout<<"latest snapshot / coherent epoch / stable camera basis: PASS\n";
    return 0;
  } catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
