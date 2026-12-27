#pragma once
#include "editor/navigation_scene.h"
#include "editor/navigation_shaders.h"
#include "viewport/display.h"
#include "viewport/navigation.h"

namespace dfv::editor::navigation {
class Gpu {
  enum {base,normal,depth,lit,sky,maps,paints,anchor,anchor_depth,shadows,balance,brdf,texture_count};
  GLuint textures_[texture_count]{},material_=0,fbo_[3]{},geometry_=0,lighting_=0;
  int width_=0,height_=0,anchor_width_=0,anchor_height_=0;
  Lighting light_;
  struct View {
    uint64_t epoch=0;
    Vec3 eye;
    std::array<Vec3,3> axes;
    float x=0,y=0,z=0;
    View()=default;
    View(const CameraState &c,int w,int h):epoch(c.epoch),eye(c.eye()){
      const auto f=c.forward(),r=c.right_axis();
      axes={r,cross(r,f),f};
      const float e=std::tan(.4f)/std::min(w,h);
      x=e*w;y=e*h;z=std::clamp(c.distance*.003f,.000001f,.05f);
    }
  };
  View previous_;
  std::array<View,3> shadows_;
  int shadow_count_=0;
  uint64_t rendered_=0,reference_epoch_=0;
  bool calibrated_=false;
  int samples_=0;
  NavigationRim rim_;

  struct State {
    GLint fbo,vao,program,array,active;
    State(){
      glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fbo);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
      glGetIntegerv(GL_CURRENT_PROGRAM,&program);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array);
      glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
      glPushAttrib(GL_ALL_ATTRIB_BITS);
      glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDisable(GL_SCISSOR_TEST);glDisable(GL_FRAMEBUFFER_SRGB);
      glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glActiveTexture(GL_TEXTURE0);
    }
    ~State(){
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);glBindVertexArray(vao);
      glUseProgram(program);glBindBuffer(GL_ARRAY_BUFFER,array);glPopAttrib();glActiveTexture(active);
    }
  };
public:
  // 缓冲可以由共享上下文上传，VAO 由执行绘制的上下文创建和释放。
  struct Buffers {
    enum {vertex,transform,index,buffer_count};
    GLuint ids[buffer_count]{},vao=0;
    GLsync ready=nullptr;
    size_t triangles=0;
    std::vector<Batch> batches;
    std::vector<Sphere> spheres;
    ir::Bounds bounds;
    void upload(Geometry data,bool streaming=false){
      if(!data.triangles)return;
      State state;
      glGenBuffers(buffer_count,ids);
      auto buffer=[&](int id,const auto &values){
        glBindBuffer(GL_ARRAY_BUFFER,ids[id]);
        const auto bytes=GLsizeiptr(values.size()*sizeof(values[0]));
        if(!streaming){
          glBufferData(GL_ARRAY_BUFFER,bytes,values.data(),GL_STATIC_DRAW);
          return;
        }
        // 驱动会在共享上下文间串行化大块上传。分段写新缓冲，给呈现线程留出提交机会。
        glBufferData(GL_ARRAY_BUFFER,bytes,nullptr,GL_STREAM_DRAW);
        constexpr GLsizeiptr chunk=512*1024;
        for(GLsizeiptr offset=0;offset<bytes;offset+=chunk)
          glBufferSubData(GL_ARRAY_BUFFER,offset,std::min(chunk,bytes-offset),
                          reinterpret_cast<const char *>(values.data())+offset);
      };
      buffer(index,data.indices);buffer(vertex,data.vertices);buffer(transform,data.transforms);
      if(streaming){ready=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);glFlush();}
      batches=std::move(data.batches);spheres=std::move(data.spheres);
      triangles=data.triangles;bounds=data.bounds;
    }
    void attach(){
      if(!triangles)return;
      if(ready){glWaitSync(ready,0,GL_TIMEOUT_IGNORED);glDeleteSync(ready);ready=nullptr;}
      glGenVertexArrays(1,&vao);glBindVertexArray(vao);
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ids[index]);
      glBindBuffer(GL_ARRAY_BUFFER,ids[vertex]);
      for(int a=0;a<7;++a)glEnableVertexAttribArray(a);
      glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),nullptr);
      glVertexAttribPointer(1,3,GL_BYTE,GL_TRUE,sizeof(Vertex),reinterpret_cast<void *>(offsetof(Vertex,normal)));
      glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void *>(offsetof(Vertex,uv)));
      glVertexAttribIPointer(3,1,GL_UNSIGNED_INT,sizeof(Vertex),reinterpret_cast<void *>(offsetof(Vertex,material)));
      glBindBuffer(GL_ARRAY_BUFFER,ids[transform]);
      for(int k=0;k<3;++k){
        glVertexAttribPointer(k+4,4,GL_FLOAT,GL_FALSE,sizeof(ir::Transform),reinterpret_cast<void *>(size_t(k)*16));
        glVertexAttribDivisor(k+4,1);
      }
    }
    void detach(){if(vao)glDeleteVertexArrays(1,&vao);vao=0;}
    void release(){
      if(ready)glDeleteSync(ready);
      detach();glDeleteBuffers(buffer_count,ids);*this={};
    }
  };
