#pragma once
#include "liquid/document.h"
#include "runtime/geometry_key.h"
#include "runtime/physics_settings.h"
#include <future>
#include <mutex>
#include <thread>

namespace dfv::liquid {
inline bool same_history(System a,System b) {
  a.frames=b.frames;a.smooth_surface=b.smooth_surface;
  for(auto &v:a.sources)if(v.emitter())v.enabled=true;
  for(auto &v:b.sources)if(v.emitter())v.enabled=true;
  return a==b;
}
struct Display {
  uint64_t frame=0;
  bool busy=false,needs_reset=false;
  std::string error;
  std::shared_ptr<const ir::Mesh> mesh;
  bool smooth_surface=true;
};
class Session {
  std::shared_ptr<const State> state_;
  std::optional<System> recipe_;
  uint64_t geometry_=0;
  mutable std::mutex mutex_;
  Display display_;
  std::map<std::string,bool> outlets_;
  std::jthread worker_;
  struct SurfaceFrame {std::shared_ptr<const State> state;double spacing=0;ir::Transform inverse;};
  SurfaceFrame displayed_input_;
  bool requested_surface_=true;
  void publish(SurfaceFrame input,std::stop_token token) {
    bool smooth;{std::lock_guard lock(mutex_);smooth=requested_surface_;}
    auto mesh=std::make_shared<ir::Mesh>(surface(*input.state,input.spacing,input.inverse,smooth));
    std::lock_guard lock(mutex_);
    if(token.stop_requested())return;
    display_.mesh=std::move(mesh);display_.frame=input.state->frame;display_.smooth_surface=smooth;
    displayed_input_=std::move(input);
  }
  template<class Job>
  void launch(Job job) {
    {std::lock_guard lock(mutex_);display_.busy=true;}
    worker_=std::jthread([this,job=std::move(job)](std::stop_token token)mutable{
      try {
        job(token);
        // 最后一张网格生成时也允许改外观。结束与检查请求使用同一把锁。
        for(;;) {
          {std::lock_guard lock(mutex_);
            if(token.stop_requested()||!display_.mesh||display_.smooth_surface==requested_surface_){display_.busy=false;return;}}
          publish(displayed_input_,token);
        }
      }catch(const std::exception &e){
        std::lock_guard lock(mutex_);if(!token.stop_requested())display_.error=e.what();display_.busy=false;
      }
    });
  }
public:
  Display display() const {std::lock_guard lock(mutex_);return display_;}
  std::optional<State> checkpoint() const {std::lock_guard lock(mutex_);if(display_.busy||!state_)return {};return *state_;}
  void stop() {worker_.request_stop();if(worker_.joinable())worker_.join();}
  ~Session(){stop();}
  void surface_style(bool smooth) {
    {std::lock_guard lock(mutex_);requested_surface_=smooth;
      if(display_.busy||!display_.mesh||display_.smooth_surface==smooth)return;}
    launch([this](std::stop_token token){publish(displayed_input_,token);});
  }
  void outlets(const System &s){std::lock_guard lock(mutex_);outlets_.clear();for(const auto &source:s.sources)if(source.emitter())outlets_.emplace(source.id,source.enabled);}
  void start(System recipe,runtime::PhysicsOptions environment,std::future<Inputs> inputs,int count,bool reset) {
    if(!reset&&display().busy)return;
    stop();
    outlets(recipe);
    {std::lock_guard lock(mutex_);requested_surface_=recipe.smooth_surface;display_.error.clear();}
    launch([this,recipe=std::move(recipe),environment,inputs=std::move(inputs),count,reset](std::stop_token token)mutable{
        while(inputs.wait_for(std::chrono::milliseconds(15))!=std::future_status::ready)if(token.stop_requested())break;
        if(!token.stop_requested()){
          auto scene=inputs.get();
          runtime::GeometryKey key;key.add(scene.world);key.add(uint64_t(environment.ground));key.add(environment.ground_height);key.add(environment.gravity);
          for(const auto &v:scene.obstacles){key.add(v.world);key.add(uint64_t(v.mesh.subdivision.level));key.points(v.mesh.positions);key.topology(v.mesh);}
          if(!reset&&state_&&state_->frame&&(key.value!=geometry_||!same_history(*recipe_,recipe))){
            std::lock_guard lock(mutex_);display_.needs_reset=true;
            throw std::runtime_error("物理输入已改变，请重置后重算");
          }
          auto bounds=boundaries(scene,environment.ground,environment.ground_height,environment.gravity);
          Solver solver(bounds,recipe.particle_spacing());
          const bool initialize=reset||!state_||state_->frame==0;
          const auto inverse=ir::inverse(scene.world);
          if(initialize)state_=std::make_shared<State>(initial_state(recipe,scene.world));
          geometry_=key.value;recipe_=recipe;
          {std::lock_guard lock(mutex_);display_.needs_reset=false;}
          using Clock=std::chrono::steady_clock;
          auto last=Clock::now();
          const Clock::duration minimum=std::chrono::milliseconds(100);
          auto interval=minimum;
          auto show=[&]{
            const auto start=Clock::now();
            publish({state_,recipe.particle_spacing(),inverse},token);
            last=Clock::now();
            // 密集液面耗时较高时减少中间预览，首帧与批次末帧始终提交。
            interval=std::max(minimum,(last-start)*6);
          };
          if(initialize)show();
          for(int i=0;i<count&&!token.stop_requested();++i){
            {std::lock_guard lock(mutex_);for(auto &source:recipe.sources)if(source.emitter())source.enabled=outlets_.at(source.id);}
            auto next=std::make_shared<State>(*state_);
            solver.advance(*next,recipe,scene.world,[&]{return token.stop_requested();});
            state_=std::move(next);
            if(i==0||i+1==count||Clock::now()-last>=interval)show();
          }
        }
    });
  }
};
}
