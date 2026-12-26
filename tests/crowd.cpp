#include "crowd/render.h"
#include "crowd/solver.h"
#include "crowd/math.h"
#include "runtime/picking.h"
#include "bench/fixtures.h"
#include "editor/scene_extension.h"
#include <chrono>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <iostream>
#include <cmath>
#include <stdexcept>

using namespace dfv;
using namespace dfv::crowd;
namespace {
void check(bool ok,const char *message){if(!ok)throw std::runtime_error(message);}
void shared_budget(){
  auto pool=std::make_shared<runtime::ViewCachePool>();
  pool->configure("test",2000,900,1200);
  check(pool->limit()==600,"未按物理内存限制容量");
  pool->resize(400);check(pool->limit()==400,"未使用指定的字节上限");
  pool->configure("test",2000,1000);
  runtime::ViewCache<ViewBatch> a,b;
  a.bind(pool,"皮肤",false);b.bind(pool,"人群",true);
  const auto mesh=std::make_shared<ViewBatch>();
  ir::Camera close_view,small_view;small_view.transform.value[3]=1;
  a.commit(close_view,mesh,700,false);
  a.commit(small_view,mesh,10,false);
  pool->resize(1001);
  check(a.find(close_view)&&a.usage().limit==1000,"小视野导致特写丢失");
  b.commit(close_view,mesh,260,false);
  a.commit(close_view,a.find(close_view),700,true);
  b.commit(small_view,mesh,50,false);
  auto s=pool->snapshot();
  check(s.summary.bytes()==750&&s.summary.limit()==1000&&s.views.size()==2&&
        !a.find(small_view)&&!b.find(close_view)&&a.find(close_view)&&b.find(small_view),"皮肤和人群没有共用半显存上限与 LRU 顺序");
  a.commit(small_view,mesh,1200,false);
  check(a.find(close_view)&&a.usage().skipped==1&&pool->snapshot().summary.bytes()==750,"超大单帧清空了历史");
  pool->resize(749);
  check(!a.find(close_view)&&b.find(small_view)&&pool->snapshot().summary.bytes()==50,"下调容量未立即按 LRU 淘汰");
  pool->resize(0);
  check(!pool->snapshot().summary.bytes()&&!a.find(close_view)&&!b.find(small_view),"关闭全局缓存后未释放所有节点");
}
void masks(){
  Config c;c.width=20;c.depth=10;c.limit=max_people;c.density=10;
  const auto all=count(c);
  for(auto kind:{MaskPreset::circle,MaskPreset::rounded,MaskPreset::noise,MaskPreset::clusters}){
    c.mask=preset_mask(kind,c);
    const auto &m=*c.mask;
    const auto restored=from_json(json(c));
    check(m.pixels==restored.mask->pixels&&restored.mask->preset==kind,"preset persistence");
    check(m.pixels==preset_mask(kind,c)->pixels&&count(c)>all/10&&count(c)<all,"preset density");
    if(kind==MaskPreset::circle)check(count(c)>all*.33&&count(c)<all*.4,"circle aspect");
    if(kind==MaskPreset::rounded)check(m.pixels.front()==0&&m.pixels[m.width*128+128]==255,"rounded corner");
    if(kind==MaskPreset::noise||kind==MaskPreset::clusters){
      check(std::count(m.pixels.begin(),m.pixels.end(),0)>m.pixels.size()/10,"no open ground");
      check(m.pixels!=preset_mask(kind,c,1)->pixels,"reroll");
      auto changed=c;changed.seed++;update_pose(c,changed);
      check(changed.mask->pixels!=m.pixels,"seed did not change mask");
    }
    if(kind==MaskPreset::clusters)check(count(c)<all*.55&&std::count(m.pixels.begin(),m.pixels.end(),0)>m.pixels.size()/3,"crowd too uniform");
    for(const auto &person:generate(c).people){
      const auto p=person.center;
      const int x=std::clamp(int((p.x/c.width+.5)*m.width),0,m.width-1);
      const int y=std::clamp(int((.5-p.y/c.depth)*m.height),0,m.height-1);
      check(m.pixels[size_t(y)*m.width+x]>0,"person in black part of preset");
      if(kind==MaskPreset::circle)check(std::hypot(p.x,p.y)<5,"circle in world space");
    }
  }
}
void scales(const editor::Document &doc){
  const auto &lib=*doc.crowds.at("group");
  auto scene=doc.loaded.scene;
  Config c;c.limit=1;c.children=false;
  const auto original=generate(c).people.front();
  auto legacy=json(c);legacy.erase("person_scale");
  check(from_json(legacy).scale(0)==1,"legacy scale");
  size_t triangles=0;
  for(double scale:{1.,.1,10.,10000.}){
    c.person_scale=scale;
    const auto frame=generate(c);const auto &person=frame.people.front();
    const float h=appearance(c,0).height;
    check(person.center.x==original.center.x&&person.center.y==original.center.y&&person.center.z==h*.5f,"scale changes stance");
    check(std::abs(person.center.z/original.center.z/scale-1)<1.e-5,"wrong height");
    const auto volume=bounds(c,{});
    check(volume.maximum.z>=h,"scale outside scene framing");
    auto &camera=scene.camera;
    camera.transform.value={1,0,0,person.center.x,0,0,1,person.center.y-h*2,0,1,0,person.center.z};
    auto &mesh=scene.meshes.front();
    const auto stats=draw(lib,c,frame,camera,{},mesh);scene.validate();
    if(!triangles)triangles=stats.triangles;
    check(stats.triangles==triangles&&stats.drawn==1,"inconsistent LOD at equal framing");
    ir::Bounds display;for(auto p:mesh.positions)display.add(p);
    check(std::abs(display.minimum.z/h)<.0001f&&std::abs(display.maximum.z/h-1)<.0001f,"geometry not scaled from feet");
    camera.transform.value[7]=person.center.y-150*h;
    check(draw(lib,c,frame,camera,{},mesh).triangles==5,"far LOD");
    auto lifted=std::make_shared<Frame>(frame);
    lifted->people[0].center.z=0;c.settled=lifted;
    Solver floor(c,{},{});floor.step();
    check(std::abs(floor.frame.people[0].center.z/h-.48f)<.0001f,"scaled ground contact");
    c.settled.reset();
    Config pair=c;pair.limit=2;pair.gravity=0;
    auto points=std::make_shared<Frame>();
    points->people={{{0,0,0}},{{float(.01*scale),0,0}}};pair.settled=points;
    runtime::PhysicsOptions env;env.ground=false;
    Solver collision(pair,{},env);collision.step();
    check(collision.contacts==1&&std::abs(collision.frame.people[1].center.x/scale-.075)<.0001,"scaled capsule separation");
  }
  c.person_scale=1;c.limit=3;c.scale_overrides={{0,.1},{2,10000.}};
  const auto before=generate(c);const auto decoded=from_json(json(c));
  check(decoded==c&&decoded.scale(1)==1,"per-person scale persistence");
  auto changed=c;changed.scale_overrides[0]=10;
  const auto after=generate(changed);
  check(before.people[1]==after.people[1]&&before.people[2]==after.people[2],"per-person scale changed neighbors");
  auto lying=std::make_shared<Frame>(before);lying->people[0].axis={1,0,0};c.settled=lying;
  update_pose(c,changed);
  check(changed.settled->people[1]==lying->people[1]&&std::abs(changed.settled->people[0].center.x-appearance(changed,0).height*.5f-
    (lying->people[0].center.x-appearance(c,0).height*.5f))<.0001f,"settled scale pivot");
  auto points=std::make_shared<Frame>();
  points->people={{{0,0,0}},{{.1f,0,0}},{{50000,0,0}}};c.settled=points;
  runtime::PhysicsOptions env;env.ground=false;
  Solver mixed(c,{},env);mixed.step();check(mixed.contacts==1,"different scale bins failed to collide");
  c.settled.reset();
  crowd::Runtime renderer;scene.camera.transform.value={1,0,0,0,0,0,1,-35,0,1,0,1};
  renderer.update(doc.crowds,{{"group",c}},scene,true);
  const auto &stats=renderer.report.at("group");
  check(renderer.person_at("group",0)==2&&renderer.person_at("group",int(stats.triangles)-1)==0&&
        renderer.person_at("group",int(stats.triangles))==-1,"face-to-person mapping");
  const auto a=scene.camera;
  const auto positions=scene.meshes.front().positions;
  const auto original_faces=scene.meshes.front().triangles;
  auto move=[&](float x){
    scene.camera.transform.value[3]=x;++scene.camera.revision;
    renderer.update(doc.crowds,{{"group",c}},scene,true);
    auto u=renderer.cache_usage();
    check(u.bytes<=u.limit,"人群缓存超过预算");
    return u;
  };
  renderer.cache_limit(renderer.cache_usage().bytes*2);
  auto second=move(.03f);check(second.entries==2&&!second.hits,"人群新机位错误命中");
  check(move(0).hits==1&&scene.meshes.front().positions==positions&&scene.meshes.front().triangles==original_faces&&
        renderer.person_at("group",0)==2,"人群往返未恢复几何和人物编号");
  check(move(-.03f).evictions==1&&move(0).hits==2&&move(.03f).hits==2,"人群缓存未按最近使用顺序淘汰");
  renderer.cache_limit(0);check(!renderer.cache_usage().bytes&&!renderer.cache_usage().entries,"关闭后人群缓存未回收");
  scene.camera=a;move(0);renderer.cache_limit(runtime::default_view_cache_bytes);move(0);
  const auto previous_hits=renderer.cache_usage().hits;
  c.scale_overrides[0]=10000;
  check(renderer.update(doc.crowds,{{"group",c}},scene,false)&&stats.frame->people[0].center.z>5000,"stale scale cache");
  check(renderer.cache_usage().hits==previous_hits&&renderer.cache_usage().entries<=1,"修改人物比例仍命中旧视图");
  scene.instances[0].visible=false;
  ir::Delta delta;c.scale_overrides[0]=.1;
  check(!renderer.update(doc.crowds,{{"group",c}},scene,true,&delta)&&delta.meshes.empty()&&delta.masks.empty(),"hidden crowd rebuilt");
  scene.instances[0].visible=true;
  check(renderer.update(doc.crowds,{{"group",c}},scene,false,&delta)&&stats.frame->people[0].center.z<.1,"show retained stale geometry");
  ir::Mesh next;FaceRanges ranges;
  auto repeated=draw(lib,c,*stats.frame,scene.camera,{},next,&ranges);repeated.frame=stats.frame;
  check(!renderer.install("group",scene.meshes.front(),next,repeated,ranges),"identical LOD invalidated scene");
}
void projection_and_noise(){
  Config c;c.project_ground=true;c.width=30;c.depth=10;c.height=999;c.density=2;
  ir::Transform world;world.value={.8f,0,.6f,8,0,1,0,-7,-.6f,0,.8f,39};
  c.scale_overrides[21]=10;
  const auto frame=generate(c,world,-4);
  check(frame.people.size()==600,"height affected planar density");
  auto thin=c;thin.height=.01;
  check(generate(thin,world,-4).people==frame.people,"height changed projected placement");
  const auto flat=generate(c);
  for(uint32_t i=0;i<frame.people.size();++i){
    const auto &p=frame.people[i];const auto h=appearance(c,i).height;
    const auto foot=world.point(p.center-p.axis*(h*.5f));
    const auto head=world.point(p.center+p.axis*(h*.5f));
    const auto &q=flat.people[i].center;
    const auto original=world.point({q.x,q.y,0});
    check(std::hypot(foot.x-original.x,foot.y-original.y)<.00002f&&std::abs(foot.z+4)<.00002f&&
          std::abs(head.z-foot.z-h)<.00002f,"projection moved XY or missed ground");
  }
  const auto box=bounds(c,world,-4);
  check(box.minimum.z==-4&&box.maximum.z<16,"projected framing includes volume height");
  runtime::PhysicsOptions env;env.ground=false;env.ground_height=-4;
  Solver solver(c,world,env);solver.step();
  for(uint32_t i=0;i<solver.frame.people.size();++i){
    const auto &p=solver.frame.people[i];
    check(std::abs(world.point(p.center-p.axis*(appearance(c,i).height*.5f)).z+4)<.00002f,"contact lost projection");
  }
  c.mask=make_mask("uv",2,1,{0,255});c.procedural=true;
  c.frequency=7.25;c.octaves=4;c.threshold=.37;c.contrast=3.5;
  const auto preview=noise_preview(c);
  const auto encoded=json(c);
  auto restored=from_json(encoded);
  check(restored.project_ground&&restored.procedural&&same_distribution(c,restored)&&
        restored.mask->pixels==c.mask->pixels&&generate(c).people==generate(restored).people,"noise round trip");
  check(noise_preview(restored)->pixels==preview->pixels&&count(c)>0&&count(c)<600,"noise coverage");
  restored.seed++;check(noise_preview(restored)->pixels!=preview->pixels,"noise seed");
  restored=c;restored.frequency*=2;check(noise_preview(restored)->pixels!=preview->pixels,"noise frequency");
  restored=c;restored.threshold+=.1;check(count(restored)<count(c),"noise threshold");
  restored.threshold=1;check(count(restored)==0,"empty noise");
  restored.procedural=false;
  for(auto p:generate(restored).people)check(p.center.x>0,"UV mask lost after noise switch");
  auto old=encoded;old.erase("distribution");old.erase("noise");old.erase("project_ground");
  const auto legacy=from_json(old);check(!legacy.project_ground&&!legacy.procedural,"legacy mode changed");
}
void noise_edge(){
  Config c;c.project_ground=c.procedural=true;c.limit=max_people;c.width=80;c.depth=40;c.density=10;
  c.threshold=0;c.contrast=100;c.edge_fade=.2;
  const auto faded=noise_preview(c);
  auto hard=c;hard.edge_fade=0;
  check(!same_distribution(c,hard)&&noise_preview(hard)->pixels!=faded->pixels,"fade cache");
  check(count(c)<count(hard)&&count(c)>count(hard)/2,"fade weight");
  for(double t:{0.,.25,.5,.75,1.}){
    check(noise_density(c,0,t)==0&&noise_density(c,1,t)==0&&noise_density(c,t,0)==0&&noise_density(c,t,1)==0,
          "edge density");
  }
  check(noise_density(c,.5,.5)==noise_density(hard,.5,.5)&&noise_density(c,.5,.5)>0,"center density");
  auto uniform=c;uniform.frequency=.000001;
  const auto half=noise_density(uniform,.1,.5);
  check(noise_density(uniform,.02,.5)<half&&half<noise_density(uniform,.18,.5)&&
        noise_density(uniform,.1,.1)<half,"edge ramp");
  auto frame=generate(c);
  int bands[3]={};
  for(const auto &p:frame.people){
    const double d=.5-std::abs(p.center.x)/c.width;
    if(d<.3)++bands[int(d*10)];
  }
  check(bands[0]<bands[1]/3&&bands[1]<bands[2]&&bands[2]>1000,"layout missed fade");
  c.settled=std::make_shared<Frame>(std::move(frame));
  auto next=c;next.edge_fade=.08;update_pose(c,next);
  check(!next.settled&&from_json(json(c)).edge_fade==c.edge_fade,"fade edit or persistence");
  hard.settled=std::make_shared<Frame>(generate(hard));
  auto old=json(hard);old["noise"].erase("edge_fade");
  const auto restored=from_json(old);
  check(restored.edge_fade==0&&restored.settled->people==hard.settled->people,"legacy pose");
  old.erase("pose_f32le");old.erase("frame");
  check(from_json(old).edge_fade==Config{}.edge_fade,"legacy noise default");
  old["individual_scales"]={{7,2.}};
  check(from_json(old).edge_fade==0,"legacy individual scale");
  old["noise"]["edge_fade"]=.51;
  bool invalid=false;
  try{from_json(old);}catch(const std::runtime_error &){invalid=true;}
  check(invalid,"overlapping fade bands accepted");
  c.settled.reset();hard.settled.reset();
  c.procedural=hard.procedural=false;
  check(same_distribution(c,hard)&&count(c)==count(hard),"fade affected UV");
}
ir::Camera overhead(float altitude){
  ir::Camera camera;camera.transform.value={1,0,0,0,0,1,0,0,0,0,-1,altitude};return camera;
}
void far_coverage(const Library &lib){
  Config c;c.project_ground=true;c.width=600;c.depth=500;c.density=.5;c.limit=max_people;
  c.draw_limit=8000;
  const auto frame=generate(c);
  ir::Mesh mesh;FaceRanges faces;
  const auto stats=draw(lib,c,frame,overhead(1400),{},mesh,&faces);
  check(stats.total==150000&&stats.drawn<=8000&&stats.marks>stats.drawn*2,"far marks missing");
  double area=0,h2=0;
  for(uint32_t i=0;i<stats.total;++i){const auto h=appearance(c,i).height;h2+=h*h;}
  for(const auto &t:mesh.triangles){
    const auto a=mesh.positions[t.vertices[0]],b=mesh.positions[t.vertices[1]],d=mesh.positions[t.vertices[2]];
    area+=.5*std::abs(cross(b-a,d-a).z);
  }
  std::cout<<"far_people="<<stats.total<<" marks="<<stats.marks<<" area_per_height_squared="<<area/h2<<"\n";
  check(area/h2>.018&&area/h2<.065,"distant people cover incorrect area");
  check(faces.size()>=stats.marks&&faces.back().second<stats.total,"mark picking");
}
double now(){return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
void navigation(const Library &lib){
  Config c;c.project_ground=true;c.width=c.depth=300;c.limit=max_people;
  c.person_scale=.01;c.draw_limit=16000;
  ir::Mesh mesh;FaceRanges faces;
  for(bool procedural:{false,true}){
    c.procedural=procedural;c.density=procedural?15000:8;c.threshold=.1;c.edge_fade=0;
    auto camera=overhead(40);camera.width=camera.height=900;
    const auto full=build(lib,c,camera,{},0,mesh,faces);
    check(full.partial_view&&!full.preview&&full.drawn<=16000,"local crowd budget");
    const auto coverage=[&](float from,float to){
      // 拉远和快速连滚的第一帧不依赖任何新计算。
      const float edge=camera.transform.value[11]*std::tan(camera.fov*.5f);
      int sides[4]{};
      for(const auto &t:mesh.triangles){
        const auto p=mesh.positions[t.vertices[0]];
        if(procedural){
          const auto normal=cross(mesh.positions[t.vertices[1]]-p,mesh.positions[t.vertices[2]]-p);
          check(unit_vector(normal).z>.8f,"extreme angle on preloaded crowd marks");
        }
        if(std::abs(p.x)<edge&&std::abs(p.y)>from*edge&&std::abs(p.y)<to*edge)++sides[p.y>0];
        if(std::abs(p.y)<edge&&std::abs(p.x)>from*edge&&std::abs(p.x)<to*edge)++sides[2+(p.x>0)];
      }
      for(int count:sides)check(count>40,"blank after camera dolly");
    };
    coverage(1.15f,1.5f);coverage(2.5f,3.f);
    camera.transform.value[11]=100;
    const auto start=now();
    const auto preview=build(lib,c,camera,{},0,mesh,faces,full,true);
    check(preview.preview&&preview.frame==full.frame&&preview.layout==full.layout&&!preview.detailed&&!preview.medium&&
          preview.drawn<=8192&&preview.triangles<=40960&&(!procedural||preview.sampled<=32768),"navigation budget or cache");
    std::cout<<"navigation_people="<<full.total<<" triangles="<<preview.triangles<<" ms="<<(now()-start)*1000<<"\n";
    coverage(1.15f,1.5f);
    auto restored=build(lib,c,camera,{},0,mesh,faces,preview);
    check(!restored.preview&&restored.drawn>preview.drawn,"did not restore full LOD");
  }
}
void foreground(const Library &lib){
  Config c;c.project_ground=true;c.width=c.depth=200;c.density=1;c.limit=40000;
  ir::Camera camera;camera.transform.value={1,0,0,0,0,0,1,0,0,1,0,1};
  ir::Mesh mesh;FaceRanges ranges;
  // 镜头在群内，约一半的人在相机背后。绘制上限再高也不能把细节全给他们。
  for(bool library:{false,true}){
    c.use_library=library;
    auto full=build(lib,from_json(json(c)),camera,{},0,mesh,ranges);
    check(full.drawn==40000&&full.medium+full.detailed>20&&full.triangles<=600000,"reopened close crowd LOD");
    auto verify_front=[&](const Stats &stats){
      size_t nearby=0;
      for(size_t k=0;k<ranges.size();++k){
        const auto [start,id]=ranges[k];
        const auto end=k+1<ranges.size()?ranges[k+1].first:stats.triangles;
        const auto p=stats.frame->people[id].center;
        if(p.y<0)check(end-start<=5,"details behind camera");
        if(p.y>2&&p.y<6&&std::abs(p.x)<1.f){
          check(end-start>5,"foreground reduced to flat triangles");++nearby;
        }
      }
      check(nearby>0,"no foreground samples");
    };
    verify_front(full);
    auto moving=build(lib,c,camera,{},0,mesh,ranges,full,true);
    check(moving.preview&&moving.medium+moving.detailed>0&&moving.triangles<=40960,"close preview budget");
    verify_front(moving);
  }
}
void dense_coverage(const editor::Document &doc){
  Config c;c.project_ground=true;c.width=c.depth=300;c.density=15000;c.person_scale=.01;c.limit=max_people;
  const auto &lib=*doc.crowds.at("group");
  auto scene=doc.loaded.scene;FaceRanges ranges;Stats stats;
  ir::Mesh ground;
  ground.positions={{-150,-150,0},{150,-150,0},{150,150,0},{-150,150,0}};
  ground.triangles.resize(2);
  ground.triangles[0].vertices={0,1,2};ground.triangles[1].vertices={0,2,3};
  scene.instances.emplace_back().mesh=uint32_t(scene.meshes.size());
  scene.meshes.push_back(std::move(ground));
  CameraState view;view.target={};view.pitch=.42f;view.yaw=0;
  constexpr int width=1230,height=920;
  // 同俯角、同一片均匀地面，用拾取射线测量真实遮挡，避免颜色和阴影干扰判断。
  auto coverage=[&](float distance){
    view.distance=distance;
    scene.camera=render_camera(view,width,height);
    stats=build(lib,c,scene.camera,{},0,scene.meshes.front(),ranges,stats);
    for(const auto &v:scene.meshes.front().positions)check(v.z>=-1.e-5f,"crowd proxy below ground");
    runtime::PickingScene picking;picking.update(scene);
    std::array<float,4> bands{};
    for(int k=0;k<4;++k){
      for(int i=0;i<2048;++i){
        const int x=width/8+random_bits(i*2)%(width*3/4);
        const int y=(k+1)*height/10+random_bits(i*2+1)%(height/10);
        if(picking.screen(view,x,y,width,height).instance==0)bands[k]+=1.f/2048;
      }
    }
    std::cout<<"distance="<<distance<<" triangles="<<stats.triangles<<" coverage="
             <<bands[0]<<","<<bands[1]<<","<<bands[2]<<","<<bands[3]<<"\n";
    check(stats.triangles<=600000&&stats.drawn<=size_t(c.draw_limit),"dense LOD budget");
    return bands;
  };
  const auto near_view=coverage(.26f),middle=coverage(1.35f),far_view=coverage(4.f);
  for(size_t i=0;i<4;++i){
    check(near_view[i]>.8f&&std::abs(middle[i]-near_view[i])<.12f&&
          std::abs(far_view[i]-near_view[i])<.12f,"dense LOD coverage mismatch");
  }
  c.draw_limit=max_people;
  const auto high=coverage(1.35f);
  check(high[1]>.8f&&stats.sampled<=240000,"high draw limit lost density or exceeded sample budget");
  const auto moving=build(lib,c,scene.camera,{},0,scene.meshes.front(),ranges,stats,true);
  check(moving.sampled<=32768&&moving.triangles<=40960&&moving.marks>0,"dense preview budget");
}
void billion(const editor::Document &doc){
  Config c;c.limit=max_people;c.width=50000;c.depth=20000;c.height=5000;c.project_ground=true;
  c.density=1;c.draw_limit=5000;
  check(count(c)==1'000'000'000,"billion count");
  c.scale_overrides[999999999]=1.25;
  const auto saved=json(c);
  check(saved.dump().size()<1024&&from_json(saved)==c,"billion saved per-person data");
  bool refused=false;
  try{Solver impossible(c,{},{});}catch(const std::runtime_error &){refused=true;}
  check(refused,"oversized simulation allocated");
  auto corrupt=saved;corrupt["pose_f32le"]="";corrupt["frame"]=1;
  refused=false;try{from_json(corrupt);}catch(const std::runtime_error &){refused=true;}
  check(refused,"oversized pose restored");
  auto scene=doc.loaded.scene;auto &mesh=scene.meshes.front();FaceRanges ranges;
  const auto &lib=*doc.crowds.at("group");
  const auto begin=now();
  auto stats=build(lib,c,overhead(60000),{},-5,mesh,ranges);
  check(stats.layout&&!stats.frame&&stats.total==max_people&&stats.sampled<=20001&&stats.drawn>1000&&
        stats.drawn<=5000&&stats.triangles<=600000&&stats.marks>0,"billion LOD budget");
  scene.validate();
  const Placement place(c,{},-5);
  const auto last=stats.person(c,place,999999999);
  check(std::abs(last.center.z+5-.5*appearance(c,999999999).height)<1.e-5,"last person height");
  std::cout<<"billion_sampled="<<stats.sampled<<" representatives="<<stats.drawn<<" triangles="<<stats.triangles
           <<" build_ms="<<(now()-begin)*1000<<"\n";
  auto camera=overhead(2);camera.transform.value[3]=last.center.x;camera.transform.value[7]=last.center.y;
  auto zoom=build(lib,c,camera,{},-5,mesh,ranges,stats);
  check(zoom.layout==stats.layout&&zoom.person(c,place,999999999)==last&&zoom.drawn<1000&&
        std::any_of(ranges.begin(),ranges.end(),[](auto r){return r.second==999999999;}),"zoom to last member");
  camera.transform.value[3]=100000;
  check(!build(lib,c,camera,{},-5,mesh,ranges,stats).drawn,"offscreen hierarchy not culled");
  c.mask=make_mask("left",3,2,{255,0,0,255,0,0});c.density=4;
  stats=build(lib,c,overhead(60000),{},-5,mesh,ranges);
  for(const auto &[face,id]:ranges)check(stats.person(c,place,id).center.x<-8300,"virtual person in black pixel");
  c.procedural=true;c.density=10;
  stats=build(lib,c,overhead(60000),{},-5,mesh,ranges);
  check(stats.total==max_people&&stats.marks>0&&stats.sampled<=20001,"billion noise distribution");
  scene.validate();
}
}
int main(int argc,char **argv)try{
  shared_budget();
  using namespace dfv::editor;
  const bool million=argc>1;
  Document d;
  std::vector<std::filesystem::path> roots;
  if(argc>2)roots.push_back(argv[2]);
  install(d,"group",0,roots);
  const auto &lib=*d.crowds.at("group");
  if(argc>2){
    lib.models();
    check(lib.available(),"LoRez templates");
    for(const auto &shape:lib.models())check(shape.triangles.size()==1852&&shape.positions.size()==928,"LoRez geometry");
  }
  masks();scales(d);projection_and_noise();noise_edge();far_coverage(lib);billion(d);navigation(lib);foreground(lib);
  dense_coverage(d);
  auto s=initial_snapshot(d);
  Config &c=s.crowds.at("group");
  c.width=40;c.depth=20;c.height=2;c.density=1;
  c.mask=make_mask("quadrant",2,2,{255,0,0,0});
  auto frame=generate(c);
  check(frame.people.size()==400&&frame.people==generate(c).people,"weighted count / seed");
  for(auto p:frame.people)check(p.center.x<0&&p.center.y>0,"top down projection");
  c.mask=make_mask("gray",1,1,{128});check(count(c)==803,"gray coverage");
  c.mask=make_mask("black",1,1,{0});check(generate(c).people.empty(),"black");
  ir::Camera camera;camera.transform.value={1,0,0,0,0,0,1,-32,0,1,0,1};
  auto &mesh=d.loaded.scene.meshes.at(0);
  draw(lib,c,generate(c),camera,{},mesh);d.loaded.scene.validate();check(mesh.triangles.empty(),"empty visual");
  c.mask=make_mask("white",1,1,{255});c.limit=100;
  auto whole=generate(c);check(whole.people.size()==100,"limit");
  check(whole.people.front().center.y<0&&whole.people.back().center.y>0,"coverage when capped");
  auto close_view=draw(lib,c,whole,camera,{},mesh);d.loaded.scene.validate();
  if(argc>2){
    camera.transform.value[7]=-7;
    check(draw(lib,c,whole,camera,{},mesh).detailed>0,"close LoRez not used");d.loaded.scene.validate();
  }
  camera.transform.value[7]=-500;
  auto distant_view=draw(lib,c,whole,camera,{},mesh);
  check(close_view.triangles>distant_view.triangles&&distant_view.drawn==100,"projected LOD");
  c.limit=2;
  auto pair=std::make_shared<Frame>();pair->people={{{0,0,1}},{{.01f,0,1}}};c.settled=pair;
  runtime::PhysicsOptions physics;
  Solver solver(c,{},physics);solver.step();
  check(solver.contacts==1&&solver.frame.people[1].center.x>.04f,"pair contact");
  const auto after=solver.frame.people;
  for(int i=0;i<40;++i)solver.step();
  check(solver.frame.people[0].center.z<after[0].center.z&&solver.frame.people[0].center.z>.4f,"gravity and floor");
  c.settled=std::make_shared<const Frame>(solver.frame);
  auto recovered=from_json(json(c));
  check(recovered.settled->people==solver.frame.people&&recovered.mask->pixels==c.mask->pixels,"pose / mask persistence");
  s.parameter_settings["group"]["crowd/Width"]={true,1,60,.2,2};
  auto restored=restore_scene_extension(scene_extension_json(d,s),{},roots,2);
  check(restored.snapshot.crowds.at("group").settled->people==solver.frame.people&&restored.snapshot.parameter_settings==s.parameter_settings,"scene persistence");
  auto copied=copy_selection(*restored.document,restored.snapshot,{},{"group"},{},true,"copy/");
  check(copied.size()==1&&restored.snapshot.crowds.contains("copy/group")&&restored.document->crowds.size()==2,"copy");
  remove_selection(*restored.document,restored.snapshot,{},{"copy/group"});
  check(restored.document->crowds.size()==1&&restored.snapshot.crowds.size()==1,"delete");
  if(million){
    Config stress;stress.width=500;stress.depth=500;stress.height=4;stress.density=2;stress.limit=max_simulated;
    const double begin=now();
    Solver batch(stress,ir::Transform::translate({0,0,1}),physics);
    const double ready=now();
    check(batch.frame.people.size()==max_simulated,"million cap");
    batch.step();
    const double solved=now();
    camera.transform.value={1,0,0,0,0,.6f,.8f,-720,0,.8f,-.6f,542};
    const auto stats=draw(lib,stress,batch.frame,camera,{},mesh);
    const double end=now();
    check(stats.triangles<stats.drawn*5,"subpixel aggregation");
    size_t contacts=batch.contacts;
    const double run=now();
    for(int i=1;i<30;++i){batch.step();contacts+=batch.contacts;}
    const double duration=now()-run+solved-ready;
    for(const auto &p:batch.frame.people)check(std::isfinite(p.center.z)&&p.center.z> -1,"finite ground");
    PROCESS_MEMORY_COUNTERS memory{};GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory));
    std::cout<<"peak_working_set_mib="<<memory.PeakWorkingSetSize/1048576.<<" mean_step_ms="<<duration*1000/30<<" contacts_30="<<contacts<<"\n";
    check(stats.drawn<=size_t(stress.draw_limit)&&stats.drawn&&stats.triangles<=600000,"render budget");
    d.loaded.scene.validate();
    std::cout<<"people="<<stats.total<<" contacts="<<batch.contacts<<" representatives="<<stats.drawn<<" triangles="<<stats.triangles
             <<" init_ms="<<(ready-begin)*1000<<" first_step_ms="<<(solved-ready)*1000<<" draw_mesh_ms="<<(end-solved)*1000<<"\n";
  }
  std::cout<<"crowd ok\n";
  return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 1;}
