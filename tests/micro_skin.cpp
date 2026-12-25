#include "skin/relief.h"
#include "runtime/graft_surface.h"
#include "runtime/picking.h"
#include "bench/graft_fixture.h"
#include "bench/camera.h"
#include "editor/scene_extension.h"
#include <iostream>
#include <fstream>
#include <thread>
#include <unordered_set>

using namespace dfv;
namespace {
using namespace skin;
using P=ir::Vec3;
void require(bool ok,const char *why){if(!ok)throw std::runtime_error(why);}
ir::Camera camera(float distance){
  ir::Camera c;c.width=c.height=112;c.transform.value[11]=-distance;return c;
}
Surface plane(Zone z){
  Surface s;s.rest=s.positions={{-.008f,-.008f,0},{-.008f,.008f,0},{.008f,.008f,0},{.008f,-.008f,0}};
  s.faces={{{0,1,2},{},0,z,true},{{2,3,0},{},1,z,true}};return s;
}
void profile(){
  using Z=Zone;
  ir::Mesh m;m.material_slots={"Body","Arms","Legs","Fingernails","Toenails","Lips","EyeSocket","Mouth"};
  m.polygon_groups={"lHand","rMid2","rFoot","lToe","rShin","AbdomenUpper","ChestUpper"};
  require(figure(m)&&region(m,1,0)==Z::palm&&region(m,1,1)==Z::finger&&region(m,2,2)==Z::sole&&region(m,2,3)==Z::toe,"手脚分区失效");
  require(region(m,3,1)==Z::fingernail&&region(m,4,3)==Z::toenail&&region(m,2,4)==Z::limb,"甲板或四肢分区失效");
  require(region(m,0,5)==Z::abdomen&&region(m,0,6)==Z::chest&&region(m,5,0)==Z::none&&region(m,6,0)==Z::none&&region(m,7,0)==Z::none,"非皮肤区域错误");
  m.polygon_groups={"root","pectoral","nipple","genitalia"};
  require(region(m,0,1)==Z::chest&&region(m,0,2)==Z::areola&&region(m,0,3)==Z::genital,"共用身体贴图的面组未独立分区");
  m.material_slots={"Inner","Breast","HD Nipples R","Genitalia Skin","GP_Torso","GP_Rectum","GP_Vagina"};m.graft_target_vertices=16556;
  require(!figure(m)&&region(m,0,0)==Z::none&&region(m,1,0)==Z::chest&&region(m,2,0)==Z::areola&&region(m,3,0)==Z::genital&&
    region(m,4,0)==Z::body&&region(m,5,0)==Z::none&&region(m,6,0)==Z::none,"插件内外区域误判");
  double limb=0,belly=0,difference=0;
  for(int i=0;i<1000;++i){
    const Sample s{{.021f*i,22.4f,58.11f},{0,0,-1},.005f,0,{}};
    limb+=std::abs(height_mm(Z::limb,s));belly+=std::abs(height_mm(Z::abdomen,s));
    difference+=std::abs(height_mm(Z::fingernail,s)-height_mm(Z::toenail,s));
    require(std::abs(height_mm(Z::none,s))==0,"保护区域出现微观位移");
  }
  require(limb>1.8*belly&&difference>1,"腹部过粗或趾甲与指甲相同");
  // 分别改变每一级纹路，确认另外两组和保护区域保持逐点一致。
  for(const auto &field:fields)if(field.legacy){
    const bool chest=std::string_view(field.key).starts_with("chest_");
    auto local=defaults,body=defaults;local.*field.value=2.2;body.*field.legacy=2.2;
    for(auto zone:{Z::chest,Z::areola,Z::genital,Z::abdomen,Z::limb,Z::none}){
      float difference=0;
      for(int i=0;i<240;++i){
        auto sample=[&](const Profile &p){return height_mm(zone,{{i*.024f,2.1f+i*.004f,6.2f},{0,0,-1},.002f,0,{},p});};
        const auto original=sample(defaults);
        if(zone==Z::chest||zone==Z::areola||zone==Z::genital)
          require(original==sample(body),"身体设置改变了独立区域");
        difference+=std::abs(original-sample(local));
      }
      const bool affected=chest?(zone==Z::chest||zone==Z::areola):zone==Z::genital;
      require(affected?difference>1.e-5f:difference==0,"局部沟槽参数无效或影响了其他区域");
    }
  }
  float fold=0;
  for(int i=0;i<300;++i){
    const Sample sole{{225,-40-.1f*i,0},{0,0,-1},.01f,0,{}};
    auto compressed=sole;compressed.compression=1;
    fold=std::max(fold,height_mm(Z::sole,sole)-height_mm(Z::sole,compressed));
  }
  require(fold>.1f,"足底褶皱未随压缩加深");
  require(follicle_depth_mm(.045f,0)<-.03f&&follicle_depth_mm(.045f,.049f)>0,"毛囊没有凹口或隆起的边缘");
  Profile regular,warped;regular.ridge_warp=0;warped.ridge_warp=1.8;warped.seed=123;
  double separation=0;
  for(int i=0;i<250;++i){
    const P v{542+.013f*i,-24,1050};
    separation+=std::abs(height_mm(Z::finger,{v,{0,0,-1},.008f,0,{},regular})-
                         height_mm(Z::finger,{v,{0,0,-1},.008f,0,{},warped}));
  }
  require(separation>1,"指腹扭曲和随机种子没有作用");
  Profile palm;palm.fold_warp=0;
  auto relief=[](float u,float v,const Profile &p){
    const float dx=u/.705f;
    return height_mm(Zone::palm,{{545+dx,-24-v-.105f*dx,1050},{0,0,-1},.005f,0,{},p});
  };
  auto lower=palm;lower.ridges=lower.pore_depth=lower.secondary=0;
  require(relief(4,0,palm)<-.09f&&std::abs(relief(4,0,palm)-relief(4,0,lower))<1.e-6f,
          "细纹叠加到了掌心主褶底部");
  auto uninterrupted=palm;uninterrupted.ridge_breaks=0;
  auto no_middle=palm;no_middle.secondary=0;
  float middle=0,branch=0;
  for(int i=0;i<1024;++i){
    const float u=16*random01(i),v=13*random01(i+5);
    const float h=relief(u,v,palm);
    middle=std::max(middle,std::abs(h-relief(u,v,no_middle)));
    branch=std::max(branch,std::abs(h-relief(u,v,uninterrupted)));
  }
  require(middle>.015f&&branch>.003f,"中纹或纹脊分叉无效");
  CameraState c;c.dolly(300);require(c.distance==.01f,"常规镜头下限变动");
  c.dolly(300,true);require(c.distance==.00015f,"微观镜头无法拉近");
  ir::Scene scene;ir::Mesh panel;panel.id="panel";panel.material_slots={"Arms"};
  panel.positions={{-1,0,-1},{1,0,-1},{0,0,1}};panel.triangles.resize(1);panel.triangles[0].vertices={0,1,2};
  scene.meshes={panel};scene.materials.resize(1);ir::Instance instance;instance.id="tile";instance.materials={0};scene.instances={instance};
  scene.validate();
  runtime::PickingScene picking;picking.update(scene);c.target={};c.yaw=c.pitch=0;c.distance=2;
  P point;auto hit=picking.screen(c,66,50,101,101,&point);
  require(hit.instance==0&&std::abs(point.y)<1.e-6f&&point.x>.2f&&point.x<.3f,"微观聚焦点未落在鼠标指向的表面");
}
void tessellation(){
  Surface s=plane(Zone::sole);auto copy=s.positions;
  require(refine(s,{},camera(2),{}).positions.empty(),"远景不应产生额外几何");
  const auto a=refine(s,{},camera(.005f),{});require(a.hairs==0&&a.faces.size()>5000&&a.positions.size()<240000,"足底过度细化、缺少细节或产生了毛发");
  auto low=defaults,high=defaults;low.lod=0;high.lod=3;
  require(refine(s,{},camera(.005f),{high}).faces.size()>2*refine(s,{},camera(.005f),{low}).faces.size(),
          "LOD 档位没有改变几何预算");
  require(a.normals.size()==a.positions.size()&&std::all_of(a.normals.begin(),a.normals.end(),
          [](P n){return std::abs(length(n)-1)<.0001f&&n.z<0;}),"微观着色法线丢失、翻转或退化");
  std::map<std::pair<uint32_t,uint32_t>,int> edges;
  for(auto f:a.faces)for(int j=0;j<3;++j){
    const auto u=f.vertices[j],v=f.vertices[(j+1)%3];
    require(u<a.positions.size()&&u!=v&&std::isfinite(a.positions[u].z),"细分索引或坐标错误");++edges[std::minmax(u,v)];
  }
  for(auto [key,n]:edges)if(n!=2){
    const auto u=a.positions[key.first],v=a.positions[key.second];
    require(n==1&&((u.x==v.x&&std::abs(u.x)==.008f)||(u.y==v.y&&std::abs(u.y)==.008f)),"材质边界或局部细分有裂缝");
  }
  for(float scale:{1000.f,10000.f,100000.f}){
    ir::Transform xf;xf.value[0]=xf.value[5]=xf.value[10]=scale;
    const auto b=refine(s,xf,camera(.005f*scale),{});
    require(a.positions==b.positions,"等比例放大后的细节改变");
  }
  Profile p;p.strength=2;const auto deep=refine(s,{},camera(.005f),{p,2});
  float height=0;
  for(size_t i=0;i<a.positions.size();++i){
    height=std::max(height,std::abs(a.positions[i].z));
    require(deep.positions[i].z==2*a.positions[i].z,"增强模式改变了纹理尺度或幅值错误");
  }
  require(height>.000025f&&s.positions==copy,"缺少实际起伏或污染了控制笼");
  const auto arm=plane(Zone::limb);const auto b=refine(arm,{},camera(.009f),{defaults,2});
  require(b.hairs>0&&b.faces.back().slot==2,"四肢没有生成独立细毛几何");
  p={};p.hair=false;require(!refine(arm,{},camera(.009f),{p,2}).hairs,"关闭细毛无效");
  const auto tip=b.positions.at(b.faces.back().vertices[0]);
  auto eye=camera(.00051f);eye.transform=ir::Transform::translate({tip.x,tip.y,tip.z-.00051f});
  const auto close=refine(arm,{},eye,{defaults,2});
  require(close.cuticle_steps>0,"高倍下毛鳞片没有出现");
  auto smooth=defaults;smooth.scale_warp=0;smooth.scale_jitter=0;
  const auto even=refine(arm,{},eye,{smooth,2});
  smooth.scale_jitter=1;
  const auto varied=refine(arm,{},eye,{smooth,2});
  require(varied.hairs==close.hairs&&even.hairs==close.hairs&&even.positions!=varied.positions&&
          varied.positions!=close.positions,"层距和翘边未独立影响毛鳞片");
  require(close.positions==refine(arm,{},eye,{defaults,2}).positions,"相同镜头下毛鳞片随机跳动");
  p.hair=true;p.scale_lip=0;
  require(!refine(arm,{},eye,{p,2}).cuticle_steps,"鳞片翘起为零时仍生成鳞片");
  p=defaults;p.pore_depth=3;
  const auto pits=refine(arm,{},camera(.009f),{p,2});
  require(pits.hairs==b.hairs&&pits.positions!=b.positions,"毛孔深度未生效或改变了生毛数量");
  p=defaults;p.hair_density=100./85;
  const auto full=refine(arm,{},camera(.009f),{p,2});
  p.hair_density=15./85;
  const auto sparse=refine(arm,{},camera(.009f),{p,2});
  p.hair_density=0;
  const auto bare=refine(arm,{},camera(.009f),{p,2});
  require(full.hairs>=b.hairs&&sparse.hairs<b.hairs&&!bare.hairs,"毛囊生毛比例不生效");
  require(std::equal(bare.positions.begin(),bare.positions.end(),full.positions.begin()),"调整生毛比例移动了皮纹或毛孔");
  std::stop_source stop;stop.request_stop();
  require(refine(arm,{},camera(.009f),{},stop.get_token()).faces.empty(),"已取消的取景生成了网格");
  require(!refine(plane(Zone::toenail),{},camera(.006f),{}).hairs,"甲板长毛");
}
void hand_distance(){
  auto hand=plane(Zone::palm);
  for(auto &v:hand.positions){v.x*=5;v.y*=10;}
  hand.rest=hand.positions;
  for(auto &v:hand.rest)v={.545f+v.x,-.024f-v.y,1.05f};
  auto c=camera(.29f);c.width=841;c.height=888;
  const auto mid=refine(hand,{},c,{});
  require(mid.faces.size()>2000&&mid.positions.size()<=hand.positions.size()+105000&&!mid.hairs,
          "整手取景缺少细节或超出中距离预算");
  auto offscreen=hand;
  const auto tile=plane(Zone::limb);
  for(auto v:tile.positions)offscreen.positions.push_back(v+P{.025f,0,-.28f});
  offscreen.rest.insert(offscreen.rest.end(),tile.rest.begin(),tile.rest.end());
  for(auto face:tile.faces){
    for(auto &v:face.vertices)v+=uint32_t(hand.positions.size());
    offscreen.faces.push_back(face);
  }
  const auto framed=refine(offscreen,{},c,{});
  require(mid.reuse_mm>=1&&framed.reuse_mm==mid.reuse_mm,"画面外的近处皮肤触发了高倍档");
  double slope=0;
  for(auto n:mid.normals){
    require(n.z<-.93f,"手背中景出现尖刺");
    slope+=n.x*n.x+n.y*n.y;
  }
  require(std::sqrt(slope/mid.normals.size())>.012,"手背中景的法线过平");
  auto flat=defaults;flat.coarse=flat.fine=0;
  const auto base=refine(hand,{},c,{flat});
  require(base.positions.size()==mid.positions.size()&&std::all_of(base.positions.begin(),base.positions.end(),
          [](P p){return p.z==0;}),"中景未沿用角色的纹路设置");
  for(auto &f:hand.faces)f.zone=Zone::limb;
  auto hair=defaults;hair.hair_density=hair.pore_density=5;
  const auto arm=refine(hand,{},c,{hair});
  require(!arm.hairs&&!arm.cuticle_steps&&arm.positions!=base.positions,"中景四肢缺少皮纹或生成了细毛");
  auto low=defaults;low.lod=0;
  require(refine(hand,{},c,{low}).positions.size()<arm.positions.size(),"中景 LOD 没有生效");
  ir::Transform placement;placement.value[0]=placement.value[5]=placement.value[10]=65536;
  auto zoom=c;zoom.transform.value[11]*=65536;
  require(refine(hand,placement,zoom,{}).positions==arm.positions,"等比例放大改变了中景细节");
  auto far=c;far.transform.value[11]*=3;
  require(refine(hand,{},far,{}).faces.empty(),"远景残留中景几何");
  far.fov=2*std::atan(std::tan(c.fov*.5f)/3);
  require(refine(hand,{},far,{}).faces.size()==arm.faces.size(),"长焦相同构图未保留中景细节");
}
void closeup(){
  // 特写时用 20 纳米的采样步长跨越随机晶格的内部边界，防止次近种子切换形成高度断层。
  float jump=0;
  for(int i=0;i<30000;++i){
    const P p{random01(5*i)*1.8f,random01(5*i+1)*1.8f,0};
    const auto h=[&](P q){return height_mm(Zone::limb,{q,{0,0,-1},.0013f,0,{}});};
    jump=std::max(jump,std::abs(h(p)-h(p+P{.00002f,0,0})));
  }
  require(jump<.0006f,"近景皮纹存在不连续高度跳变");
  // UV 两侧使用不同材质。几何仍须焊接，并独立保留原皮面的置换方向。
  auto s=plane(Zone::limb);
  for(auto &uv:s.faces[1].uv)uv={1,1};
  auto p=defaults;p.hair=false;p.strength=2;
  auto c=camera(.00025f);c.transform.value[3]=.00003f;
  const auto detail=refine(s,{},c,{p,2,true});
  require(detail.base_normals.size()==detail.positions.size()&&!detail.faces.empty(),"近景丢失基面法线");
  std::map<std::pair<uint32_t,uint32_t>,int> seam;
  for(const auto &f:detail.faces){
    const auto [a,b,k]=f.vertices;
    require(cross(detail.positions[b]-detail.positions[a],detail.positions[k]-detail.positions[a]).z<0,
            "特写三角形发生翻转或退化");
    for(int j=0;j<3;++j){
      const auto u=f.vertices[j],v=f.vertices[(j+1)%3];
      require(f.uv[j].x==float(f.slot)&&detail.base_normals[u]==P{0,0,-1},"独立 UV 或置换方向丢失");
      const auto x=detail.positions[u],y=detail.positions[v];
      if(x.x==x.y&&y.x==y.y)++seam[std::minmax(u,v)];
    }
  }
  require(seam.size()>20&&std::all_of(seam.begin(),seam.end(),[](auto &item){return item.second==2;}),
          "特写 UV 缝两侧的二分边不匹配");
}
void weld(){
  const auto scene=bench::graft_fixture();runtime::GraftSurface g(scene,{0,1},false);
  auto follower=scene.meshes[1].positions;const auto xf=ir::inverse(scene.instances[0].transform)*scene.instances[1].transform;
  for(auto &v:follower)v=xf.point(v);
  const auto reference=g.interpolate({scene.meshes[0].positions,follower});
  require(reference==g.positions(),"静止参考未采用共同细分模板");
  for(auto p:scene.meshes[1].graft_vertex_pairs)follower[p[0]].x+=1;
  require(reference==g.interpolate({scene.meshes[0].positions,follower}),"接缝错误使用附件坐标");
  require(g.interpolate({scene.meshes[0].positions}).empty(),"缺失附件未安全回退");
}
// 开放边界原本就可能存在。比较欧拉特征数，合法二分不会改变它，
// 只细分共边一侧留下的 T 接缝会多出一条边。仅计入被面引用的顶点。
int64_t topology(const std::vector<Face> &faces){
  std::unordered_set<uint64_t> edges;
  std::unordered_set<uint32_t> points;
  for(const auto &f:faces)for(int i=0;i<3;++i){
    const uint32_t a=f.vertices[i],b=f.vertices[(i+1)%3];
    points.insert(a);
    edges.insert((uint64_t(std::min(a,b))<<32)|std::max(a,b));
  }
  return int64_t(points.size()+faces.size())-int64_t(edges.size());
}
// 可选真实 DUFEX 验证只读取数据，不保存场景或渲染角色。
void inspect(const char *file,const char *project){
  nlohmann::json config;std::ifstream(project)>>config;
  std::vector<std::filesystem::path> paths;for(auto &r:config.at("content_roots"))paths.push_back(std::filesystem::u8path(r.get<std::string>()));
  auto loaded=editor::load_scene_extension(std::filesystem::u8path(file),paths,1);
  const auto &doc=*loaded.document;auto scene=doc.loaded.scene;const auto &snapshot=loaded.snapshot;
  runtime::DeformationRuntime poses(scene,doc.catalog.targets,doc.skeletons.skins,doc.formulas.graphs);
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(5);
  for(;;){
    const auto p=poses.prepare(snapshot.values,snapshot.poses);require(p.error.empty(),p.error.c_str());
    if(!p.pending)break;require(std::chrono::steady_clock::now()<deadline,"等待形变数据超时");
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  poses.evaluate(snapshot.values,snapshot.poses);
  std::map<int,size_t> zones;size_t bodies=0,groups=0;
  for(auto &m:scene.meshes){
    if(figure(m))++bodies;else if(!m.graft_target_vertices)continue;
    for(const auto &t:m.triangles)zones[int(region(m,t.material_slot,t.polygon_group))]++;
  }
  for(auto members:runtime::graft_groups(scene)){
    if(!figure(scene.meshes[scene.instances[members[0]].mesh]))continue;
    runtime::GraftSurface g(scene,members,false);Surface s;std::vector<std::span<const P>> rest;
    for(size_t p=0;p<members.size();++p){
      auto mesh=scene.instances[members[p]].mesh;rest.emplace_back(doc.loaded.scene.meshes[mesh].positions);
      s.append(scene.meshes[mesh],g.triangles(p),g.vertices(p));
    }
    s.rest=g.interpolate(rest);s.positions=g.positions();require(s.rest.size()==s.positions.size(),"真实插件共同细分失败");
    auto f=std::find_if(s.faces.begin(),s.faces.end(),[](const auto &t){return t.zone==Zone::finger;});require(f!=s.faces.end(),"未识别实际指节");
    const auto p=s.positions.at(f->vertices[0]);
    auto config=defaults;config.hair=false;
    const auto original=topology(s.faces);
    for(float distance:{.003f,.0004f,.29f}){
      auto c=camera(distance);
      c.transform=ir::Transform::translate({p.x,p.y,p.z-distance});
      if(distance>.2f){c.width=841;c.height=888;}
      const auto start=std::chrono::steady_clock::now();
      const auto detail=refine(s,{},c,{config});
      const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start);
      require(detail.faces.size()>s.faces.size(),"真实网格细化失败");
      require(topology(detail.faces)==original,"局部细分改变了宿主和插件的连接关系");
      std::cout<<"graft parts "<<members.size()<<" base "<<s.faces.size()<<" detailed "<<detail.faces.size()
               <<" distance "<<distance<<" topology "<<original<<" build_ms "<<elapsed.count()
               <<" reuse_mm "<<detail.reuse_mm<<std::endl;
    }
    const auto graft=std::find_if(s.faces.begin(),s.faces.end(),[](auto &face){return face.zone==Zone::areola;});
    if(graft!=s.faces.end()){
      auto c=camera(.003f);
      const auto [i,j,k]=graft->vertices;
      const auto a=s.positions[i],b=s.positions[j],d=s.positions[k];
      const auto front=unit(cross(b-a,d-a)),right=unit(b-a),up=cross(right,front);
      const auto eye=(a+b+d)*(1.f/3)+front*.00035f;
      c.transform.value={right.x,up.x,-front.x,eye.x,right.y,up.y,-front.y,eye.y,right.z,up.z,-front.z,eye.z};
      const auto patch=refine(s,{},c,{config,0,true,true});
      require(patch.faces.size()>s.faces.size()&&topology(patch.faces)==original,"极近插件微观几何出现裂缝");
      require(patch.origin!=P{}&&patch.normals.size()==patch.positions.size(),"插件缺少局部原点或平滑法线");
      size_t sampled=0,flipped=0;
      const auto centre=eye-patch.origin-front*.00035f;
      for(const auto &face:patch.faces){
        const auto [u,v,w]=face.vertices;const auto x=patch.positions[u];
        if(length(x-centre)>.0002f)continue;
        const auto n=cross(patch.positions[v]-x,patch.positions[w]-x);
        if(!(dot(n,patch.base_normals[u])>0))++flipped;
        ++sampled;
      }
      std::cout<<"graft closeup "<<patch.faces.size()<<" distance 0.00035 topology "<<original
               <<" central triangles "<<sampled<<" inverted or degenerate "<<flipped<<std::endl;
      require(sampled>1000&&flipped==0,"极近插件表面出现退化或翻转");
    }
    ++groups;
  }
  std::cout<<"figures "<<bodies<<" assemblies "<<groups<<" zones "<<nlohmann::json(zones).dump()<<std::endl;
  require(bodies>0&&groups>0,"场景中缺少可识别的带插件角色");
}
}
int main(int argc,char **argv)try{
  profile();tessellation();hand_distance();closeup();weld();
  if(argc==3)inspect(argv[1],argv[2]);
  std::cout<<"micro skin passed\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
