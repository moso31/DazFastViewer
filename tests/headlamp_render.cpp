#include "bench/fixtures.h"
#include "bench/output.h"
#include "cycles/adapter.h"
#include "cycles/runtime_paths.h"
#include "editor/navigation_lighting.h"
#include "render_ir/default_options.h"
#include "scene/integrator.h"
#include "scene/pass.h"
#include "scene/scene.h"
#include "scene/shader.h"
#include "session/session.h"
#include "util/path.h"
#include <OpenColorIO/OpenColorIO.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>

using namespace dfv;
namespace fs=std::filesystem;
using J=nlohmann::json;
static void check(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}

int main(int argc,char **argv)try{
  check(argc>=3,"HeadlampRenderTest <输出目录> <运行包目录> [cuda]");
  const auto output=fs::absolute(argv[1]);fs::create_directories(output);
  auto config=OCIO_NAMESPACE::Config::CreateRaw()->createEditableCopy();
  config->setRole("scene_linear","raw");OCIO_NAMESPACE::SetCurrentConfig(config);
  ccl::path_init(fs::absolute(argv[2]).string(),cycles_user_directory());
  const bool cuda=argc>3&&std::string(argv[3])=="cuda";
  const auto devices=ccl::Device::available_devices(cuda?ccl::DEVICE_MASK_CUDA:ccl::DEVICE_MASK_OPTIX);
  check(!devices.empty(),"找不到渲染设备");
  ccl::SessionParams params;params.device=devices.front();params.background=params.headless=true;
  params.samples=16;params.threads=4;params.use_auto_tile=params.use_resolution_divider=false;
  ccl::SceneParams sp;sp.background=true;sp.bvh_type=ccl::BVH_TYPE_DYNAMIC;
  sp.use_texture_cache=false;sp.auto_texture_cache=false;
  double trace_ms=0;
  ccl::Session session(params,sp);auto &scene=*session.scene;
  session.dfv_event=[&](const char *name,uint64_t,double ms){if(std::string_view(name)=="path_trace")trace_ms+=ms;};
  auto *pass=scene.create_node<ccl::Pass>();pass->set_name(ccl::ustring("combined"));pass->set_type(ccl::PASS_COMBINED);
  scene.integrator->set_use_denoise(false);scene.integrator->set_use_adaptive_sampling(false);
  scene.integrator->set_max_bounce(8);scene.integrator->set_seed(1337);
  CyclesAdapter adapter(scene,true);
  ir::Scene s;s.options.environment=ir::default_options(true);
  auto set=[&](const char *id,double v){
    auto &node=s.options.environment;const auto *p=ir::option(node,id);check(p,id);
    ir::set_option(node,size_t(p-node.parameters.data()),0,v);
  };
  set("Environment Mode",3);
  CameraState eye;eye.yaw=eye.pitch=0;eye.distance=2;eye.target={};
  s.camera=render_camera(eye,240,160);
  ir::Material surface;surface.id="panel";surface.specular=0;surface.roughness=1;
  s.materials={surface};
  ir::Mesh panel;panel.id="panel";panel.material_slots={"panel"};panel.smooth=false;
  panel.positions={{-8,0,-.6f},{8,0,-.6f},{8,0,.6f},{-8,0,.6f}};
  ir::Triangle a,b;a.vertices={0,1,2};b.vertices={0,2,3};panel.triangles={a,b};s.meshes={panel};
  ir::Instance wall;wall.id="panel";wall.materials={0};s.instances={wall};
  adapter.load(s);
  J records=J::array();std::vector<float> frame;
  auto render=[&](std::string name,const ir::Delta &delta={},bool sync=false){
    {
      ccl::thread_scoped_lock lock(scene.mutex);
      if(sync)adapter.synchronize(s);else adapter.apply(delta);
    }
    ccl::BufferParams buffers;const int w=s.camera.width,h=s.camera.height;
    buffers.width=buffers.full_width=w;buffers.height=buffers.full_height=h;
    fs::create_directories(output/name);
    auto driver=std::make_unique<Output>(output/name,false,s.options);auto *result=driver.get();
    session.set_output_driver(std::move(driver));trace_ms=0;
    session.reset(params,buffers);session.start();session.wait();
    check(!session.progress.get_error(),session.progress.get_error_message().c_str());
    check(result->written&&result->error.empty(),"无法读取渲染图像");
    auto red=[&](int x,int y){
      double sum=0;for(int i=-2;i<=2;++i)for(int j=-2;j<=2;++j)sum+=result->linear_pixels[4*((y+i)*w+x+j)];
      return sum/25;
    };
    double mean=0;
    for(size_t i=0;i<result->linear_pixels.size();i+=4)mean+=result->linear_pixels[i];
    const std::array values={red(w/2,h/2),red(6,h/2),red(w/2,5),mean/(w*h)};
    records.push_back({{"case",name},{"trace_ms",trace_ms},{"red_center_edge_sky_mean",values}});
    std::cout<<records.back().dump()<<std::endl;
    frame=std::move(result->linear_pixels);
    return values;
  };
  auto options=[&]{ir::Delta d;d.options=s.options;return d;};
  auto camera=[&]{ir::Delta d;d.camera=s.camera;return d;};
  const auto lit=render("scene-only");
  check(lit[0]>.1&&lit[1]>.02&&lit[1]<lit[0]*.85&&lit[2]<.001,"仅场景头灯无效、光锥错误或照亮了背景");
  set("Auto Headlamp",0);check(render("off",options())[0]<.001,"关闭后仍残留头灯光照");
  set("Auto Headlamp",1);set("DFV Headlamp Intensity",2);
  check(std::abs(render("double",options())[0]/lit[0]-2)<.01,"强度没有线性变化");
  set("DFV Headlamp Intensity",1);render("reset",options());
  eye.yaw=std::numbers::pi_v<float>;eye.target.x=3;
  s.camera=render_camera(eye,240,160);
  check(std::abs(render("opposite",camera())[0]/lit[0]-1)<.01,"相机移到另一侧后光锥未跟随");
  eye.distance=4;s.camera=render_camera(eye,240,160);
  check(std::abs(render("far",camera())[0]/lit[0]-.625)<.01,"头灯距离衰减错误");
  check(adapter.stats().geometry_updates==0,"移动相机或编辑头灯重建了网格");
  ir::AreaLight lamp;lamp.id="green";lamp.kind=ir::LightKind::point;lamp.power={0,20,0};
  lamp.transform=ir::Transform::translate({3,2,0});s.lights={lamp};
  check(render("green-light",{},true)[0]<.001,"已有绿灯时仍叠加白色头灯");
  s.lights[0].power={};ir::Delta edit;edit.lights={{0,s.lights[0]}};
  check(render("zero-power",edit)[0]>.1,"灯功率归零后未恢复自动头灯");
  edit.lights[0].value=lamp;check(render("power-back",edit)[0]<.001,"重新点亮场景灯时头灯仍开启");
  set("Auto Headlamp",2);check(render("forced",options())[0]>.1,"手动开启没有叠加补光");
  set("Environment Mode",1);set("Environment Intensity",0);
  check(render("dome-only",options())[0]<.001,"仅穹顶未屏蔽头灯");
  set("Environment Mode",0);s.lights.clear();set("Auto Headlamp",1);
  check(render("removed",{},true)[0]>.1,"移动相机以外的完整同步未恢复头灯");
  surface.id="cutout";surface.opacity=0;s.materials.push_back(surface);
  wall.id="cutout";wall.materials={1};wall.transform=ir::Transform::translate({0,1,0});s.instances.push_back(wall);
  check(std::abs(render("cutout",{},true)[0]/lit[0]-.625)<.01,"透明裁切中断头灯或改变了光程");

  // 固定相机、采样数、HDRI 和反弹次数。交替开关，剔除预热、编译与磁盘写出。
  s=build_fixture(false,output);s.lights.clear();s.options.environment=ir::default_options(true);
  eye.yaw=.12f;eye.pitch=.2f;eye.distance=6;eye.target={0,0,1};s.camera=render_camera(eye,640,360);
  s.options.environment_file=output/"dome.exr";
  std::vector<float> hdr(32*16*3,.08f);std::fill_n(hdr.begin()+3*(6*32+13),3,15.f);
  auto image=OIIO::ImageOutput::create(s.options.environment_file.string());
  check(image&&image->open(s.options.environment_file.string(),OIIO::ImageSpec(32,16,3,OIIO::TypeDesc::FLOAT))&&
        image->write_image(OIIO::TypeDesc::FLOAT,hdr.data())&&image->close(),"测试穹顶写入失败");
  for(bool flat:{false,true}){
    editor::navigation::Lighting lighting;lighting.prepare(s.options,s.environment,{},flat);
    check(lighting.headlamp==1,"预览把穹顶主光当成场景灯");
  }
  // 对照普通 Cycles 聚光灯。光源朝向局部 -Z，在焦点距离处匹配轴心辐照度。
  ir::AreaLight spot;spot.id="camera-spot";spot.kind=ir::LightKind::spot;spot.transform=s.camera.transform;
  for(int k:{2,6,10})spot.transform.value[k]*=-1;
  const float f=std::tan(s.camera.fov*.5f),d2=eye.distance*eye.distance,pi=std::numbers::pi_v<float>;
  spot.angle=2*std::acos(ir::headlamp_cone(f*s.camera.width/s.camera.height,f).outer_cos);
  const float power=4*pi*pi*d2/(1+d2/16);
  spot.power={power,power,power};
  params.samples=128;render("warmup",{},true);
  const std::array names={"dome-without-headlamp","dome-and-scene","ordinary-spot"};
  std::vector<double> times[3];double sky[3]{},mean[3]{};std::vector<float> previous[3];J noise;
  for(int i=0;i<6;++i){
    scene.integrator->set_seed(1337+i);
    for(int j=0;j<3;++j){
      const int k=(i+j)%3;set("Auto Headlamp",k==1);
      const bool change_lights=k==2?s.lights.empty():!s.lights.empty();
      s.lights.clear();if(k==2)s.lights.push_back(spot);
      const auto *world=scene.default_background->graph.get();
      auto values=render(names[k],options(),change_lights);
      if(!change_lights)check(scene.default_background->graph.get()==world,"只调头灯时重建了 HDRI 着色器");
      sky[k]=values[2];mean[k]=values[3];if(i)times[k].push_back(trace_ms);
      // 同一照明方案用两个种子重复渲染，比较全图线性 RGB 的平均绝对差。
      if(i==1)previous[k]=std::move(frame);
      if(i==2){
        double diff=0;
        for(size_t p=0;p<frame.size();++p)if(p%4!=3)diff+=std::abs(frame[p]-previous[k][p]);
        noise[names[k]]=diff/(frame.size()/4*3);
      }
    }
    check(sky[0]>0&&std::abs(sky[0]-sky[1])<.001,"头灯改变了 HDRI 背景");
    check(mean[1]>mean[0]+.005,"穹顶与场景模式没有叠加头灯");
    check(mean[2]>mean[0]+.005,"对照聚光灯未生效");
  }
  for(auto &t:times)std::sort(t.begin(),t.end());
  J report={{"device",params.device.description},{"samples",params.samples},{"cases",records},{"mean_absolute_rgb_change",noise},
            {"off_ms",times[0][2]},{"on_ms",times[1][2]},{"spot_ms",times[2][2]},{"ratio",times[1][2]/times[0][2]}};
  std::ofstream(output/"checks.json")<<report.dump(2);
  std::cout<<"PASS "<<times[0][2]<<" ms / "<<times[1][2]<<" ms / "<<times[2][2]<<" ms\n";
  return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<std::endl;return 1;}
