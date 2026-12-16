#pragma once
#include "crowd/solver.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace dfv::crowd {
// 工作线程只保留最近一个可显示帧。主线程消费慢时不累计网格或历史帧。
class Session {
public:
  struct Display {
    std::shared_ptr<const Frame> frame;
    bool done=false;
    std::string error;
  };
private:
  std::mutex mutex_;
  Display latest_;
  std::atomic_bool stop_after_step_{false};
  std::jthread worker_;
public:
  Session(const Config &c,ir::Transform world,runtime::PhysicsOptions env):
    worker_([this,c,world,env](std::stop_token token){
      try{
        using Clock=std::chrono::steady_clock;
        Solver solver(c,world,env);
        auto next=Clock::now()+std::chrono::milliseconds(160);
        for(int step=0;step<c.steps&&!token.stop_requested();++step){
          const auto start=Clock::now();
          if(!solver.step(token))return;
          if(step+1==c.steps||stop_after_step_){
            auto f=std::make_shared<const Frame>(std::move(solver.frame));
            std::lock_guard lock(mutex_);latest_={std::move(f),true,{}};return;
          }
          if(Clock::now()>=next){
            auto f=std::make_shared<const Frame>(solver.frame);
            std::lock_guard lock(mutex_);latest_={std::move(f),false,{}};
            next=Clock::now()+std::chrono::milliseconds(160);
          }
          if(c.steps>1&&!stop_after_step_)std::this_thread::sleep_until(start+std::chrono::milliseconds(33));
        }
      }catch(const std::exception &e){std::lock_guard lock(mutex_);latest_={nullptr,true,e.what()};}
    }){}
  void stop(){stop_after_step_=true;}
  Display display(){std::lock_guard lock(mutex_);return latest_;}
};
}
