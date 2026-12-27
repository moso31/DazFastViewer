#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace dfv {
inline double now() {
  static const auto origin=std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now()-origin).count();
}
struct Frame {
  uint64_t id=0, epoch=0;
  int samples=0, width=0, height=0;
  double produced=0;
};
class Telemetry {
  std::mutex mutex_;
  std::ofstream events_;
  std::ofstream swaps_;
  std::ofstream graphics_;
  // 编辑器的输入、场景和呈现线程只记录时间和数据。磁盘写入不持有这把锁。
  enum class Kind {event,progress,report};
  struct Record {Kind kind;std::string text;Frame frame;double time,ms;};
  std::vector<Record> pending_;
  std::condition_variable wake_;
  std::thread writer_;
  bool closing_=false;
  void write_event(const char *kind,const Frame &frame,double time,double ms){
    events_<<kind<<','<<time<<','<<frame.id<<','<<frame.epoch<<','<<frame.samples<<','
           <<frame.width<<','<<frame.height<<','<<ms<<'\n';
  }
  void consume(const std::filesystem::path &directory){
    std::ofstream progress(directory/"cycles-progress.log");
    std::vector<Record> batch;
    for(;;){
      {
        std::unique_lock lock(mutex_);
        wake_.wait_for(lock,std::chrono::milliseconds(100),[&]{return closing_||pending_.size()>=256;});
        if(closing_&&pending_.empty())break;
        batch.swap(pending_);
      }
      wake_.notify_all();
      if(batch.empty())continue;
      for(const auto &r:batch){
        switch(r.kind){
          case Kind::event:write_event(r.text.c_str(),r.frame,r.time,r.ms);break;
          case Kind::progress:progress<<r.time<<" "<<r.text<<'\n';break;
          case Kind::report:std::ofstream(directory/"render-state.json")<<r.text;break;
        }
      }
      events_.flush();progress.flush();batch.clear();
    }
  }
  void enqueue(Kind kind,std::string text,const Frame &frame={},double ms=0){
    if(!writer_.joinable())return;
    std::unique_lock lock(mutex_);
    // 长时间存储设备无响应时限制积压量。正常帧只需入队，不等待输出。
    wake_.wait(lock,[&]{return pending_.size()<16384;});
    pending_.push_back({kind,std::move(text),frame,now(),ms});
    if(pending_.size()==256)wake_.notify_one();
  }
public:
  std::atomic<uint64_t> produced{0}, submitted{0}, displayed_epoch{0}, readback_bytes{0}, skipped{0};
  std::atomic<int> displayed_samples{0};
  std::atomic<double> first_frame{-1}, measurement_start{-1}, measurement_end{-1};
  std::atomic<double> last_present_time{0};
  std::atomic<uint64_t> measured_frames{0};
  explicit Telemetry(const std::filesystem::path &directory,bool editor=false) {
    std::filesystem::create_directories(directory);
    events_.open(directory/"events.csv");
    if(!events_) throw std::runtime_error("不能写入性能日志");
    events_<<"event,seconds,frame_id,camera_epoch,samples,width,height,value_ms\n";
    events_<<std::fixed<<std::setprecision(6);
    swaps_.open(directory/"swaps.csv");
    if(!swaps_) throw std::runtime_error("不能写入呈现日志");
    swaps_<<"swap_id,qpc_begin,qpc_end,frame_id,camera_epoch\n";
    graphics_.open(directory/"graphics-recovery.log",std::ios::app);
    if(editor)writer_=std::thread([this,directory]{consume(directory);});
  }
  ~Telemetry(){
    if(writer_.joinable()){
      {std::lock_guard lock(mutex_);closing_=true;}
      wake_.notify_one();writer_.join();
    }
  }
  void progress(const std::string &text){enqueue(Kind::progress,text);}
  void report(std::string json){enqueue(Kind::report,std::move(json));}
  void swap(uint64_t id,int64_t begin,int64_t end,const Frame &frame) {
    swaps_<<id<<','<<begin<<','<<end<<','<<frame.id<<','<<frame.epoch<<'\n';
  }
  // 故障即时落盘；诊断失败不能打断析构或再次覆盖原始异常。
  void graphics(const char *stage,const std::string &message) noexcept {
    try {
      std::lock_guard lock(mutex_);
      const auto utc_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
      graphics_<<std::fixed<<std::setprecision(6)<<now()<<" utc_ms="<<utc_ms<<" "<<stage<<" "<<message<<std::endl;
    } catch(...) {}
  }
  void event(const char *kind,const Frame &frame={},double duration_ms=0) {
    if(writer_.joinable()){enqueue(Kind::event,kind,frame,duration_ms);return;}
    std::lock_guard lock(mutex_);
    write_event(kind,frame,now(),duration_ms);
  }
  void present(const Frame &frame) {
    last_present_time=now();
    submitted.fetch_add(1);
    if(first_frame.load()<0) first_frame.store(now());
    const auto previous=displayed_epoch.exchange(frame.epoch);
    displayed_samples=frame.samples;
    const double begin=measurement_start.load(),end=measurement_end.load(),time=now();
    if(previous!=frame.epoch && begin>=0 && time>=begin && (end<0 || time<end)) measured_frames++;
    event("present_submitted",frame);
  }
};
}
