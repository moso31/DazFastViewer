#pragma once
#include "bench/camera.h"
#include "cycles/adapter.h"
#include "render_ir/options.h"
#include <epoxy/gl.h>
#include <QImageReader>
#include <future>
#include <map>
#include <optional>
#include <stop_token>

namespace dfv::editor {
// Cycles 正在上传微观网格时，用普通角色在当前相机下做一次独立的深度测试与光栅化。
// CPU 只在场景版本变化时准备几何。导航过程中只更新相机，完全不读取光追帧。
class SkinNavigation {
  struct Part {
    runtime::Subdivision subdivision;
    std::optional<runtime::GraftSurface> graft;
    size_t member=0;
    ir::Transform world;
    std::vector<ir::Vec3> points;
    std::vector<ir::Triangle> cage;
    std::vector<uint32_t> hidden,materials;
    bool smooth=true;
    const auto &faces()const{
      return graft?graft->triangles(member):subdivision.active()?subdivision.triangles():cage;
    }
  };
  struct Vertex {Vec3 position;std::array<GLbyte,4> normal;std::array<GLubyte,4> color;};
  struct Paint {
    ir::Vec3 color;
    ir::Vec2 scale,offset;
    float opacity;
    int albedo,mask;
  };
  struct Input {
    std::vector<Part> parts;
    std::vector<Paint> materials;
    std::vector<std::filesystem::path> files;
    size_t faces=0;
  };
  struct Key {uint64_t scene=0,revision=0;bool operator==(const Key &)const=default;};
  Key requested_,building_;
  std::future<std::vector<Vertex>> task_;
  std::stop_source stop_;
  bool started_=false;
  GLuint vbo_=0,image_=0;
  GLsizei count_=0;
  uint64_t last_camera_=0;
  int width_=0,height_=0;
  std::array<float,3> background_{};
  float gain_=1;

