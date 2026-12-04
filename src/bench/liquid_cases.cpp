#include "bench/liquid_cases.h"
#include "liquid/lattice.h"
#include "liquid/session.h"
#include <chrono>
#include <numeric>
#include <unordered_map>

namespace dfv::liquid::bench {
using J=nlohmann::json;
namespace {
constexpr double cup_height=.070;
void require(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}
void triangle(ir::Mesh &m,int a,int b,int c){
  ir::Triangle t;t.vertices={uint32_t(a),uint32_t(b),uint32_t(c)};t.source_polygon=uint32_t(m.triangles.size());m.triangles.push_back(t);
}
void object(ir::Scene &scene,std::string id,ir::Mesh mesh,ir::Material mat,ir::Transform t={}){
  mesh.id=id+"/mesh";mat.id=id+"/material";mesh.material_slots={id};
  ir::Instance v;v.id=id;v.instance_node=id;v.instance_label=id;v.transform=t;v.mesh=uint32_t(scene.meshes.size());v.materials={uint32_t(scene.materials.size())};
  scene.meshes.push_back(std::move(mesh));scene.materials.push_back(std::move(mat));scene.instances.push_back(v);
}
ir::Mesh cup(){
  ir::Mesh m;constexpr int n=64;
  for(auto [r,z]:{std::pair{.03,0.},std::pair{.03,cup_height},std::pair{.032,cup_height},std::pair{.032,-.002}}){
    for(int i=0;i<n;++i){double a=2*pi*i/n;m.positions.push_back({float(r*std::cos(a)),float(r*std::sin(a)),float(z)});}
  }
  for(int i=0;i<n;++i){int j=(i+1)%n;
    for(int k=0;k<3;++k){int a=k*n+i,b=k*n+j,c=(k+1)*n+i,d=(k+1)*n+j;triangle(m,a,c,b);triangle(m,b,c,d);}
    if(i>0&&i<n-1){triangle(m,0,i,j);triangle(m,3*n,3*n+j,3*n+i);}
  }
  return m;
}
J point(Vec3 p){return {p.x,p.y,p.z};}
Source jet(float diameter,double flow){
  Source s;s.id="outlet";s.shape=Shape::disk;s.size={diameter,diameter,diameter};s.use_flow=true;s.flow_ml_s=flow;return s;
}
void arm(Fixture &f,const std::filesystem::path &path,const std::vector<std::filesystem::path> &roots){
  auto asset=daz::load(path,{roots});auto skeleton=daz::load_skeletons(asset);
  const runtime::Skin *skin=nullptr;
  for(const auto &s:skeleton.skins)if(std::any_of(s.joints.begin(),s.joints.end(),[](const auto &j){return j.id=="lForearmBend"||j.name=="lForearmBend";})){skin=&s;break;}
  require(skin,"未找到带左前臂蒙皮的 Genesis 8 骨架");
  auto joint=[&](std::string name){for(size_t i=0;i<skin->joints.size();++i)if(skin->joints[i].id==name||skin->joints[i].name==name)return i;throw std::runtime_error("缺少骨骼 "+name);};
  auto pose=skin->initial;auto forearm=joint("lForearmBend"),hand=joint("lHand"),shoulder=joint("lShldrBend");
  // Genesis 8 的前臂弯曲使用已声明为 Bend 的旋转通道。
  int axis=-1;for(int i=0;i<3;++i)if(skin->joints[forearm].channels[i+3].label=="Bend")axis=i;
  require(axis>=0,"前臂未声明 Bend 通道");
  const auto &channel=skin->joints[forearm].channels[axis+3];const float angle=channel.minimum< -60?-80.f:80.f;
  auto &r=pose[forearm].rotation_degrees;(axis==0?r.x:axis==1?r.y:r.z)=angle;
  const auto transforms=runtime::joint_transforms(*skin,pose);
  const auto &instance=asset.scene.instances.at(skin->instance);auto mesh=asset.scene.meshes.at(instance.mesh);
  mesh.positions=runtime::deform(*skin,pose,mesh.positions);
  auto pivot=[&](size_t j){auto p=skin->joints[j].center_cm;return instance.transform.point(transforms[j].point({p.x*.01f,-p.z*.01f,p.y*.01f}));};
  const auto e=pivot(forearm),w=pivot(hand),h=pivot(shoulder);
  const auto up=unit(unit(h-e)+unit(w-e)),x=unit((w-e)-up*dot(w-e,up)),y=cross(up,x);
  require(length(y)>.99,"肘尖布置退化");
  const ir::Transform orient{{x.x,x.y,x.z,float(-dot(x,e)),y.x,y.y,y.z,float(-dot(y,e)),up.x,up.y,up.z,float(.22-dot(up,e))}};
  const auto world=orient*instance.transform;
  // 用完整已摆姿的真实三角网格做碰撞。近景显示统一的皮肤色，便于比较透明液滴。
  for(auto &t:mesh.triangles)t.material_slot=0;
  mesh.subdivision={};
  for(auto &p:mesh.polygons)p.material_slot=0;
  ir::Material skin_mat;skin_mat.base_color={.57f,.30f,.19f};skin_mat.roughness=.42f;object(f.scene,"posed-arm",std::move(mesh),skin_mat,world);
  auto &s=f.system;s.colliders={"posed-arm"};s.spacing=.0016;s.viscosity=.04;s.adhesion=4;s.tension=.04;
  const auto ee=orient.point(e),ww=orient.point(w);
  Boundaries b;b.ground=false;b.add(f.scene.meshes.back(),world);b.build();
  auto low=b.first_surface(ee-Vec3{0,0,.10f},ee);
  require(low.has_value(),"肘尖下方截面未命中实际蒙皮");
  for(auto vertex:f.scene.meshes.back().positions){auto q=world.point(vertex);
    if(std::hypot(q.x-ee.x,q.y-ee.y)<.045f&&q.z>ee.z-.08f&&q.z<low->z)*low=q;}
  const auto target=*low+(ww-ee)*.045+Vec3{0,0,.015f};const auto skin_hit=b.first_surface(target-Vec3{0,.12f,0},target+Vec3{0,.04f,0});
  require(skin_hit.has_value(),"肘尖附近给液截面未命中皮肤");
  f.elbow_low=*low;f.camera_target=*low+Vec3{.005f,-.005f,-.004f};f.distance=.145f;f.pitch=.015f;f.yaw=.12f;
  s.origin=*skin_hit-Vec3{0,.003f,-.001f};s.sources={jet(.004f,2.)};s.sources[0].rotation.x=78;f.shutoff=60;
  f.setup={{"source_asset",path.string()},{"skin",instance.id},{"posed_vertices",f.scene.meshes.back().positions.size()},
    {"posed_faces",f.scene.meshes.back().triangles.size()},{"joint",skin->joints[forearm].id},{"axis",axis},{"bend_degrees",angle},
    {"elbow_low_m",point(*low)},{"skin_hit_m",point(*skin_hit)},{"wrist_m",point(ww)},{"shoulder_m",point(orient.point(h))},{"elbow_m",point(ee)}};
}
struct ArmMetrics {
  double wet_ml=0,penetrated_ml=0,attached_pendant_ml=0,free_ml=0,neck_ratio=1;
  std::vector<size_t> pendant,free;
};
ArmMetrics arm_metrics(const State &state,const Boundaries &b,Vec3 elbow,double spacing){
  ArmMetrics m;const auto &p=state.particles;
  std::vector<size_t> parent(p.size());std::iota(parent.begin(),parent.end(),0);
  auto root=[&](size_t i){while(i!=parent[i]){parent[i]=parent[parent[i]];i=parent[i];}return i;};
  const double h=1.85*spacing;std::unordered_map<Cell,std::vector<size_t>,CellHash> cells;
  std::vector<bool> wet(p.size());
  for(size_t i=0;i<p.size();++i){
    auto distance=b.signed_distance(p[i].position,.12);wet[i]=distance&&std::abs(*distance)<1.3*spacing;
    if(wet[i])m.wet_ml+=p[i].volume*1e6;
    if(distance&&*distance<-.3*spacing)m.penetrated_ml+=p[i].volume*1e6;
    auto cell=cell_at(p[i].position*(1/h));
    for(int x=-1;x<=1;++x)for(int y=-1;y<=1;++y)for(int z=-1;z<=1;++z)if(auto it=cells.find(cell+Cell{x,y,z});it!=cells.end())
      for(auto j:it->second)if(length(p[i].position-p[j].position)<=h)parent[root(i)]=root(j);
    cells[cell].push_back(i);
  }
  std::map<size_t,bool> attached;for(size_t i=0;i<p.size();++i)if(wet[i])attached[root(i)]=true;
  std::map<size_t,std::map<int,int>> slices;
  for(size_t i=0;i<p.size();++i){auto delta=p[i].position-elbow;if(delta.z>=-spacing||std::hypot(delta.x,delta.y)>.055||delta.z<-.12)continue;
    const auto id=root(i);if(attached[id]){m.attached_pendant_ml+=p[i].volume*1e6;m.pendant.push_back(i);++slices[id][int(std::floor(-delta.z/spacing))];}
    else{m.free_ml+=p[i].volume*1e6;m.free.push_back(i);}}
  for(auto &[id,bins]:slices)if(bins.size()>=3)for(auto it=std::next(bins.begin());std::next(it)!=bins.end();++it){
    int lobe=0;for(auto lower=std::next(it);lower!=bins.end();++lower)lobe=std::max(lobe,lower->second);
    if(lobe>=3)m.neck_ratio=std::min(m.neck_ratio,double(it->second)/lobe);
  }
  return m;
}
// 用同一批粒子的最近等值面顶点定位水滴，再沿整个网格拓扑检查它是否仍接触皮肤。
J surface_contact(const State &state,const std::vector<size_t> &tracked,const Boundaries &b,double spacing,bool smooth){
  auto mesh=surface(state,spacing,{},smooth);std::vector<size_t> parent(mesh.positions.size());std::iota(parent.begin(),parent.end(),0);
  auto root=[&](size_t i){while(parent[i]!=i){parent[i]=parent[parent[i]];i=parent[i];}return i;};
  for(const auto &t:mesh.triangles){auto a=root(t.vertices[0]);for(int k=1;k<3;++k)parent[root(t.vertices[k])]=a;}
  std::set<size_t> wet,components;
  for(size_t i=0;i<mesh.positions.size();++i){auto id=root(i);components.insert(id);if(b.signed_distance(mesh.positions[i],spacing))wet.insert(id);}
  int attached=0,free=0,missing=0;
  for(auto i:tracked){
    const auto p=state.particles.at(i).position;size_t index=0;double distance=std::numeric_limits<double>::infinity();
    for(size_t j=0;j<mesh.positions.size();++j){auto d=mesh.positions[j]-p;double v=dot(d,d);if(v<distance){distance=v;index=j;}}
    if(distance>4*spacing*spacing)++missing;else if(wet.contains(root(index)))++attached;else ++free;
  }
  return {{"frame",state.frame},{"tracked_particles",tracked.size()},{"mesh_connected_to_skin",attached},{"mesh_separate_from_skin",free},{"no_nearby_surface",missing},{"mesh_components",components.size()}};
}
}
Fixture fixture(const std::string &name,const std::filesystem::path &actor,const std::vector<std::filesystem::path> &roots){
  Fixture f;auto &s=f.system;s.id="liquid-"+name;s.seed=373;
  if(name=="ball"||name=="box"){
    s.spacing=.005;f.camera_target={0,0,.12f};f.distance=.72f;
    if(name=="box"){auto &v=s.sources[0];v.shape=Shape::box;const float side=float(.1*std::cbrt(pi/6));v.size={side,side,side};s.origin.z=.2f+side*.5f;}
  }else if(name=="cup"){
    ir::Material glass;glass.base_color={.72f,.85f,.92f};glass.opacity=.16f;glass.transmission=.45f;glass.thin_walled=true;glass.ior=1.47f;glass.roughness=.10f;object(f.scene,"cup",cup(),glass);
    s.colliders={"cup"};s.spacing=.003;s.origin={0,0,float(cup_height+.007)};s.sources={jet(.012f,50)};
    f.camera_target={0,0,.036f};f.distance=.17f;f.pitch=.20f;
    f.setup={{"inner_diameter_m",.06},{"inner_height_m",cup_height},{"wall_m",.002},{"outlet_above_rim_m",.007},{"settling_frames",60}};
  }else if(name=="arm")arm(f,actor,roots);else throw std::invalid_argument("未知液体用例 "+name);
  ir::Mesh floor;floor.positions={{-2,-2,0},{2,-2,0},{2,2,0},{-2,2,0}};triangle(floor,0,1,2);triangle(floor,0,2,3);
  ir::Material slate;slate.base_color={.22f,.27f,.32f};slate.roughness=.5f;
  object(f.scene,"floor",std::move(floor),slate,ir::Transform::translate({0,0,name=="cup"?-.0021f:0.f}));
  editor::Document d;d.loaded.scene=std::move(f.scene);install(d,s,false);f.scene=std::move(d.loaded.scene);
  if(name=="cup"){auto &water=f.scene.materials.back();water.base_color={.15f,.53f,.79f};water.refraction_color={.73f,.91f,.99f};water.transmission=.68f;water.roughness=.12f;}
  f.setup["recipe"]=json(s);f.setup["camera"]={{"target",point(f.camera_target)},{"distance",f.distance},{"yaw",f.yaw},{"pitch",f.pitch}};
  return f;
}
J measure(const std::string &name,Fixture f,const Capture &capture){
  const auto start=std::chrono::steady_clock::now();auto &s=f.system;auto in=inputs(f.scene,s);
  runtime::PhysicsOptions environment;environment.ground=name!="cup";
  auto b=boundaries(in,environment.ground,environment.ground_height,environment.gravity);const bool arm=name=="arm",cup_case=name=="cup",drop=!cup_case&&!arm;
  const double spacing=s.particle_spacing();
  Solver solver(b,spacing);
  const auto inverse=ir::inverse(in.world);constexpr int end=sequence_frames;
  J report={{"setup",f.setup},{"fps",fps},{"grid_spacing_m",spacing*2},{"contact_radius_m",spacing*.38},
    {"tolerances",{{"contact_frame", {11,14}},{"max_leak_ml",.20},{"cup_depth_error_m",.006},{"max_injection_error_ml",.04},
      {"max_skin_penetration_ml",.03},{"minimum_pendant_ml",.02},{"maximum_neck_ratio",.67},{"minimum_detached_ml",.012},{"continuation_max_error_m",0.}}}};
  report["setup"]["recipe"]=json(s);
  report["last_frame"]=end;
  report["frame_columns"]={"frame","liquid_ml","lateral_span_m","outside_ml"};
  if(arm)report["skin_frame_columns"]={"frame","on_skin_ml","attached_below_tip_ml","neck_to_lobe_slice_ratio","free_below_tip_ml","penetrated_ml"};
  if(cup_case){
    report["depth_method"]="静置 60 帧后取杯内粒子高度的第 99 百分位，加半个粒子间距估计自由面高度";
    bool open=!b.blocked({0,0,.1f},{0,0,.004f}),wall=b.blocked({0,0,.04f},{.04f,0,.04f}),bottom=b.blocked({0,0,.01f},{0,0,-.01f});
    report["collision_section"]={{"open_mouth",open},{"wall",wall},{"bottom",bottom}};require(open&&wall&&bottom,"杯腔截面错误");
  }
  State state=initial_state(s,in.world);double spread=0,leak=0,penetration=0,peak_wet=0,peak_pendant=0,peak_free=0,min_neck=1;int first=-1,pendant=-1,neck=-1,detached=-1;
  std::vector<std::pair<State,std::vector<size_t>>> neck_states;
  std::vector<size_t> detached_particles;
  int visible_break=-1;bool visible_attachment=false;
  const int key=drop?17:cup_case?90:40;
  auto record=[&](int frame){
    if(capture&&(arm||frame%3==0||(drop&&frame>=9&&frame<=22)||frame==key||frame==first||frame==detached)){
      auto mesh=surface(state,spacing,inverse,s.smooth_surface);capture(f,state,mesh,false);
      if(frame==key)capture(f,state,mesh,true);
    }
  };
  record(0);
  State single120;
  for(int frame=1;frame<=end;++frame){
    if(frame==f.shutoff+1&&!drop)s.sources[0].enabled=false;
    solver.advance(state,s,in.world);
    double radius=0,below=0,inside=0;std::vector<float> levels;double low=1e6;
    for(auto &p:state.particles){const auto q=p.position;const auto r=std::hypot(q.x,q.y);radius=std::max(radius,double(r));low=std::min(low,double(q.z));
      if(drop&&q.z<0)below+=p.volume*1e6;
      if(cup_case){if(q.z<-.0001f||r>.032f)below+=p.volume*1e6;else if(q.z<cup_height&&r<.03f){inside+=p.volume*1e6;levels.push_back(q.z);}}
    }
    if(drop&&first<0&&low<=spacing*.65)first=frame;
    spread=std::max(spread,2*radius);leak=std::max(leak,below);
    if(arm){
      auto m=arm_metrics(state,b,f.elbow_low,spacing);penetration=std::max(penetration,m.penetrated_ml);peak_wet=std::max(peak_wet,m.wet_ml);
      if(first<0&&m.wet_ml>=.02)first=frame;
      if(pendant<0&&m.attached_pendant_ml>=.02)pendant=frame;
      if(neck>=0&&frame>neck&&detached<0){
        for(auto it=neck_states.rbegin();it!=neck_states.rend();++it){
          std::vector<size_t> tracked;std::set_intersection(it->second.begin(),it->second.end(),m.free.begin(),m.free.end(),std::back_inserter(tracked));
          double separated=0;for(auto i:tracked)separated+=state.particles[i].volume*1e6;
          if(separated<.012)continue;
          detached=frame;detached_particles=std::move(tracked);report["detached_tracked_ml"]=separated;
          auto before=surface_contact(it->first,detached_particles,b,spacing,s.smooth_surface);
          visible_attachment=before["mesh_connected_to_skin"].get<size_t>()*2>=detached_particles.size();
          report["neck_surface"].push_back(std::move(before));break;
        }
      }
      if(detached<0&&pendant>=0&&m.attached_pendant_ml>=.02){min_neck=std::min(min_neck,m.neck_ratio);if(m.neck_ratio<=.67){if(neck<0)neck=frame;neck_states.emplace_back(state,std::move(m.pendant));}}
      if(detached>=0&&visible_break<0&&frame<=detached+3){
        auto after=surface_contact(state,detached_particles,b,spacing,s.smooth_surface);
        if(after["mesh_separate_from_skin"].get<size_t>()*2>=detached_particles.size())visible_break=frame;
        report["neck_surface"].push_back(std::move(after));
      }
      peak_pendant=std::max(peak_pendant,m.attached_pendant_ml);peak_free=std::max(peak_free,m.free_ml);
      report["skin_frames"].push_back({frame,m.wet_ml,m.attached_pendant_ml,m.neck_ratio,m.free_ml,m.penetrated_ml});
    }
    if(cup_case&&frame==end){
      std::sort(levels.begin(),levels.end());report["depth_m"]=levels.empty()?0:levels[size_t((levels.size()-1)*.99)]+.5*spacing;report["retained_ml"]=inside;
    }
    if(frame%6==0||frame==first)report["frames"].push_back({frame,volume(state)*1e6,2*radius,below});
    record(frame);if(frame==120)single120=state;
  }
  if(!drop)s.sources[0].enabled=true;
  Session session;
  for(int batch=0;batch<2;++batch){
    if(!drop&&batch*60==f.shutoff)s.sources[0].enabled=false;
    std::promise<Inputs> evaluated;evaluated.set_value(inputs(f.scene,s));session.start(s,environment,evaluated.get_future(),60,false);
    while(session.display().busy)std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const auto display=session.display();if(!display.error.empty())throw std::runtime_error(display.error);
    require(display.frame==60*(batch+1),"编辑器后台续算帧数错误");
  }
  const auto resumed=session.checkpoint();
  const bool continued=resumed&&single120.particles==resumed->particles&&single120.emitters==resumed->emitters&&single120.frame==resumed->frame;
  report["continuation_identical"]=continued;report["contact_frame"]=first;report["max_spread_m"]=spread;report["max_leaked_ml"]=leak;report["volume_ml"]=volume(state)*1e6;
  bool pass;
  if(drop)pass=first>=11&&first<=14&&spread>.11&&leak<=.20;
  else if(cup_case){const double goal=.0001/(pi*.03*.03);report["theoretical_depth_m"]=goal;pass=std::abs(volume(state)*1e6-100)<.04&&report["retained_ml"].get<double>()>=99.8&&leak<=.20&&std::abs(report["depth_m"].get<double>()-goal)<=.006;}
  else {report["elbow_collection_frame"]=pendant;report["neck_frame"]=neck;report["detach_frame"]=detached;report["max_wet_ml"]=peak_wet;report["max_pendant_ml"]=peak_pendant;
    report["minimum_neck_ratio"]=min_neck;report["max_detached_ml"]=peak_free;report["max_penetrated_ml"]=penetration;
    report["mesh_attached_before_break"]=visible_attachment;report["mesh_break_frame"]=visible_break;report["tolerances"]["mesh_break_lag_frames"]=3;
    pass=first>=0&&pendant>=first&&neck>=pendant&&detached>neck&&penetration<=.03&&visible_attachment&&visible_break>=detached;}
  report["passed"]=pass&&continued;report["seconds"]=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();return report;
}
}
