#include "skin/relief.h"
#include "skin/breast.h"
#include "skin/graft_detail.h"
#include "skin/vertex_pages.h"
#include "runtime/graft_surface.h"
#include "runtime/view_cache.h"
#include "runtime/picking.h"
#include "bench/graft_fixture.h"
#include "bench/fixtures.h"
#include "editor/scene_extension.h"
#include <complex>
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
void hand_folds(){
  Profile p;p.ridges=p.secondary=p.coarse=p.fine=p.grain=p.pore_depth=0;
  p.folds=3;
  PadChart chart{{600,-40,1000},{.8f,.6f,0},{.6f,-.8f,0},{0,0,-1}};
  chart.joints={{{-67,0,10},{-39,0,9},{-17,0,8}}};
  auto sample=[&](float u,float v,const Profile &profile){
    return Sample{chart.origin+chart.along*u+chart.across*v,chart.volar,.48f,0,{},profile,&chart};
  };
  auto exaggerated=p;exaggerated.folds=24;
  float deepest=0;
  for(int i=-60;i<=60;++i){
    const auto base=sample(-39+.05f*i,0,p),high=sample(-39+.05f*i,0,exaggerated);
    const float h=height_mm(Zone::finger,high);
    deepest=std::max(deepest,-h);
    require(h==8*height_mm(Zone::finger,base)&&h==mid_height_mm(Zone::finger,high),"大褶深度未按倍率同步到近景和中景");
  }
  require(deepest>1,"大褶深度仍受旧下限截断");
  // 中景横截面上分别数指节两侧的谷。随机数应按手、手指和关节分配，不能随采样点重抽。
  auto valleys=[&](float v){
    int count=0;bool inside=false;
    for(int k=-160;k<=160;++k){
      const auto s=sample(-40+.05f*k,v,p);
      const float h=mid_height_mm(Zone::finger,s);
      require(h==height_mm(Zone::finger,s)&&std::isfinite(h),"指节褶在远近档之间移动或出现无效高度");
      if(h<-.083f&&!inside){++count;inside=true;}
      if(h>-.042f)inside=false;
    }
    return count;
  };
  bool left=false,right=false,multiple=false;
  std::unordered_set<int> counts;
  for(int seed:{0,1,41,42,28019}){
    p.fold_seed=seed;
    for(chart.digit=1;chart.digit<=5;++chart.digit){
      const auto a=valleys(-3.7f),b=valleys(3.7f);
      counts.insert(valleys(0));
      left|=a>b;right|=a<b;multiple|=a>=3||b>=3;
    }
  }
  require(left&&right&&multiple&&counts.size()>=2,"中景副褶数量固定或只能出现在指节一侧");
  auto other=p;other.fold_seed+=1;
  auto global=p;global.seed=37;
  for(auto zone:{Zone::palm,Zone::finger}){
    float changed=0,whole=0,hand=0;
    for(int k=0;k<320;++k){
      const float u=(zone==Zone::palm?-12.f:-48.f)+.1f*k;
      auto h=[&](const Profile &profile){return mid_height_mm(zone,sample(u,0,profile));};
      const float original=h(p);
      changed+=std::abs(original-h(other));whole+=std::abs(original-h(global));
      chart.origin.x*=-1;hand+=std::abs(original-h(p));chart.origin.x*=-1;
      require(original==h(p),"恢复同一手部种子后褶线不稳定");
    }
    require(changed>1&&whole>1&&hand>1,"手部种子、全局种子或左右手未独立生成布局");
  }
  for(auto zone:{Zone::toe,Zone::sole,Zone::limb,Zone::fingernail}){
    const Sample s{{225,-51,0},{0,0,-1},.01f,0,{},p};
    const Sample t{s.p,s.normal,s.d,0,{},other};
    require(height_mm(zone,s)==height_mm(zone,t)&&mid_height_mm(zone,s)==mid_height_mm(zone,t),
            "手部褶皱种子改变了手外皮纹或甲面");
  }
}
void finger_axis(){
  // 基型中斜放的试片，变形后水平摆放。甲面与皮面分离，关节位置仅由面组共边确定。
  ir::Mesh mesh;mesh.material_slots={"Arms","Fingernails"};
  mesh.polygon_groups={"lHand","lIndex1","lIndex2","lIndex3","lThumb1","rThumb2"};
  require(region(mesh,0,4)==Zone::palm&&region(mesh,0,5)==Zone::finger,"拇指掌骨被当成第三节手指");
  Surface s;
  for(float u:{-8.f,0.f,8.f,16.f,24.f,32.f,40.f,46.f,54.f,62.f})
    for(float v:{-8.f,0.f,8.f})s.positions.push_back({(u-30)*.001f,v*.001f,0});
  for(unsigned i=0;i<9;++i)for(unsigned j=0;j<2;++j){
    const auto k=i*3+j,group=i==0?0u:i<4?1u:i<7?2u:3u;
    mesh.triangles.push_back({{k,k+1,k+3},{},0,group});
    mesh.triangles.push_back({{k+3,k+1,k+4},{},0,group});
  }
  s.positions.insert(s.positions.end(),{{.025f,-.004f,.01f},{.031f,0,.01f},{.025f,.004f,.01f}});
  mesh.triangles.push_back({{30,31,32},{},1,3});
  for(auto v:s.positions)s.rest.push_back({.59f+.6f*v.x-.8f*v.y,-.04f+.8f*v.x+.6f*v.y,1+v.z});
  s.append(mesh,mesh.triangles);
  Settings settings;auto &p=settings.profile;p.folds=3;p.coarse=p.fine=p.grain=p.secondary=p.ridges=p.pore_depth=0;
  auto c=camera(.12f);c.width=c.height=900;
  const auto d=refine(s,{},c,settings);
  for(float centre:{5.8f,22.5f,43.1f})for(float across:{-3.f,0.f,3.f}){
    float deepest=0;
    for(const auto &v:d.positions)if(std::abs(v.x*1000+30-centre)<1.65f&&std::abs(v.y*1000-across)<.26f)
      deepest=std::max(deepest,v.z*1000);
    require(deepest>.11f,"指节褶没有沿各节面组横向分布");
  }
}
void foot_details(){
  // 五趾共用 Toe 面组的模型也应该在自己的基型足轴上横向成褶。单独的拇趾试片
  // 只有一块趾甲，足轴在静止空间斜放，在视口中已经沿 x 轴摆正。
  Surface s;
  const P origin{.231f,-.125f,.03f},along{.6f,-.8f,0},across{.8f,.6f,0};
  auto point=[&](float u,float v,float z=0){
    s.positions.push_back({(u+22)*.001f,v*.001f,z*.001f});
    s.rest.push_back(origin+along*(u*.001f)+across*(v*.001f)+P{0,0,z*.001f});
  };
  constexpr float rows[]={-222,-160,-110,-74,-54,-38,-32,-26,-18,-12,-6,0,6};
  for(float u:rows)for(float v:{-12.f,0.f,12.f})point(u,v);
  for(unsigned i=0;i+1<std::size(rows);++i)for(unsigned j=0;j<2;++j){
    const auto k=i*3+j;
    const auto zone=rows[i]<-74?Zone::sole:Zone::toe;
    s.faces.push_back({{k,k+1,k+3},{},0,zone,true});
    s.faces.push_back({{k+3,k+1,k+4},{},0,zone,true});
  }
  const auto k=uint32_t(s.positions.size());
  point(-3,-4,12);point(6,0,12);point(-3,4,12);
  s.faces.push_back({{k,k+1,k+2},{},0,Zone::toenail,true});
  Settings config;
  auto &p=config.profile;p.folds=3;p.coarse=p.fine=p.grain=p.secondary=p.ridges=p.pore_depth=0;
  auto c=camera(.12f);c.width=c.height=900;
  const auto a=refine(s,{},c,config);
  for(float centre:{-32.f,-17.6f})for(float side:{-3.f,0.f,3.f}){
    float deepest=0;
    for(const auto &v:a.positions)if(std::abs(v.x*1000-22-centre)<2&&std::abs(v.y*1000-side)<.3f&&v.z<.001f)
      deepest=std::max(deepest,v.z*1000);
    require(deepest>.10f,"拇趾根部、趾间关节未按足轴横向定位");
  }
  PadChart toe{origin*1000,along,across,{0,0,-1},{{{},{-32,0,13},{-18,0,12}}},1,1,{},true};
  auto sample=[&](float u,float v){return Sample{toe.origin+along*u+across*v,toe.volar,.16f,0,{},p,&toe};};
  float changed=0;
  for(int i=0;i<180;++i){
    const auto t=sample(-42+.21f*i,2);
    const float h=height_mm(Zone::toe,t);
    require(h==mid_height_mm(Zone::toe,t)&&std::isfinite(h),"拇趾屈褶在远近档位置不一致或出现无效高度");
    if(i<12)require(std::abs(h)<.001f,"拇趾下方出现第三道固定褶");
    ++p.foot_fold_seed;changed+=std::abs(h-height_mm(Zone::toe,t));--p.foot_fold_seed;
    require(h==height_mm(Zone::toe,t),"拇趾种子恢复后褶线不稳定");
  }
  require(changed>1,"足部褶皱种子无效");
  p.ridges=1;p.folds=0;p.ridge_breaks=0;
  auto ridge=[&](Zone z,float u,float v){
    RidgeBump b{.05f,1};ridge_bump(z,sample(u,v),b);return b.value;
  };
  require(ridge(Zone::toe,-4,0).y>ridge(Zone::toe,-32,0).y,"趾腹没有向根部减弱");
  const auto arch=ridge(Zone::sole,-64,-22),heel=ridge(Zone::sole,-123,0),fore=ridge(Zone::sole,19,-31);
  require(arch.y>0&&heel.y>arch.y&&fore.y>arch.y,"足弓、足跟、跖垫分区权重错误");
  for(auto z:{Zone::toe,Zone::sole,Zone::palm,Zone::finger}){
    const auto before=ridge(z,-9,3);
    ++p.foot_ridge_seed;const auto after=ridge(z,-9,3);--p.foot_ridge_seed;
    require((before!=after)==(z==Zone::toe||z==Zone::sole)&&before==ridge(z,-9,3),"足部纹脊种子影响手部或不可复现");
  }
}
void hand_ridges(){
  PadChart h{{600,0,1000},{0,1,0},{-1,0,0},{0,0,-1}};
  h.joints={{{-67,0,10},{-39,0,9},{-17,0,8}}};
  Profile p;p.folds=p.secondary=p.ridge_warp=p.ridge_breaks=0;
  auto sample=[&](float u,float v){
    return Sample{h.origin+h.along*u+h.across*v,h.volar,.32f,0,{},p,&h};
  };
  auto ridge=[&](float u,float v,Zone zone=Zone::palm){
    RidgeBump b{.07f,1};ridge_bump(zone,sample(u,v),b);return b.value;
  };
  for(int seed:{0,1,42,28019}){
    p.ridge_seed=seed;
    for(h.digit=1;h.digit<=5;++h.digit){
      const float tip=ridge(-4,1,Zone::finger).y,base=ridge(-64,1,Zone::finger).y;
      require(tip>1.5f*base&&base>0,"指腹纹脊未向指根平滑减弱");
    }
    const float centre=ridge(-20,0).y;
    require(centre>0&&ridge(-20,-37).y>centre&&ridge(-20,36).y>centre,"掌心或掌缘缺少分区权重");
    // 三叉上方的纹脊横过指垫，下方分成两个方向。检查相位的纵横变化，避免退化成平行线。
    for(auto root:h.roots){
      auto phase=[&](float x,float y){return ridge(root.x-9+x,root.y+y).x;};
      require(phase(6,0)-phase(4,0)>12&&phase(-5,0)-phase(-5,-4)>12&&phase(-5,0)-phase(-5,4)>12,
              "指根下方未形成三叉纹流");
    }
    float along=0,across=0;
    for(int i=-740;i<=740;++i){
      const float v=.05f*i;
      const auto t=ridge(-20,v);
      across+=std::abs(t.x-ridge(-20,v+.05f).x);
      along+=std::abs(t.x-ridge(-19.95f,v).x);
      require(std::abs(ridge(27,v).x-ridge(27,v+.05f).x)<2.5f,"相邻掌垫之间的纹脊相位跳变");
    }
    require(across>2*along,"近腕侧的掌纹未转为纵向");
  }
  p.folds=2;p.fold_warp=0;
  require(ridge(4,0).y==0,"中景纹脊覆盖了掌面主褶");
  for(auto zone:{Zone::palm,Zone::finger,Zone::toe,Zone::sole}){
    const float u=zone==Zone::finger?-7.f:-18.f;
    auto before=ridge(u,3,zone);
    const float large=mid_height_mm(zone,sample(u,3));
    ++p.ridge_seed;
    auto after=ridge(u,3,zone);
    const bool hand=zone==Zone::palm||zone==Zone::finger;
    require((before.x!=after.x)==hand&&(before.y!=after.y)==hand&&large==mid_height_mm(zone,sample(u,3)),
            "手部纹脊种子没有独立改变手部细纹");
    --p.ridge_seed;
    require(ridge(u,3,zone)==before,"恢复纹脊种子后布局改变");
  }
}
void sweat_pores(){
  // 只保留汗孔。用纹心附近负高度连通域的两个主轴测量孔形，包含斜向的长缝。
  Profile p;p.folds=p.secondary=p.ridges=p.coarse=p.fine=p.grain=0;
  PadChart pad{{600,-40,1000},{1,0,0},{0,1,0},{0,0,-1}};
  pad.digit=1;pad.joints={{{-67,0,10},{-39,0,9},{-17,0,8}}};
  for(auto zone:{Zone::finger,Zone::toe}){
    pad.plantar=zone==Zone::toe;
    pad.origin=pad.plantar?P{45,-117,11}:P{600,-40,1000};
    const float centre=pad.plantar?-8.f:-2.f;
    constexpr int n=300;
    std::vector<bool> inside(n*n);
    auto height=[&](int id,const Profile &profile){
      const P pt=pad.origin+P{centre+.01f*(id%n-n/2),.01f*(id/n-n/2),0};
      return height_mm(zone,{pt,pad.volar,.005f,0,{},profile,&pad});
    };
    int bottom=0,rim=0;float deepest=0,highest=0;
    for(int id=0;id<n*n;++id){
      const float h=height(id,p);
      if(h<deepest){bottom=id;deepest=h;}
      if(h>highest){rim=id;highest=h;}
      inside[id]=h<-.003f;
    }
    auto deep=p;deep.pore_depth=32;
    require(deepest<-.02f&&height(bottom,deep)==32*deepest,"汗孔深度被截断或改变了孔位");
    require(highest>0&&height(rim,deep)==highest,"加深汗孔时抬高了孔缘");
    deep.pore_rim=8;
    require(height(rim,deep)==8*highest&&height(bottom,deep)==32*deepest,"孔缘高度被截断或改变了孔底");
    int holes=0;
    for(int id=0;id<n*n;++id)if(inside[id]){
      std::vector<int> points{id};inside[id]=false;
      double x=0,y=0,xx=0,yy=0,xy=0;bool edge=false;
      for(size_t i=0;i<points.size();++i){
        const int a=points[i]%n,b=points[i]/n;
        x+=a;y+=b;xx+=a*a;yy+=b*b;xy+=a*b;
        if(!a||!b||a==n-1||b==n-1){edge=true;continue;}
        for(int step:{-1,1,-n,n})if(inside[points[i]+step]){
          inside[points[i]+step]=false;points.push_back(points[i]+step);
        }
      }
      const double count=double(points.size());
      if(edge||count<12)continue;
      xx-=x*x/count;yy-=y*y/count;xy-=x*y/count;
      const auto diff=std::hypot(xx-yy,2*xy);
      require(xx+yy+diff<1.7*1.7*(xx+yy-diff),"纹心附近的汗孔被拉成长缝");
      ++holes;
    }
    require(holes>=12,"回环纹心缺少脊顶汗孔");
  }
}
void mid_ridges(){
  for(auto zone:{Zone::finger,Zone::palm,Zone::toe,Zone::sole}){
    auto s=plane(zone);
    for(auto &v:s.rest)v=v+(zone==Zone::toe||zone==Zone::sole?P{.225f,0,0}:P{.5422f,-.0237f,1.05f});
    auto c=camera(0);c.width=c.height=900;
    auto frame=[&](float fraction){c.transform.value[11]=-.016f/(2*std::tan(.5f*c.fov)*fraction);};
    Settings settings;settings.retain_samples=true;
    for(float share:{.10f,.20f}){
      frame(share);
      const auto mid=refine(s,{},c,settings);
      require(mid.samples&&mid.ridge.size()==mid.positions.size(),"中景缺失手掌或指趾相位");
      double sum=0;
      for(auto r:mid.ridge){
        require(std::isfinite(r.x)&&r.y>=0&&r.y<.0001f,"中景指纹振幅异常");
        sum+=r.y;
      }
      require(sum>mid.positions.size()*2.e-6,"中景指纹被过度滤除");
      auto disabled=settings;disabled.profile.ridge_mid=0;
      const auto off=refine(s,{},c,disabled);
      require(off.ridge.empty()&&off.positions==mid.positions&&off.normals==mid.normals&&
              off.faces.size()==mid.faces.size(),"开关中景指纹不应改变几何");
      require(mid.bytes()>=off.bytes()+mid.ridge.size()*sizeof(ir::Vec2),"缓存遗漏中景指纹占用");
      auto reuse=settings;reuse.previous=mid.samples;
      const auto next=refine(s,{},c,reuse);
      require(next.reused&&next.ridge==mid.ridge,"复用高度时丢失中景指纹");
      const Detail *past[]={&mid};
      const auto display=compose(s.faces,{},c,next,past);
      require(display.ridge==mid.ridge,"合并历史页后中景指纹发生变化");
    }
    frame(.1f);c.width=c.height=320;
    require(refine(s,{},c,settings).ridge.empty(),"像素不足时没有滤除纹脊");
    frame(.95f);c.width=c.height=900;
    require(refine(s,{},c,settings).ridge.empty(),"近景几何与中景凹凸重复");
  }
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
  for(const auto &field:fields)if(field.legacy&&(std::string_view(field.key).starts_with("chest_")||std::string_view(field.key).starts_with("genital_"))){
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
  for(float scale:{1.f/1024,.125f,.5f,1000.f,10000.f,100000.f}){
    ir::Transform xf;xf.value[0]=xf.value[5]=xf.value[10]=scale;
    const auto b=refine(s,xf,camera(.005f*scale),{});
    require(a.positions==b.positions,"等比例缩放后的细节改变");
  }
  ir::Transform stretch;stretch.value[10]=1000;
  const auto front=camera(2);
  require(projected_scale(stretch,front)==1&&!near_surface(s.positions,stretch,front),
          "仅沿视线拉伸使相同构图的平面过早开启细分");
  stretch.value[0]=-8;
  require(projected_scale(stretch,front)==8&&near_surface(s.positions,stretch,front),
          "没有按镜像角色在画面上的伸缩率开启细分");
  auto side=front;side.transform.value={0,0,1,-2, 0,1,0,0, -1,0,0,0};
  require(projected_scale(stretch,side)==1000,"变更机位没有更新细分所用的投影尺度");
  ir::Transform parent;parent.value[0]=parent.value[5]=.5f;parent.value[1]=-.5f;parent.value[4]=.5f;
  require(std::abs(projected_scale(parent*stretch,front)-std::sqrt(32.))<1.e-6,
          "旋转父级下没有按画面内的最大拉伸折算细分");
  Profile p;p.strength=16;const auto deep=refine(s,{},camera(.005f),{p,2});
  float height=0;
  for(size_t i=0;i<a.positions.size();++i){
    height=std::max(height,std::abs(a.positions[i].z));
    require(deep.positions[i].z==16*a.positions[i].z,"增强模式改变了纹理尺度或幅值错误");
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
  for(auto field:{&Profile::scale_warp,&Profile::scale_jitter,&Profile::scale_lip}){
    auto strong=defaults;strong.*field=6;
    const auto six=refine(arm,{},eye,{strong,2});
    strong.*field=8;
    const auto eight=refine(arm,{},eye,{strong,2});
    require(six.cuticle_steps&&eight.cuticle_steps&&six.positions!=eight.positions,"毛鳞片仍按旧倍率限幅");
  }
  p.hair=true;p.scale_lip=0;
  require(!refine(arm,{},eye,{p,2}).cuticle_steps,"鳞片翘起为零时仍生成鳞片");
  p=defaults;p.pore_depth=3;
  const auto pits=refine(arm,{},camera(.009f),{p,2});
  require(pits.hairs==b.hairs&&pits.positions!=b.positions,"毛孔深度未生效或改变了生毛数量");
  {
    Profile q;q.hair=false;q.coarse=q.fine=q.grain=q.pore_rim=0;q.pore_width=2;q.pore_warp=8;
    const auto one=refine(arm,{},camera(.009f),{q});
    q.pore_depth=32;
    const auto enlarged=refine(arm,{},camera(.009f),{q});
    require(one.positions.size()==enlarged.positions.size(),"毛孔深度改变了网格布局");
    float depth=0;
    for(size_t i=0;i<one.positions.size();++i){
      require(enlarged.positions[i].z==32*one.positions[i].z,"毛囊深度在生成几何时被截断");
      depth=std::max(depth,enlarged.positions[i].z);
    }
    q.pore_warp=6;
    require(depth>.00048f&&refine(arm,{},camera(.009f),{q}).positions!=enlarged.positions,"毛囊深度或孔口扭曲仍有限幅");
  }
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
void detail_distance(){
  auto palm=plane(Zone::palm);
  for(auto &p:palm.rest)p=p+P{.5422f,-.0237f,1.05f};
  auto view=[](float width){
    auto c=camera(0);c.width=c.height=800;c.transform.value[11]=-width/(2*std::tan(.5f*c.fov));return c;
  };
  auto far=defaults;far.detail_range=4;
  const auto close=view(.042f);
  const auto a=refine(palm,{},close,{}),b=refine(palm,{},close,{far});
  require(defaults.detail_range==1&&!a.faces.empty()&&a.positions==b.positions&&a.normals==b.normals,"延长细节距离改变了近景");
  const auto mid=view(.21f);
  const auto old=refine(palm,{},mid,{}),fine=refine(palm,{},mid,{far});
  require(!old.faces.empty()&&fine.faces.size()>old.faces.size()&&fine.positions.size()<1100005,
          "延长细节距离没有增加实际网格细分或超过预算");
  auto distant=view(.60f);distant.width=distant.height=320;
  require(!near_surface(palm.positions,{},distant)&&refine(palm,{},distant,{}).faces.empty(),"默认远景未正常淡出");
  const auto detail=refine(palm,{},distant,{far});
  require(near_surface(palm.positions,{},distant,far)&&!detail.faces.empty()&&detail.ridge.empty(),
          "远景未启用网格或错误地放大了亚像素纹脊");
  Settings local;
  local.lod.multiplier=2;local.profile.detail_range=2;
  require(refine(palm,{},distant,local).positions==detail.positions,"应用与角色的距离倍率没有相乘");
  local={};
  auto &q=local.lod.levels[2];
  q.fade_start=650;q.fade_end=800;
  require(near_surface(palm.positions,{},distant,local.profile,local.lod)&&!refine(palm,{},distant,local).faces.empty(),
          "本档淡出距离没有传入预筛选和细分");
  local.profile.lod=1;
  require(refine(palm,{},distant,local).faces.empty(),"精细档的淡出距离污染了标准档");
  local.profile.lod=2;
  const auto original=refine(palm,{},mid,local);
  q.blend_start=240;q.blend_end=300;
  const auto near=refine(palm,{},mid,local);
  require(near.faces.size()>original.faces.size(),"修改近景过渡范围没有增加分段");
  q.grid=72;
  require(refine(palm,{},mid,local).faces.size()<near.faces.size(),"近景分段目标未生效");
  q=default_lod.levels[2];q.samples=.05;
  require(refine(palm,{},close,local).faces.size()<a.faces.size(),"近景像素采样数未生效");
  q=default_lod.levels[2];q.min_step_um=1000;
  require(refine(palm,{},close,local).faces.size()<a.faces.size(),"近景最小步长单位或传递错误");
  q=default_lod.levels[2];q.mid_grid=30;
  require(refine(palm,{},mid,local).faces.size()<old.faces.size(),"中景分段目标未生效");
  q=default_lod.levels[2];q.budget=256;q.mid_budget=64;
  const auto limited=refine(palm,{},close,local),limited_mid=refine(palm,{},mid,local);
  require(limited.budget_limited&&limited_mid.budget_limited&&limited.positions.size()<=260&&
          limited_mid.positions.size()<=68,"应用的近景或中景中点上限未生效");
  local.retain_samples=true;
  const auto previous=refine(palm,{},mid,local);
  local.previous=previous.samples;
  q.fade_start=170;
  const auto next=refine(palm,{},mid,local);
  const Detail *history[]={&previous};
  require(next.samples&&previous.samples&&!next.reused&&compose(palm.faces,{},mid,next,history).faces.empty(),
          "切换 LOD 参数后复用了旧采样页或合并了旧几何");
  Settings extended;extended.retain_samples=true;
  for(auto [width,multiplier]:{std::pair{3.f,16.},std::pair{8.f,32.}}){
    extended.profile.detail_range=width==3.f?5:16;
    require(!near_surface(palm.positions,{},view(width),extended.profile),"倍率太低时未按原距离淡出");
    extended.profile.detail_range=multiplier;
    const auto high=refine(palm,{},view(width),extended);
    require(near_surface(palm.positions,{},view(width),extended.profile)&&high.samples&&
            high.samples->profile.detail_range==multiplier&&high.samples->triangles.size()>palm.faces.size()&&high.ridge.empty(),
            "16 倍或更高的手动输入在预筛选或网格阶段被截断");
  }
  distant.transform.value[3]=2;
  require(!near_surface(palm.positions,{},distant,far)&&refine(palm,{},distant,{far}).faces.empty(),
          "细节距离倍率改变了视锥范围");
}
void preview_hairs(){
  const auto arm=plane(Zone::limb);
  auto c=camera(.003f);c.width=c.height=768;
  Settings settings;settings.hair_slot=2;settings.lod.first_budget=12000;
  settings.retain_samples=true;settings.local_origin=true;
  const auto original=refine(arm,{},c,settings);
  require(original.hairs&&original.cuticle_steps&&original.samples,"四肢特写缺少毛干、毛鳞片或缓存");
  auto hair_faces=[](const Detail &d){
    return std::count_if(d.faces.begin(),d.faces.end(),[](const Face &f){return f.slot==2;});
  };
  int phases=0;size_t previous=0;
  settings.preview=[&](Detail &&d,int pass){
    require(pass==++phases&&d.hairs==original.hairs&&d.cuticle_steps&&!d.samples,"近处预览缺少可见毛鳞片或毛干");
    if(pass==2)require(d.cuticle_steps==original.cuticle_steps,"近景第二轮没有覆盖可见的完整鳞片层次");
    const size_t count=hair_faces(d);
    require(count>previous&&count<size_t(hair_faces(original))&&d.positions.size()==d.normals.size(),"预览毛干几何没有按轮次细化");
    previous=count;
  };
  const auto final=refine(arm,{},c,settings);
  require(phases==2&&final.hairs==original.hairs&&final.cuticle_steps==original.cuticle_steps&&
          final.positions==original.positions&&final.normals==original.normals&&
          final.samples&&final.samples->strands.size()==original.hairs,"预览影响了最终细毛或重复写入缓存");
  // 两个基面都跨过相机平面，仍须能找到斜视下位于画幅中的皮肤。
  {
    auto oblique=arm;
    for(auto &p:oblique.positions){p.z=p.x*.9f;p.x*=.43589f;}
    std::stop_source stop;
    settings.preview=[&](Detail &&d,int pass){
      require(pass==1&&d.hairs&&d.cuticle_steps,"贴近皮肤侧视时缺少细毛或鳞片");
      stop.request_stop();
    };
    refine(oblique,{},c,settings,stop.get_token());
    require(stop.stop_requested(),"三角形跨相机平面时跳过了全部预览");
  }
  {
    std::stop_source stop;settings.profile.scale_lip=0;
    settings.preview=[&](Detail &&d,int pass){
      require(pass==1&&d.hairs==original.hairs&&!d.cuticle_steps,"关闭鳞片仍有搭接面或误删了毛干");
      stop.request_stop();
    };
    refine(arm,{},c,settings,stop.get_token());
    require(stop.stop_requested(),"关闭鳞片后没有生成预览");
  }
  for(size_t i=0;i<original.hairs;++i)
    require(final.samples->strands[i].seed==original.samples->strands[i].seed,"预览改变了毛根随机种子");
  for(int mode=0;mode<2;++mode){
    std::stop_source stop;
    settings.profile.hair=mode!=0;settings.profile.hair_density=mode?0:1;
    settings.preview=[&](Detail &&d,int pass){
      require(pass==1&&!d.hairs&&!hair_faces(d),"关闭细毛或生毛比例为零时预览仍生成毛干");
      stop.request_stop();
    };
    const auto cancelled=refine(arm,{},c,settings,stop.get_token());
    require(stop.stop_requested()&&cancelled.faces.empty(),"毛发预览取消后仍然生成了完整网格");
  }
}
void focus_preview(){
  auto hand=plane(Zone::palm);
  for(auto &p:hand.rest)p=p+P{.5422f,-.0237f,1.05f};
  auto c=camera(.024f);c.width=c.height=640;
  Settings settings;settings.lod.first_budget=12000;settings.lod.tiles=8;
  const auto original=refine(hand,{},c,settings);
  size_t last=0;
  int phases=0;
  settings.preview=[&](Detail &&d,int pass){
    require(pass==++phases&&!d.samples&&d.positions.size()>last,"临时网格顺序错误或进入了精细视图缓存");
    require(d.positions.size()<=hand.positions.size()+(pass==1?12000:48000),"预览顶点超出本轮上限");
    if(pass==1){
      const auto core=std::count_if(d.positions.begin(),d.positions.end(),[](auto p){
        return std::abs(p.x)<.004f&&std::abs(p.y)<.004f;
      });
      require(core>d.positions.size()/2,"同一深度的首轮网格没有优先集中在画面中间");
      const auto outer=std::count_if(d.positions.begin(),d.positions.end(),[](auto p){
        return p.y<-.006f&&std::abs(p.x)<.007f;
      });
      require(outer>32&&!d.ridge.empty(),"预览边缘缺少基础细分或纹脊采样");
    }
    last=d.positions.size();
  };
  const auto final=refine(hand,{},c,settings);
  require(phases==2&&final.positions==original.positions&&final.normals==original.normals&&
          final.faces.size()==original.faces.size(),"临时预览改变了最终精细几何");
  std::stop_source cancel;
  settings.preview=[&](Detail &&,int pass){require(pass==1,"取消后继续发布了网格");cancel.request_stop();};
  require(refine(hand,{},c,settings,cancel.get_token()).faces.empty()&&cancel.stop_requested(),"取消预览仍然发布了最终结果");
  // 左侧较近的窄片与居中的远处平面同时入镜。首轮应把大部分细分给窄片。
  auto layers=hand;
  for(const auto &p:hand.positions)layers.positions.push_back(p*.16f+P{-.0029f,0,-.014f});
  layers.rest.insert(layers.rest.end(),hand.rest.begin(),hand.rest.end());
  for(auto face:hand.faces){
    for(auto &v:face.vertices)v+=4;
    layers.faces.push_back(face);
  }
  cancel=std::stop_source{};
  settings.preview=[&](Detail &&d,int pass){
    const auto closer=std::count_if(d.positions.begin(),d.positions.end(),[](auto p){return p.z<-.01f;});
    require(pass==1&&closer>d.positions.size()/2,"首轮没有优先细分侧面的近处皮肤");
    cancel.request_stop();
  };
  refine(layers,{},c,settings,cancel.get_token());
  require(cancel.stop_requested(),"前后两层皮肤未生成预览");
  settings.lod.priority=false;phases=0;
  settings.preview=[&](Detail &&,int){++phases;};
  require(refine(hand,{},c,settings).positions==original.positions&&!phases,"关闭预览没有保留原渲染方式");
}
void progress_mesh(){
  PreparedSurface prepared{plane(Zone::body)};
  auto &s=prepared.surface;
  for(auto &f:s.faces)for(auto &uv:f.uv)uv.x=float(f.slot);
  auto c=camera(.024f);c.width=c.height=512;
  Settings settings;settings.profile.pore_density=0;settings.need_base_normals=true;
  settings.lod.first_budget=12000;settings.lod.passes=1;
  auto &q=settings.lod.levels[2];q.budget=2300000;q.grid=1152;q.samples=4;
  settings.prepared=&prepared;
  settings.lod.progress=false;
  int count=0;
  settings.preview=[&](Detail &&,int pass){require(pass==++count,"预览顺序错误");};
  auto original=refine(s,{},c,settings);
  require(prepared.basis&&original.positions.size()>2000000&&count==1&&!original.progress_points,
          "关闭部分显示时仍发布了中间网格，或者没有保存基面");
  original.faces.clear();original.faces.shrink_to_fit();
  auto basis=prepared.basis;
  count=0;size_t picked=0;
  settings.lod.progress=true;settings.retain_samples=true;
  settings.preview=[&](Detail &&d,int pass){
    require(pass==++count&&!d.samples,"临时网格重复提交或写入缓存");
    if(pass==1)return;
    require(pass==2&&d.positions.size()>12004&&d.positions.size()<original.positions.size()&&
            d.normals.size()==d.positions.size()&&d.base_normals.size()==d.positions.size(),
            "中间网格没有细化或丢失法线");
    picked=d.positions.size()-s.positions.size();
    std::map<std::pair<uint32_t,uint32_t>,int> seam;
    for(const auto &f:d.faces)for(int k=0;k<3;++k){
      const auto i=f.vertices[k],j=f.vertices[(k+1)%3];
      require(i<d.positions.size()&&j<d.positions.size()&&f.uv[k].x==float(f.slot),"中间网格 UV 接缝或编号错误");
      const auto a=d.positions[i],b=d.positions[j];
      if(a.x==a.y&&b.x==b.y)++seam[std::minmax(i,j)];
    }
    require(seam.size()>10&&std::all_of(seam.begin(),seam.end(),[](const auto &e){return e.second==2;}),
            "中间网格的基面对角线存在裂缝");
  };
  auto final=refine(s,{},c,settings);
  require(count==2&&picked==final.progress_points&&picked&&prepared.basis==basis&&final.samples&&
    final.positions==original.positions&&final.normals==original.normals,"优先采样改变了最终几何或未复用中间顶点");
  original={};final={};
  // 相机移动时基面可以共用，投影和可见区域必须重新计算。
  c.transform.value[3]=.003f;
  q.grid=420;settings.retain_samples=false;settings.lod.passes=2;
  settings.keep_first=true;count=0;
  settings.preview=[&](Detail &&,int pass){require(pass==2&&++count==1,"小幅平移后重复生成首轮");};
  auto moved=refine(s,{},c,settings);
  settings.prepared=nullptr;settings.preview={};
  auto independent=refine(s,{},c,settings);
  require(count==1&&moved.positions==independent.positions&&moved.normals==independent.normals,
          "沿用基面后新视角与独立求值不一致");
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
void partial_view(){
  auto s=plane(Zone::finger);
  s.faces[1].uv.fill({1,1});
  auto c=camera(.006f);c.width=c.height=240;
  Settings settings;settings.retain_samples=true;
  const auto first=refine(s,{},c,settings);
  require(first.samples&&first.bytes()>0&&!first.reused,"第一次求值未建立采样表");
  c.transform.value[3]=.00085f;
  settings.previous=first.samples;
  const auto second=refine(s,{},c,settings);
  const auto fresh=refine(s,{},c,{});
  auto tiny=settings;tiny.cache_limit=1024;
  const auto uncached=refine(s,{},c,tiny);
  require(!uncached.samples&&uncached.positions==fresh.positions&&uncached.normals==fresh.normals,
          "容量不足仍然打包历史页，或当前视野的细节被降低");
  require(second.reused>second.positions.size()/3&&second.positions==fresh.positions&&second.normals==fresh.normals,
          "平移时未复用重叠区，或复用后几何与全量求值不同");
  const auto &table=*second.samples;
  std::unordered_set<const SampleTable::Page*> originals;
  for(const auto &page:first.samples->pages)originals.insert(page.get());
  size_t shared=0;
  for(const auto &page:table.pages)shared+=originals.count(page.get());
  require(shared>0&&table.address.size()==fresh.positions.size(),"未共享未改变的顶点页");
  for(size_t i=0;i<table.address.size();++i)
    require(table.at(i).position==fresh.positions[i]&&table.at(i).normal==fresh.normals[i],"复用页内的坐标或法线改变");
  size_t seam=0;
  require(table.triangles.size()==fresh.faces.size()&&!table.seams.empty(),"打包丢失接缝或三角形");
  for(size_t i=0;i<fresh.faces.size();++i){
    const auto &f=fresh.faces[i];const auto &tri=table.triangles[i];
    require(tri.vertices==f.vertices&&(tri.flags&~SampleTable::smooth_bit)==f.slot,"打包改变了材质或索引");
    for(size_t j=0;j<3;++j){
      const auto uv=seam<table.seams.size()&&table.seams[seam].corner==3*i+j?table.seams[seam++].uv:table.uv[f.vertices[j]];
      require(uv==f.uv[j],"接缝 UV 改变");
    }
  }
  std::cout<<"shared pages "<<shared<<"/"<<table.pages.size()<<", reused "<<second.reused<<"/"<<table.address.size()<<"\n";
  settings.profile.ridges=0;
  require(!refine(s,{},c,settings).reused,"修改纹脊参数后仍复用旧高度");
  settings.profile=defaults;
  c.transform.value[11]=-.004f;
  const auto close=refine(s,{},c,settings);
  const auto detailed=refine(s,{},c,{});
  require(!close.reused&&close.positions==detailed.positions&&close.normals==detailed.normals,
          "推近镜头后错误使用了低精度样本");
}
void adjacent_nails(){
  for(auto zone:{Zone::finger,Zone::toe}){
    const auto nail=zone==Zone::finger?Zone::fingernail:Zone::toenail;
    const auto origin=zone==Zone::finger?P{.545f,-.024f,1.05f}:P{.225f,0,0};
    auto s=plane(zone);
    s.positions.insert(s.positions.end(),{{-.010f,-.008f,0},{-.010f,.008f,0}});
    s.rest=s.positions;
    for(auto &v:s.rest)v=v+origin;
    s.faces.push_back({{4,5,1},{},0,nail,true});
    const auto c=camera(.005f);
    const auto a=refine(s,{},c,{});
    // 另一根指趾的甲板在静止空间中更近，但不与这块指腹连通。
    s.positions.insert(s.positions.end(),{{.040f,-.002f,0},{.040f,.002f,0},{.043f,0,0}});
    for(size_t i=6;i<9;++i)s.rest.push_back(s.positions[i]+origin-P{.034f,0,0});
    s.faces.push_back({{6,7,8},{},0,nail,true});
    const auto b=refine(s,{},c,{});
    require(a.positions.size()>6&&a.positions.size()+3==b.positions.size(),"相邻指趾测试未覆盖预期细分区域");
    for(size_t i=6;i<a.positions.size();++i)
      require(a.positions[i]==b.positions[i+3],"纹心跨过指趾间的空隙，造成指腹纹路断层");
  }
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
// 在向上返回途中检查上次挂载的实际网格。此时还没有停稳，不能依赖再次生成。
void pan_check(const Surface &s,const ir::Transform &xf,Profile profile,CameraState start,bool translate=false){
  const auto a=render_camera(start,841,888);
  auto down=start;
  if(translate)down.move(0,1,0,.045f);else down.look(0,85);
  const auto b=render_camera(down,a.width,a.height);
  auto visible=[](const ir::Camera &c,P point,float margin){
    const auto v=ir::inverse(c.transform).point(point);
    const float f=std::tan(.5f*c.fov)/std::min(c.width,c.height);
    return v.z>0&&std::abs(v.x)<v.z*f*c.width*margin&&std::abs(v.y)<v.z*f*c.height*margin;
  };
  auto count=[&](const Detail &d,const ir::Camera &inside,const ir::Camera &outside){
    size_t n=0;
    for(const auto &f:d.faces)if(f.zone!=Zone::none){
      const auto p=xf.point(d.positions[f.vertices[0]]+d.origin);
      if(visible(inside,p,.93f)&&!visible(outside,p,1.25f))++n;
    }
    return n;
  };
  Settings cfg{profile,99,true,true,true};cfg.cache_limit=runtime::default_view_cache_bytes;
  auto first=refine(s,xf,a,cfg);
  cfg.previous=first.samples;
  auto second=refine(s,xf,b,cfg);
  const auto top=count(first,a,b),bottom=count(second,b,a);
  std::cout<<"pan: original="<<top<<" new="<<bottom<<" top_during_return="<<count(second,a,b)
           <<" reused="<<second.reused<<" bytes="<<first.bytes()<<","<<second.bytes()<<std::endl;
  require(first.samples&&second.samples&&first.bytes()+second.bytes()<=cfg.cache_limit,"两次取景超出测试缓存");
  const Detail *past[]={&first};
  const auto display=compose(s.faces,xf,b,second,past);
  const auto kept=count(display,a,b),fresh=count(display,b,a);
  std::cout<<"navigation: kept="<<kept<<" new="<<fresh<<" geometry="<<display.positions.size()<<" faces="<<display.faces.size()<<std::endl;
  require(top>100&&bottom>100&&kept>=top*.9&&fresh>=bottom*.99,"回看途中丢失上一个视野或降低当前精度");
  require(topology(display.faces)==topology(second.faces)+int64_t(display.hairs)-int64_t(second.hairs),"历史区域拼接破坏了拓扑");
  if(translate){
    // 连续跨过三个取景区域后，第一块区域仍应能从非最近的 LRU 条目拼回。
    down.move(0,1,0,.045f);const auto c=render_camera(down,a.width,a.height);
    cfg.previous=second.samples;
    const auto third=refine(s,xf,c,cfg);
    const Detail *older[]={&second,&first};
    const auto joined=compose(s.faces,xf,c,third,older);
    require(count(joined,a,b)>=top*.9&&topology(joined.faces)==topology(s.faces),"连续平移后第一块历史细节消失或撕裂");
    require(joined.normals.size()==joined.positions.size()&&joined.base_normals.size()==joined.positions.size(),"拼接后法线数量错误");
    for(auto &face:joined.faces){
      const auto [u,v,w]=face.vertices;
      require(cross(joined.positions[v]-joined.positions[u],joined.positions[w]-joined.positions[u]).z<0,
              "拼接后出现翻转或退化面");
      for(auto uv:face.uv)require(uv.x==float(face.slot),"接缝两侧材质 UV 被混合");
    }
  }
}
void graft_boundary_test(){
  // 两条路径都落在 1/4 A + 1/2 B + 1/4 保护点。有效区域内 A、B 应按 1:2 混合。
  const GraftPoint a{2,1,1,{1,0,0}},b{1,2,1,{0,1,0}},blank{1,1,0};
  const auto u=graft_midpoint(graft_midpoint(a,blank),b);
  const auto v=graft_midpoint(graft_midpoint(a,b),graft_midpoint(blank,b));
  for(const auto &p:{u,v}){
    require(p.weight==.75f&&std::abs(p.along-4.f/3)<1.e-6f&&std::abs(p.across-5.f/3)<1.e-6f&&
            length(p.layers-P{1.f/3,2.f/3,0})<1.e-6f,"共边附近的分区和伸缩受二分路径影响");
  }
  {
    const GraftPoint p{2,1,.75f,{1,0,0},1},q{1,2,.25f,{0,1,0},0};
    require(std::abs(graft_midpoint(p,q).inner-.75f)<1.e-6f&&std::abs(graft_midpoint(q,p).inner-.75f)<1.e-6f,
            "内壁权重在二分路径中被丢失");
  }
  // texture-statistics.zip/curves.csv，间距 8 px，沿纹理与横向、A 到 H 的常规 P90 范围。
  // 仅用作平面内的旋转测试角，不把照片的明暗转角解释成三维法线或位移。
  struct Probe {int scale;float low,high;};
  constexpr Probe probes[]={{1,39.79f,55.11f},{2,22.09f,27.57f},{4,11.81f,14.69f}};
  PreparedSurface prepared;
  auto &s=prepared.surface;s=plane(Zone::genital);
  s.graft={GraftKind::golden_palace,{-10,-15,0},{1,0,0},{0,1,0}};
  s.faces[0].graft_area=GraftArea::majora;
  s.faces[1].zone=Zone::none;
  Settings cfg;cfg.prepared=&prepared;cfg.retain_samples=true;cfg.profile.lod=0;
  // 保留默认的三层基础纹理。外侧生效，保护面、共边和所有二分点保持在原平面。
  for(const auto &probe:probes)for(float degrees:{probe.low,probe.high}){
    auto c=camera(.015f);c.width=c.height=64*probe.scale;
    const auto r=degrees*std::numbers::pi_v<float>/180;
    auto &m=c.transform.value;m[0]=m[5]=std::cos(r);m[4]=std::sin(r);m[1]=-m[4];
    auto detail=refine(s,{},c,cfg);
    size_t inside=0,outside=0;
    float leak=0;
    for(const auto &f:detail.faces)for(auto i:f.vertices){
      if(f.zone==Zone::none){
        ++inside;
        leak=std::max(leak,std::abs(detail.positions[i].z));
        require(detail.normals[i]==P{0,0,-1},"外侧位移改变了保护面法线");
        require(detail.complexion.empty()||detail.complexion[i]==ir::Vec2{},"共边出现跨区颜色");
      }else if(detail.positions[i].z!=0)++outside;
    }
    require(inside>3&&outside>100,"旋转试片未覆盖细分共边和外侧");
    if(leak)std::cerr<<"graft boundary leak (um): "<<leak*1.e6f<<'\n';
    require(leak==0,"默认基础纹理或邻点平滑越过了附件保护边界");
    cfg.previous=detail.samples;
  }
}
#include "graft_texture.inl"
void graft_detail_test(){
  graft_boundary_test();
  graft_texture({});
  // 三种控制笼用不同的锚点和焊接表。材料名相同、顶点编号不匹配时不能命中。
  auto fixture=[](GraftKind kind){
    const bool male=kind==GraftKind::g8_male,gp=kind==GraftKind::golden_palace;
    ir::Mesh mesh;mesh.graft_target_vertices=male?16384:16556;
    mesh.positions.resize(male?1170:gp?2254:736);
    mesh.source_polygon_count=male?1152:gp?2238:718;
    mesh.graft_vertex_pairs.resize(gp?44:34);
    auto anchors=[&](int l,int r,int a,int b){
      mesh.positions[l]={.015f,0,0};mesh.positions[r]={-.015f,0,0};
      mesh.positions[a]={.012f,.03f,0};mesh.positions[b]={-.012f,.03f,0};
    };
    mesh.material_slots={"Genitalia"};mesh.polygon_groups={"Hip","gen1","testes"};
    if(male){
      mesh.graft_vertex_pairs[0]={2,48};mesh.graft_vertex_pairs[1]={104,9287};anchors(905,904,1073,1050);
    }else if(gp){
      mesh.graft_vertex_pairs[0]={5,922};mesh.graft_vertex_pairs[1]={1282,10689};anchors(987,1395,914,1312);
      mesh.material_slots={"GP_Torso","GP_Labia Minora","GP_Vagina","GP_Rectum","GP_Torso_Back"};
      mesh.polygon_groups={"Hip","Left Labium Majora 1"};
    }else{
      mesh.graft_vertex_pairs[0]={546,48};mesh.graft_vertex_pairs[1]={606,12};anchors(547,569,626,627);
    }
    return mesh;
  };
  for(auto kind:{GraftKind::g8_male,GraftKind::g8_female,GraftKind::golden_palace}){
    auto m=fixture(kind);
    const auto frame=locate_graft(m,m.positions);
    require(frame.kind==kind&&frame.along==P{0,1,0},"附件控制笼定位失败");
    if(kind==GraftKind::golden_palace){
      Surface s;
      for(unsigned i=0;i<5;++i)m.triangles.push_back({{0,1,2},{},i,1});
      m.triangles.push_back({{0,1,2},{},0,0});
      s.append(m,m.triangles);
      for(size_t i=0;i<s.faces.size();++i)require(s.faces[i].graft_detail()==(i<3),"附件遗漏外侧面组、阴道内壁或侵入躯干");
      require(s.faces[2].graft_area==GraftArea::vagina&&s.faces[2].zone==Zone::genital,"阴道内壁未按独立材质定位");
      require(s.faces[0].zone==Zone::genital&&s.faces.back().zone==Zone::body,"共用材质的外侧面和躯干未分开采样");
      auto hip=m.triangles[1];hip.polygon_group=0;
      require(graft_area(kind,m,hip,Zone::genital)==GraftArea::pelvis&&
              graft_area(kind,m,m.triangles.back(),Zone::body)==GraftArea::none,
              "Pelvis 中央混入同组的外围躯干");
      m.polygon_groups.emplace_back("Clitoris");
      auto t=m.triangles[3];t.polygon_group=2;
      for(unsigned id:{2226u,2227u,2228u,2229u}){
        t.source_polygon=id;
        require(graft_area(kind,m,t,Zone::none)==((id==2227||id==2228)?GraftArea::hood:GraftArea::none),
                "前端异材质面漏接或越过相邻保护面");
      }
      t.source_polygon=2227;t.polygon_group=0;
      require(graft_area(kind,m,t,Zone::none)==GraftArea::none,"异材质面例外误伤躯干");
    }
    m.graft_vertex_pairs[0][1]++;
    require(locate_graft(m,m.positions).kind==GraftKind::none,"未知拓扑误用附件定位点");
    Profile p;GraftPattern pattern(frame,p);
    auto no_vein=p;no_vein.genital_veins=0;
    auto no_mid=p;no_mid.genital_mid_folds=0;
    auto dense=p;dense.genital_fold_density=2;
    auto other=p;other.genital_seed=839;GraftPattern changed(frame,other);
    auto high=p;high.genital_veins=37;
    const bool male=kind==GraftKind::g8_male;
    auto sparse=p;sparse.genital_fold_density=0;
    auto high_mid=no_vein;high_mid.genital_mid_folds=32;
    float vein=0,middle=0,density=0,seed=0,peak_fold=0;
    // 固定面积，单改两个主方向上的伸缩。去掉血管后分别测量两个方向的坡度，
    // 同时检查纹路方向与起伏，避免调低振幅后仍留下成排的平行条纹。
    const GraftPoint strain[]={{.67f,1/.67f},{1,1},{1/.67f,.67f}};
    double slope[3]{},sx=0,sy=0;
    for(int i=-64;i<64;++i)for(int j=0;j<80;++j){
      const P xyz{.25f*i,.25f*j,kind==GraftKind::g8_male?-18.f:2.f};
      auto sample=[&](const Profile &q){return pattern.sample(xyz,.05f,{},q).height;};
      const auto a=sample(p),b=sample(no_vein);
      peak_fold=std::max(peak_fold,std::abs(b));
      require(sample(sparse)==sample(no_mid),"短褶密度为零时仍有附加沟纹");
      require(std::abs(sample(high_mid)-b-31*(a-sample(no_mid)))<1.e-5f,"短褶深度倍率未独立生效");
      if(male||(i>10&&i<57)){
        for(int k=0;k<3;++k){
          const auto relief=[&](P x){return pattern.sample(x,.05f,strain[k],no_vein).height;};
          const auto h=relief(xyz);
          const double dx=relief(xyz+P{.12f,0,0})-h,dy=relief(xyz+P{0,.12f,0})-h;
          slope[k]+=dx*dx+dy*dy;
          if(k==1){sx+=dx*dx;sy+=dy*dy;}
        }
      }
      vein=std::max(vein,std::abs(a-b));middle=std::max(middle,std::abs(a-sample(no_mid)));
      density=std::max(density,std::abs(a-sample(dense)));
      seed=std::max(seed,std::abs(a-changed.sample(xyz,.05f,{},other).height));
      require(std::abs(a*2-pattern.sample(xyz,.1f,{2,2},p).height)<1e-5f,"局部等比缩放导致纹路游动");
      require(std::abs(sample(high)-b-37*(a-b))<1e-5f,"附件血管倍率被截断");
    }
    require(std::min(sx,sy)>.22*std::max(sx,sy),"附件默认表面仍有强烈的单向等距刻线");
    if(male){
      require(vein>.18f&&middle>.031f&&density>.025f&&seed>.10f,"男性附件的血管、断续沟纹或种子未生效");
      require(peak_fold>.035f&&peak_fold<.070f,"默认短褶过弱或恢复了深刻线");
      require(slope[0]>1.35*slope[1]&&slope[2]<.4*slope[1],"局部受压与拉伸时褶皱没有相应增强和变浅");
    }else{
      require(vein>.003f&&vein<.012f&&middle>.018f&&peak_fold<.080f&&density>.012f&&seed>.008f,
              "女性附件的浅表变化被抹平或过重");
      require(std::abs(slope[0]-slope[2])<.01*slope[1],"女性表面错误叠加了男性轴向收拢褶");
    }
    require(pattern.sample({0,20,-28},.02f,{1,1,0},p).height==0,"共边权重未屏蔽位移");
    if(kind==GraftKind::g8_female)require(pattern.sample({1,20,-9},.02f,{},p).height==0,"单一材质的深层面未退出");
  }
  for(auto kind:{GraftKind::golden_palace,GraftKind::g8_female}){
    auto mesh=fixture(kind);
    const bool gp=kind==GraftKind::golden_palace;
    if(gp)mesh.polygon_groups.push_back("Clitoris");
    // 同槽、同面组、顶点位置完全一致，改变源多边形编号仍须正确识别贴合的两层。
    ir::Triangle tip{{0,1,2},{},gp?1u:0u,gp?2u:0u,gp?1114u:321u};
    auto cover=tip;cover.source_polygon=gp?1116u:17u;
    mesh.triangles={tip,cover};
    Surface s;s.append(mesh,mesh.triangles);
    require(s.faces[0].graft_area==GraftArea::glans&&s.faces[1].graft_area==(gp?GraftArea::hood:GraftArea::automatic),
            "共享材质导致包皮与阴蒂头混为一层");
    for(size_t i=0;i<s.graft.rim.size();++i)s.graft.rim[i]={float(4*i),gp?5.f:1.5f,-4};
    Profile p;GraftPattern pattern(s.graft,p);
    struct Patch {P centre;GraftArea area;};
    const Patch patches[]={
      {{10,18,4},gp?GraftArea::majora:GraftArea::automatic},
      {{gp?5.f:1.5f,18,4},gp?GraftArea::minora:GraftArea::automatic},
      {{.65f,gp?54.f:39.f,4},s.faces[1].graft_area},
      {{.65f,gp?54.f:39.f,4},s.faces[0].graft_area}};
    auto check=[&](double Profile::*field,unsigned region,bool tint=false){
      Profile zero=p;zero.*field=0;
      float response=0;
      for(unsigned i=0;i<4;++i){
        const auto &patch=patches[i];
        GraftPoint pt;pt.layers=graft_layers(patch.area);
        for(int j=-20;j<=20;++j){
          const auto xyz=patch.centre+P{.014f*j,.05f*j,.012f*j};
          auto sample=[&](const Profile &profile){return pattern.sample(xyz,.06f,pt,profile);};
          const auto a=sample(p),b=sample(zero);
          if(tint)require(a.height==b.height&&a.skin_weight==b.skin_weight,"局部着色改变了网格高度");
          const float delta=tint?std::abs(a.complexion.x-b.complexion.x)+std::abs(a.complexion.y-b.complexion.y):
                                 std::abs(a.height-b.height);
          if(i!=region)require(delta<1.e-7f,"独立分区控制影响到了另一区域");
          else response=std::max(response,delta);
        }
      }
      require(response>.0001f,"分区参数没有改变目标表面");
    };
    check(&Profile::labia_majora_relief_um,0);
    check(&Profile::labia_majora_furrows_um,0);
    check(&Profile::labia_minora_rim_um,1);
    check(&Profile::labia_minora_rim_width_mm,1);
    check(&Profile::labia_minora_folds_um,1);
    check(&Profile::labia_minora_pigment,1,true);
    check(&Profile::clitoral_hood_folds_um,2);
    check(&Profile::clitoral_glans_relief_um,3);
    check(&Profile::clitoral_glans_roughness,3,true);
    // 只保留中型层。近处两种足够细的采样应完全重合，远处过密的短褶应退出。
    auto isolated=p;isolated.genital_veins=isolated.genital_folds=0;
    auto dense=isolated;dense.genital_fold_density=2;
    for(int region:{0,1}){
      GraftPoint pt;pt.layers=graft_layers(patches[region].area);
      float peak=0,coarse=0;
      for(int i=-100;i<=100;++i){
        const auto pos=patches[region].centre+P{.003f*i,.033f*i,.006f*i};
        const auto height=[&](float d,const Profile &v){return pattern.sample(pos,d,pt,v).height;};
        const float h=height(.005f,isolated);
        require(h==height(.02f,isolated),"近景换档移动了附件纹理");
        require(height(.3f,dense)==0&&height(.6f,isolated)==0,"超出采样精度的短褶未淡出");
        peak=std::max(peak,std::abs(h));coarse=std::max(coarse,std::abs(height(.3f,isolated)));
      }
      require(peak>.005f&&coarse>.001f&&coarse<peak,"附件宽褶与细纹未分层过滤");
    }
    if(gp){
      const P close{5,18,4};
      GraftPoint join;join.layers={0,.75f,.25f};
      Profile no_rim=p;no_rim.labia_minora_rim_um=0;no_rim.labia_minora_folds_um=0;no_rim.labia_minora_pigment=0;
      auto a=pattern.sample(close,.06f,join,p),b=pattern.sample(close,.06f,join,no_rim);
      require(a.height==b.height&&a.complexion==b.complexion,"过渡权重导致相邻两区混入第三个分区");
      GraftPoint inner;inner.layers=graft_layers(GraftArea::minora);
      require(pattern.sample({5,18,1},.06f,inner,no_rim).complexion.x==0,"局部色素为零时衰减区仍残留颜色");
    }
    Profile high=p;high.labia_minora_rim_um=925;
    require(GraftPattern(s.graft,high).margin()>.925f,"游离缘高度未计入视锥余量");
    // 新增的女性外阴与内壁微观结构。
    GraftPoint outer_pt;
    GraftPoint vagina_pt;vagina_pt.layers=graft_layers(GraftArea::vagina);vagina_pt.inner=1;
    auto response=[&](P centre,const GraftPoint &m,double Profile::*field,const Profile &profile,float d=.05f){
      Profile zero=profile;zero.*field=0;
      float peak=0;
      for(int i=-12;i<=12;++i)for(int j=-12;j<=12;++j){
        const P xyz{centre.x+.5f*i,centre.y+.5f*j,centre.z};
        peak=std::max(peak,std::abs(pattern.sample(xyz,d,m,profile).height-pattern.sample(xyz,d,m,zero).height));
      }
      return peak;
    };
    auto delta_at=[&](P xyz,const GraftPoint &m,double Profile::*field,const Profile &profile){
      Profile zero=profile;zero.*field=0;
      return std::abs(pattern.sample(xyz,.05f,m,profile).height-pattern.sample(xyz,.05f,m,zero).height);
    };
    const float outer_z=gp?-4.f:4.f;
    const P stretch_zone{gp?5.5f:3.f,25,outer_z},pebble_zone{gp?10.f:4.5f,25,outer_z},
      junction_zone{.5f,gp?48.f:43.2f,outer_z};
    require(response(stretch_zone,outer_pt,&Profile::labia_stretch_um,p)>1.e-4f,"阴唇过渡拉伸纹理未生效");
    require(response(pebble_zone,outer_pt,&Profile::labia_pebble_um,p)>1.e-4f,"阴唇鸡皮起伏未生效");
    require(response(junction_zone,outer_pt,&Profile::clitoral_junction_um,p)>1.e-4f,"阴蒂上方交汇褶皱未生效");
    require(delta_at({0,25,outer_z},outer_pt,&Profile::labia_stretch_um,p)==0&&
            delta_at({0,25,outer_z},outer_pt,&Profile::labia_pebble_um,p)==0&&
            delta_at({10,junction_zone.y,outer_z},outer_pt,&Profile::clitoral_junction_um,p)==0,
            "新增外阴纹理越过各自分区");
    {
      Profile pebble_zero=p;pebble_zero.labia_pebble_um=0;
      Profile sparse=p;sparse.genital_fold_density=0;
      Profile sparse_zero=sparse;sparse_zero.labia_pebble_um=0;
      float sparse_gain=0,far_gain=0;
      for(int i=-12;i<=12;++i)for(int j=-12;j<=12;++j){
        const P xyz{pebble_zone.x+.5f*i,pebble_zone.y+.5f*j,outer_z};
        sparse_gain=std::max(sparse_gain,std::abs(pattern.sample(xyz,.05f,outer_pt,sparse).height-
          pattern.sample(xyz,.05f,outer_pt,sparse_zero).height));
        far_gain=std::max(far_gain,std::abs(pattern.sample(xyz,.7f,outer_pt,p).height-
          pattern.sample(xyz,.7f,outer_pt,pebble_zero).height));
      }
      require(sparse_gain==0&&far_gain==0,"鸡皮起伏未随中型褶皱密度或远距采样淡出");
    }
    // 阴道内壁：GP_Vagina 独立材质切换到黏膜褶，并保留开口、管壁和宫颈分区。
    if(gp){
      const P tube_xyz{.3f,15,-40},intro_xyz{.3f,15,-5},cervix_xyz{4,19.4f,-84};
      const auto wall_view=pattern.sample(tube_xyz,.05f,vagina_pt,p);
      const auto skin_view=pattern.sample({10,18,0},.05f,outer_pt,p);
      require(wall_view.skin_weight<.2f&&skin_view.skin_weight>.25f&&wall_view.skin_weight<skin_view.skin_weight,
              "阴道内壁与外皮的皮肤权重未分层");
      require(response(tube_xyz,vagina_pt,&Profile::vaginal_folds_um,p)>1.e-4f,"阴道内壁主褶未生效");
      require(response(intro_xyz,vagina_pt,&Profile::vaginal_introitus_um,p)>1.e-4f,"阴道口收束褶未生效");
      require(response(cervix_xyz,vagina_pt,&Profile::cervical_folds_um,p)>1.e-4f,"宫颈与穹窿褶皱未生效");
      require(response(tube_xyz,vagina_pt,&Profile::vaginal_wrinkles_um,p)>1.e-4f,"阴道黏膜细皱纹未生效");
      {
        Profile folds_off=p;folds_off.genital_folds=0;
        Profile mid_off=p;mid_off.genital_mid_folds=0;
        Profile density_off=p;density_off.genital_fold_density=0;
        require(response(tube_xyz,vagina_pt,&Profile::vaginal_folds_um,folds_off)==0,"主褶倍率未控制内壁主褶");
        require(response(tube_xyz,vagina_pt,&Profile::vaginal_wrinkles_um,mid_off)==0,"中型褶皱倍率未控制黏膜细纹");
        require(response(tube_xyz,vagina_pt,&Profile::vaginal_wrinkles_um,density_off)==0,"褶皱密度为零时仍有黏膜细纹");
      }
      {
        GraftPoint scaled{2,2,1,graft_layers(GraftArea::vagina),1};
        require(std::abs(pattern.sample(tube_xyz,.1f,scaled,p).height-2*wall_view.height)<1.e-5f,
                "内壁局部等比缩放导致纹路游动");
      }
    }
    // 新增参数都计入视锥余量。
    {
      const float baseline=GraftPattern(s.graft,p).margin();
      for(double Profile::*field:{&Profile::labia_stretch_um,&Profile::labia_pebble_um,&Profile::clitoral_junction_um}){
        Profile large=p;large.*field=10000;
        require(GraftPattern(s.graft,large).margin()>baseline,"新增微观参数未计入视锥余量");
      }
      if(gp)for(double Profile::*field:{&Profile::vaginal_folds_um,&Profile::vaginal_wrinkles_um,
          &Profile::vaginal_introitus_um,&Profile::cervical_folds_um}){
        Profile large=p;large.*field=10000;
        require(GraftPattern(s.graft,large).margin()>baseline,"内壁参数未计入视锥余量");
      }
    }
  }
  const auto stretch=graft_stretch({0,1,0},{1,0,0},{.5f,1,0},{0,0,.5f},{-2,0,.25f});
  require(std::abs(stretch.along-2)<1.e-6f&&std::abs(stretch.across-.5f)<1.e-6f,"非等比形变的切平面方向错位");

  // 同一张试片的两个三角面分别作为外侧和内层。跨接缝的中点也必须保持原位。
  PreparedSurface prepared;
  auto &s=prepared.surface;s=plane(Zone::genital);
  s.graft={GraftKind::g8_male,{0,0,18},{1,0,0},{0,1,0}};
  s.faces[0].graft_area=GraftArea::male;s.faces[1].zone=Zone::none;
  Settings cfg;cfg.prepared=&prepared;cfg.retain_samples=true;cfg.profile.lod=0;
  cfg.profile.genital_depth=cfg.profile.genital_fine=cfg.profile.genital_grain=0;
  const auto c=camera(.015f);
  cfg.profile.genital_mode=0;
  auto off=refine(s,{},c,cfg);
  require(off.complexion.empty()&&prepared.basis,"关闭后仍然分配附件属性或未生成缓存");
  cfg.profile.genital_mode=1;cfg.previous=off.samples;
  const auto on=refine(s,{},c,cfg);
  require(!on.complexion.empty()&&on.samples&&!on.reused,"自动适配未生效或复用了旧参数");
  size_t hits=0,border=0;
  for(const auto &f:on.faces)for(auto i:f.vertices){
    if(!f.graft_detail()){
      require(on.positions[i].z==0&&on.complexion[i]==ir::Vec2{},"附加位移或颜色跨过焊接边");
      ++border;
    }else if(std::abs(on.positions[i].z)>1.e-6f&&on.complexion[i]!=ir::Vec2{})++hits;
  }
  require(hits>100&&border>3,"外表面细分或接缝缝合未覆盖");
  cfg.previous=on.samples;
  const auto again=refine(s,{},c,cfg);
  require(again.reused&&again.positions==on.positions&&again.complexion==on.complexion,"相机缓存复用改变了附件高度或色素");
  cfg.profile.genital_pigment=cfg.profile.genital_roughness=0;
  const auto plain=refine(s,{},c,cfg);
  require(plain.complexion.empty()&&plain.positions==on.positions&&plain.normals==on.normals,
          "关闭附件材质改变了顶点、法线或仍分配属性");
  cfg.profile.genital_pigment=cfg.profile.genital_roughness=3;
  cfg.profile.genital_veins=cfg.profile.genital_folds=cfg.profile.genital_mid_folds=0;
  const auto tint=refine(s,{},c,cfg);
  require(std::any_of(tint.complexion.begin(),tint.complexion.end(),[](auto v){return v.x!=0&&v.y!=0;})&&
          tint.positions==off.positions&&tint.normals==off.normals,"仅保留材质变化时仍生成了附加起伏");
}
void breast_test(){
  BreastFrame f{{30,0,0},{1,0,0},{0,1,0}},hd=f;hd.hd=true;
  Profile p;p.lod=0;p.hair=false;p.pore_depth=p.pore_density=0;
  const BreastPattern body(f,p,0),legacy(hd,p,0),other(f,p,1);
  auto full=p;full.breast_mode=3;BreastPattern both(hd,full,0);
  auto off=p;off.duct_count=0;BreastPattern none(f,off,0);
  auto deep=p;deep.duct_depth=12;BreastPattern more(f,deep,0);
  auto no_glands=p;no_glands.gland_height=0;BreastPattern bare(f,no_glands,0);
  int glands=0,ducts=0,different=0;
  for(int i=-210;i<=210;++i)for(int j=-210;j<=210;++j){
    const auto q=f.origin+P{.1f*i,.1f*j,0};
    const auto a=body.sample(q,.006f,0,p),b=legacy.sample(q,.006f,0,p),c=both.sample(q,.006f,0,full);
    require(a.height==c.height&&a.complexion==c.complexion,"完整结构随是否有附件改变");
    require(std::isfinite(a.height)&&std::isfinite(a.complexion.x),"结构出现无效数值");
    if(length(q-f.origin)>5)require(b.height==0&&b.complexion==ir::Vec2{},"HD 自动模式叠加了已有的根部或乳晕");
    if(length(q-f.origin)>20)require(a.height==0&&a.complexion==ir::Vec2{},"乳晕边界未恢复原皮肤");
    const auto surrounding=bare.sample(q,.006f,0,no_glands);
    if(a.height-surrounding.height>.05f){
      ++glands;require(a.complexion.y<surrounding.complexion.y-.01f,"隆起与粗糙度位置不一致");
    }
    const auto plain=none.sample(q,.006f,0,off);
    if(plain.height-a.height>.001f){
      ++ducts;
      require(a.complexion.x>plain.complexion.x&&length(q-f.origin)<3,"乳管口位置或材质错误");
      require(std::abs(plain.height-more.sample(q,.006f,0,deep).height-12*(plain.height-a.height))<.00001f,
              "乳管口深度倍率被截断");
      require(body.sample(q,.9f,0,p).height==none.sample(q,.9f,0,off).height,"远距离未滤除微小开口");
    }
    different+=a.height!=other.sample(q,.006f,0,p).height;
  }
  require(glands>100&&ducts>1&&different>100,"缺少隆起、乳管口或左右布局雷同");
  // 单独检查没有大轮廓、开口和腺体的区域，避免用个别深坑掩盖大面积平坦。
  auto texture=off;
  texture.nipple_height=texture.nipple_folds=texture.nipple_root_folds=texture.nipple_mid_folds=texture.gland_height=0;
  BreastPattern patch(f,texture,0);
  auto smooth_patch=texture;
  smooth_patch.chest_depth=smooth_patch.chest_fine=smooth_patch.chest_grain=0;
  {
    auto shape=smooth_patch;shape.nipple_height=1;
    auto at=[&](const Profile &p,float x,float y=0){return BreastPattern(f,p,0).sample(f.origin+P{x,y,0},.06f,0,p).height;};
    auto tip=shape;tip.nipple_tip=1;
    auto narrow=shape;narrow.nipple_tip=-1;
    require(at(tip,1.5f)>at(shape,1.5f)&&at(narrow,1.5f)<at(shape,1.5f),"顶部饱满度未改变截面");
    auto shoulder=shape;shoulder.nipple_shoulder=1;
    auto base=shape;base.nipple_base=1;
    require(at(shoulder,3)>at(shape,3)&&at(base,4.5f)>at(shape,4.5f)&&at(base,0)==at(shape,0),"侧壁或根部形状串值");
    auto indent=shape;indent.nipple_indent=1;
    require(at(indent,0)<.03f&&at(indent,3)==at(shape,3),"端面凹陷未局限在中心");
    auto oval=shape;oval.nipple_oval=1;
    require(std::abs(at(oval,3)-at(shape,2))<.00001f&&at(oval,0,3)==at(shape,0,3),"横向拉伸影响了纵向");
    oval.nipple_oval=-1;
    require(std::abs(at(oval,0,3)-at(shape,0,2))<.00001f&&at(oval,3)==at(shape,3),"纵向拉伸影响了横向");
    auto folds=smooth_patch;folds.nipple_mid_folds=1;
    auto dense=folds;dense.nipple_fold_density=2;
    auto zero=folds;zero.nipple_fold_density=0;
    auto strong=folds;strong.nipple_mid_folds=8;
    auto root=smooth_patch;root.nipple_root_folds=2;
    auto main=smooth_patch;main.nipple_folds=2;
    int up=0,down=0,changes=0,dense_changes=0,roots=0;
    double sum=0;
    for(int j=-50;j<=50;j+=2){
      float prev=0,prev_dense=0;
      for(int i=-59;i<=59;++i){
        const float x=i*.1f,y=j*.1f,r=std::hypot(x,y);
        const float mid=at(folds,x,y),d=at(dense,x,y);
        require(at(zero,x,y)==0&&std::abs(at(strong,x,y)-8*mid)<.00001f,"中褶深度被截断或密度为零未关闭");
        if(r<1.8f)require(at(root,x,y)==0,"根部加深影响了端面中心");
        if(r>3.7f)require(at(main,x,y)==0,"端面主沟加深影响了根部");
        if(r>4&&std::abs(at(root,x,y))>.05f)++roots;
        if(r<5){
          up+=mid>.012f;down+=mid<-.012f;sum+=mid;
          changes+=prev*mid<0;dense_changes+=prev_dense*d<0;
        }
        prev=mid;prev_dense=d;
      }
    }
    require(roots>100&&up>200&&down>200&&std::abs(sum)<15,"中型褶皱缺少起伏或整体过度下陷");
    require(changes>150&&dense_changes>changes*1.4,"提高密度后没有增加中型褶皱");
    auto unchanged=p;unchanged.nipple_root_folds=5;unchanged.nipple_tip=-2;unchanged.nipple_oval=2;unchanged.nipple_indent=3;
    BreastPattern hd_shape(hd,unchanged,0);
    for(int j=0;j<60;++j){
      auto q=f.origin+P{j*.1f,.7f,0};
      require(hd_shape.sample(q,.06f,0,unchanged).height==legacy.sample(q,.06f,0,p).height,"自动模式改变了 HD 附件原有轮廓");
    }
  }
  for(float y:{0.f,4.f,8.f,12.f})for(float step:{.06f,.13f}){
    int raised=0,lowered=0;
    for(int j=-20;j<=20;++j)for(int i=-20;i<=20;++i){
      const auto q=f.origin+P{i*.1f,y+j*.1f,0};
      const auto a=patch.sample(q,step,0,texture),b=patch.sample(q,step,0,smooth_patch);
      require(b.height==0,"局部皮丘未跟随胸部纹理开关");
      raised+=a.height>.02f;lowered+=a.height<-.02f;
      if(std::abs(a.height)>.04f)require(a.complexion!=b.complexion,"皮丘缺少对应的局部材质");
    }
    require(raised>100&&lowered>100,"局部只有少数点状起伏");
  }
  // Test7 的完整结构在 5 倍高度下曾出现等高平台。去掉细纹后单独检查轮廓，
  // 不能依赖一个中心凹坑把原本平坦的截面误判为有曲率。
  for(double height:{1.,5.}){
    auto shape=off;shape.nipple_height=height;shape.nipple_folds=shape.nipple_root_folds=shape.nipple_mid_folds=shape.gland_height=0;
    shape.chest_depth=shape.chest_fine=shape.chest_grain=0;
    BreastPattern surface(f,shape,0);
    auto h=[&](P p){return surface.sample(f.origin+p,.06f,0,shape).height;};
    for(P axis:{P{1,0,0},P{0,1,0},P{-1,0,0},P{0,-1,0}}){
      require(h({})-h(axis*1.8f)>.095f*height&&h(axis*1.8f)>h(axis*3.5f),"端面出现平顶或折返");
      // 偏心轮廓各方向的根部半径不同，逐段检查斜率能否平滑回到零。
      float prev=h(axis*3.5f),slope=h(axis*3.4f)-prev;
      for(int j=36;j<=62;++j){
        const float next=h(axis*(.1f*j)),drop=prev-next;
        require(drop>=0&&std::abs(drop-slope)<.006f*height,"根部出现折返或硬边");
        prev=next;slope=drop;
      }
      require(prev==0&&slope==0,"轮廓在根部未回到基面");
    }
  }
  // 用不同的采样原点覆盖开口落在网格空隙的情况。确认普通精度仍能分辨多个独立凹点。
  for(float step:{.06f,.13f})for(int k=0;k<4;++k){
    std::vector<P> points;
    float deepest=0;
    for(float y=-3+.24f*k*step;y<3;y+=step)for(float x=-3+.19f*k*step;x<3;x+=step){
      const auto q=f.origin+P{x,y,0};
      const float depth=none.sample(q,step,0,off).height-body.sample(q,step,0,p).height;
      deepest=std::max(deepest,depth);
      if(depth>.055f&&
         std::none_of(points.begin(),points.end(),[&](P pt){return length(q-pt)<.55f;}))points.push_back(q);
    }
    require(points.size()>=5&&deepest>.17f,"实际采样步长下乳管口丢失过多或过浅");
  }
  // 合成试片检查未命中、缓存、形变和历史拼接。局部位置来自静止网格，与材质 UV 独立。
  auto s=plane(Zone::chest);for(auto &point:s.rest)point.x+=.030f;
  Settings cfg{p};cfg.retain_samples=true;
  auto c=camera(.008f);
  auto missing=refine(s,{},c,cfg);
  require(missing.complexion.empty(),"未知拓扑不应生成局部材质");
  s.breasts[0]=f;
  auto first=refine(s,{},c,cfg);
  require(first.samples&&first.complexion.size()==first.positions.size()&&first.positions!=missing.positions,"本体微观结构未写入几何或属性");
  const auto n=first.complexion.size();
  require(first.bytes()>=first.samples->bytes()+n*sizeof(ir::Vec2),"缓存遗漏局部属性");
  cfg.previous=first.samples;
  auto again=refine(s,{},c,cfg);
  require(again.reused>0&&again.complexion==first.complexion&&again.positions==first.positions,"命中缓存后局部结构发生变化");
  for(auto &face:s.faces)face.uv.fill({.8f,.4f});
  for(auto &pt:s.positions)pt.x+=.012f;
  c.transform.value[3]=.012f;cfg.previous.reset();
  auto moved=refine(s,{},c,cfg);
  auto peak=[](const auto &d){float f=0;for(auto q:d.complexion)f=std::max(f,q.x);return f;};
  require(std::abs(peak(first)-peak(moved))<.005f,"换 UV 或平移后局部位置漂移");
  c.transform.value[3]=.014f;auto next=refine(s,{},c,cfg);
  const Detail *history[]={&moved};auto display=compose(s.faces,{},c,next,history);
  require(display.complexion.size()==display.positions.size()&&peak(display)>.1f,"历史视图没有移交局部材质");
  cfg.profile.breast_mode=0;
  require(refine(s,{},c,cfg).complexion.empty(),"关闭后仍分配局部材质");

  // Test7 从下方近看，中心在画面下沿外约 1 毫米，沿法线隆起后移入视口。
  // 直接测量中心附近的实际位移，防止仅扩大细分区域、仍按基面位置抹掉高度。
  auto tilted=plane(Zone::chest);tilted.breasts[0]=f;
  const P centre{0,-.00535f,0},normal{0,.8f,-.6f},up{0,.6f,.8f};
  for(auto &x:tilted.rest)x.x+=.030f;
  for(auto &x:tilted.positions)x=centre+P{x.x,0,0}+up*x.y;
  Settings close{off};close.profile.lod=2;close.profile.nipple_height=5;
  close.profile.nipple_folds=close.profile.nipple_root_folds=close.profile.nipple_mid_folds=close.profile.gland_height=0;
  close.profile.chest_depth=close.profile.chest_fine=close.profile.chest_grain=0;
  close.lod.first_budget=16000;close.lod.levels[2].grid=550;
  int previews=0;
  auto verify=[&](const Detail &d){
    int samples=0;
    for(auto pt:d.positions){
      const auto delta=(pt+d.origin-centre)*1000.f;
      if(std::abs(delta.x)>.35f||std::abs(dot(delta,up))>.35f)continue;
      ++samples;
      require(dot(delta,normal)>5.4f,"移入画面的隆起仍按基面位置被裁掉");
    }
    require(samples>=6,"移入画面的隆起没有分配细分采样点");
  };
  close.preview=[&](Detail &&d,int){verify(d);++previews;};
  auto oblique=refine(tilted,{},camera(.010f),close);
  verify(oblique);require(previews>0,"缺少斜视预览检查");
  require(topology(oblique.faces)==topology(tilted.faces),"扩大局部采样区后产生破面");
}
Surface wall_tile(){
  auto s=plane(Zone::genital);
  for(auto &q:s.rest)q={.014f,.015f+q.y,-.04f+q.x};
  for(auto &f:s.faces)f.graft_area=GraftArea::vagina;
  s.graft={GraftKind::golden_palace,{},{1,0,0},{0,1,0}};
  return s;
}
void wall_transition_test(){
  // 连续平面横跨内壁、两侧及保护面，入口在 ±2 mm，外边在 ±11 mm。
  Surface s;s.graft={GraftKind::golden_palace,{0,-15,-2},{1,0,0},{0,1,0}};
  constexpr int half=112,cols=2*half+1;
  for(int y=-2;y<=2;++y)for(int x=-half;x<=half;++x){
    const auto a=uint32_t(s.positions.size());
    s.positions.push_back({x*.000125f,y*.0005f,0});
    if(x==half||y==2)continue;
    const auto side=std::abs(x+.5f)/8;
    const auto area=side<2?GraftArea::vagina:side<5?GraftArea::pelvis:side<8?GraftArea::minora:
                    side<11?GraftArea::majora:GraftArea::none;
    const auto zone=area==GraftArea::none?Zone::body:Zone::genital;
    for(const auto tri:{std::array{a,a+cols,a+cols+1},std::array{a+cols+1,a+1,a}}){
      s.faces.push_back({tri,{},uint32_t(area),zone,true});
      s.faces.back().graft_area=area;
    }
  }
  s.rest=s.positions;
  auto c=camera(.06f);c.width=c.height=240;
  Settings cfg;auto &p=cfg.profile;p.enabled=true;p.hair=false;p.lod=0;
  p.genital_pigment=p.genital_roughness=p.wall_strand_density=0;
  const auto detail=refine(s,{},c,cfg);
  p.wall_pelvis_strength=0;
  const auto flat=refine(s,{},c,cfg);
  p.wall_pelvis_strength=2;
  const auto strong=refine(s,{},c,cfg);
  p.wall_pelvis_strength=1;
  p.wall_fade_mm=16;
  const auto wide=refine(s,{},c,cfg);
  p.wall_outer_mix=0;
  const auto original=refine(s,{},c,cfg);
  for(int side:{-1,1}){
    const auto at=[&](int x){return 2*cols+half+side*x;};
    const auto seam=at(16);
    const auto film=[&](int x){return -detail.complexion.at(at(x)).y;};
    float peak=0;
    for(int x=0;x<=half;++x){
      const auto i=at(x);
      if(x<=16||x>=40)
        require(flat.positions[i]==strong.positions[i],"Pelvis 倍率影响相邻分区或共边");
      else{
        const auto h=detail.positions[i].z-flat.positions[i].z;
        peak=std::max(peak,std::abs(h));
        require(std::abs(strong.positions[i].z-flat.positions[i].z-2*h)<1.e-9f&&
                strong.complexion[i]==flat.complexion[i],"Pelvis 褶皱倍率改变湿膜或振幅非线性");
      }
    }
    require(peak>1.e-6f,"Pelvis 中央没有独立褶皱");
    require(film(16)>.065f&&std::abs(film(15)-film(17))<.02f,"入口湿润度中断");
    require(std::abs(detail.positions[seam-1].z+detail.positions[seam+1].z-2*detail.positions[seam].z)<.000025f,
            "入口两侧出现高度台阶");
    require(film(36)>.02f&&film(56)>.003f&&film(56)>-wide.complexion.at(at(56)).y&&
            original.complexion.at(at(36)).y==0,"外侧细节未覆盖或过渡参数未生效");
    float change=0;
    for(int x=18;x<=56;++x)change=std::max(change,std::abs(detail.positions[at(x)].z-original.positions[at(x)].z));
    require(change>1.e-6f,"外侧缺少真实几何起伏");
    for(int x=84;x<=half;++x)
      require(detail.positions[at(x)]==original.positions[at(x)]&&film(x)==0,"外皮或保护边被内壁覆盖");
  }
  // 把管口两侧最邻近的窄面横向拉长约 400 倍，复现大倍率下孤立顶点突出。
  for(auto &r:s.rest){
    const float d=std::abs(r.x)-.002f;
    if(std::abs(d)<.00051f)r.x=std::copysign(.002f+d/400,r.x);
  }
  p.wall_strength=3.2;p.wall_outer_mix=1;p.wall_fade_mm=8;
  const auto stretched=refine(s,{},c,cfg);
  for(int side:{-1,1})for(int dx=-3;dx<=3;++dx){
    const auto i=2*cols+half+side*(16+dx);
    require(std::abs(stretched.positions[i].z)<.000003f,"高拉伸管口处产生几何尖刺");
  }
  // 急弯处的位移上限包含总倍率，低幅微纹不受影响。
  p.strength=2.5;
  GraftPoint point;point.layers={};point.inner=-.45f;point.edge_mm=8;point.pelvis_mm=1;
  const GraftPattern pattern(s.graft,p);
  bool limited=false;
  for(int i=0;i<50;++i){
    const P pos{3.f,.1f*i,0};
    point.inverse_clearance=0;
    const auto base=pattern.sample(pos,.02f,point,p);
    point.inverse_clearance=40;
    const auto safe=pattern.sample(pos,.02f,point,p);
    require(std::abs(safe.height*p.strength)<.02501&&safe.complexion==base.complexion,
            "急弯位移超过安全高度或改变了湿膜");
    limited|=safe.height!=base.height;
    point.inverse_clearance=.01f;
    require(pattern.sample(pos,.02f,point,p).height==base.height,"平缓表面上的微纹被压低");
  }
  require(limited,"急弯试片没有触发高度保护");
}
void wall_bridge_test(){
  // 独立圆管，镜头沿轴线向里看。关闭褶间短丝，避免同侧细节代替跨壁检测。
  Surface s;s.graft={GraftKind::golden_palace,{},{1,0,0},{0,1,0}};
  auto cylinder=[&](float radius,bool barrier){
    const uint32_t first=uint32_t(s.positions.size()),sides=32;
    for(uint32_t j=0;j<=24;++j)for(uint32_t i=0;i<sides;++i){
      const float angle=2*std::numbers::pi_v<float>*i/sides;
      const float x=radius*std::cos(angle),y=radius*std::sin(angle),z=.012f+.0025f*j;
      s.positions.push_back({x,y,z});s.rest.push_back({x,y+.015f,-z});
      if(j==24)continue;
      const auto a=first+j*sides+i,b=first+j*sides+(i+1)%sides;
      for(auto tri:{std::array{a,a+sides,b+sides},std::array{b+sides,b,a}}){
        s.faces.push_back({tri,{},0,barrier?Zone::none:Zone::genital,true});
        if(!barrier)s.faces.back().graft_area=GraftArea::vagina;
      }
    }
  };
  cylinder(.015f,false);
  Settings cfg;auto &p=cfg.profile;p.enabled=true;p.hair=false;p.lod=0;p.wall_strand_span_mm=0;
  cfg.hair_slot=1;cfg.retain_samples=true;
  auto c=camera(0);c.width=c.height=320;c.fov=.95f;
  const auto tube=refine(s,{},c,cfg);
  std::cout<<"tube bridges "<<tube.filaments<<std::endl;
  require(tube.filaments>=3&&tube.samples&&tube.samples->strands.size()==tube.filaments,"管道视角没有跨壁拉丝");
  for(auto strand:tube.samples->strands){
    auto centre=[&](uint32_t start){
      P sum{};for(uint32_t i=0;i<8;++i)sum=sum+tube.positions[start+i];
      return sum*(1.f/8);
    };
    const auto a=centre(strand.vertex),b=centre(strand.vertex+14*8);
    require(length(b-a)>.015f&&length(b-a)<.035f&&tube.faces[strand.face].slot==2,"长丝未跨过管道或材质槽错误");
    for(auto q:{a,b}){
      float gap=1;
      for(size_t i=0;i<s.positions.size();++i)gap=std::min(gap,length(q-tube.positions[i]));
      require(gap<.00013f,"长丝端点未附着在最终壁面");
    }
  }
  p.wall_bridge_span_mm=10;
  require(!refine(s,{},c,cfg).filaments,"跨壁最大跨度没有生效");
  p.wall_bridge_span_mm=34;
  cylinder(.012f,true);
  require(!refine(s,{},c,cfg).filaments,"跨壁拉丝穿过了遮挡套管");
}
void wall_test(){
  wall_transition_test();
  wall_bridge_test();
  const auto s=wall_tile();
  GraftPoint point;point.inner=1;
  Profile p;p.enabled=true;p.hair=false;p.lod=0;
  const GraftPattern pattern(s.graft,p);
  auto dry=p;dry.wall_wetness=0;
  auto other=p;other.wall_seed++;
  const GraftPattern shifted(s.graft,other);
  const P centre{14,15,-40};
  auto wet=pattern.sample(centre,.01f,point,p),plain=pattern.sample(centre,.01f,point,dry);
  require(wet.height==plain.height&&wet.complexion.y<plain.complexion.y,"湿润度与起伏未独立");
  require(shifted.sample(centre,.01f,point,other).height!=wet.height&&
          shifted.sample({9,20,0},.01f,{},other).height==pattern.sample({9,20,0},.01f,{},p).height,
          "内壁种子未生效或改变了外表面");
  using FieldPtr=double Profile::*;
  struct Band {FieldPtr height,width,net,pleat,sac;float step;};
  const Band layers[]={
    {&Profile::vaginal_folds_um,&Profile::wall_cm_width,&Profile::wall_cm_net,&Profile::wall_cm_pleat,&Profile::wall_cm_sac,.08f},
    {&Profile::vaginal_wrinkles_um,&Profile::wall_mm_width,&Profile::wall_mm_net,&Profile::wall_mm_pleat,&Profile::wall_mm_sac,.012f},
    {&Profile::wall_micro_height_um,&Profile::wall_micro_width_um,&Profile::wall_micro_net,&Profile::wall_micro_pleat,&Profile::wall_micro_sac,.002f},
    {&Profile::wall_grain_height_um,&Profile::wall_grain_width_um,&Profile::wall_grain_net,&Profile::wall_grain_pleat,&Profile::wall_grain_sac,.0008f}};
  auto zero=p;for(auto &layer:layers)zero.*layer.height=0;
  require(pattern.sample(centre,.001f,point,zero).height==0,"内壁关闭后仍有混合形态");
  // 15 mm 半径的独立管壁，在中段均匀测量。用分位差排除极少数异常尖点。
  std::vector<float> heights;
  for(int j=0;j<160;++j)for(int i=0;i<256;++i){
    const float a=2*std::numbers::pi_v<float>*i/256;
    const P pos{15*std::cos(a),15+15*std::sin(a),-18.f-j*.32f};
    heights.push_back(pattern.sample(pos,.05f,point,p).height);
  }
  std::sort(heights.begin(),heights.end());
  const float p05=heights[heights.size()/20],p95=heights[heights.size()*19/20];
  std::cout<<"wall reference p05_mm "<<p05<<" median_mm "<<heights[heights.size()/2]<<" p95_mm "<<p95<<std::endl;
  require(p95-p05>.85f&&p95-p05<1.4f&&heights.back()<2.6f,"管壁大褶过强或失去主要轮廓");
  for(const auto &layer:layers){
    auto single=zero;single.*layer.height=p.*layer.height;
    auto off=single;off.*layer.width=0;
    require(pattern.sample(centre,layer.step,point,off).height==0&&pattern.sample(centre,5,point,single).height==0,
            "关闭宽度或远距采样未滤除内壁纹理");
    float lo=100,hi=-100;
    for(auto field:{layer.net,layer.pleat,layer.sac}){
      auto test=single;test.*field=0;
      float change=0;
      for(int j=0;j<900;++j){
        const P pos{14,15,-44+j*layer.step};
        const auto h=pattern.sample(pos,layer.step,point,single).height;
        require(std::isfinite(h),"内壁采样非有限");
        change=std::max(change,std::abs(h-pattern.sample(pos,layer.step,point,test).height));
        lo=std::min(lo,h);hi=std::max(hi,h);
      }
      require(change>.00002f*float(single.*layer.height),"某一档的网脊、层褶或囊顶没有独立生效");
    }
    std::cout<<"wall step_um "<<layer.step*1000<<" peak_to_valley_um "<<(hi-lo)*1000<<std::endl;
    require(hi-lo>.00032f*float(single.*layer.height),"内壁层的起伏低于相应尺度");
  }
  // 在孤立曲面上验证最终几何、透明材质槽和跨机位复用。只测量顶点，不输出角色图像。
  Settings cfg;cfg.profile=p;cfg.retain_samples=true;cfg.hair_slot=2;
  auto c=camera(.024f);c.width=c.height=256;
  const auto a=refine(s,{},c,cfg);
  std::cout<<"wall patch filaments "<<a.filaments<<" faces "<<a.faces.size()<<std::endl;
  require(a.samples&&a.filaments>0&&a.hairs==0&&a.positions.size()==a.normals.size(),"内壁拉丝、法线或缓存缺失");
  for(const auto &strand:a.samples->strands){
    require(strand.filament&&a.faces.at(strand.face).slot==3,"拉丝错误使用皮肤或毛发槽");
    require(length(a.normals[strand.vertex])>.99f,"拉丝法线无效");
  }
  cfg.previous=a.samples;
  const auto b=refine(s,{},c,cfg);
  require(b.positions==a.positions&&a.filaments==b.filaments,"相同姿态的拉丝布局不稳定");
  const Detail *history[]={&a};
  auto merged=compose(s.faces,{},c,b,history);
  require(merged.filaments==b.filaments&&merged.hairs==0&&merged.positions.size()==b.positions.size(),"历史网格遗漏或重复拉丝");
  cfg.profile.wall_strand_density=0;
  const auto no_threads=refine(s,{},c,cfg);
  require(!no_threads.filaments&&no_threads.positions.size()==a.samples->edges.size()&&
          std::equal(no_threads.positions.begin(),no_threads.positions.end(),a.positions.begin()),"拉丝密度改变表面");
  cfg.profile=p;cfg.profile.genital_mode=0;
  require(!refine(s,{},c,cfg).filaments,"仅表面纹理模式仍有拉丝");
}
void wall_closeup(){
  const auto s=wall_tile();
  Settings cfg;cfg.profile.enabled=true;cfg.profile.wall_strand_density=0;cfg.retain_samples=true;
  auto c=camera(.006f);c.width=c.height=640;c.fov=.26f;
  const auto patch=refine(s,{},c,cfg);
  require(bool(patch.samples),"内壁近摄没有顶点页");
  auto off=cfg.profile;off.wall_grain_height_um=0;
  GraftPattern pattern(s.graft,off);
  GraftPoint m;m.inner=1;
  size_t count=0;float change=0,step=0;
  for(size_t i=0;i<patch.positions.size();++i){
    const auto pos=patch.positions[i]*1000;
    if(std::abs(pos.x)>.12f||std::abs(pos.y)>.12f)continue;
    const auto d=patch.samples->at(i).height.step;
    const P rest{14,15+pos.y,-40+pos.x};
    const float coarse=pattern.sample(rest,d,m,off).height;
    const float full=pattern.sample(rest,d,m,cfg.profile).height;
    require(std::abs(pos.z+full)<.00015f,"内壁细纹没有写入最终置换");
    change=std::max(change,std::abs(pos.z+coarse));step=std::max(step,d);++count;
  }
  std::cout<<"wall closeup vertices "<<count<<" step_um "<<step*1000<<" grain_delta_um "<<change*1000<<std::endl;
  require(count>1000&&step<.007f&&change>.00012f,"近摄网格未解析微米细纹");
}
// 可选真实场景验证只读取数据，不保存场景或渲染角色。
// 看向管口，按共边和相邻顶点分层统计真实姿态下的几何变化。只测顶点，不出图。
void wall_rim_check(const Surface &s,const std::unordered_set<uint32_t> &pelvis){
  std::vector<unsigned> band(s.positions.size(),99);
  P mouth{},inside{};unsigned shared=0,count=0;
  const auto depth=cross(s.graft.along,s.graft.across);
  for(const auto &f:s.faces)if(f.graft_area==GraftArea::vagina)for(auto id:f.vertices){
    if(pelvis.contains(id)&&band[id]){
      band[id]=0;mouth=mouth+s.positions[id];++shared;
    }
    const float z=dot(s.rest[id]*1000-s.graft.origin,depth);
    if(z>13&&z<19){inside=inside+s.positions[id];++count;}
  }
  require(shared&&count,"管口没有与骨盆相接的顶点");
  mouth=mouth*(1.f/shared);inside=inside*(1.f/count);
  const auto axis=unit(inside-mouth),eye=mouth-axis*.029f;
  const auto u=unit(cross(axis,std::abs(axis.x)<.9f?P{1,0,0}:P{0,1,0})),v=cross(axis,u);
  auto c=camera(0);c.width=c.height=384;c.fov=.93f;
  c.transform.value={u.x,v.x,axis.x,eye.x,u.y,v.y,axis.y,eye.y,u.z,v.z,axis.z,eye.z};
  for(unsigned i=0;i<6;++i)for(const auto &f:s.faces)if(f.graft_detail()){
    const auto [a,b,d]=f.vertices;
    if(std::min({band[a],band[b],band[d]})==i)
      for(auto id:f.vertices)band[id]=std::min(i+1,band[id]);
  }
  Settings cfg;auto &p=cfg.profile;p.enabled=true;p.hair=false;p.lod=0;p.wall_strand_density=0;
  for(auto [gain,local]:{std::pair{.8,1.},std::pair{3.2,1.},std::pair{.8,3.}}){
    p.wall_strength=gain;p.wall_pelvis_strength=local;
    const auto mesh=refine(s,{},c,cfg);
    float seam=0,edge=0,slope=0,stretch=0;
    unsigned flips=0,n=0;
    auto offset=[&](uint32_t i){return mesh.positions[i]-(s.positions[i]-mesh.origin);};
    for(const auto &f:s.faces)if(f.graft_detail()){
      const auto [a,b,d]=f.vertices;
      if(std::max({band[a],band[b],band[d]})>6)continue;
      const auto x=unit(cross(s.positions[b]-s.positions[a],s.positions[d]-s.positions[a]));
      const auto y=unit(cross(mesh.positions[b]-mesh.positions[a],mesh.positions[d]-mesh.positions[a]));
      const auto m=graft_stretch(s.graft.along,s.rest[b]-s.rest[a],s.rest[d]-s.rest[a],s.positions[b]-s.positions[a],s.positions[d]-s.positions[a]);
      stretch=std::max(stretch,m.scale());
      if(dot(x,y)<0)++flips;
      ++n;
      for(int j=0;j<3;++j){
        const auto i=f.vertices[j],k=f.vertices[(j+1)%3];
        const float h=length(offset(i))*1000;
        if(!band[i])seam=std::max(seam,h);
        if(pelvis.contains(i))edge=std::max(edge,h);
        const float spacing=length(s.positions[i]-s.positions[k]);
        if(spacing>.000001f)slope=std::max(slope,length(offset(i)-offset(k))/spacing);
      }
    }
    std::cout<<"rim strength "<<gain<<" pelvis "<<local<<" vertices "<<shared<<" stretch "<<stretch<<" seam_mm "<<seam
             <<" outside_mm "<<edge<<" slope "<<slope<<" inversions "<<flips<<"/"<<n<<std::endl;
    require(seam<.01f&&flips==0,"管口共边位移过大或附近出现翻面");
    // 同侧内部边成对消去。管口每一段细分边都必须在外侧找到同一对顶点。
    std::unordered_set<uint64_t> rim;
    auto key=[](uint32_t i,uint32_t j){return (uint64_t(std::min(i,j))<<32)|std::max(i,j);};
    for(const auto &f:mesh.faces)if(f.graft_area==GraftArea::vagina)for(int j=0;j<3;++j){
      const auto e=key(f.vertices[j],f.vertices[(j+1)%3]);
      if(!rim.erase(e))rim.insert(e);
    }
    const auto segments=rim.size();
    for(const auto &f:mesh.faces)if(f.graft_area==GraftArea::pelvis)for(int j=0;j<3;++j)
      rim.erase(key(f.vertices[j],f.vertices[(j+1)%3]));
    std::cout<<"rim segments "<<segments<<" unmatched "<<rim.size()<<std::endl;
    require(segments>=shared&&rim.empty(),"管口内外侧的细分边未完全焊接");
  }
}
void inspect(const char *file,const char *project,bool pan,bool breast=false,bool wall=false){
  nlohmann::json config;std::ifstream(project)>>config;
  std::vector<std::filesystem::path> paths;for(auto &r:config.at("content_roots"))paths.push_back(std::filesystem::u8path(r.get<std::string>()));
  const auto path=std::filesystem::u8path(file);
  editor::RestoredScene loaded;
  if(path.extension()==".duf"){
    auto &d=*(loaded.document=std::make_shared<editor::Document>());
    d.source_file=path;d.loaded=daz::load(path,{paths,false,false});
    d.catalog=daz::discover_morphs(d.loaded,paths,{},true);
    d.skeletons=daz::load_skeletons(d.loaded);
    d.formulas=daz::enable_formulas(d.catalog,d.skeletons,&d.loaded.scene);
    loaded.snapshot=editor::initial_snapshot(d);
  }else loaded=editor::load_scene_extension(path,paths,1);
  const auto &doc=*loaded.document;auto scene=doc.loaded.scene;const auto &snapshot=loaded.snapshot;
  runtime::DeformationRuntime poses(scene,doc.catalog.targets,doc.skeletons.skins,doc.formulas.graphs);
  const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(5);
  for(;;){
    const auto p=poses.prepare(snapshot.values,snapshot.poses);require(p.error.empty(),p.error.c_str());
    if(!p.pending)break;require(std::chrono::steady_clock::now()<deadline,"等待形变数据超时");
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  poses.evaluate(snapshot.values,snapshot.poses);
  if(wall){
    size_t groups=0;
    for(auto members:runtime::graft_groups(scene)){
      runtime::GraftSurface g(scene,members,false);Surface s;std::vector<std::span<const P>> rest;
      std::array<std::unordered_set<uint32_t>,5> regions;
      for(size_t i=0;i<members.size();++i){
        const auto index=scene.instances[members[i]].mesh;
        const auto &model=scene.meshes[index];
        rest.emplace_back(doc.loaded.scene.meshes[index].positions);
        auto face=s.faces.size();
        s.append(model,g.triangles(i),g.vertices(i),0,rest.back());
        if(locate_graft(model,rest.back()).kind!=GraftKind::golden_palace)continue;
        for(const auto &tri:g.triangles(i))if(model.draws(tri)){
          const auto &v=s.faces.at(face++).vertices;
          const auto &name=model.polygon_groups.at(tri.polygon_group),&slot=model.material_slots.at(tri.material_slot);
          const int part=name=="Hip"&&slot=="GP_Labia Minora"?0:name=="Clitoris"?1:
            name.starts_with("Left Labium")?2:name.starts_with("Right Labium")?3:name=="Hip"&&slot=="GP_Torso"?4:-1;
          if(part>=0)regions[part].insert(v.begin(),v.end());
        }
      }
      if(s.graft.kind!=GraftKind::golden_palace)continue;
      s.rest=g.interpolate(rest);s.positions=g.positions();
      wall_rim_check(s,regions[0]);
      unsigned count=0;float closest=1e9f;const Face *target=nullptr;
      for(const auto &f:s.faces)if(f.graft_area==GraftArea::vagina){
        ++count;
        const auto r=s.rest[f.vertices[0]]*1000-s.graft.origin;
        const auto distance=length(r-s.graft.along*15-s.graft.across*14-cross(s.graft.along,s.graft.across)*40);
        if(distance<closest){closest=distance;target=&f;}
      }
      require(target&&count>0,"场景附件未命中 GP_Vagina");
      const auto [a,b,c]=target->vertices;
      const auto n=unit(cross(s.positions[b]-s.positions[a],s.positions[c]-s.positions[a]));
      const auto x=unit(s.positions[b]-s.positions[a]),y=cross(x,n);
      const auto eye=(s.positions[a]+s.positions[b]+s.positions[c])*(1.f/3)+n*.012f;
      auto cam=camera(.012f);cam.width=cam.height=512;
      cam.transform.value={x.x,y.x,-n.x,eye.x,x.y,y.y,-n.y,eye.y,x.z,y.z,-n.z,eye.z};
      Settings cfg;cfg.profile.enabled=true;cfg.profile.hair=false;cfg.local_origin=true;
      const auto mesh=refine(s,{},cam,cfg);
      size_t refined=0;
      for(const auto &f:mesh.faces)if(f.graft_area==GraftArea::vagina)++refined;
      std::cout<<"owner "<<scene.instances[members[0]].id<<" wall base "<<count<<" refined "<<refined
               <<" filaments "<<mesh.filaments<<" retries "<<mesh.retries<<" sample_ms "<<mesh.sample_ms<<std::endl;
      require(refined>count&&mesh.normals.size()==mesh.positions.size(),"真实内壁未进入细分");
      for(auto v:mesh.positions)require(std::isfinite(dot(v,v)),"目标场景产生非有限坐标");
      // 保持真实姿态，以仅开启跨壁长丝的取景单独核对管道覆盖。
      auto tube_cfg=cfg;tube_cfg.profile.lod=0;tube_cfg.profile.wall_strand_span_mm=0;
      auto centre=[&](float depth){
        P sum{};unsigned total=0;
        for(const auto &f:s.faces)if(f.graft_area==GraftArea::vagina){
          const auto id=f.vertices[0];
          const auto r=s.rest[id]*1000-s.graft.origin;
          if(std::abs(dot(r,cross(s.graft.along,s.graft.across))-depth)<3){sum=sum+s.positions[id];++total;}
        }
        require(total>0,"找不到管道取景截面");
        return sum*(1.f/total);
      };
      const auto origin=centre(14),axis=unit(centre(60)-origin);
      const auto u=unit(cross(axis,std::abs(axis.x)<.9f?P{1,0,0}:P{0,1,0})),v=cross(axis,u);
      auto interior=camera(0);interior.width=interior.height=384;interior.fov=1.05f;
      interior.transform.value={u.x,v.x,axis.x,origin.x,u.y,v.y,axis.y,origin.y,u.z,v.z,axis.z,origin.z};
      const auto bridges=refine(s,{},interior,tube_cfg);
      std::cout<<"wall bridges "<<bridges.filaments<<std::endl;
      require(bridges.filaments>0,"场景管道没有完整跨壁拉丝");
      // 清空其它粗糙度来源，单独统计原始顶点上的湿膜权重。只读场景，不出图。
      auto survey=camera(.18f);survey.width=survey.height=384;survey.fov=1.1f;
      survey.transform.value[3]=s.positions[a].x;survey.transform.value[7]=s.positions[a].y;
      survey.transform.value[11]+=s.positions[a].z;
      cfg.profile.lod=cfg.profile.breast_mode=cfg.profile.wall_strand_density=0;
      cfg.profile.genital_pigment=cfg.profile.genital_roughness=0;
      const auto check=refine(s,{},survey,cfg);
      cfg.profile.wall_pelvis_strength=0;
      const auto without_pelvis=refine(s,{},survey,cfg);
      size_t changed=0;
      for(uint32_t i=0;i<s.positions.size();++i)if(check.positions[i]!=without_pelvis.positions[i]){
        require(regions[0].contains(i)&&check.complexion[i]==without_pelvis.complexion[i],
                "Pelvis 倍率影响其它面组或湿膜");
        ++changed;
      }
      std::cout<<"pelvis changed "<<changed<<"/"<<regions[0].size()<<std::endl;
      require(changed>0,"中央褶皱倍率未作用到实际网格");
      cfg.profile.wall_pelvis_strength=1;
      cfg.profile.wall_outer_mix=0;
      const auto external=refine(s,{},survey,cfg);
      const char *names[]={"central","clitoris","left","right","peripheral"};
      for(int j=0;j<5;++j){
        size_t hits=0;
        for(auto v:regions[j])if(check.complexion.at(v).y<-.000001f)++hits;
        std::cout<<"wall coverage "<<names[j]<<" "<<hits<<"/"<<regions[j].size()<<std::endl;
        require(!regions[j].empty()&&(j==4?hits==0:hits>0),"附件过渡未覆盖目标分区或越过骨盆保护区");
      }
      for(auto id:regions[4])require(check.positions[id]==external.positions[id],"骨盆外围顶点被过渡位移改变");
      ++groups;
    }
    require(groups>0,"场景缺少 Golden Palace 2254");
    return;
  }
  if(breast){
    bool body=false,hd=false;
    for(auto &m:scene.meshes){
      if(!figure(m)&&!m.graft_target_vertices)continue;
      const auto index=size_t(&m-scene.meshes.data());
      const auto &rest=doc.loaded.scene.meshes[index].positions;
      Surface s;s.append(m,m.triangles,{},0,rest);
      if(!s.breasts[0])continue;
      std::vector<runtime::JointRegions> regions(1);
      runtime::local_surfaces(regions[0],doc.loaded.scene.meshes[index]);
      require(regions[0].surfaces.empty()==s.breasts[0].hd,"本体选区被套用到 HD 附件或未生成");
      for(const auto &frame:s.breasts){
        require(bool(frame),"一侧缺少参考点");
        const auto zone=frame.hd?Zone::areola:Zone::chest;
        float nearest=100;uint32_t v=0;
        for(const auto &face:s.faces)if(face.zone==zone)for(auto j:face.vertices){
          const auto d=length(rest.at(j)*1000-frame.origin);
          if(d<nearest){nearest=d;v=j;}
        }
        if(nearest>1&&!frame.hd)continue; // 被附件遮住的宿主
        require(nearest<.01f,"端面不在可见面组内");
        if(!frame.hd){
          const int key=frame.origin.x>0?runtime::left_areola:runtime::right_areola;
          const auto bounds=runtime::joint_region_bounds(m,{},regions[0],key);
          require(!bounds.empty&&length(bounds.maximum-bounds.minimum)<.1f,"本体局部聚焦退回整人或空选区");
          size_t hits=0;
          for(size_t t=0;t<m.triangles.size();++t){
            const auto &face=m.triangles[t];
            if(!m.draws(face)||std::find(face.vertices.begin(),face.vertices.end(),v)==face.vertices.end())continue;
            const runtime::PickHit hit{0,int(t)};
            require(runtime::hover_region(hit,-1,-1,regions).joint==key&&runtime::selection_region(hit,{}, {},regions,true).joint==key,
                    "原生局部悬停和点击不一致");
            ++hits;
          }
          require(hits>0,"原生局部没有可拾取面");
          std::cout<<"local "<<key<<" triangles "<<std::count(regions[0].surfaces.begin(),regions[0].surfaces.end(),key)
                   <<" diagonal_mm "<<length(bounds.maximum-bounds.minimum)*1000<<std::endl;
        }
        s.rest=rest;s.positions=m.positions;
        P normal{};
        for(const auto &face:s.faces)if(std::find(face.vertices.begin(),face.vertices.end(),v)!=face.vertices.end()){
          const auto [i,j,k]=face.vertices;
          normal=normal+unit(cross(m.positions[j]-m.positions[i],m.positions[k]-m.positions[i]));
        }
        normal=unit(normal);
        const auto right=unit(cross(normal,{0,0,1})),up=cross(right,normal),eye=m.positions[v]+normal*.011f;
        auto c=camera(.011f);c.width=256;c.height=224;
        c.transform.value={right.x,up.x,-normal.x,eye.x,right.y,up.y,-normal.y,eye.y,right.z,up.z,-normal.z,eye.z};
        Settings cfg;cfg.profile.enabled=true;cfg.profile.hair=false;cfg.profile.lod=1;cfg.local_origin=true;
        cfg.retain_samples=true;
        auto a=refine(s,{},c,cfg);cfg.profile.breast_mode=0;auto b=refine(s,{},c,cfg);
        require(!a.complexion.empty()&&b.complexion.empty()&&a.samples&&b.samples,"实际面组缺少局部结构或网格样本");
        // 开启隆起后，画面边缘会额外分割。沿二分边对应同一基面位置，不能按数组下标比较。
        const auto &edges=a.samples->edges;
        std::vector<uint32_t> match(edges.size(),UINT32_MAX);
        for(uint32_t i=0;i<edges.size();++i){
          if(i<s.positions.size())match[i]=i;
          if(match[i]==UINT32_MAX)continue;
          for(auto j=edges[i].head;j;j=edges[j].next){
            const auto other=match[edges[j].other];
            if(other==UINT32_MAX)continue;
            if(auto id=SampleTable::find(b.samples->edges,match[i],other))match[j]=id;
          }
        }
        size_t hits=0;float offset=0;
        for(size_t j=0;j<edges.size();++j)if(match[j]!=UINT32_MAX&&a.complexion[j]!=ir::Vec2{}){
          ++hits;offset=std::max(offset,1000*length(a.positions[j]-b.positions[match[j]]));
        }
        std::cout<<"breast "<<(frame.hd?"HD":"native")<<" vertex "<<v<<" changed "<<hits<<" peak_mm "<<offset
                 <<" attribute_bytes "<<a.complexion.size()*sizeof(ir::Vec2)<<" sample_ms "<<a.sample_ms<<" off_ms "<<b.sample_ms<<std::endl;
        require(hits>100&&offset>.005f&&(frame.hd?offset<.32f:offset>.8f),"实际网格局部结构未生效或旧 HD 出现重复隆起");
        (frame.hd?hd:body)=true;
      }
    }
    require(body&&hd,"该验证场景应同时包含原生及 HD 两种可见曲面");return;
  }
  if(pan){
    require(snapshot.view.has_value(),"文件没有保存机位");
    const auto &v=*snapshot.view;
    CameraState start;start.target={v[0],v[1],v[2]};start.distance=v[3];start.yaw=v[4];start.pitch=v[5];start.roll=snapshot.view_roll;
    for(size_t i=0;i<doc.catalog.targets.size();++i){
      const auto &p=snapshot.values[i].micro_skin;
      if(!p.enabled)continue;
      const auto id=doc.catalog.targets[i].instance;
      const auto &actor=scene.instances[id];Surface s;
      for(auto members:runtime::graft_groups(scene))if(members[0]==id){
        runtime::GraftSurface g(scene,members,false);std::vector<std::span<const P>> rest;
        for(size_t j=0;j<members.size();++j){
          const auto mesh=scene.instances[members[j]].mesh;rest.emplace_back(doc.loaded.scene.meshes[mesh].positions);
          if(scene.instances[members[j]].visible)s.append(scene.meshes[mesh],g.triangles(j),g.vertices(j));
        }
        s.rest=g.interpolate(rest);s.positions=g.positions();
      }
      if(s.faces.empty()){
        const auto &m=scene.meshes[actor.mesh];runtime::Subdivision subd(m);
        s.rest=subd.evaluate(doc.loaded.scene.meshes[actor.mesh].positions);s.positions=subd.evaluate(m.positions);
        s.append(m,subd.active()?subd.triangles():m.triangles);
      }
      pan_check(s,actor.transform,p,start);return;
    }
    throw std::runtime_error("没有启用微观皮肤的角色");
  }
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
  if(argc==4&&std::string_view(argv[3])=="--wall-check"){inspect(argv[1],argv[2],false,false,true);return 0;}
  wall_test();wall_closeup();
  if(argc==2&&std::string_view(argv[1])=="--wall-only")return 0;
  if(argc==3&&std::string_view(argv[1])=="--graft-texture"){graft_texture(argv[2]);return 0;}
  if(argc==4&&std::string_view(argv[3])=="--breast-check"){inspect(argv[1],argv[2],false,true);return 0;}
  breast_test();
  if(argc==2&&std::string_view(argv[1])=="--breast-only"){std::cout<<"breast passed\n";return 0;}
  graft_detail_test();
  if(argc==2&&std::string_view(argv[1])=="--graft-only"){std::cout<<"graft detail passed\n";return 0;}
  if(argc==4&&std::string_view(argv[3])=="--saved-pan"){inspect(argv[1],argv[2],true);return 0;}
  profile();tessellation();mid_ridges();hand_ridges();sweat_pores();hand_folds();finger_axis();foot_details();detail_distance();focus_preview();preview_hairs();progress_mesh();hand_distance();partial_view();adjacent_nails();closeup();weld();
  CameraState start;start.target={};start.yaw=0;start.pitch=-std::numbers::pi_v<float>*.5f;start.distance=.006f;
  auto tile=plane(Zone::palm);tile.faces[1].uv.fill({1,1});
  auto p=defaults;p.lod=0;
  pan_check(tile,{},p,start);pan_check(tile,{},p,start,true);
  if(argc==3)inspect(argv[1],argv[2],false);
  std::cout<<"micro skin passed\n";return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
