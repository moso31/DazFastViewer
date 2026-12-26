#pragma once
#include "editor/navigation_gpu.h"
#include "viewport/navigation.h"
#include <future>

namespace dfv::editor {
class Navigation {
  navigation::Gpu gpu_;
  struct Key {
    uint64_t scene,revision,geometry;
    bool operator==(const Key &)const=default;
  };
  Key requested_{},building_{},uploaded_{};
  uint64_t serial_=1;
  std::future<navigation::Gpu> task_;
  std::stop_source stop_;
  bool started_=false;
  struct Measurement {GLuint query=0;Frame frame;};
  std::array<Measurement,8> measurements_{};
  std::vector<std::future<void>> captures_;
public:
  void invalidate(){++serial_;stop_.request_stop();}
  void release(bool context=true){
    invalidate();
    // 销毁共享上下文前，必须等正在上传的工作线程解除绑定。
    if(task_.valid())try{task_.get().release(context);}catch(const std::exception &){}
    for(auto &capture:captures_)capture.wait();
    captures_.clear();
    for(auto &m:measurements_){if(context&&m.query)glDeleteQueries(1,&m.query);m={};}
    gpu_.release(context);requested_=uploaded_={};started_=false;
  }
  bool ready()const{return gpu_.triangles()&&requested_==uploaded_&&requested_.geometry==serial_;}
  size_t triangles()const{return ready()?gpu_.triangles():0;}
  bool anchored()const{return ready()&&gpu_.anchored();}
  int rim_samples()const{return gpu_.rim_samples();}
  // 只在后台上传。切换场景时让旧任务自行取消，不阻塞呈现线程。
  void update(uint64_t generation,uint64_t revision,const ir::Scene &scene,const CyclesAdapter &adapter,
              bool allow_start,Telemetry &telemetry,GLContext &context){
    const Key key{generation,revision,serial_};
    if(requested_!=key){
      stop_.request_stop();requested_=key;started_=false;gpu_.release(true);
    }
    if(task_.valid()){
      if(task_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
      try{
        auto data=task_.get();
        if(building_==key&&!stop_.stop_requested()&&data.triangles()){
          gpu_=std::move(data);gpu_.attach();uploaded_=key;
        }else data.release(true);
      }catch(const std::exception &e){
        telemetry.graphics("navigation_unavailable",e.what());gpu_.release(true);
      }
    }
    if(started_||!allow_start||epoxy_gl_version()<43)return;
    started_=true;building_=key;stop_=std::stop_source{};
    const double begin=now();
    auto input=navigation::snapshot(scene,adapter);
    Frame f;f.id=input.faces;telemetry.event("navigation_snapshot",f,1000*(now()-begin));
    if(input.faces)task_=std::async(std::launch::async,
      [in=std::move(input),stop=stop_.get_token(),&context,&telemetry]()mutable{
        auto data=navigation::prepare(std::move(in),stop);
        navigation::Gpu result;
        if(stop.stop_requested()||data.vertices.empty())return result;
        GLContext::Binding binding(context);
        if(stop.stop_requested())return result;
        const double start=now();
        try{result.upload(std::move(data));}
        catch(...){result.release(true);throw;}
        Frame frame;frame.id=result.triangles();telemetry.event("navigation_upload",frame,1000*(now()-start));
        return result;
      });
  }
  void reference(const CameraState &camera,int w,int h,const Display &display){
    if(ready())gpu_.reference(camera,w,h,display);
  }
  bool draw(const CameraState &camera,int w,int h,Display &display,Telemetry *probe){
    if(!ready())return false;
    Measurement *timer=nullptr;
    if(probe){
      for(auto &m:measurements_){
        if(m.frame.epoch){
          GLint done=0;glGetQueryObjectiv(m.query,GL_QUERY_RESULT_AVAILABLE,&done);
          if(!done)continue;
          GLuint64 ns=0;glGetQueryObjectui64v(m.query,GL_QUERY_RESULT,&ns);
          probe->event("navigation_gpu",m.frame,ns/1e6);m.frame={};
        }
        timer=&m;
      }
      if(timer){
        if(!timer->query)glGenQueries(1,&timer->query);
        timer->frame={triangles(),camera.epoch,0,w,h};glBeginQuery(GL_TIME_ELAPSED,timer->query);
      }
    }
    const bool result=gpu_.draw(camera,w,h,display);
    if(timer)glEndQuery(GL_TIME_ELAPSED);
    return result;
  }
  // 仅诊断开启。将当前后缓冲异步复制到独立 PBO，不在帧间隔内等待像素或压缩 PNG。
  void save(const std::filesystem::path &path,int width,int height,GLContext &context,Telemetry &telemetry){
    std::erase_if(captures_,[](auto &f){return f.wait_for(std::chrono::seconds(0))==std::future_status::ready;});
    GLint previous=0,read=0;
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&previous);glGetIntegerv(GL_READ_BUFFER,&read);
    GLuint pbo=0;glGenBuffers(1,&pbo);glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo);
    glBufferData(GL_PIXEL_PACK_BUFFER,size_t(width)*height*4,nullptr,GL_STREAM_READ);
    glReadBuffer(GL_BACK);glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glReadBuffer(read);glBindBuffer(GL_PIXEL_PACK_BUFFER,previous);
    const auto fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);glFlush();
    captures_.push_back(std::async(std::launch::async,[=,&context,&telemetry]{
      try{
        QImage image(width,height,QImage::Format_RGBA8888);
        {
          GLContext::Binding binding(context);
          glWaitSync(fence,0,GL_TIMEOUT_IGNORED);glDeleteSync(fence);
          glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo);
          glGetBufferSubData(GL_PIXEL_PACK_BUFFER,0,image.sizeInBytes(),image.bits());
          glBindBuffer(GL_PIXEL_PACK_BUFFER,0);glDeleteBuffers(1,&pbo);
        }
        if(!image.mirrored().save(QString::fromStdWString(path.wstring())))
          telemetry.graphics("navigation_capture_failure","写入实时预览失败");
      }catch(const std::exception &e){telemetry.graphics("navigation_capture_failure",e.what());}
    }));
  }
};
}
