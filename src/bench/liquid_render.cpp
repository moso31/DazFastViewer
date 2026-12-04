#include "bench/liquid_render.h"
#include "bench/liquid_cases.h"
#include "bench/fixtures.h"
#include "cycles/adapter.h"
#include "runtime/geometry_key.h"
#include "render_ir/options.h"
#include "scene/integrator.h"
#include "scene/pass.h"
#include "scene/scene.h"
#include "session/session.h"
#include "session/output_driver.h"
#include <QImage>
#include <QPainter>
#include <fstream>
#include <future>

namespace dfv::liquid::bench {
namespace fs=std::filesystem;
namespace {
using J=nlohmann::json;
constexpr int width=480,height=320;
class Image final:public ccl::OutputDriver{
public:
  QImage pixels;std::string error;
  void write_render_tile(const Tile &tile)override{
    if(tile.size!=tile.full_size){error="验收图像意外分块";return;}
    const auto w=tile.size.x,h=tile.size.y;std::vector<float> linear(size_t(w)*h*4);
    if(!tile.get_pass_pixels("combined",4,linear.data())){error="无法读取 Combined";return;}
    QImage rgb(w,h,QImage::Format_RGB32);
    for(int y=0;y<h;++y){auto *row=reinterpret_cast<QRgb *>(rgb.scanLine(h-1-y));for(int x=0;x<w;++x){
      auto *p=&linear[4*(size_t(y)*w+x)];
      auto c=ir::display_color({}, {p[0],p[1],p[2]},(x+.5f)/w,1-(y+.5f)/h,float(w)/h);
      if(!std::isfinite(c.x+c.y+c.z)){error="液体验收渲染包含非有限像素";return;}
      auto byte=[](float n){return int(std::clamp(n,0.f,1.f)*255+.5f);};row[x]=qRgb(byte(c.x),byte(c.y),byte(c.z));
    }}
    pixels=std::move(rgb);
  }
};
std::string frame_name(uint64_t n){const auto digits=std::to_string(n);return std::string(4-digits.size(),'0')+digits+".png";}
class Sequence {
  fs::path dir_;
  ccl::SessionParams params_;
  ccl::BufferParams buffer_;
  std::unique_ptr<ccl::Session> renderer_;
  std::unique_ptr<CyclesAdapter> adapter_;
  ir::Scene scene_;
  QImage previous_;
  uint64_t previous_frame_=0,previous_fingerprint_=0;
  size_t surface_=0;
  std::vector<ir::Material> materials_;
  CameraState camera_;
public:
  J evidence={{"frames",J::array()}};
  Sequence(const fs::path &dir,const Fixture &f,const ccl::DeviceInfo &device):dir_(dir),scene_(f.scene){
    fs::create_directories(dir_);surface_=scene_.instances.back().mesh;materials_=scene_.materials;
    scene_.environment={.6f,.72f,.86f};ir::AreaLight sun;sun.id="key";sun.kind=ir::LightKind::distant;sun.power={2.8f,2.6f,2.4f};sun.angle=.12f;sun.transform.value={1,0,0,0,0,.8f,.6f,0,0,-.6f,.8f,0};scene_.lights={sun};
    camera_.target={f.camera_target.x,f.camera_target.y,f.camera_target.z};camera_.yaw=f.yaw;camera_.pitch=f.pitch;camera_.distance=f.distance;
    scene_.camera=render_camera(camera_,width,height);
    params_.device=device;params_.background=params_.headless=true;params_.samples=64;params_.threads=3;params_.use_resolution_divider=false;params_.use_auto_tile=false;
    ccl::SceneParams sp;sp.background=true;sp.bvh_type=ccl::BVH_TYPE_DYNAMIC;sp.use_texture_cache=false;sp.auto_texture_cache=false;
    renderer_=std::make_unique<ccl::Session>(params_,sp);auto &scene=*renderer_->scene;
    auto *pass=scene.create_node<ccl::Pass>();pass->set_name(ccl::ustring("combined"));pass->set_type(ccl::PASS_COMBINED);
    scene.integrator->set_use_denoise(false);scene.integrator->set_use_adaptive_sampling(false);scene.integrator->set_max_bounce(8);
    adapter_=std::make_unique<CyclesAdapter>(scene,false,true);adapter_->load(scene_);buffer_.width=buffer_.full_width=width;buffer_.height=buffer_.full_height=height;
    evidence["device"]=device.description;evidence["samples"]=params_.samples;
  }
  QImage draw(const fs::path &path){
    {ccl::thread_scoped_lock lock(renderer_->scene->mutex);adapter_->synchronize(scene_);}
    auto output=std::make_unique<Image>();auto *result=output.get();renderer_->set_output_driver(std::move(output));renderer_->reset(params_,buffer_);renderer_->start();renderer_->wait();
    if(renderer_->progress.get_error())throw std::runtime_error(renderer_->progress.get_error_message());
    if(result->pixels.isNull()||!result->error.empty())throw std::runtime_error("液体验收输出失败 "+result->error);
    fs::create_directories(path.parent_path());if(!result->pixels.save(QString::fromStdWString(path.wstring())))throw std::runtime_error("不能保存图像 "+path.string());
    return result->pixels;
  }
  void capture(const Fixture &f,const State &state,const ir::Mesh &mesh,bool recolor){
    scene_.meshes[surface_]=mesh;scene_.materials=materials_;scene_.instances.back().materials=f.scene.instances.back().materials;const auto &instance=scene_.instances.back();
    if(mesh.material_slots!=std::vector<std::string>{"液面"}||instance.id!=f.system.id+"/surface")throw std::runtime_error("动态液面身份改变");
    if(recolor){editor::MaterialOverrides patch;auto &slot=patch[instance.id]["液面"];slot["base_color"]={.65,.025,.012};slot["transmission"]=.04;slot["roughness"]=.23;editor::apply_material_overrides(scene_,f.scene,patch);}
    scene_.camera=render_camera(camera_,width,height);auto file=frame_name(state.frame);
    auto image=draw(dir_/(recolor?"recolor":"side")/file);
    runtime::GeometryKey fingerprint;fingerprint.points(mesh.positions);fingerprint.topology(mesh);
    for(const auto &p:state.particles){fingerprint.add(p.position.x);fingerprint.add(p.position.y);fingerprint.add(p.position.z);fingerprint.add(p.velocity.x);fingerprint.add(p.velocity.y);fingerprint.add(p.velocity.z);fingerprint.add(std::bit_cast<uint64_t>(p.volume));}
    for(const auto &[id,e]:state.emitters){fingerprint.add(id);fingerprint.add(std::bit_cast<uint64_t>(e.remainder));fingerprint.add(std::bit_cast<uint64_t>(e.volume));fingerprint.add(uint64_t(e.random));}
    if(recolor){int different=0;for(int y=0;y<height;++y)for(int x=0;x<width;++x){auto a=image.pixel(x,y),b=previous_.pixel(x,y);
        different+=std::abs(qRed(a)-qRed(b))+std::abs(qGreen(a)-qGreen(b))+std::abs(qBlue(a)-qBlue(b))>12;}
      evidence["recolor"]={{"frame",state.frame},{"different_pixels",different},{"physical_state_identical",state.frame==previous_frame_&&previous_fingerprint_==fingerprint.value}};
    }else{previous_=image;previous_frame_=state.frame;previous_fingerprint_=fingerprint.value;
      evidence["frames"].push_back({state.frame,mesh.positions.size(),mesh.triangles.size(),state.particles.size()});
      QImage overlay=image;QPainter dots(&overlay);dots.setPen(QColor(255,80,130,205));
      const auto view=camera_.matrix();const auto focal=std::min(width,height)*.5f/std::tan(.4f);
      for(const auto &p:state.particles){auto d=p.position-Vec3{view[3],view[7],view[11]};auto z=d.x*view[2]+d.y*view[6]+d.z*view[10];if(z<=0)continue;
        dots.drawPoint(QPointF(width*.5+(d.x*view[0]+d.y*view[4]+d.z*view[8])*focal/z,height*.5-(d.x*view[1]+d.y*view[5]+d.z*view[9])*focal/z));}
      dots.end();fs::create_directories(dir_/"particles");if(!overlay.save(QString::fromStdWString((dir_/"particles"/file).wstring())))throw std::runtime_error("无法保存粒子与液面对照图");
      if(f.system.id=="liquid-ball"||f.system.id=="liquid-box"){auto top=camera_;top.pitch=1.56f;top.target.z=0;top.distance=1.55f;++top.epoch;scene_.camera=render_camera(top,width,height);draw(dir_/"top"/file);}
    }
  }
};
J individual(const std::string &name,const fs::path &root,const fs::path &actor,const std::vector<fs::path> &roots,const ccl::DeviceInfo &device){
  auto execute=[&](const std::string &kind,const std::string &variant,Fixture f){Sequence frames(root/name/variant,f,device);
    auto metrics=measure(kind,std::move(f),[&](const auto &layout,const auto &state,const auto &surface,bool recolor){frames.capture(layout,state,surface,recolor);});
    metrics["renders"]=frames.evidence;auto &r=frames.evidence.at("recolor");metrics["passed"]=metrics.at("passed").get<bool>()&&r.at("physical_state_identical").get<bool>()&&r.at("different_pixels").get<int>()>10;
    return metrics;};
  auto f=fixture(name,actor,roots);auto metrics=execute(name,"base",f);
  if(name=="ball"){auto control=execute("box","box",fixture("box",{},{}));metrics["passed"]=metrics["passed"].get<bool>()&&control["passed"].get<bool>();metrics["equal_volume_box"]=std::move(control);}
  if(name=="arm"){
    auto viscous=f,sticky=f;viscous.system.viscosity*=5;sticky.system.adhesion*=4;
    auto v=execute(name,"viscous",viscous),a=execute(name,"high-adhesion",sticky);
    const bool changed=v["skin_frames"]!=metrics["skin_frames"]&&a["skin_frames"]!=metrics["skin_frames"];
    metrics["passed"]=metrics["passed"].get<bool>()&&changed;metrics["controls_influence_flow"]=changed;
    metrics["higher_viscosity"]=std::move(v);metrics["higher_adhesion"]=std::move(a);
  }
  return metrics;
}
}
int render_batch(const fs::path &output,const fs::path &actor,const std::vector<fs::path> &roots){
  const auto devices=ccl::Device::available_devices(ccl::DEVICE_MASK_OPTIX|ccl::DEVICE_MASK_CPU);
  if(devices.empty())throw std::runtime_error("没有可用的 Cycles 设备");
  auto gpu=std::find_if(devices.begin(),devices.end(),[](const auto &d){return d.type==ccl::DEVICE_OPTIX;});const auto device=gpu==devices.end()?devices.front():*gpu;
  std::vector<std::future<J>> jobs;fs::create_directories(output);
  for(std::string name:{"ball","cup","arm"})jobs.push_back(std::async(std::launch::async,[&,name]{
    J result;try{result=individual(name,output,actor,roots,device);}catch(const std::exception &e){result={{"passed",false},{"error",e.what()}};}
    result["case"]=name;std::ofstream(output/(name+".json"))<<result.dump(2);return result;}));
  J summary={{"passed",true},{"cases",J::object()},{"sample_period_frames",3},{"last_frame",sequence_frames},{"fps",fps}};
  for(auto &job:jobs){
    auto r=job.get();bool pass=r.at("passed").get<bool>();std::set<int> available;
    if(r.contains("renders"))for(const auto &frame:r.at("renders").at("frames"))available.insert(frame.at(0).get<int>());
    for(int frame=0;frame<=sequence_frames;frame+=3)if(!available.contains(frame))pass=false;
    summary["cases"][r.at("case").get<std::string>()]=pass;if(!pass)summary["passed"]=false;
  }
  std::ofstream(output/"batch.json")<<summary.dump(2);return summary["passed"].get<bool>()?0:1;
}
}
