#include "liquid/model.h"
#include "liquid/math.h"
#include "liquid/solver.h"
#include "bench/liquid_cases.h"
#include "daz/documents.h"
#include "editor/scene_extension.h"
#include "liquid/session.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <numeric>
#define NOMINMAX
#include <windows.h>
#include <psapi.h>

using namespace dfv;
using namespace dfv::liquid;
namespace {
void check(bool ok,const char *why) { if(!ok) throw std::runtime_error(why); }
void sources() {
  System ball; ball.id="liquid-a"; ball.colliders={"cup/mesh"};
  System jet; jet.id="liquid-b";
  auto &source=jet.sources[0];
  source.shape=Shape::disk; source.id="tap"; source.size={.01f,.01f,.01f};
  source.use_flow=true; source.flow_ml_s=50; jet.spacing=.002;
  Systems scene{{ball.id,ball},{jet.id,jet}};
  check(from_json(json(scene.at(ball.id)))==ball && from_json(json(jet))==jet,"液体配置往返失败");
  auto legacy=json(ball);
  legacy.erase("fast_preview");
  legacy.erase("smooth_surface");
  legacy["origin"][1]=double(-.12345678f);
  legacy["sources"][0]["size"][0]=double(.1f);
  legacy["sources"][0]["rotation"][1]=double(12.34567f);
  legacy["sources"][0]["velocity"][2]=double(-.0000012345f);
  legacy["viscosity"]=.0000123456789;
  const auto configured=from_json(legacy);
  auto clean=json(configured);
  check(clean["origin"][1]==-.12345678&&clean["sources"][0]["size"][0]==.1&&clean["sources"][0]["rotation"][1]==12.34567&&
        clean["sources"][0]["velocity"][2]==-.0000012345&&clean["viscosity"]==.0000123456789&&
        from_json(nlohmann::json::parse(clean.dump()))==configured,"保存单精度参数暴露尾数或截断了有效精度");
  State first=initial_state(ball),second=initial_state(jet);
  const auto original=first.particles;
  check(!original.empty()&&second.particles.empty(),"初始体与喷口初始化错误");
  check(std::abs(volume(first)-pi*.001/6)<1e-10,"球体初始液量错误");
  auto preview=ball;preview.fast_preview=true;
  const auto coarse=initial_state(preview);
  check(configured.smooth_surface&&!configured.fast_preview&&from_json(json(preview))==preview&&preview.spacing==ball.spacing&&
        coarse.particles.size()<first.particles.size()/4&&std::abs(volume(coarse)-volume(first))<1e-12,"预演未保留原粒距、初始液量或旧工程的标准精度");
  for(int i=0;i<120;++i) emit_particles(second,jet,{},1/fps);
  check(first.particles==original&&first.emitters.empty(),"独立系统共享了求解状态");
  check(std::abs(volume(second)-.0001)<=std::pow(jet.spacing,3)*1.001,"喷口计量错误");
  const auto n=second.particles.size();
  source.enabled=false; emit_particles(second,jet,{},1/fps);
  check(second.particles.size()==n,"关闭喷口后仍新增液体");
  source.enabled=true; source.shape=Shape::rectangle; source.rotation={0,90,0}; source.spread_degrees=15;
  auto angled=initial_state(jet);
  emit_particles(angled,jet,{},.05);
  check(!angled.particles.empty(),"旋转喷口为空");
  for(const auto &p:angled.particles)
    check(p.velocity.x<0 && std::hypot(p.velocity.y,p.velocity.z)<=-p.velocity.x*.269,"发射方向或半角错误");
  source.rotation={};source.use_flow=false;source.speed=.25;source.spread_degrees=0;
  const auto expected=.25*source.size.x*source.size.y*.1;
  auto direct=initial_state(jet);
  emit_particles(direct,jet,{},.1);
  check(std::abs(volume(direct)-expected)<=std::pow(jet.spacing,3),"速度模式的截面通量错误");
  const double z=direct.particles.at(0).position.z,issued=direct.emitters.at(source.id).volume;
  source.enabled=false;Boundaries b;b.ground=false;
  advance(direct,jet,{},b);
  check(direct.particles[0].position.z<z&&direct.emitters.at(source.id).volume==issued,"关闭后水尾未运动");
  ball.sources[0].shape=Shape::box;
  check(std::abs(volume(initial_state(ball))-.001)<1e-9,"方盒一次性填充错误");
  source.enabled=true;ball.sources.push_back(source);auto combined=initial_state(ball);const auto fill=volume(combined);
  emit_particles(combined,ball,{},.1);
  check(volume(combined)>fill&&std::abs(volume(combined)-fill-expected)<=std::pow(ball.spacing,3),"初始体与喷口未共同注入");
  ir::Transform mirror;mirror.value[0]=-1;check(outlet_axis(mirror).z== -1,"镜像改变了朝下的喷射方向");
}
void physical_controls() {
  System s; s.id="controls";s.spacing=.005;s.sources[0].size={.035f,.035f,.035f};
  s.tension=0;s.viscosity=0;
  auto start=initial_state(s);
  for(auto &p:start.particles)p.velocity.x=p.position.z>0?.11f:-.11f;
  Boundaries bounds;bounds.ground=false;bounds.gravity=0;
  auto sample=[&](System settings){auto state=start;for(int i=0;i<3;++i)advance(state,settings,{},bounds);return state.particles;};
  const auto base=sample(s);
  auto separated=start;
  separated.particles.push_back({{100000,0,0},{},1e-9});
  for(int i=0;i<3;++i)advance(separated,s,{},bounds);
  check(separated.particles.size()==base.size()+1&&std::equal(base.begin(),base.end(),separated.particles.begin()),"远处孤立液滴导致稀疏网格与紧凑网格结果不同");
  auto changed=s;changed.viscosity=2;
  auto viscous=sample(changed);
  auto shear=[](const std::vector<Particle> &p){double sum=0;for(const auto &v:p)sum+=std::abs(v.velocity.x);return sum;};
  check(shear(viscous)<shear(base),"提高黏度未减弱相对流动");
  changed=s;changed.tension=.1;const auto tension=sample(changed);
  check(tension!=base,"表面张力没有作用");
  changed.density=500;check(sample(changed)!=tension,"密度没有作用于表面力");
  changed=s;changed.turbulence=.8;auto turbulent=sample(changed);
  check(turbulent!=base&&sample(changed)==turbulent,"湍流未生效或种子不稳定");
  changed.turbulence_scale*=2;check(sample(changed)!=turbulent,"湍流尺度未生效");
  ir::Vec3 pos{0,0,.001f},wet=pos,v{.1f,0,-.1f},w=v;
  bounds.ground=true;bounds.contact(pos,pos,v,.002,0,.01);bounds.contact(wet,wet,w,.002,20,.01);
  check(w.x<v.x&&w.z==0&&v.z==0,"表面附着未减弱贴面滑动");
}
size_t pieces(const ir::Mesh &mesh) {
  std::vector<size_t> link(mesh.positions.size());
  std::iota(link.begin(),link.end(),size_t(0));
  auto root=[&](size_t v){while(link[v]!=v){link[v]=link[link[v]];v=link[v];}return v;};
  for(auto &t:mesh.triangles)for(int j=1;j<3;++j)link[root(t.vertices[j])]=root(t.vertices[0]);
  size_t count=0;
  for(size_t i=0;i<link.size();++i)count+=root(i)==i;
  return count;
}
double surface_volume(const ir::Mesh &m) {
  double total=0;
  for(const auto &t:m.triangles)total+=dot(m.positions[t.vertices[0]],cross(m.positions[t.vertices[1]],m.positions[t.vertices[2]]))/6;
  return std::abs(total);
}
double largest_edge_angle(const ir::Mesh &mesh) {
  struct Edge {ir::Vec3 normal{};int count=0,orientation=0;};
  std::map<std::pair<uint32_t,uint32_t>,Edge> edges;double angle=0;
  for(const auto &tri:mesh.triangles) {
    const auto &f=tri.vertices;
    const auto n=unit(cross(mesh.positions[f[1]]-mesh.positions[f[0]],mesh.positions[f[2]]-mesh.positions[f[0]]));
    check(length(n)>.99,"液滴包含退化三角形");
    for(int i=0;i<3;++i) {
      auto a=f[i],b=f[(i+1)%3];auto &edge=edges[std::minmax(a,b)];
      if(edge.count)angle=std::max(angle,std::acos(std::clamp(dot(n,edge.normal),-1.,1.)));
      edge.normal=n;++edge.count;edge.orientation+=a<b?1:-1;
    }
  }
  for(const auto &[key,e]:edges)check(e.count==2&&e.orientation==0,"液滴边缘未闭合或绕序不一致");
  return angle*180/pi;
}
nlohmann::json surface_edges() {
  constexpr double h=.005;
  State state;state.system_id="surface";
  state.particles.push_back({{},{},h*h*h});
  const double raw=largest_edge_angle(surface(state,h,{},false));
  const double smooth=largest_edge_angle(surface(state,h,{},true));
  if(smooth>=raw*.85)throw std::runtime_error("液滴最大相邻面夹角（原始、柔和） "+std::to_string(raw)+"、"+std::to_string(smooth));
  state.particles.push_back({{float(2.1*h),0,0},{},h*h*h});
  state.particles.push_back({{float(7*h),0,0},{},h*h*h});
  const auto before=pieces(surface(state,h,{},false)),after=pieces(surface(state,h,{},true));
  check(before==3&&after==2,"液面未连接近邻或误连远处液滴");
  state.particles.back().position.x=1000;
  check(pieces(surface(state,h,{},true))==2,"稀疏液面丢失孤立液滴或误连远处粒子");
  state.particles.resize(1);state.particles[0].position=ir::Vec3{.5f,.5f,.5f}*h;
  check(!surface(state,h,{},true).triangles.empty(),"位于采样格中央的孤立水滴消失");
  // 同样的两片弯曲薄膜沿采样网格平移，检查连接效果和真正的大间隙。
  int raw_joined=0,smooth_joined=0;
  for(double phase:{-.35,-.2,0.,.15,.3,.45})for(double gap:{2.4,4.}) {
    State film;
    for(int y=-4;y<=4;++y)for(int x=0;x<4;++x)for(bool right:{false,true}){
      const double column=right?gap+x:-double(x);
      const ir::Vec3 p{float((column+phase)*h),float((y+.12)*h),float((.02*y*y+.03*column*column)*h)};
      film.particles.push_back({p,{},h*h*h});
    }
    const auto count=pieces(surface(film,h,{},true));
    if(gap>3.)check(count==2,"柔和连接跨过了薄膜的大间隙");
    else {smooth_joined+=count==1;raw_joined+=pieces(surface(film,h,{},false))==1;}
  }
  check(smooth_joined==6&&raw_joined<smooth_joined,"薄膜的近邻连接未改善或依赖网格对齐");
  return {{"raw_max_dihedral_degrees",raw},{"smooth_max_dihedral_degrees",smooth},{"raw_components",before},{"smooth_components",after},
          {"thin_film_offsets",6},{"thin_film_raw_joined",raw_joined},{"thin_film_smooth_joined",smooth_joined}};
}
nlohmann::json physics() {
  const auto start=std::chrono::steady_clock::now();
  System s; s.id="probe";s.spacing=.004;s.sources[0].size={.04f,.04f,.04f};
  s.sources[0].center.z=.12f;s.tension=0;
  Boundaries bounds; bounds.ground=false;
  auto state=initial_state(s),original=state;
  const double initial_mesh=surface_volume(surface(state,s.spacing));
  for(int i=0;i<4;++i)advance(state,s,{},bounds);
  double center=0;
  for(const auto &p:state.particles)center+=p.position.z/state.particles.size();
  const double ratio=surface_volume(surface(state,s.spacing))/initial_mesh;
  check(std::abs(center-(.12-.5*9.81*std::pow(4/fps,2)))<.008,"自由落体高度错误");
  check(ratio>.85&&ratio<1.15&&volume(state)==volume(original),"液体体积漂移");
  bounds.gravity=0;
  s.sources[0].size={.03f,.03f,.03f};
  s.sources[0].center={-.025f,0,0};s.sources[0].velocity={-.25f,0,0};
  auto other=s.sources[0];other.id="right";other.center.x=.025f;other.velocity.x=.25f;
  s.sources.push_back(other);
  Source neck;neck.id="neck";neck.shape=Shape::box;neck.size={.03f,.008f,.008f};
  s.sources.push_back(neck);
  auto split=initial_state(s);
  const auto before=pieces(surface(split,s.spacing));
  for(int f=0;f<12;++f)advance(split,s,{},bounds);
  const auto after=pieces(surface(split,s.spacing));
  check(before==1&&after>1,"液颈未由连续液体分离");
  s.sources.pop_back();s.sources[0].velocity.x=.18f;s.sources[1].velocity.x=-.18f;
  auto merge=initial_state(s);
  check(pieces(surface(merge,s.spacing))==2,"初始液滴没有分开");
  std::vector<size_t> merge_history;
  for(int f=0;f<18;++f) {
    advance(merge,s,{},bounds);
    merge_history.push_back(pieces(surface(merge,s.spacing)));
  }
  if(std::find(merge_history.begin(),merge_history.end(),size_t(1))==merge_history.end())
    throw std::runtime_error("两滴接触后未汇合，逐帧连通分量 "+nlohmann::json(merge_history).dump());
  PROCESS_MEMORY_COUNTERS counters{};counters.cb=sizeof(counters);
  check(GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof(counters)),"峰值内存读取失败");
  return {{"solver","CPU MAC FLIP/PIC"},{"particle_spacing_m",s.spacing},{"grid_spacing_m",2*s.spacing},
    {"frames_per_second",fps},{"free_fall_frame",4},{"center_z_m",center},{"surface_volume_ratio",ratio},
    {"neck_pieces_before",before},{"neck_pieces_after",after},{"merge_components_by_frame",merge_history},
    {"elapsed_seconds",std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()},
    {"peak_working_set_bytes",counters.PeakWorkingSetSize}};
}
}
void document_and_session() {
  editor::Document doc;System s;s.id="a";s.spacing=.007;
  install(doc,s);auto other=s;other.id="b";other.fast_preview=true;other.smooth_surface=false;other.colliders={"a/surface"};install(doc,other);
  auto snap=editor::initial_snapshot(doc);s.viscosity=.036;snap.liquid_overrides[s.id]=s;
  snap.parameter_settings["a/surface"]["liquid/SizeX"]={false,.001,100000,.1,2};
  const auto file=std::filesystem::temp_directory_path()/("dfv-liquid-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".dufex");
  auto shader=file;shader.replace_extension(".duf");
  std::ofstream(shader)<<R"({"asset_info":{"type":"preset_shader"},"material_library":[{"id":"Default","diffuse":{"channel":{"id":"diffuse","value":[0.8,0.12,0.03]}}}],"scene":{"materials":[{"url":"#Default"}]}})";
  auto preset=daz::load(shader,{{shader.parent_path()},false});
  check(editor::apply_surface_materials(doc,snap,preset,{{0,0}})==1&&find(doc,snap,"a/surface")->viscosity==.036,"通用 Shader 改写了物性或未命中液面");
  snap.material_overrides["a/surface"]["液面"]["roughness"]=.31;
  editor::save_scene_extension(file,doc,snap);
  auto stored=nlohmann::json::parse(daz::document_bytes(file));
  check(stored.at("operations")[0]["liquid"]["sources"][0]["size"][0]==.1&&stored.at("state")["liquids"][0]["sources"][0]["size"][0]==.1,"DUFEX 的创建或编辑记录保留了厘米换算尾数");
  stored["operations"][0]["liquid"]["sources"][0]["size"][0]=double(.1f);
  auto legacy=editor::restore_scene_extension(stored,file.parent_path(),{file.parent_path()},2);
  check(legacy.document->operations[0]["liquid"]["sources"][0]["size"][0]==.1,"旧文件的创建记录未还原为可往返小数");
  auto restored=editor::load_scene_extension(file,{file.parent_path()},2);std::filesystem::remove(file);
  std::filesystem::remove(shader);
  check(*find(*restored.document,restored.snapshot,"a/surface")==s,"DUFEX 丢失液体配置");
  check(*find(*restored.document,restored.snapshot,"b/surface")==other,"DUFEX 丢失快速预演设置");
  check(restored.snapshot.parameter_settings==snap.parameter_settings,"DUFEX 丢失小数位设置");
  check(restored.snapshot.material_overrides==snap.material_overrides,"DUFEX 丢失液面覆盖");
  editor::Document merged;editor::append_document(merged,*restored.document,"copy/");
  check(merged.liquids.at("copy/b").colliders.at(0)=="copy/a/surface","追加未重映射碰撞身份");
  auto baseline=editor::initial_snapshot(merged);auto ids=editor::copy_selection(merged,baseline,{0},{},{},false,"dup/");
  check(!ids.empty()&&find(merged,baseline,merged.catalog.targets.at(ids.front()).id),"对象副本丢失液体身份");
  const auto input=inputs(doc.loaded.scene,s);
  auto future=[&]{std::promise<Inputs> p;p.set_value(input);return p.get_future();};
  Session one,two;
  auto wait=[](Session &job){auto start=std::chrono::steady_clock::now();while(job.display().busy){
    if(std::chrono::steady_clock::now()-start>std::chrono::seconds(35))throw std::runtime_error("后台液体求解超时");
    std::this_thread::sleep_for(std::chrono::milliseconds(2));}auto result=job.display();if(!result.error.empty())throw std::runtime_error(result.error);return result;};
  one.start(s,{},future(),8,false);two.start(s,{},future(),4,false);wait(two);two.start(s,{},future(),4,false);
  auto a=wait(one),b=wait(two);check(a.frame==8&&a.mesh->positions==b.mesh->positions&&a.mesh->triangles==b.mesh->triangles,"分段续算与整段不同");
  const auto frozen=one.checkpoint();one.surface_style(false);const auto raw=wait(one);
  check(!raw.smooth_surface&&raw.frame==8&&raw.mesh->positions!=a.mesh->positions&&one.checkpoint()->particles==frozen->particles,"切换液面外观改变了物理或未重建定格");
  auto styled=s;styled.smooth_surface=false;one.start(styled,{},future(),2,false);
  one.surface_style(true);two.start(s,{},future(),2,false);
  const auto restyled=wait(one),continued=wait(two);
  check(restyled.smooth_surface&&restyled.frame==10&&restyled.mesh->positions==continued.mesh->positions&&
        one.checkpoint()->particles==two.checkpoint()->particles,"运行中切换外观改变续算结果或漏掉最终外观");
  auto preview=s;preview.fast_preview=true;
  two.start(preview,{},future(),1,false);
  while(two.display().busy)std::this_thread::sleep_for(std::chrono::milliseconds(2));
  check(two.display().needs_reset&&two.display().frame==10,"切换预演后继续使用了标准粒子历史");
  two.start(preview,{},future(),2,true);const auto coarse=wait(two);
  auto manual=s;manual.spacing*=2;
  Session manual_session;manual_session.start(manual,{},future(),2,true);const auto reference=wait(manual_session);
  check(coarse.frame==2&&two.checkpoint()->particles==manual_session.checkpoint()->particles&&coarse.mesh->positions==reference.mesh->positions&&
        coarse.mesh->triangles==reference.mesh->triangles,"预演的粒子、碰撞或表面与两倍粒距不符");
  one.start(s,{},future(),100,false);one.start(s,{},future(),0,true);a=wait(one);
  check(a.frame==0&&a.mesh->triangles.size()==doc.loaded.scene.meshes[0].triangles.size(),"重置后发布了过期帧");
  auto old=editor::scene_extension_json(editor::Document{},editor::initial_snapshot(editor::Document{}));
  check(editor::restore_scene_extension(old,{}, {},1).document->liquids.empty(),"旧工程液体集合不为空");
}
// 顺序计时，避免不同场景争用 CPU。逐帧指纹覆盖粒子位置、速度和携带的液量。
static nlohmann::json solver_timing(liquid::bench::Fixture f,bool ground,bool fast_preview,bool smooth) {
  using Clock=std::chrono::steady_clock;
  auto &s=f.system;
  s.fast_preview=fast_preview;s.smooth_surface=smooth;
  validate(s);
  const auto in=inputs(f.scene,s);
  runtime::PhysicsOptions environment;environment.ground=ground;
  const auto b=boundaries(in,ground,environment.ground_height,environment.gravity);
  Solver solver(b,s.particle_spacing());
  const auto inverse=ir::inverse(in.world);
  auto state=initial_state(s,in.world);
  auto session_recipe=s;
  runtime::GeometryKey trajectory;
  double solve_seconds=0,mesh_seconds=0;
  for(int frame=1;frame<=bench::sequence_frames;++frame) {
    if(frame==f.shutoff+1)for(auto &src:s.sources)if(src.emitter())src.enabled=false;
    auto start=Clock::now();
    solver.advance(state,s,in.world);
    solve_seconds+=std::chrono::duration<double>(Clock::now()-start).count();
    trajectory.add(uint64_t(state.particles.size()));
    for(const auto &p:state.particles) {
      for(auto v:{p.position,p.velocity}){trajectory.add(v.x);trajectory.add(v.y);trajectory.add(v.z);}
      trajectory.add(std::bit_cast<uint64_t>(p.volume));
    }
    if(frame%10==0) {
      start=Clock::now();
      auto mesh=surface(state,s.particle_spacing(),inverse,s.smooth_surface);
      mesh_seconds+=std::chrono::duration<double>(Clock::now()-start).count();
    }
  }
  Session session;
  auto batch=[&](int n) {
    std::promise<Inputs> evaluated;evaluated.set_value(in);session.start(session_recipe,environment,evaluated.get_future(),n,false);
    while(session.display().busy)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto d=session.display();if(!d.error.empty())throw std::runtime_error(d.error);
  };
  const auto start=Clock::now();
  if(std::any_of(s.sources.begin(),s.sources.end(),[](const Source &src){return src.emitter();})){
    batch(f.shutoff);for(auto &src:session_recipe.sources)if(src.emitter())src.enabled=false;
    batch(bench::sequence_frames-f.shutoff);
  }else batch(bench::sequence_frames);
  const double session_seconds=std::chrono::duration<double>(Clock::now()-start).count();
  const auto final=session.checkpoint();
  check(final&&state.frame==final->frame&&state.particles==final->particles&&state.emitters==final->emitters,"计时用编辑器任务与逐帧推进不一致");
  return {{"frames",state.frame},{"spacing_mm",s.particle_spacing()*1000},{"particles",state.particles.size()},
          {"volume_ml",volume(state)*1e6},{"trajectory",trajectory.value},{"solve_seconds",solve_seconds},
          {"mesh_seconds_18_frames",mesh_seconds},{"session_seconds",session_seconds}};
}
int main(int argc,char **argv) {
  try {
    if(argc>=5&&std::string(argv[1])=="--timing"){
      std::vector<std::filesystem::path> roots;for(int i=5;i<argc;++i)roots.emplace_back(argv[i]);
      nlohmann::json report;const std::string quality=argv[3];
      check(quality=="standard"||quality=="preview"||quality=="standard-raw","计时精度必须为 standard、preview 或 standard-raw");
      for(std::string id:{"ball","cup","arm"})
        report[id]=solver_timing(bench::fixture(id,argv[4],roots),id!="cup",quality=="preview",quality!="standard-raw");
      std::ofstream out(argv[2]);out.exceptions(std::ios::failbit|std::ios::badbit);out<<report.dump(2);return 0;
    }
    if(argc>=4&&std::string(argv[1])=="--cases"){
      const auto out=std::filesystem::path(argv[2]);std::filesystem::create_directories(out);
      std::vector<std::filesystem::path> roots;for(int i=4;i<argc;++i)roots.emplace_back(argv[i]);
      std::vector<std::future<bool>> runs;
      for(std::string id:{"ball","cup","arm"})runs.push_back(std::async(std::launch::async,[&,id]{
        nlohmann::json r;try{auto f=bench::fixture(id,argv[3],roots);r=bench::measure(id,f);
          if(id=="ball")r["equal_volume_box"]=bench::measure("box",bench::fixture("box",{},{}));
          if(id=="arm"){auto viscous=f;viscous.system.viscosity*=5;auto sticky=f;sticky.system.adhesion*=4;
            r["higher_viscosity"]=bench::measure(id,viscous);r["higher_adhesion"]=bench::measure(id,sticky);}
        }catch(const std::exception &e){r={{"passed",false},{"error",e.what()}};}
        std::ofstream(out/(id+".json"))<<r.dump(2);return r.value("passed",false);}));
      bool pass=true;for(auto &job:runs)pass=job.get()&&pass;return pass?0:1;
    }
    sources();physical_controls();auto edge_report=surface_edges();document_and_session();auto report=physics();report["surface_edges"]=std::move(edge_report);
    if(argc>1){std::ofstream file(argv[1]);file.exceptions(std::ios::failbit|std::ios::badbit);file<<report.dump(2);}
    std::cout<<report.dump()<<"\nLiquidTest PASS\n"; return 0;
  }
  catch(const std::exception &e) { std::cerr<<e.what()<<'\n'; return 1; }
}
