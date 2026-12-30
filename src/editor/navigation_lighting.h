#pragma once
#include "bench/camera.h"
#include "render_ir/headlamp.h"
#include "render_ir/night_sky.h"
#include "render_ir/sun_sky.h"
#include <OpenImageIO/imageio.h>
#include <stop_token>

namespace dfv::editor::navigation {
struct Lighting {
  static constexpr int width=512,height=256,limit=8;
  std::vector<ir::AreaLight> lights;
  std::vector<Vec3> sky,background;
  std::array<Vec3,9> sh{};
  std::array<Vec3,3> rotation{};
  Vec3 backdrop{};
  float headlamp=0;
  bool dome=false;

  // 只保留一张小的线性穹顶。按立体角积分二阶球谐，并卷积余弦半球 / π。
  void project() {
    constexpr float pi=std::numbers::pi_v<float>;
    // 提取的主光已单独计算漫反射、镜面反射和阴影。两种环境积分都要扣除这份能量。
    auto luma=[](Vec3 c){return .2126f*c.x+.7152f*c.y+.0722f*c.z;};
    auto dot=[](Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;};
    float average=0,peak=0;int brightest=0;
    for(int i=0;i<width*height;++i){
      const float l=luma(sky[i]);
      average+=l*std::sin((i/width+.5f)*pi/height);
      if(l>peak){peak=l;brightest=i;}
    }
    const float threshold=average*pi*3/(width*height);
    if(dome&&peak>threshold)background=sky;
    const float polar=(brightest/width+.5f)*pi/height,az=pi-2*pi*(brightest%width+.5f)/width;
    const Vec3 sun={std::sin(polar)*std::cos(az),std::sin(polar)*std::sin(az),std::cos(polar)};
    Vec3 power{};
    for(int y=0;y<height;++y){
      const float theta=(y+.5f)*pi/height,z=std::cos(theta),r=std::sin(theta);
      for(int x=0;x<width;++x){
        const float phi=pi-2*pi*(x+.5f)/width,a=r*std::cos(phi),b=r*std::sin(phi);
        const float basis[]={1,2*a,2*b,2*z,3.75f*a*b,3.75f*b*z,3.75f*z*a,
                             .9375f*(a*a-b*b),.3125f*(3*z*z-1)};
        auto c=sky[y*width+x]*(pi*r/(2*width*height));
        if(peak>threshold&&dot(sun,{a,b,z})>.975f){
          const float l=luma(sky[y*width+x]);
          if(l>threshold){
            power=power+c*((1-threshold/l)*4*pi);
            c=c*(threshold/l);
            sky[y*width+x]=sky[y*width+x]*(threshold/l);
          }
        }
        for(int k=0;k<9;++k)sh[k]=sh[k]+c*basis[k];
      }
    }
    if(luma(power)>0){
      ir::AreaLight light;light.kind=ir::LightKind::distant;
      light.power={power.x,power.y,power.z};
      for(int i=0;i<3;++i)light.transform.value[i*4+2]=dot(rotation[i],sun);
      lights.insert(lights.begin(),light);
    }
  }
  bool read_dome(const std::filesystem::path &path,Vec3 tint,std::stop_token stop) {
    if(path.empty())return false;
    const auto name=path.u8string();
    auto file=OIIO::ImageInput::open(std::string(name.begin(),name.end()));
    if(!file)return false;
    const auto &s=file->spec();
    if(s.width<=0||s.height<=0||s.nchannels<3||s.width>32768||s.height>32768)return false;
    // 分块读取，避免在常驻的 Cycles HDRI 之外再分配整张浮点大图。
    const int block=s.tile_height?s.tile_height:32;
    if(int64_t(block)*s.width>8'388'608)return false;
    std::vector<float> data(size_t(s.width)*block*3);
    std::vector<int> samples(width*height);
    sky.assign(width*height,{});
    for(int y=0;y<s.height;y+=block){
      if(stop.stop_requested())return false;
      const int end=std::min(y+block,s.height);
      const bool ok=s.tile_height?
        file->read_tiles(0,0,s.x,s.x+s.width,s.y+y,s.y+end,s.z,s.z+1,0,3,OIIO::TypeDesc::FLOAT,data.data()):
        file->read_scanlines(0,0,s.y+y,s.y+end,s.z,0,3,OIIO::TypeDesc::FLOAT,data.data());
      if(!ok)return false;
      for(int v=y;v<end;++v)for(int u=0;u<s.width;++u){
        const auto *c=&data[((v-y)*s.width+u)*3];
        const int i=(v*height/s.height)*width+u*width/s.width;
        if(std::isfinite(c[0]+c[1]+c[2]))sky[i]=sky[i]+Vec3{c[0]*tint.x,c[1]*tint.y,c[2]*tint.z};
        ++samples[i];
      }
    }
    for(int i=0;i<width*height;++i)if(samples[i])sky[i]=sky[i]*(1.f/samples[i]);
    for(int y=0;y<height;++y)for(int x=0;x<width;++x)
      if(!samples[y*width+x])sky[y*width+x]=sky[(y*s.height/height*height/s.height)*width+x*s.width/width*width/s.width];
    return true;
  }
  void prepare(const ir::RenderOptions &o,ir::Vec3 ambient,std::stop_token stop,bool flat=false) {
    const auto &n=o.environment;
    const auto mode=int(ir::number(n,"Environment Mode",0));
    const bool night=ir::night_enabled(n);
    const auto &bg=o.backdrop;backdrop={bg[0],bg[1],bg[2]};
    dome=n.id.empty()||ir::number(n,"Draw Dome",0);
    // 在从穹顶提取主光之前判断，HDRI 和太阳都不算用户添加的场景灯。
    headlamp=ir::headlamp_gain(o,lights);
    if(!ir::scene_lights(o))lights.clear();
    const auto t=ir::color(n,"Environment Tint");
    const auto intensity=float(ir::number(n,"Environment Intensity",1));
    auto tint=Vec3{t.x,t.y,t.z}*(mode==3?0.f:float(ir::number(n,"Environment Map",1))*intensity);
    if(n.id.empty())tint={ambient.x,ambient.y,ambient.z};
    rotation={Vec3{1,0,0},Vec3{0,1,0},Vec3{0,0,1}};
    if(flat){
      sky.assign(width*height,mode==3?Vec3{}:Vec3{ambient.x,ambient.y,ambient.z});
    }else if(mode==2||night){
      const auto d=ir::solar_direction(n);
      const float daylight=night?float(1-ir::night_astronomy(n).darkness):1;
      double units=ir::number(n,"SS RGB Unit Conversion",1);
      if(!units)units=1./80000;
      const float gain=daylight*intensity*float(ir::number(n,"SS Multiplier",.10132)*units);
      const float power=gain*std::max(0.f,d.z)*float(ir::number(n,"SS Sun Disk Intensity",1))*75;
      ir::AreaLight sun;sun.kind=ir::LightKind::distant;
      sun.transform.value[2]=d.x;sun.transform.value[6]=d.y;sun.transform.value[10]=d.z;
      sun.power={power*t.x,.93f*power*t.y,.82f*power*t.z};
      if(power>0)lights.insert(lights.begin(),sun);
      sky.resize(width*height);
      for(int y=0;y<height;++y){
        const float z=std::cos((y+.5f)*std::numbers::pi_v<float>/height);
        const auto c=Vec3{(4-2*z)*t.x,(5-z)*t.y,7*t.z}*(gain*(z<0?.2f:1.f));
        std::fill_n(sky.begin()+y*width,width,c);
      }
    }else if((mode==0||mode==1)&&read_dome(o.environment_file,tint,stop)){
      // 与 CyclesAdapter::environment 一致的世界方向到 DAZ 穹顶方向变换。
      auto rotate=[&](int axis,double degrees){
        const float a=float(degrees*std::numbers::pi/180),c=std::cos(a),s=std::sin(a);
        for(auto &v:rotation){
          float &p=axis==0?v.y:axis==1?v.z:v.x,&q=axis==0?v.z:axis==1?v.x:v.y;
          const float u=p*c-q*s;q=q*c+p*s;p=u;
        }
      };
      rotate(2,ir::number(n,"Dome Orientation Y",0));rotate(0,ir::number(n,"Dome Orientation X",0));
      rotate(1,-ir::number(n,"Dome Orientation Z",0));rotate(2,-ir::number(n,"Dome Rotation",0));
    }else sky.assign(width*height,tint);
    project();
  }
};
}
