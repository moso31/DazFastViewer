#pragma once
#include "bench/output.h"
#include "cycles/adapter.h"
#include "skin/micro_surface.h"
#include "scene/scene.h"
#include "scene/mesh.h"
#include "scene/object.h"
#include "scene/pass.h"
#include "scene/integrator.h"
#include "session/session.h"
#include "device/device.h"
#include <cuew.h>
#include <fstream>
#include <numbers>
#include <thread>

namespace dfv {
// 独立材质试片，不读取用户资产。用同一会话检查换部位、缩放、导航停稳和远景恢复。
inline int micro_skin_check(const ccl::DeviceInfo &device,const std::filesystem::path &output,bool complexion_only=false){
  using namespace ccl;
  auto check=[](bool ok,const char *why){if(!ok)throw std::runtime_error(why);};
  SessionParams params;params.device=device;params.background=params.headless=true;params.samples=24;
  params.threads=4;params.use_resolution_divider=false;params.use_auto_tile=false;
  SceneParams sp;sp.background=true;sp.bvh_type=BVH_TYPE_DYNAMIC;sp.use_texture_cache=false;sp.auto_texture_cache=false;
  Session session(params,sp);auto &scene=*session.scene;
  auto *pass=scene.create_node<Pass>();pass->set_name(ustring("combined"));pass->set_type(PASS_COMBINED);
  scene.integrator->set_use_denoise(false);scene.integrator->set_use_adaptive_sampling(false);
  skin::Profile profile;profile.enabled=true;CyclesAdapter adapter(scene);
  auto cache_pool=std::make_shared<runtime::ViewCachePool>();
  size_t device_memory=0;
  check(cuDeviceTotalMem&&cuDeviceTotalMem(&device_memory,device.num)==CUDA_SUCCESS&&device_memory,"无法查询渲染设备容量");
  cache_pool->configure(device.description,device_memory,runtime::default_view_cache_bytes);adapter.skin_cache_pool(cache_pool);
  ir::Scene source;source.environment={.13f,.14f,.17f};
  ir::Material clay;clay.id="sample";clay.roughness=.55f;clay.base_color={.46f,.33f,.225f};source.materials={clay};
  ir::AreaLight sun;sun.id="key";sun.kind=ir::LightKind::distant;sun.power={2.5f,2.4f,2.25f};sun.angle=.055f;
  sun.transform.value={-.6f,0,.8f,0, 0,1,0,0, -.8f,0,-.6f,0};source.lights={sun};
  ir::Mesh mesh;mesh.id="sample";mesh.material_slots={"Body","Arms","Legs","Fingernails","Toenails"};
  mesh.positions={{-.018f,-.018f,0},{-.018f,.018f,0},{.018f,.018f,0},{.018f,-.018f,0}};
  mesh.triangles.resize(2);mesh.triangles[0].vertices={0,1,2};mesh.triangles[1].vertices={2,3,0};
  source.meshes={mesh};ir::Instance inst;inst.id="tile";inst.materials={0,0,0,0,0};source.instances={inst};
  BufferParams buffers;buffers.full_width=buffers.width=source.camera.width=512;buffers.full_height=buffers.height=source.camera.height=384;
  nlohmann::json report=nlohmann::json::array();
  auto render=[&](const char *name,bool detailed=true){
    for(auto *geometry:scene.geometry)if(geometry->is_mesh())
      check(std::any_of(scene.objects.begin(),scene.objects.end(),[&](auto *o){return o->get_geometry()==geometry;}),
            "存在没有对象的网格，材质置换无法取得有效对象索引");
    auto folder=output/name;std::filesystem::create_directories(folder);auto result=std::make_unique<Output>(folder);auto *written=result.get();
    session.set_output_driver(std::move(result));session.reset(params,buffers);session.start();session.wait();
    check(!session.progress.get_error(),session.progress.get_error_message().c_str());
    check(written->written&&written->error.empty()&&!written->linear_pixels.empty(),"微观几何渲染未写出");
    double mean=0,square=0;
    const auto &pixels=written->linear_pixels;
    for(size_t i=0;i<pixels.size();i+=4){mean+=pixels[i];square+=pixels[i]*pixels[i];}
    mean*=4./pixels.size();const double sigma=std::sqrt(std::max(0.,square*4/pixels.size()-mean*mean));
    report.push_back({{"sample",name},{"triangles",adapter.stats().micro_triangles},{"hairs",adapter.stats().micro_hairs},{"mean",mean},{"sigma",sigma}});
    if(!(mean>.008&&(detailed?(sigma>.002&&adapter.stats().micro_triangles>0):adapter.stats().micro_triangles==0)))
      throw std::runtime_error(std::string("试片均匀或微观几何状态不符 ")+report.back().dump());
    return pixels;
  };
  if(complexion_only){
    // 只用蓝色平面验证材质链。填充定位用的控制点，其余顶点不参与三角面。
    auto &tile=source.meshes[0];
    tile.positions.resize(16556);
    tile.source_polygon_count=16368;tile.polygon_groups={"lPectoral","rPectoral"};
    source.materials[0].base_color={.24f,.51f,.72f};
    source.materials[0].roughness=.42f;
    source.camera.transform.value[11]=-.020f;
    auto rest=source;
    auto &points=rest.meshes[0].positions;
    for(int i=0;i<4;++i)points[i].x+=.04f;
    points[6569]={.03f,0,0};points[3913]={.038f,0,0};points[3911]={.022f,0,0};
    points[3903]={.03f,.008f,0};points[3896]={.03f,-.008f,0};
    profile.lod=1;profile.hair=false;profile.duct_count=profile.gland_height=profile.nipple_folds=profile.nipple_root_folds=profile.nipple_mid_folds=profile.nipple_height=0;
    profile.areola_pigment=profile.areola_roughness=0;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{{0,profile}});adapter.synchronize(source);}
    auto original=render("original");
    auto variant=[&](const char *name,double color,double rough,bool graft=false){
      if(graft){profile.genital_pigment=color;profile.genital_roughness=rough;}
      else{profile.areola_pigment=color;profile.areola_roughness=rough;}
      {thread_scoped_lock lock(scene.mutex);adapter.skin_options({{0,profile}},rest);}
      const auto pixels=render(name);
      double delta=0;
      for(size_t i=0;i<pixels.size();++i)delta+=std::abs(pixels[i]-original[i]);
      report.back()["mean_abs_change"]=delta/pixels.size();
      return delta/pixels.size();
    };
    const double tint=variant("color",1,0),rough=variant("roughness",0,3),restored=variant("restored",0,0);
    // 关闭轮廓、开口、腺体和着色后，在蓝色试片内部比较大面积的几何明暗变化。
    // 按小块取平均并看中位数，单独几个很深的凹点无法通过这项检查。
    profile.breast_mode=0;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_options({{0,profile}},rest);}
    const auto plain=render("base_skin");
    std::vector<double> blocks;
    for(int y=64;y<320;y+=32)for(int x=64;x<320;x+=32){
      double change=0;
      for(int j=y;j<y+32;++j)for(int i=x;i<x+32;++i){
        const auto k=4*(j*buffers.width+i);
        change+=std::abs(original[k+1]-plain[k+1]);
      }
      blocks.push_back(change/1024);
    }
    std::sort(blocks.begin(),blocks.end());
    report.back()["median_block_change"]=blocks[blocks.size()/2];
    check(tint>.001&&rough>.00001&&restored<.00001,"局部色素、粗糙度或还原异常");
    check(blocks[blocks.size()/2]>.009,"试片外围的起伏过少");

    // 用附件替换蓝色平面。材质与宿主分开，防止借用宿主的属性节点误通过。
    ir::Mesh patch;patch.id="patch";patch.material_slots={"GP_Labia Minora"};
    patch.polygon_groups={"Left Labium Majora 1"};
    patch.graft_target_vertices=16556;patch.source_polygon_count=2238;
    patch.positions.assign(tile.positions.begin(),tile.positions.begin()+4);
    patch.positions.resize(2254);
    patch.positions[987]={.004f,-.019f,-.003f};patch.positions[1395]={-.026f,-.019f,-.003f};
    patch.positions[914]={.001f,.011f,-.003f};patch.positions[1312]={-.023f,.011f,-.003f};
    patch.graft_vertex_pairs={{5,922},{1282,10689}};
    for(uint32_t i=100;i<142;++i)patch.graft_vertex_pairs.push_back({i,i});
    for(uint32_t i=0;i<2;++i){
      auto &t=tile.triangles[i];t.source_polygon=i;
      ir::Polygon f;f.vertices.assign(t.vertices.begin(),t.vertices.end());f.uv.resize(3);
      tile.polygons.push_back(f);patch.polygons.push_back(f);
    }
    patch.triangles=tile.triangles;
    tile.hidden_polygons=patch.graft_hidden_polygons={0,1};
    source.meshes.push_back(std::move(patch));
    ir::Instance part;part.id="patch";part.graft_source=0;part.mesh=1;part.materials={1};
    source.instances.push_back(part);
    source.materials.push_back(source.materials.front());source.materials.back().id="independent";
    rest=source;
    profile.genital_pigment=profile.genital_roughness=0;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{{0,profile}});adapter.synchronize(source);}
    original=render("graft-original");
    const double graft_color=variant("graft-color",1,0,true),graft_rough=variant("graft-roughness",0,3,true);
    const double graft_restore=variant("graft-restored",0,0,true);
    check(graft_color>.0001&&graft_rough>.00001&&graft_restore<.00001,"附件独立材质未接收色素、粗糙度或未还原");
    // 同一蓝色试片切到内壁槽。只改变参考坐标与槽位，验证最终 Cycles 材质而非高度图。
    auto &wall=source.meshes[1];
    wall.id="wall-tile";wall.material_slots={"GP_Vagina"};wall.polygon_groups={"Vagina"};
    rest=source;
    auto &ref=rest.meshes[1].positions;
    for(unsigned i=0;i<4;++i)ref[i]={.014f,.015f+ref[i].y,-.04f+ref[i].x};
    ref[987]={.015f,0,0};ref[1395]={-.015f,0,0};
    ref[914]={.012f,.02f,0};ref[1312]={-.012f,.02f,0};
    profile.wall_wetness=profile.wall_strand_density=0;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{{0,profile}});adapter.synchronize(source);}
    original=render("wall-dry");
    profile.wall_wetness=1;
    const double wet=variant("wall-wet",0,0,true);
    const auto base_count=adapter.stats().micro_triangles;
    profile.wall_strand_density=1;
    variant("wall-filaments",0,0,true);
    check(wet>.00001&&adapter.stats().micro_triangles>base_count,"内壁材质或黏液拉丝未进入 Cycles");
    // 去掉两层宏观位移，保持同一镜头，检查微米层上的细纹是否真正进入着色。
    profile.wall_strand_density=profile.vaginal_folds_um=profile.vaginal_wrinkles_um=0;
    profile.wall_grain_height_um=0;profile.lod=2;
    source.camera.transform.value[11]=-.0011f;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{{0,profile}});adapter.synchronize(source);}
    original=render("wall-micro");
    profile.wall_grain_height_um=skin::defaults.wall_grain_height_um;
    const double grain=variant("wall-grain",0,0,true);
    check(grain>.0001,"近摄试片缺少微米细纹");

    // 直径 30 毫米的独立蓝色管道。从轴线上取景，只开跨壁长丝，对照同一圈壁面。
    // 150 至 749 避开焊接点和基型定位点，所有面均由此处生成。
    wall.id="wall-tube";wall.triangles.clear();wall.polygons.clear();
    constexpr uint32_t first=150,sides=24,rows=25;
    for(uint32_t j=0;j<rows;++j)for(uint32_t i=0;i<sides;++i){
      const float angle=2*std::numbers::pi_v<float>*i/sides;
      const auto a=first+j*sides+i,b=first+j*sides+(i+1)%sides;
      wall.positions[a]={.015f*std::cos(angle),.015f*std::sin(angle),.012f+.0025f*j};
      if(j+1==rows)continue;
      for(auto tri:{std::array{a,a+sides,b+sides},std::array{b+sides,b,a}}){
        wall.triangles.push_back({tri,{},0,0,uint32_t(wall.polygons.size())});
        ir::Polygon face;face.vertices.assign(tri.begin(),tri.end());face.uv.resize(3);
        wall.polygons.push_back(std::move(face));
      }
    }
    source.camera.transform.value[11]=0;source.camera.fov=.94f;
    rest=source;
    auto &reference=rest.meshes[1].positions;
    for(uint32_t i=first;i<first+rows*sides;++i){reference[i].y+=.015f;reference[i].z*=-1;}
    reference[987]={.015f,0,0};reference[1395]={-.015f,0,0};
    reference[914]={.012f,.02f,0};reference[1312]={-.012f,.02f,0};
    profile=skin::defaults;profile.enabled=true;profile.lod=1;profile.hair=false;
    profile.wall_strand_span_mm=profile.wall_bridge_span_mm=0;
    profile.genital_pigment=profile.genital_roughness=0;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{{0,profile}});adapter.synchronize(source);}
    original=render("tube-plain");
    const auto plain_count=adapter.stats().micro_triangles;
    profile.wall_bridge_span_mm=skin::defaults.wall_bridge_span_mm;
    const double bridge=variant("tube-bridges",0,0,true);
    check(bridge>.00001&&adapter.stats().micro_triangles>plain_count,"管道内没有可见的跨壁拉丝");

    // 展平的连续试片。左侧为内壁，中央跨越两种外侧面组，最右为保护面。
    wall.id="wall-transition";wall.triangles.clear();wall.polygons.clear();
    wall.material_slots={"GP_Vagina","GP_Labia Minora","GP_Torso"};
    wall.polygon_groups={"Vagina","Hip","Left Labium Majora 1"};
    source.instances[1].materials={1,1,1};
    constexpr uint32_t columns=19;
    for(uint32_t j=0;j<columns;++j)for(uint32_t i=0;i<columns;++i){
      const auto a=first+j*columns+i;
      wall.positions[a]={(float(i)-9)*.002f,(float(j)-9)*.002f,0};
      if(j+1==columns||i+1==columns)continue;
      const uint32_t material=i<7?0:i<13?1:2,group=i<7?0:i<10||i>=13?1:2;
      for(auto tri:{std::array{a,a+columns,a+columns+1},std::array{a+columns+1,a+1,a}}){
        wall.triangles.push_back({tri,{},material,group,uint32_t(wall.polygons.size())});
        ir::Polygon face;face.vertices.assign(tri.begin(),tri.end());face.uv.resize(3);
        face.material_slot=material;face.polygon_group=group;wall.polygons.push_back(std::move(face));
      }
    }
    source.camera.transform.value[11]=-.020f;source.camera.fov=.82f;
    auto strip=source;
    auto &coords=strip.meshes[1].positions;
    for(uint32_t i=first;i<first+columns*columns;++i){
      const float d=coords[i].x+.004f;
      coords[i]={.002f+.6f*d,.015f+coords[i].y,-.003f+.8f*d};
    }
    for(auto id:{987,1395,914,1312})coords[id]=reference[id];
    rest=std::move(strip);
    profile.wall_bridge_span_mm=profile.wall_outer_mix=0;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{{0,profile}});adapter.synchronize(source);}
    original=render("transition-off");
    profile.wall_outer_mix=skin::defaults.wall_outer_mix;
    const double transition=variant("transition-on",0,0,true);
    std::ofstream(output/"complexion.json")<<report.dump(2);
    check(transition>.00001,"连续试片缺少内外过渡");
    return 0;
  }
  auto sample=[&](const char *name,const char *group,uint32_t slot,float distance,ir::Vec3 centre={}){
    source.camera.transform.value[11]=-distance;
    source.meshes[0].polygon_groups={group};for(auto &t:source.meshes[0].triangles)t.material_slot=slot;
    auto rest=source;for(auto &p:rest.meshes[0].positions){
      if(slot==3||slot==4)p.y=-p.y; // 甲板试片取背侧，指趾试片取掌跖侧。
      p=ir::Transform::translate(centre).point(p);
    }
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{{0,profile}});adapter.synchronize(source);}
    return render(name);
  };
  sample("palm","lHand",1,.009f,{.5507f,-.0246f,1.050f});sample("sole","rFoot",2,.009f,{.23774f,-.04308f,0});
  // 斜视主褶与高光，尽量暴露疏采样的锯齿。四档使用相同的取景和种子。
  const auto front=source.camera;
  source.camera.transform.value={1,0,0,0, 0,.6f,.8f,-.0072f, 0,-.8f,.6f,0};
  for(int level=0;level<4;++level){
    profile.lod=level;
    sample(("palm-lod"+std::to_string(level)).c_str(),"lHand",1,.0054f,{.5507f,-.0246f,1.050f});
  }
  source.camera=front;profile=skin::defaults;profile.enabled=true;
  {
    // 同一 16 mm 指腹在 900 像素短边上取景，只改逐像素强度，分开记录属性和实际设备分配。
    const auto original=buffers;
    constexpr int resolution=900;
    buffers.full_width=buffers.width=source.camera.width=resolution;
    buffers.full_height=buffers.height=source.camera.height=resolution;
    for(auto &p:source.meshes[0].positions)p.x=std::copysign(.008f,p.x);
    const auto *gpu=static_cast<GPUDevice *>(session.device.get());
    for(int percent:{10,20,50}){
      const float distance=.016f/(2*std::tan(.5f*source.camera.fov)*(.01f*percent));
      const auto name="finger-"+std::to_string(percent);
      auto draw=[&](const std::string &tag,double strength){
        profile.ridge_mid=strength;
        auto pixels=sample(tag.c_str(),"lMid3",1,distance,{.5422f,-.0237f,1.050f});
        report.back()["ridge_bytes"]=adapter.stats().micro_ridge_bytes;
        report.back()["cuda_bytes"]=gpu->dfv_device_bytes();
        return pixels;
      };
      const auto flat=draw(name+"-off",0);
      const auto count=adapter.stats().micro_triangles;
      check(!adapter.stats().micro_ridge_bytes,"关闭中景指纹后仍上传属性");
      const auto raised=draw(name,1);
      check(count==adapter.stats().micro_triangles,"中景指纹改变了细分预算");
      const int radius=resolution*percent/200-2;
      double change=0;
      for(int y=-radius;y<radius;++y)for(int x=-radius;x<radius;++x){
        const auto offset=4*((y+resolution/2)*resolution+x+resolution/2);
        change+=std::abs(flat[offset]-raised[offset]);
      }
      change/=4*radius*radius;
      report.back()["mean_abs_change"]=change;
      check(percent==50||(change>.001&&adapter.stats().micro_ridge_bytes>0),"中景指纹着色没有生效");
    }
    buffers=original;source.camera=front;source.meshes[0]=mesh;
  }
  sample("toe-mid","lToe",2,.021f,{.2244f,.00192f,0});
  {
    auto &patch=source.meshes[0];
    // 中性弧形试片，离原点一米以上。分别观察整面高光和极近处的原始网格交点。
    for(bool closeup:{false,true}){
      patch=mesh;patch.positions.clear();patch.triangles.clear();
      const float step=closeup?.00041f:.008f,radius=closeup?.003f:.074f;
      const ir::Vec3 mid{.186f,.105f,1.436f};
      for(int j=-8;j<=8;++j)for(int i=-8;i<=8;++i){
        float x=i*step,y=j*step;
        patch.positions.push_back({mid.x+x,mid.y+y,mid.z+(x*x+.6f*y*y)*.5f/radius});
        if(i<8&&j<8)for(auto t:mesh.triangles){
          const uint32_t k=uint32_t(patch.positions.size()-1);
          const uint32_t indices[]={k,k+17,k+18,k+1};
          for(auto &v:t.vertices)v=indices[v];
          patch.triangles.push_back(t);
        }
      }
      source.camera.transform=ir::Transform::translate(mid);
      sample(closeup?"micro-grid":"palm-wide",closeup?"ChestUpper":"lHand",closeup?0:1,(closeup?.00053f:.103f)-mid.z,
             closeup?ir::Vec3{}:ir::Vec3{.359f,-.129f,-.386f});
    }
    source.camera=front;patch=mesh;
  }
  {
    // 短边覆盖约 245 mm，模拟整只手和一段前臂入镜。对照帧只切换角色微观开关。
    auto &patch=source.meshes[0];
    for(auto &v:patch.positions){v.x*=6;v.y*=5;}
    patch.polygon_groups={"lHand"};patch.smooth=true;
    for(auto &t:patch.triangles)t.material_slot=1;
    source.camera.transform.value[11]=-.29f;
    auto rest=source;
    for(auto &p:rest.meshes[0].positions)p={.545f+p.x,-.024f-p.y,1.05f};
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(rest,{});adapter.synchronize(source);}
    render("hand-mid-off",false);
    const auto start=std::chrono::steady_clock::now();
    {thread_scoped_lock lock(scene.mutex);adapter.skin_options({{0,profile}},rest);}
    const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start);
    render("hand-mid");
    report.back()["prepare_ms"]=elapsed.count();
    check(!adapter.stats().micro_hairs&&adapter.stats().micro_triangles<=210000,"整手取景几何开销过大");
    source.camera=front;patch=mesh;
  }
  sample("finger","lMid3",1,.004f,{.5422f,-.0237f,1.050f});sample("toe","lToe",2,.004f,{.2244f,.00192f,0});
  sample("fingernail","lIndex3",3,.0028f,{.6155f,-.0614f,.974f});sample("toenail","rToe",4,.0028f,{.26f,-.106f,.026f});
  sample("abdomen","Abdomen",0,.004f);const auto standard=sample("arm","lForearm",1,.0075f);
  check(adapter.stats().micro_hairs>0,"近景细毛丢失");
  for(float scale:{1000.f,10000.f,100000.f}){
    ir::Transform placement;placement.value[0]=placement.value[5]=placement.value[10]=scale;
    auto c=source.camera;c.transform.value[11]*=scale;
    {thread_scoped_lock lock(scene.mutex);ir::Delta delta;delta.camera=c;delta.instances.push_back({0,placement});adapter.apply(delta);}
    auto pixels=render(("arm-"+std::to_string(int(scale))).c_str());
    double error=0,sum=0;for(size_t i=0;i<pixels.size();i+=4){error+=std::abs(standard[i]-pixels[i]);sum+=standard[i];}
    report.back()["relative_error"]=error/sum;check(error/sum<.01,"放大后几何或明暗异常");
  }
  {thread_scoped_lock lock(scene.mutex);ir::Delta d;d.instances.push_back({0,{}});d.camera=source.camera;d.camera->transform.value[11]=-1;
    adapter.apply(d,true);adapter.apply({});check(adapter.stats().micro_triangles==0,"拉远后没有回收细节");
    d.camera=source.camera;d.instances.clear();adapter.apply(d,true);check(!adapter.stats().micro_triangles,"导航中重复细分");adapter.apply({});}
  const auto again=render("return");double error=0,total=0;
  for(size_t i=0;i<standard.size();++i)if(i%4!=3){error+=std::abs(again[i]-standard[i]);total+=standard[i];}
  report.back()["relative_error"]=error/total;check(error/total<.0001,"回到原视角后明暗异常");
  // 用实际生成的毛干选择微距镜头，避免测试落到一块没有毛发的表面。
  {
    const auto &patch=source.meshes[0];skin::Surface s;s.rest=s.positions=patch.positions;s.append(patch,patch.triangles);
    auto c=source.camera;
    const auto overview=skin::refine(s,{},c,{profile,5});
    float best=1;ir::Vec3 target;
    for(const auto &f:overview.faces)if(f.slot==5){
      const auto p=overview.positions[f.vertices[0]];if(p.z>-.00012f)continue;
      const float d=p.x*p.x+p.y*p.y;if(d<best){best=d;target=p;}
    }
    check(best<1,"未找到可观察的毛干");
    c.transform=ir::Transform::translate({target.x,target.y,target.z-.00016f});
    check(skin::refine(s,{},c,{profile,5}).cuticle_steps>0,"细毛高倍分支未生成鳞片");
    {thread_scoped_lock lock(scene.mutex);ir::Delta d;d.camera=c;adapter.apply(d);}
    render("cuticle");
    c.fov=.30f;
    auto inspect=[&](const char *name,double jitter,double warp){
      auto p=profile;p.scale_jitter=jitter;p.scale_warp=warp;
      {thread_scoped_lock lock(scene.mutex);adapter.skin_options({{0,p}},source);ir::Delta d;d.camera=c;adapter.apply(d);}
      return render(name);
    };
    const auto even=inspect("hair-even",0,0);
    check(inspect("hair-spacing",1,0)!=even&&inspect("hair-edges",0,1)!=even,"鳞片层距或边缘扭曲未改变画面");
    inspect("hair-close",1,1);
  }
  profile.ridge_warp=1.7;profile.seed=24;
  sample("loop","lMid3",1,.005f,{.5422f,-.0237f,1.050f});
  profile={};profile.enabled=true;profile.hair=false;profile.pore_depth=2.5;profile.pore_width=1.85;
  sample("pores","lForearm",1,.004f);
  profile={};profile.enabled=true;profile.coarse=1.7;profile.fine=1.6;profile.grain=1.5;profile.hair=false;
  sample("dry","lForearm",1,.004f);
  profile={};profile.enabled=true;sample("ordinary","lForearm",1,.004f);
  profile.hair=false;
  sample("macro","lForearm",1,.00025f);
  sample("macro-mid","lForearm",1,.00055f);
  profile.hair=true;
  profile.hair_density=15./85;
  sample("sparse","lForearm",1,.0075f);
  const auto sparse=adapter.stats().micro_hairs;
  profile.hair_density=100./85;
  sample("full","lForearm",1,.0075f);
  check(sparse<adapter.stats().micro_hairs,"生毛比例未改变可见细毛数量");
  profile.hair_density=0;
  sample("bare","lForearm",1,.0075f);
  check(!adapter.stats().micro_hairs,"0% 生毛比例仍有细毛");
  profile={};profile.enabled=true;
  source.camera.transform.value[11]=-.0075f;
  // 将一个三角面替换为带独立 UV 和材质槽的插件，验证真实合并对象的近景更新。
  auto &host=source.meshes[0];host.source_polygon_count=2;host.hidden_polygons={1};
  for(uint32_t i=0;i<2;++i){
    auto &t=host.triangles[i];t.source_polygon=i;
    ir::Polygon p;p.vertices.assign(t.vertices.begin(),t.vertices.end());p.uv.resize(3);p.material_slot=t.material_slot;
    host.polygons.push_back(p);
  }
  ir::Mesh graft;graft.id="attachment";graft.material_slots={"Breast"};graft.graft_target_vertices=4;graft.graft_target_polygons=2;
  graft.source_polygon_count=1;graft.graft_hidden_polygons={1};graft.graft_vertex_pairs={{0,2},{1,3},{2,0}};
  graft.positions={host.positions[2],host.positions[3],host.positions[0]};graft.triangles.resize(1);graft.triangles[0].vertices={0,1,2};
  ir::Polygon poly;poly.vertices={0,1,2};poly.uv={{2,0},{2,1},{3,0}};graft.polygons.push_back(poly);
  source.meshes.push_back(graft);ir::Instance part;part.id="graft";part.mesh=1;part.graft_source=0;part.materials={0};source.instances.push_back(part);
  {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(source,{{0,profile}});adapter.synchronize(source);}
  render("graft");
  {thread_scoped_lock lock(scene.mutex);ir::Delta d;d.meshes.push_back({0,source.meshes[0].positions});
   d.meshes[0].positions[0].z=.0003f;adapter.apply(d);}
  render("graft-motion");
  // 同一物体同时有 GeoGraft、真实纹理置换和微观几何。首次上传与设置切换均应安全。
  const auto file=output/"height.exr";
  auto height=OIIO::ImageOutput::create(file.string());
  const float values[]{.36f,.55f,.48f,.40f};
  check(height&&height->open(file.string(),OIIO::ImageSpec(2,2,1,OIIO::TypeDesc::FLOAT))&&
        height->write_image(OIIO::TypeDesc::FLOAT,values)&&height->close(),"写入置换试片失败");
  ir::Texture texture;texture.file=file;texture.colorspace=ir::ColorSpace::linear;source.textures.push_back(texture);
  auto &material=source.materials[0];material.displacement_texture=0;material.displacement_strength=1;
  material.displacement_min=-.00002f;material.displacement_max=.00002f;
  {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(source,{{0,profile}});adapter.synchronize(source);}
  render("displacement");
  // 将两块平面试片一起移到远离局部原点的位置，放大时仍应保持同一条接缝。
  {
    auto tile=source;
    tile.meshes[1].material_slots[0]="HD Nipples R";
    for(auto &m:tile.meshes)for(auto &v:m.positions)v.z+=1.4375f;
    tile.camera.transform.value[11]=1.4375f-.00035f;
    auto p=profile;p.hair=false;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(tile,{{0,p}});adapter.synchronize(tile);}
    const auto normal=render("graft-close");
    auto enlarged=tile;
    for(auto &item:enlarged.instances){
      auto &m=item.transform.value;m[0]=m[5]=m[10]=65536;
    }
    enlarged.camera.transform.value[11]*=65536;
    {thread_scoped_lock lock(scene.mutex);adapter.synchronize(enlarged);}
    const auto zoom=render("graft-zoom");
    double difference=0,total=0;
    for(size_t i=0;i<normal.size();i+=4){difference+=std::abs(normal[i]-zoom[i]);total+=normal[i];}
    report.back()["relative_error"]=difference/total;
    check(difference/total<.02,"远离原点的插件放大后出现明暗异常");
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(source,{{0,profile}});adapter.synchronize(source);}
  }
  // 用远大于细分边长的常量置换检查毛孔边缘和不同 UV 的两侧是否翻折。
  {
    auto test=source;
    auto &m=test.materials.front();m.displacement_min=m.displacement_max=.00012f;
    test.camera.transform.value[11]=-.0015f;
    auto p=profile;p.hair=false;
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(test,{{0,p}});adapter.synchronize(test);}
    render("offset");
    bool checked=false;
    for(auto *o:scene.objects)if(o->get_visibility()&&o->get_geometry()->is_mesh()){
      auto *mesh=static_cast<Mesh *>(o->get_geometry());
      const auto *v=mesh->get_position();
      check(mesh->num_triangles()>1000&&std::abs(v[0].z+.00012f)<1.e-7f,"试片没有沿基面法线真实置换");
      size_t reversed=0;
      for(size_t f=0;f<mesh->num_triangles();++f){
        auto at=[&](int j){return v[mesh->get_triangles()[3*f+j]];};
        const auto a=at(0),b=at(1),c=at(2);
        if((b.x-a.x)*(c.y-a.y)>(b.y-a.y)*(c.x-a.x))++reversed;
      }
      report.back()["reversed"]=reversed;
      check(reversed==0,"恒定贴图置换导致微观网格三角面翻转");
      checked=true;
    }
    check(checked,"未找到可见置换网格");
    {thread_scoped_lock lock(scene.mutex);adapter.skin_reference(source,{{0,profile}});adapter.synchronize(source);}
    render("displacement-resumed");
  }
  const auto object_count=scene.objects.size(),geometry_count=scene.geometry.size();
  adapter.defer_skin();
  auto settle=[&]{
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    while(!adapter.prepare_skin()){
      check(std::chrono::steady_clock::now()<deadline,"后台微观网格未完成");
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    thread_scoped_lock lock(scene.mutex);
    check(adapter.commit_skin()&&!adapter.skin_pending(),"无法提交停稳后的微观网格");
  };
  for(int pass=0;pass<2;++pass){
    adapter.skin_options({},source);settle();
    check(scene.objects.size()+1==object_count&&scene.geometry.size()+1==geometry_count,"关闭后没有回收临时对象");
    render("displacement-off",false);
    adapter.skin_options({{0,profile}},source);
    check(!adapter.prepare_skin(),"微观生成阻塞在调用线程");
    auto moving=source.camera;
    for(int j=0;j<24;++j){
      moving.transform.value[3]=j*.00006f;ir::Delta d;d.camera=moving;
      thread_scoped_lock lock(scene.mutex);adapter.apply(d,true);
      check(!adapter.stats().micro_triangles,"移动时安装了旧微观结果");
    }
    {thread_scoped_lock lock(scene.mutex);ir::Delta d;d.camera=source.camera;adapter.apply(d);}
    profile.hair=pass!=0;profile.strength=pass==0?2:1;adapter.skin_options({{0,profile}},source);settle();
    check(scene.objects.size()==object_count&&scene.geometry.size()==geometry_count,"反复切换后临时节点数量异常");
    check(bool(adapter.stats().micro_hairs)==profile.hair,"后台结果未采用最新的细毛设置");
    render(pass==0?"displacement-enhanced":"displacement-restored");
  }
  // 微调以当前安装网格为基准。连续小步离开覆盖范围后应重新生成。
  {
    ir::Delta d;d.camera=source.camera;
    for(int i=1;i<=4;++i){
      d.camera->transform.value[3]=i*.000001f;
      thread_scoped_lock lock(scene.mutex);adapter.apply(d,true);adapter.apply({});
      check(!adapter.skin_pending(),"极小幅度移动重复生成微观网格");
    }
    d.camera->transform.value[3]=.00008f;
    {thread_scoped_lock lock(scene.mutex);adapter.apply(d,true);adapter.apply({});}
    check(adapter.skin_pending(),"连续平移出界后未刷新");
    const auto start=std::chrono::steady_clock::now();
    settle();
    const auto partial_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    const auto shifted=render("displacement-shifted");
    report.back()["reused_samples"]=adapter.stats().micro_reused;
    report.back()["shared_bytes"]=adapter.stats().skin_cache.shared;
    report.back()["settle_ms"]=partial_ms;
    check(adapter.stats().micro_reused>0,"特写平移未复用重叠采样");
    d.camera->transform.value[3]=.000001f;
    {thread_scoped_lock lock(scene.mutex);adapter.apply(d);}
    const auto back=std::chrono::steady_clock::now();
    adapter.prepare_skin();check(adapter.cached_skin_ready(),"返回微距视图时未复用容差范围内的网格");
    settle();
    const auto hit_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-back).count();
    const auto near_pixels=render("cached-near");report.back()["settle_ms"]=hit_ms;
    report.back()["cache_bytes"]=adapter.stats().skin_cache.bytes;
    check(adapter.stats().skin_cache.hits>0,"特写往返命中未登记");
    const auto id=adapter.stats().skin_cache.active;
    const auto before=cache_pool->snapshot();
    check(id&&!before.views.empty()&&!before.views.front().pages.empty(),"无法查看已安装视图的物理顶点页");
    const auto first_page=before.views.front().pages.front().id;
    auto pitch=[&](float angle,bool moving=false){
      const float y=std::sin(angle),z=std::cos(angle);
      auto &v=d.camera->transform.value;
      v[5]=z;v[6]=-y;v[9]=y;v[10]=z;++d.camera->revision;
      thread_scoped_lock lock(scene.mutex);adapter.apply(d,true);if(!moving)adapter.apply({});
    };
    pitch(.43f);settle();
    check(adapter.stats().micro_history_vertices>0,"向下转动后没有合入上方的缓存顶点");
    const auto down_id=adapter.stats().skin_cache.active;
    pitch(0,true);
    check(!adapter.skin_pending()&&adapter.stats().skin_cache.active==down_id,"回看途中错误地重新挂载了网格");
    const auto moving=render("pitch-moving");
    double nav_error=0,nav_total=0;
    for(size_t i=0;i<moving.size();i+=4){nav_error+=std::abs(moving[i]-near_pixels[i]);nav_total+=near_pixels[i];}
    check(nav_total>0&&nav_error/nav_total<.045,"回看途中纹理与原近景相差过大");
    report.back()["moving_mae"]=nav_error/nav_total;
    report.back()["retained_vertices"]=adapter.stats().micro_history_vertices;
    pitch(1.37f);settle();
    const auto away=cache_pool->snapshot();
    check(away.summary.limit()==before.summary.limit()&&away.summary.bytes()<=device_memory/2,"抬头后上限变化或超出显存的一半");
    check(std::any_of(away.views.begin(),away.views.end(),[&](const auto &v){return v.id==id;}),"抬头后丢失上一个特写");
    pitch(.006f);
    adapter.prepare_skin();check(adapter.cached_skin_ready(),"低头回到相邻角度仍然重新细分");
    settle();
    const auto returned=cache_pool->snapshot();
    check(returned.views.front().id==id&&returned.views.front().pages.front().id==first_page,"返回原位未复用原物理页");
    render("pitch-return");report.back()["original_view"]=id;report.back()["restored_view"]=returned.views.front().id;
    report.back()["original_page"]=first_page;report.back()["restored_page"]=returned.views.front().pages.front().id;
    report.back()["vram"]=device_memory;report.back()["bytes"]=returned.summary.bytes();
    report.back()["before_bytes"]=before.summary.skin.frame;report.back()["away_bytes"]=away.summary.skin.frame;
    d.camera=source.camera;
    adapter.skin_cache_limit(0);
    d.camera->transform.value[3]=.00008f;
    {thread_scoped_lock lock(scene.mutex);adapter.apply(d);}
    const auto cold=std::chrono::steady_clock::now();
    settle();
    const auto cold_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-cold).count();
    const auto uncached=render("uncached-near");report.back()["settle_ms"]=cold_ms;
    double error=0,total=0;
    for(size_t i=0;i<shifted.size();++i){error+=std::abs(shifted[i]-uncached[i]);total+=shifted[i];}
    check(error<total*.0001&&!adapter.stats().micro_reused,"重叠区复用与重新生成的画面不同");
    adapter.skin_cache_limit(runtime::default_view_cache_bytes);
    d.camera=source.camera;d.camera->transform.value[11]=-.29f;
    {thread_scoped_lock lock(scene.mutex);adapter.apply(d);}
    settle();const auto initial=render("displacement-mid");
    d.camera->transform.value[3]=.001f;
    {thread_scoped_lock lock(scene.mutex);adapter.apply(d,true);adapter.apply({});}
    check(!adapter.skin_pending(),"中景毫米级平移未复用网格");
    d.camera->transform.value[3]=.002f;
    {thread_scoped_lock lock(scene.mutex);adapter.apply(d,true);adapter.apply({});}
    check(adapter.skin_pending(),"中景累计平移出界后未刷新");
    settle();
    const auto hits=adapter.stats().skin_cache.hits;
    d.camera->transform.value[3]=0;++d.camera->revision;
    {thread_scoped_lock lock(scene.mutex);adapter.apply(d);}
    adapter.prepare_skin();check(adapter.cached_skin_ready(),"返回旧机位时仍启动了异步细分");
    settle();
    const auto cached=render("cached-mid");
    const auto &cache=adapter.stats().skin_cache;
    report.back()["cache_bytes"]=cache.bytes;report.back()["cache_hits"]=cache.hits;
    check(cache.hits==hits+1&&cache.bytes<=cache.limit&&cache.entries>=2,"返回旧视图未命中缓存");
    double delta=0,energy=0;
    for(size_t i=0;i<cached.size();++i){delta+=std::abs(cached[i]-initial[i]);energy+=initial[i];}
    check(delta<energy*.0001,"复用后渲染不一致");
    adapter.skin_cache_limit(0);
    check(!cache.bytes&&!cache.entries&&!adapter.skin_pending(),"关闭缓存未释放历史记录或重建了当前视图");
  }
  std::ofstream(output/"micro-skin.json")<<report.dump(2);return 0;
}
}