private:
  Buffers scene_,crowds_;
  static GLuint program(const char *vert,const char *frag){
    const auto id=glCreateProgram();
    for(auto type:{GL_VERTEX_SHADER,GL_FRAGMENT_SHADER}){
      const auto shader=glCreateShader(type);
      const char *src=type==GL_VERTEX_SHADER?vert:frag;
      glShaderSource(shader,1,&src,nullptr);glCompileShader(shader);
      GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
      if(!ok){
        char info[2048]{};glGetShaderInfoLog(shader,sizeof(info),nullptr,info);
        glDeleteShader(shader);glDeleteProgram(id);throw std::runtime_error(info);
      }
      glAttachShader(id,shader);glDeleteShader(shader);
    }
    glLinkProgram(id);GLint ok=0;glGetProgramiv(id,GL_LINK_STATUS,&ok);
    if(!ok){
      char info[2048]{};glGetProgramInfoLog(id,sizeof(info),nullptr,info);
      glDeleteProgram(id);throw std::runtime_error(info);
    }
    return id;
  }
  void image(int index,GLenum format,int w,int h,const void *data=nullptr){
    const bool z=format==GL_DEPTH_COMPONENT32F;
    glBindTexture(GL_TEXTURE_2D,textures_[index]);
    glTexImage2D(GL_TEXTURE_2D,0,format,w,h,0,z?GL_DEPTH_COMPONENT:GL_RGB,GL_FLOAT,data);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,index==sky?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    const bool mips=index==sky||index==anchor||index==balance;
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mips?GL_LINEAR_MIPMAP_LINEAR:GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mips?GL_LINEAR:GL_NEAREST);
    if(mips)glGenerateMipmap(GL_TEXTURE_2D);
  }
  void resize(int w,int h){
    if(width_==w&&height_==h)return;
    width_=w;height_=h;rendered_=reference_epoch_=0;samples_=0;calibrated_=false;previous_={};
    image(base,GL_RGBA16F,w,h);image(normal,GL_RGBA8,w,h);image(depth,GL_DEPTH_COMPONENT32F,w,h);
    image(lit,GL_RGBA16F,w,h);
    image(balance,GL_RGBA16F,128,128);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo_[0]);
    auto attach=[&](GLenum slot,int id){
      glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,slot,GL_TEXTURE_2D,textures_[id],0);
    };
    attach(GL_COLOR_ATTACHMENT0,base);attach(GL_COLOR_ATTACHMENT1,normal);attach(GL_DEPTH_ATTACHMENT,depth);
    const GLenum targets[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2,targets);
    auto check=[](){
      if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error("导航帧缓冲创建失败");
    };
    check();
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo_[1]);attach(GL_COLOR_ATTACHMENT0,lit);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);check();
  }
  void sampler(GLuint p,const char *name,int id,GLenum target=GL_TEXTURE_2D)const{
    glActiveTexture(GL_TEXTURE0+id);glBindTexture(target,textures_[id]);
    glUniform1i(glGetUniformLocation(p,name),id);
  }
  static void vector(GLint loc,Vec3 v){glUniform3f(loc,v.x,v.y,v.z);}
  static void matrix(GLint loc,const std::array<Vec3,3> &m){
    static_assert(sizeof(Vec3)==3*sizeof(float));
    glUniformMatrix3fv(loc,1,GL_FALSE,&m[0].x);
  }
  void raster(const View &v,int layer=-1){
    if(layer<0){
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo_[0]);glViewport(0,0,width_,height_);
    }else{
      glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo_[2]);glDrawBuffer(GL_NONE);
      glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,textures_[shadows],0,layer);
    }
    glDepthMask(GL_TRUE);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_GREATER);glClearDepth(0);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(geometry_);
    sampler(geometry_,"maps",maps,GL_TEXTURE_2D_ARRAY);sampler(geometry_,"paints",paints,GL_TEXTURE_BUFFER);
    matrix(glGetUniformLocation(geometry_,"axes"),v.axes);
    vector(glGetUniformLocation(geometry_,"eye"),v.eye);
    glUniform2f(glGetUniformLocation(geometry_,"extent"),v.x,v.y);
    glUniform1f(glGetUniformLocation(geometry_,"near_z"),v.z);
    glUniform1i(glGetUniformLocation(geometry_,"ortho"),v.z==0);
    const float rx=std::sqrt(1+v.x*v.x),ry=std::sqrt(1+v.y*v.y);
    auto visible=[&](const Sphere &s){
      if(layer>=0)return true;
      const auto d=s.center-v.eye;
      auto dot=[&](Vec3 a){return a.x*d.x+a.y*d.y+a.z*d.z;};
      const float z=dot(v.axes[2]);
      return z+s.radius>v.z&&std::abs(dot(v.axes[0]))<=v.x*z+s.radius*rx&&
             std::abs(dot(v.axes[1]))<=v.y*z+s.radius*ry;
    };
    for(const auto *mesh:{&scene_,&crowds_}){
      if(!mesh->triangles)continue;
      glBindVertexArray(mesh->vao);
      for(const auto &b:mesh->batches){
        int start=b.transform;
        for(int i=start;i<=b.transform+b.instances;++i){
          if(i<b.transform+b.instances&&visible(mesh->spheres[i]))continue;
          if(i>start)glDrawElementsInstancedBaseInstance(GL_TRIANGLES,b.count,GL_UNSIGNED_INT,
            reinterpret_cast<void *>(size_t(b.first)*sizeof(uint32_t)),i-start,start);
          start=i+1;
        }
      }
    }
  }
  // 只有投影物或灯光改变时才重建深度层。
  void build_shadows(){
    constexpr int size=1536;
    auto bounds=scene_.bounds;
    if(!crowds_.bounds.empty){bounds.add(crowds_.bounds.minimum);bounds.add(crowds_.bounds.maximum);}
    shadow_count_=bounds.empty?0:int(std::min(light_.lights.size(),shadows_.size()));
    glBindTexture(GL_TEXTURE_2D_ARRAY,textures_[shadows]);
    glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_DEPTH_COMPONENT24,size,size,std::max(1,shadow_count_),0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_COMPARE_FUNC,GL_GEQUAL);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glViewport(0,0,size,size);glEnable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(-3.5f,-3);
    const auto c=bounds.center();const Vec3 center{c.x,c.y,c.z};
    const float radius=std::max(1e-5f,bounds.extent()*.9f);
    for(int i=0;i<shadow_count_;++i){
      const auto &l=light_.lights[i];auto &v=shadows_[i];
      const auto &m=l.transform.value;
      const bool sun=l.kind==ir::LightKind::distant;
      v.eye=sun?center:Vec3{m[3],m[7],m[11]};
      auto f=sun||l.kind==ir::LightKind::spot?normalized({-m[2],-m[6],-m[10]}):normalized(center-v.eye);
      if(std::abs(f.x)+std::abs(f.y)+std::abs(f.z)<.1f)f={0,0,-1};
      const auto r=normalized(cross(f,std::abs(f.z)<.95f?Vec3{0,0,1}:Vec3{0,1,0}));
      v.axes={r,cross(r,f),f};
      v.z=sun?0:radius*.002f;v.x=v.y=sun?radius:1.1f;
      raster(v,i);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
  }
  void shade(const View &v,bool measuring=false){
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo_[1]);glDisable(GL_DEPTH_TEST);glUseProgram(lighting_);
    sampler(lighting_,"base_map",base);sampler(lighting_,"normal_map",normal);sampler(lighting_,"depth_map",depth);
    sampler(lighting_,"sky",sky);sampler(lighting_,"anchor",anchor);sampler(lighting_,"anchor_depth",anchor_depth);
    sampler(lighting_,"shadow_map",shadows,GL_TEXTURE_2D_ARRAY);
    sampler(lighting_,"brdf",brdf);
    auto loc=[&](const char *key){return glGetUniformLocation(lighting_,key);};
    glUniform1i(loc("measuring"),measuring);
    glUniform1i(loc("rim_pass"),measuring?0:rim_.count);
    if(!measuring&&rim_.count){
      // 目标是同机位的线性颜色。仅轮廓像素需要补光，不重复光栅化或读回。
      glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);
      glBlendColor(0,0,0,rim_.weight());glBlendFunc(GL_CONSTANT_ALPHA,GL_ONE_MINUS_CONSTANT_ALPHA);
    }
    if(measuring){
      glViewport(0,0,128,128);
      glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures_[balance],0);
      glUniform1i(loc("balance"),sky);
    }else sampler(lighting_,"balance",balance);
    matrix(loc("axes"),v.axes);glUniform2f(loc("extent"),v.x,v.y);glUniform1f(loc("near_z"),v.z);
    matrix(loc("old_axes"),previous_.axes);glUniform2f(loc("old_extent"),previous_.x,previous_.y);
    glUniform1f(loc("old_near"),previous_.z);vector(loc("eye_delta"),v.eye-previous_.eye);
    glUniform1f(loc("confidence"),samples_>=2?std::min(.92f,.55f+.025f*samples_):0.f);
    glUniform1i(loc("calibrated"),calibrated_);
    matrix(loc("rotation"),light_.rotation);vector(loc("backdrop"),light_.backdrop);
    glUniform1i(loc("dome"),light_.dome);glUniform3fv(loc("sky_sh"),9,&light_.sh[0].x);
    const int count=std::min(int(light_.lights.size()),Lighting::limit);
    glUniform1i(loc("shadow_count"),shadow_count_);
    for(int i=0;i<shadow_count_;++i){
      const auto &s=shadows_[i];const auto delta=v.eye-s.eye;
      matrix(loc("shadow_axes")+i,s.axes);
      glUniform4f(loc("shadow_origin")+i,delta.x,delta.y,delta.z,s.z==0?1.f:0.f);
      glUniform3f(loc("shadow_scale")+i,s.x,s.y,s.z);
    }
    glUniform1i(loc("count"),count);
    const int positions=loc("positions"),powers=loc("powers"),directions=loc("directions");
    for(int i=0;i<count;++i){
      const auto &l=light_.lights[i];const auto &m=l.transform.value;
      const auto d=normalized({m[2],m[6],m[10]});
      glUniform4f(positions+i,m[3]-v.eye.x,m[7]-v.eye.y,m[11]-v.eye.z,float(l.kind));
      glUniform4f(powers+i,l.power.x,l.power.y,l.power.z,l.kind==ir::LightKind::area?l.width*l.height:0.f);
      glUniform4f(directions+i,d.x,d.y,d.z,std::cos(.5f*l.angle));
    }
    glDrawArrays(GL_TRIANGLES,0,3);
    if(measuring){
      glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures_[lit],0);
      glBindTexture(GL_TEXTURE_2D,textures_[balance]);glGenerateMipmap(GL_TEXTURE_2D);
    }
  }