  // 优先沿用常规细分，先降低独立模型、再降低焊接模型的细分级别。
  // 只复制最终选中的控制笼。顶点缓存至多为 150 万 × 3 × 20 字节。
  static Input snapshot(const ir::Scene &scene,const CyclesAdapter &adapter){
    constexpr size_t limit=1'500'000;
    size_t base=0,joined=0,regular=0;
    for(size_t i=0;i<scene.instances.size();++i){
      const auto &o=scene.instances[i];const auto &m=scene.meshes[o.mesh];
      if(!o.visible||m.triangles.empty()||m.dynamic_palette)continue;
      base+=m.triangles.size();
      size_t part=0;
      if(const auto *g=adapter.graft_surface(i,part)){
        joined+=g->triangles(part).size();
        regular+=g->triangles(part).size();
      }else{
        joined+=m.triangles.size();
        const auto &sub=adapter.subdivision(o.mesh);
        regular+=sub.active()?sub.triangles().size():m.triangles.size();
      }
    }
    if(std::min({regular,joined,base})>limit)return {};
    Input in;
    for(size_t i=0;i<scene.instances.size();++i){
      const auto &o=scene.instances[i];const auto &m=scene.meshes[o.mesh];
      if(!o.visible||m.triangles.empty()||m.dynamic_palette)continue;
      auto &part=in.parts.emplace_back();
      part.world=o.transform;part.hidden=m.hidden_polygons;part.materials=o.materials;part.smooth=m.smooth;
      if(const auto *g=adapter.graft_surface(i,part.member);g&&std::min(regular,joined)<=limit){
        part.graft=*g;part.world=g->transform(scene,uint32_t(i));
      }else{
        if(regular<=limit)part.subdivision=adapter.subdivision(o.mesh);
        if(!part.subdivision.active())part.cage=m.triangles;
        part.points=m.positions;
      }
      in.faces+=part.faces().size();
    }
    for(const auto &m:scene.materials){
      const float alpha=m.cloud||m.transmission>.8f?0.f:std::clamp(m.opacity,0.f,1.f);
      in.materials.push_back({{gamma(m.base_color.x),gamma(m.base_color.y),gamma(m.base_color.z)},
        m.uv_scale,m.uv_offset,alpha,m.color_texture,m.opacity_texture});
    }
    for(const auto &t:scene.textures)in.files.push_back(t.file);
    return in;
  }
  static float gamma(float v){return std::pow(std::clamp(v,0.f,1.f),1.f/2.2f);}
  static std::vector<Vertex> prepare(Input in,std::stop_token stop){
    std::map<int,QImage> images;
    auto texel=[&](int index,float u,float v){
      if(index<0||size_t(index)>=in.files.size())return qRgb(255,255,255);
      auto [it,fresh]=images.try_emplace(index);
      auto &image=it->second;
      if(fresh&&images.size()<=64&&!in.files[index].empty()){
        QImageReader reader(QString::fromStdWString(in.files[index].wstring()));
        reader.setScaledSize({128,128});
        image=reader.read().convertToFormat(QImage::Format_RGB32);
      }
      if(image.isNull())return qRgb(255,255,255);
      const int x=std::clamp(int((u-std::floor(u))*image.width()),0,image.width()-1);
      const int y=std::clamp(int((v-std::floor(v))*image.height()),0,image.height()-1);
      return image.pixel(x,image.height()-1-y);
    };
    std::vector<Vertex> out;out.reserve(3*in.faces);
    for(auto &part:in.parts){
      if(stop.stop_requested())return {};
      if(part.subdivision.active())part.points=part.subdivision.evaluate(part.points);
      const auto &points=part.graft?part.graft->positions():part.points;
      const auto *ids=part.graft?&part.graft->vertices(part.member):nullptr;
      std::vector<Vec3> positions(points.size()),normals(points.size());
      for(size_t i=0;i<points.size();++i){
        const auto p=part.world.point(points[i]);positions[i]={p.x,p.y,p.z};
      }
      auto indices=[&](const ir::Triangle &face){
        auto idx=face.vertices;if(ids)for(auto &i:idx)i=(*ids)[i];return idx;
      };
      auto normal=[&](const auto &f){
        const auto a=positions[f[0]];
        return cross(positions[f[1]]-a,positions[f[2]]-a);
      };
      if(part.smooth)for(const auto &face:part.faces()){
        const auto f=indices(face);const auto n=normal(f);
        for(auto i:f)normals[i]=normals[i]+n;
      }
      for(const auto &face:part.faces()){
        if(stop.stop_requested())return {};
        if(std::binary_search(part.hidden.begin(),part.hidden.end(),face.source_polygon)||
           face.material_slot>=part.materials.size())continue;
        const auto &m=in.materials[part.materials[face.material_slot]];
        if(m.opacity<.1f)continue;
        const auto f=indices(face);
        const auto flat=part.smooth?Vec3{}:normalized(normal(f));
        for(int j=0;j<3;++j){
          const float u=face.uv[j].x*m.scale.x+m.offset.x,v=face.uv[j].y*m.scale.y+m.offset.y;
          const auto tex=texel(m.albedo,u,v);
          const float a=m.opacity*qGray(texel(m.mask,u,v));
          const auto n=part.smooth?normalized(normals[f[j]]):flat;
          out.push_back({positions[f[j]],{GLbyte(n.x*127),GLbyte(n.y*127),GLbyte(n.z*127),0},
                         {GLubyte(m.color.x*qRed(tex)),GLubyte(m.color.y*qGreen(tex)),GLubyte(m.color.z*qBlue(tex)),GLubyte(a)}});
        }
      }
    }
    return out;
  }
public:
  void release(bool context=true){
    stop_.request_stop();
    if(task_.valid()&&task_.wait_for(std::chrono::seconds(0))==std::future_status::ready){
      try{task_.get();}catch(const std::exception &){}
    }
    if(context){if(vbo_)glDeleteBuffers(1,&vbo_);if(image_)glDeleteTextures(1,&image_);}
    vbo_=image_=0;count_=0;requested_={};started_=false;last_camera_=0;
  }
  // 只在呈现上下文中调用。异步任务尚未退出时不覆盖 future，换场景也不等待磁盘。
  void update(uint64_t generation,uint64_t revision,const ir::Scene &scene,const CyclesAdapter &adapter){
    const Key key{generation,revision};
    if(requested_!=key){release();requested_=key;}
    if(task_.valid()){
      if(task_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
      std::vector<Vertex> vertices;
      try{vertices=task_.get();}catch(const std::exception &){return;}
      if(building_==key&&!stop_.stop_requested()&&!vertices.empty()){
        glGenBuffers(1,&vbo_);glBindBuffer(GL_ARRAY_BUFFER,vbo_);
        glBufferData(GL_ARRAY_BUFFER,vertices.size()*sizeof(Vertex),vertices.data(),GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER,0);count_=GLsizei(vertices.size());
      }
    }
    if(started_)return;
    started_=true;building_=key;stop_=std::stop_source{};
    auto in=snapshot(scene,adapter);
    if(!in.faces)return;
    const auto &bg=scene.options.backdrop;
    const auto color=ir::display_color(scene.options,{bg[0],bg[1],bg[2]});
    background_={color.x,color.y,color.z};
    // 顶点色已在显示空间，温和跟随曝光，避免从明亮的光追画面切到暗色代理。
    gain_=std::clamp(std::pow(ir::exposure(scene.options),1.f/6),.65f,1.35f);
    task_=std::async(std::launch::async,prepare,std::move(in),stop_.get_token());
  }
  size_t triangles()const{return size_t(count_)/3;}
  int width()const{return width_;}
  int height()const{return height_;}
  void save(const std::filesystem::path &path)const{
    QImage image(width_,height_,QImage::Format_RGBA8888);
    glBindTexture(GL_TEXTURE_2D,image_);glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,image.bits());
    glBindTexture(GL_TEXTURE_2D,0);image.mirrored().save(QString::fromStdWString(path.wstring()));
  }
  bool draw(uint64_t generation,uint64_t revision,const CameraState &camera,int width,int height){
    if(requested_!=Key{generation,revision}||!count_||width<=0||height<=0)return false;
    glPushAttrib(GL_ALL_ATTRIB_BITS);glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    glUseProgram(0);glActiveTexture(GL_TEXTURE0);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);glDisable(GL_TEXTURE_2D);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    const int w=std::max(1,(width+5)/10),h=std::max(1,(height+5)/10);
    if(!image_||last_camera_!=camera.epoch||w!=width_||h!=height_){
      // 宽高各取一成，投影视锥仍用原视口比例。只复制本次清屏后实际绘制的新画面。
      glViewport(0,0,w,h);glDepthMask(GL_TRUE);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);
      glClearColor(background_[0],background_[1],background_[2],1);
      glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
      const double z=std::max(.00001,.005*camera.distance),extent=z*std::tan(.4)/std::min(width,height);
      glMatrixMode(GL_PROJECTION);glFrustum(-width*extent,width*extent,-height*extent,height*extent,z,std::max(100.,100.*camera.distance));
      glMatrixMode(GL_MODELVIEW);
      glEnable(GL_LIGHTING);glEnable(GL_LIGHT0);glEnable(GL_NORMALIZE);glEnable(GL_COLOR_MATERIAL);
      glColorMaterial(GL_FRONT_AND_BACK,GL_AMBIENT_AND_DIFFUSE);
      glLightModeli(GL_LIGHT_MODEL_TWO_SIDE,GL_TRUE);
      const float a=.46f*gain_,d=.56f*gain_;
      const GLfloat ambient[]={a,a,a,1},diffuse[]={d,d,d,1},light[]={-.32f,.55f,1,0};
      glLightModelfv(GL_LIGHT_MODEL_AMBIENT,ambient);glLightfv(GL_LIGHT0,GL_DIFFUSE,diffuse);glLightfv(GL_LIGHT0,GL_POSITION,light);
      const auto m=camera.matrix();
      const float view[]={m[0],m[1],-m[2],0,m[4],m[5],-m[6],0,m[8],m[9],-m[10],0,0,0,0,1};
      glLoadMatrixf(view);glTranslatef(-m[3],-m[7],-m[11]);
      glEnable(GL_ALPHA_TEST);glAlphaFunc(GL_GREATER,.28f);
      glBindBuffer(GL_ARRAY_BUFFER,vbo_);
      glEnableClientState(GL_VERTEX_ARRAY);glEnableClientState(GL_COLOR_ARRAY);glEnableClientState(GL_NORMAL_ARRAY);
      glVertexPointer(3,GL_FLOAT,sizeof(Vertex),nullptr);
      glNormalPointer(GL_BYTE,sizeof(Vertex),reinterpret_cast<const void *>(offsetof(Vertex,normal)));
      glColorPointer(4,GL_UNSIGNED_BYTE,sizeof(Vertex),reinterpret_cast<const void *>(offsetof(Vertex,color)));
      glDrawArrays(GL_TRIANGLES,0,count_);
      glBindBuffer(GL_ARRAY_BUFFER,0);glDisable(GL_ALPHA_TEST);glDisable(GL_COLOR_MATERIAL);glDisable(GL_LIGHTING);
      if(!image_)glGenTextures(1,&image_);
      glBindTexture(GL_TEXTURE_2D,image_);
      if(width_!=w||height_!=h||!last_camera_){
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
      }
      glReadBuffer(GL_BACK);glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,w,h);
      last_camera_=camera.epoch;width_=w;height_=h;
    }
    glViewport(0,0,width,height);glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    glDisable(GL_DEPTH_TEST);glDisable(GL_LIGHTING);glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,image_);glColor4f(1,1,1,1);
    glBegin(GL_QUADS);
    glTexCoord2f(0,0);glVertex2f(-1,-1);glTexCoord2f(1,0);glVertex2f(1,-1);
    glTexCoord2f(1,1);glVertex2f(1,1);glTexCoord2f(0,1);glVertex2f(-1,1);
    glEnd();
    glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glPopClientAttrib();glPopAttrib();
    return true;
  }
};
}
