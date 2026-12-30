#pragma once
#include "editor/navigation_gpu.h"
#include "runtime/skeleton.h"
#include "viewport/navigation.h"
#include <atomic>
#include <future>

namespace dfv::editor {
class Navigation {
  navigation::RayViewport rays_;
  Telemetry *log_=nullptr;
  bool fallback_=false,placements_valid_=false;
  uint32_t deforming_=UINT32_MAX;
  size_t pose_bytes_=0;
  std::vector<uint32_t> actors_;
  navigation::Gpu gpu_;
  PreviewHair hair_;
  std::atomic<float> strand_width_{PreviewHair{}.width};
  struct Key {
    uint64_t scene,revision,geometry;
    bool operator==(const Key &)const=default;
  };
  Key requested_{},building_{},uploaded_{};
  uint64_t serial_=1,minimum_epoch_=0;
  std::future<navigation::Gpu> task_;
  std::future<navigation::Gpu::Buffers> crowd_task_;
  std::vector<navigation::Paint> materials_;
  std::vector<uint32_t> palette_;
  navigation::Input shading_;
  bool flat_=false,building_flat_=false;
  std::stop_source stop_;
  bool started_=false,crowds_dirty_=false;
  struct Measurement {GLuint query=0;Frame frame;};
  std::array<Measurement,8> measurements_{};
  std::vector<std::future<void>> captures_;
  // 只保留一个在途批次。上传期间若再次停稳，丢弃旧结果，直接取最新网格。
  void refresh_crowds(const ir::Scene &scene,Telemetry &telemetry,GLContext &context){
    navigation::Input input;
    const double begin=now();
    input.palette=palette_;input.materials=materials_;
    navigation::snapshot_crowds(input,scene);
    Frame f;f.id=input.crowd_faces;telemetry.event("navigation_crowd_snapshot",f,1000*(now()-begin));
    crowds_dirty_=false;stop_=std::stop_source{};
    crowd_task_=std::async(std::launch::async,[in=std::move(input),stop=stop_.get_token(),&context]()mutable{
      navigation::Gpu::Buffers buffers;
      auto geometry=navigation::prepare_geometry(in.crowds,in.crowd_faces,in.materials,stop);
      if(stop.stop_requested()||!geometry.triangles)return buffers;
      GLContext::Binding binding(context);
      if(stop.stop_requested())return buffers;
      buffers.upload(std::move(geometry),true);
      if(const auto code=glGetError();code!=GL_NO_ERROR){
        buffers.release();
        throw std::runtime_error("导航人群上传失败，OpenGL "+std::to_string(code));
      }
      return buffers;
    });
  }
public:
  // 在场景同步锁内或首次启动前更新。普通细分角色也可使用，不依赖皮肤材质名。
  void actors(const std::vector<runtime::Skin> &skins){
    actors_.clear();
    for(const auto &s:skins)if(!s.static_local_weights)actors_.push_back(s.instance);
  }
  void sync(ccl::Device &device,const CyclesAdapter &adapter,uint64_t epoch,Telemetry &telemetry){
    rays_.sync(device,adapter,epoch,telemetry,actors_,strand_width_.load());
  }
  void set_hair(PreviewHair hair){
    hair_=hair;
    strand_width_=hair.width;
    gpu_.set_hair(hair);
  }
  bool ray_traced()const{return ready()&&gpu_.ray_traced();}
  PreviewPaint paint(uint64_t generation)const{
    return requested_.scene==generation?gpu_.paint(palette_):PreviewPaint{};
  }
  bool matches(uint64_t epoch)const{return ray_traced()&&rays_.revision()==epoch;}
  bool hold_move(const CameraState &camera,int w,int h,Display &display)const{
    return !fallback_&&gpu_.hold_move(camera,w,h,display);
  }
  size_t move_micro()const{return rays_.micro();}
  size_t move_triangles()const{return rays_.triangles();}
  size_t micro()const{return ray_traced()?rays_.micro():0;}
  void fail_ray(const std::exception &ex){
    if(log_)log_->graphics("optix_navigation_failure",ex.what());
    fallback_=true;invalidate();rays_.disable();
  }
  bool move(const CameraState &camera,int w,int h,Display &display,std::span<const uint32_t> ids,
            const ir::Transform &delta,std::span<const ir::Instance> placements={},const navigation::Pose *pose=nullptr){
    try{
      if(!rays_.move(ids,delta,placements,pose))return false;
      const bool ok=gpu_.draw(camera,w,h,display,true);
      if(log_&&pose&&pose_bytes_!=rays_.pose_bytes()){
        pose_bytes_=rays_.pose_bytes();log_->event("optix_pose_geometry_bytes",{pose_bytes_,camera.epoch});
      }
      rays_.reset_move();
      if(log_&&ok)log_->event(pose?"optix_pose_present":ids.empty()?"optix_instance_present":"optix_transform_present",
                             {rays_.triangles(),camera.epoch,0,w,h});
      return ok;
    }catch(const std::exception &ex){rays_.reset_move();fail_ray(ex);return false;}
  }
  bool has_placements(uint64_t generation)const{
    return gpu_.ray_traced()&&!fallback_&&placements_valid_&&requested_.scene==generation;
  }
  bool deform(const CameraState &camera,int w,int h,Display &display,uint64_t generation,
              const navigation::Pose &pose){
    if(!gpu_.ray_traced()||fallback_||requested_.scene!=generation||pose.members.empty()||
       (!placements_valid_&&deforming_!=pose.host))return false;
    return move(camera,w,h,display,{},{},pose.scene.instances,&pose);
  }
  bool drag(const CameraState &camera,int w,int h,Display &display,uint64_t generation,
            const ir::Scene &scene,std::span<const uint32_t> ids,const ir::Transform &delta){
    if(ids.empty()||!has_placements(generation))return false;
    // 上一笔平移可能还未产生新的导航快照。先对齐最新实例矩阵，再叠加这次拖动。
    return move(camera,w,h,display,ids,delta,scene.instances);
  }
  bool can_place(uint64_t generation,const ir::Delta &pending)const{
    return has_placements(generation)&&
      !pending.instances.empty()&&pending.meshes.empty()&&pending.masks.empty()&&pending.grafts.empty()&&
      pending.visibility.empty()&&pending.materials.empty()&&pending.lights.empty()&&!pending.options;
  }
  bool place(const CameraState &camera,int w,int h,Display &display,uint64_t generation,
             const ir::Scene &scene,const ir::Delta &pending){
    // 连续单步输入时，上一轮变换可能已经提交而尚未同步。对照完整的最新
    // 实例矩阵，不能只套用最后一次增量或等待光追追上当前机位。
    if(!can_place(generation,pending))return false;
    return move(camera,w,h,display,{},{},scene.instances);
  }
  void invalidate(bool placement_only=false,uint32_t actor=UINT32_MAX){
    ++serial_;
    if(!placement_only){
      // 允许连续重算同一人物，不能把另一人物的旧姿势或已经隐藏的部件带入新手势。
      deforming_=placements_valid_||deforming_==actor?actor:UINT32_MAX;
      placements_valid_=false;
    }
    // 共享预览的后台任务只含着色输入。等 update 比较新旧材质后再决定是否取消。
    if(fallback_||shading_.materials.empty())stop_.request_stop();
  }
  void crowds_changed(){crowds_dirty_=true;}
  void release(bool context=true){
    invalidate();stop_.request_stop();
    // 销毁共享上下文前，必须等正在上传的工作线程解除绑定。
    if(task_.valid())try{task_.get().release(context);}catch(const std::exception &){}
    if(crowd_task_.valid())try{auto data=crowd_task_.get();if(context)data.release();}catch(const std::exception &){}
    for(auto &capture:captures_)capture.wait();
    captures_.clear();
    for(auto &m:measurements_){if(context&&m.query)glDeleteQueries(1,&m.query);m={};}
    gpu_.release(context);requested_=uploaded_={};minimum_epoch_=0;started_=crowds_dirty_=false;
    rays_.release(context);fallback_=false;
    materials_.clear();palette_.clear();shading_={};flat_=building_flat_=false;
  }
  bool ready()const{return gpu_.triangles()&&requested_==uploaded_&&requested_.geometry==serial_;}
  size_t triangles()const{return ready()?gpu_.triangles():0;}
  bool has_crowds()const{return ready()&&gpu_.has_crowds();}
  bool anchored()const{return ready()&&!flat_&&gpu_.anchored();}
  int rim_samples()const{return gpu_.rim_samples();}
  // 只在后台上传。切换场景时让旧任务自行取消，不阻塞呈现线程。
  void update(uint64_t generation,uint64_t revision,uint64_t epoch,const ir::Scene &scene,const CyclesAdapter &adapter,
              bool allow_start,Telemetry &telemetry,GLContext &context){
    log_=&telemetry;
    const Key key{generation,revision,serial_};
    if(!fallback_&&rays_.unavailable()){
      fallback_=true;invalidate();rays_.disable();return;
    }
    if(requested_!=key){
      bool reuse=false;
      if(!fallback_&&requested_.scene==generation&&!shading_.materials.empty()){
        const auto in=navigation::material_input(scene);
        reuse=in.materials==shading_.materials&&in.palette==shading_.palette&&in.files==shading_.files&&
              ir::same_environment_except_headlamp(in.options,shading_.options)&&
              in.ambient==shading_.ambient&&in.lighting.lights==shading_.lighting.lights;
        if(reuse)gpu_.set_headlamp(ir::headlamp_gain(scene.options,scene.lights));
      }
      if(reuse){
        // 几何更新不会使正在解码的贴图失效。等待新快照后再允许呈现。
        building_=key;
      }else{
        stop_.request_stop();started_=flat_=placements_valid_=false;gpu_.release(true);shading_={};
      }
      // 只在场景、编辑版本或几何失效时提高门槛。首份材质上传期间可能已经
      // 开始下一轮细分，仍可先用同一编辑版本已发布的网格响应输入。
      minimum_epoch_=epoch;
      uploaded_={};requested_=key;crowds_dirty_=false;
    }
    if(crowd_task_.valid()){
      if(crowd_task_.wait_for(std::chrono::seconds(0))!=std::future_status::ready){
        // 整理顶点期间又开始转动时，取消尚未开始的上传，避免共享上下文阻塞新机位。
        // 保留已在显示的三维网格。下次停稳即使人群命中缓存也要补交最新批次。
        if(uploaded_==key&&(!allow_start||crowds_dirty_)&&stop_.request_stop()){
          crowds_dirty_=true;telemetry.event("navigation_crowd_deferred");
        }
        return;
      }
      try{
        auto data=crowd_task_.get();
        if(uploaded_==key&&!stop_.stop_requested()&&!crowds_dirty_){
          const auto start=now();
          Frame f;f.id=data.triangles;
          gpu_.replace_crowds(std::move(data));
          telemetry.event("navigation_crowd",f,1000*(now()-start));
        }else data.release();
      }catch(const std::exception &e){
        telemetry.graphics("navigation_crowd_failure",e.what());
        invalidate();return;
      }
    }
    if(task_.valid()){
      if(task_.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try{
          auto data=task_.get();
          if(building_==key&&!stop_.stop_requested()&&data.triangles()){
            gpu_.release(true);gpu_=std::move(data);gpu_.attach();flat_=building_flat_;
            gpu_.set_hair(hair_);
            // 后台贴图尚在上传时，头灯也可能已编辑，始终使用最新值。
            gpu_.set_headlamp(ir::headlamp_gain(scene.options,scene.lights));
            if(!gpu_.ray_traced())uploaded_=key;
          }else data.release(true);
        }catch(const std::exception &e){
          if(stop_.stop_requested())return;
          telemetry.graphics("navigation_unavailable",e.what());
          if(!fallback_){fail_ray(e);return;}
        }
      }
    }
    if(gpu_.ray_traced()){
      const auto before=rays_.revision();
      if(rays_.acquire(minimum_epoch_)){
        uploaded_=key;placements_valid_=true;deforming_=UINT32_MAX;
        if(before!=rays_.revision()){
          gpu_.scene_updated();crowds_dirty_=false;
          telemetry.event("optix_swap",{rays_.triangles(),rays_.revision()});
        }
      }
      if(!flat_||uploaded_!=key)return;
    }
    if(task_.valid()||epoxy_gl_version()<43||(!allow_start&&(fallback_||flat_)))return;
    if(!flat_&&started_&&uploaded_==key){
      if(crowds_dirty_)refresh_crowds(scene,telemetry,context);
      return;
    }
    if(!flat_&&started_&&!crowds_dirty_)return;
    auto *rays=(fallback_||rays_.unavailable())?nullptr:&rays_;
    if(rays&&(!rays->acquire(minimum_epoch_)||!rays->triangles()))return;
    started_=true;building_=key;stop_=std::stop_source{};
    const double begin=now();
    auto input=rays?navigation::material_input(scene):navigation::snapshot(scene,adapter);
    building_flat_=rays&&!flat_&&(!input.files.empty()||!input.options.environment.id.empty());
    if(rays)shading_=input;
    palette_=std::move(input.palette);materials_=input.materials;crowds_dirty_=false;
    Frame f;f.id=rays?rays->triangles():input.faces+input.crowd_faces;
    telemetry.event(rays?"optix_materials":"navigation_snapshot",f,1000*(now()-begin));
    if(f.id)task_=std::async(std::launch::async,
      [rays,in=std::move(input),stop=stop_.get_token(),&context,&telemetry,flat=building_flat_,
       usage=rays?rays->usage():std::vector<size_t>{},count=f.id]()mutable{
        auto data=flat?navigation::prepare_flat(std::move(in),stop):navigation::prepare(std::move(in),stop,std::move(usage));
        navigation::Gpu result;
        if(stop.stop_requested()||(!rays&&!data.scene.triangles&&!data.crowds.triangles))return result;
        GLContext::Binding binding(context);
        if(stop.stop_requested())return result;
        const double start=now();
        try{result.upload(std::move(data),rays);}
        catch(...){result.release(true);throw;}
        Frame frame;frame.id=count;telemetry.event(flat?"optix_base_upload":"navigation_upload",frame,1000*(now()-start));
        return result;
      });
  }
  void reference(const CameraState &camera,int w,int h,const Display &display){
    if(ready()&&!crowds_dirty_&&!crowd_task_.valid()){
      try{gpu_.reference(camera,w,h,display);}
      catch(const std::exception &e){if(!gpu_.ray_traced())throw;fail_ray(e);}
    }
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
    bool result=false;
    try{result=gpu_.draw(camera,w,h,display);}
    catch(const std::exception &e){if(!gpu_.ray_traced())throw;fail_ray(e);}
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