public:
  // VAO 和 FBO 属于各自的上下文。缓冲、着色器、纹理可以跨上下文共享。
  void detach(){
    glDeleteFramebuffers(3,fbo_);scene_.detach();crowds_.detach();
    for(auto &id:fbo_)id=0;
  }
  void release(bool context){
    if(context){
      glDeleteFramebuffers(3,fbo_);scene_.release();crowds_.release();
      glDeleteTextures(texture_count,textures_);glDeleteBuffers(1,&material_);
      if(geometry_)glDeleteProgram(geometry_);
      if(lighting_)glDeleteProgram(lighting_);
    }
    *this=Gpu{};
  }
  void attach(){
    State state;
    scene_.attach();crowds_.attach();glGenFramebuffers(3,fbo_);
  }
  void replace_crowds(Buffers next){
    State state;
    crowds_.release();crowds_=std::move(next);crowds_.attach();
    // 镜头未动也要重画深度。仅保留全局亮度校准，避免等待光追时闪回未校准的照明。
    rendered_=reference_epoch_=0;samples_=0;rim_={};
    build_shadows();
  }
  void upload(Prepared data){
    State state;
    geometry_=program(geometry_vertex,geometry_fragment);
    lighting_=program(screen_vertex,lighting_fragment);
    glGenBuffers(1,&material_);glGenTextures(texture_count,textures_);
    static_assert(sizeof(Paint)==16*sizeof(float));
    scene_.upload(std::move(data.scene));crowds_.upload(std::move(data.crowds));attach();
    glBindBuffer(GL_ARRAY_BUFFER,material_);
    glBufferData(GL_ARRAY_BUFFER,data.materials.size()*sizeof(Paint),data.materials.data(),GL_STATIC_DRAW);
    glBindTexture(GL_TEXTURE_BUFFER,textures_[paints]);glTexBuffer(GL_TEXTURE_BUFFER,GL_RGBA32F,material_);
    glBindTexture(GL_TEXTURE_2D_ARRAY,textures_[maps]);
    constexpr int side=Prepared::side;
    glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_RGBA8,side,side,std::max(1,int(data.textures.size())),0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    for(int i=0;i<int(data.textures.size());++i)
      glTexSubImage3D(GL_TEXTURE_2D_ARRAY,0,0,0,i,side,side,1,GL_RGBA,GL_UNSIGNED_BYTE,data.textures[i].constBits());
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    light_=std::move(data.lighting);
    image(sky,GL_RGB16F,Lighting::width,Lighting::height,light_.sky.data());
    // 反射采样第一级及以上。只有可见的穹顶背景需要带原始太阳亮度的零级。
    if(!light_.background.empty())
      glTexSubImage2D(GL_TEXTURE_2D,0,0,0,Lighting::width,Lighting::height,GL_RGB,GL_FLOAT,light_.background.data());
    std::vector<Vec3>().swap(light_.sky);std::vector<Vec3>().swap(light_.background);
    static const EnvironmentBrdf table;
    glBindTexture(GL_TEXTURE_2D,textures_[brdf]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RG16F,table.side,table.side,0,GL_RG,GL_FLOAT,table.values.data());
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    build_shadows();
    detach();
    glFinish();
    if(const auto code=glGetError();code!=GL_NO_ERROR)
      throw std::runtime_error("导航资源准备失败，OpenGL "+std::to_string(code));
  }
  // 亮度只在这一轮首次可用的光追帧上校准。单样本只参与区域平均，
  // 后续较干净的样本可用来复用内部表面，不能重新标定轮廓。
  void reference(const CameraState &camera,int w,int h,const Display &display){
    const auto frame=display.drawn_frame();
    if(!triangles()||!display.linear_texture()||frame.samples<1||w<=0||h<=0)return;
    const bool same=reference_epoch_==frame.epoch&&width_==w&&height_==h&&
                    anchor_width_==frame.width&&anchor_height_==frame.height;
    if(same&&(samples_>=32||frame.samples<samples_*2))return;
    State state;
    resize(w,h);
    if(!same){
      rendered_=0;rim_={};
      previous_=View(camera,w,h);raster(previous_);
      image(anchor_depth,GL_DEPTH_COMPONENT32F,w,h);
      glCopyImageSubData(textures_[depth],GL_TEXTURE_2D,0,0,0,0,textures_[anchor_depth],GL_TEXTURE_2D,0,0,0,0,w,h,1);
      image(anchor,GL_RGBA16F,frame.width,frame.height);
      anchor_width_=frame.width;anchor_height_=frame.height;
    }
    glCopyImageSubData(display.linear_texture(),GL_TEXTURE_2D,0,0,0,0,textures_[anchor],GL_TEXTURE_2D,0,0,0,0,frame.width,frame.height,1);
    glBindTexture(GL_TEXTURE_2D,textures_[anchor]);glGenerateMipmap(GL_TEXTURE_2D);
    if(!same)shade(previous_,true);
    reference_epoch_=frame.epoch;samples_=frame.samples;calibrated_=true;
  }
  bool draw(const CameraState &camera,int w,int h,Display &display){
    if(!triangles()||w<=0||h<=0)return false;
    if(rendered_!=camera.epoch||w!=width_||h!=height_){
      State state;
      resize(w,h);
      rim_={};
      const View v(camera,w,h);
      raster(v);shade(v);rendered_=camera.epoch;
    }else if(rim_.advance(camera,now())){
      State state;
      shade(View(camera,w,h));
    }
    display.draw_linear(textures_[lit],w,h);
    return true;
  }
  size_t triangles() const {return scene_.triangles+crowds_.triangles;}
  bool has_crowds() const {return crowds_.triangles!=0;}
  int rim_samples() const {return rim_.count;}
  bool anchored() const {return samples_!=0;}
};
}
