#include "skin/graft_detail.h"
#include "skin/relief.h"

namespace dfv::skin {
GraftFrame locate_graft(const ir::Mesh &mesh,std::span<const Vec3> ref){
  if(!mesh.graft_target_vertices)return {};
  // 焊接关系属于源拓扑，换材质、改节点名、改变细分等级都不影响。未知版本不套用控制点表。
  struct Layout {
    GraftKind kind;
    size_t host,vertices,polygons,seams;
    std::array<uint32_t,2> first,last;
    uint32_t left,right,front_left,front_right;
  };
  constexpr Layout layouts[]={
    {GraftKind::g8_male,16384,1170,1152,34,{2,48},{104,9287},905,904,1073,1050},
    {GraftKind::g8_female,16556,736,718,34,{546,48},{606,12},547,569,626,627},
    {GraftKind::golden_palace,16556,2254,2238,44,{5,922},{1282,10689},987,1395,914,1312}
  };
  const auto &pairs=mesh.graft_vertex_pairs;
  for(const auto &l:layouts){
    if(mesh.graft_target_vertices!=l.host||ref.size()!=l.vertices||mesh.source_polygon_count!=l.polygons||
       pairs.size()!=l.seams||std::find(pairs.begin(),pairs.end(),l.first)==pairs.end()||
       std::find(pairs.begin(),pairs.end(),l.last)==pairs.end())continue;
    const auto origin=(ref[l.left]+ref[l.right])*.5f;
    const auto x=unit(ref[l.left]-ref[l.right]);
    const auto t=(ref[l.front_left]+ref[l.front_right])*.5f-origin;
    const auto axis=t-x*dot(t,x);
    if(length(x)<.99f||length(axis)<.001f)return {};
    GraftFrame frame{l.kind,origin*1000,x,unit(axis)};
    if(l.kind!=GraftKind::g8_male){
      // 两种拓扑各沿游离缘取一条控制线。只记录源顶点编号，位置由当前附件给出。
      constexpr unsigned g8[]={42,400,89,242,83,468,672,58,64};
      constexpr unsigned gp[]={1044,1045,1040,1062,1061,996,995,1011,1016};
      for(size_t i=0;i<frame.rim.size();++i){
        const auto point=(ref[l.kind==GraftKind::g8_female?g8[i]:gp[i]]-origin)*1000;
        frame.rim[i]={dot(point,frame.along),std::abs(dot(point,x)),dot(point,cross(frame.along,x))};
        if(i&&frame.rim[i].x<=frame.rim[i-1].x){frame.rim={};break;}
      }
    }
    return frame;
  }
  return {};
}
GraftArea graft_area(GraftKind kind,const ir::Mesh &mesh,const ir::Triangle &triangle,Zone zone){
  using enum GraftArea;
  const auto slot=triangle.material_slot,group=triangle.polygon_group,id=triangle.source_polygon;
  if(kind==GraftKind::none||zone==Zone::none||group>=mesh.polygon_groups.size()||slot>=mesh.material_slots.size())return none;
  const auto &name=mesh.polygon_groups[group];
  if(kind==GraftKind::g8_male)
    return zone==Zone::genital&&(name=="testes"||(name.size()==4&&name.starts_with("gen")&&name[3]>='1'&&name[3]<='6'))?male:none;
  // 阴蒂头和包皮在基型上几乎贴合。用共同细分后仍保留的源多边形编号分开两层。
  // 此表只适用于 locate_graft 已核对的拓扑，编号为单个附件内的局部编号。
  if(kind==GraftKind::g8_female){
    if(zone!=Zone::genital||name!="Hip")return none;
    if((id>=294&&id<=301)||(id>=318&&id<=324)||id==326||
       (id>=456&&id<=467)||id==470||id==471)return glans;
    return automatic;
  }
  const auto &material=mesh.material_slots[slot];
  if((material=="GP_Torso"||material=="GP_Labia Minora")&&name.find("Labium Majora")!=std::string::npos)return majora;
  if(material!="GP_Labia Minora")return none;
  if(name!="Clitoris")return minora;
  // 左右两组源面相隔 408，Hip 和内层面已经在上面排除。
  const auto face=id>=1495?id-408:id;
  if(face==1087||(face>=1101&&face<=1115)||face==1117||face==1119||face==1120||
     face==1122||(face>=1145&&face<=1147))return glans;
  return hood;
}
Vec3 graft_layers(GraftArea area){
  switch(area){
    case GraftArea::majora:return {1,0,0};
    case GraftArea::minora:return {};
    case GraftArea::hood:return {0,1,0};
    case GraftArea::glans:return {0,0,1};
    default:return {-1,0,0};
  }
}

GraftPoint graft_midpoint(const GraftPoint &a,const GraftPoint &b){
  // 共边的分区和伸缩未定义。按有效覆盖量插值，使同一点经不同路径二分后结果相同。
  if(a.weight==b.weight)
    return {.5f*(a.along+b.along),.5f*(a.across+b.across),a.weight,(a.layers+b.layers)*.5f};
  const float sum=a.weight+b.weight;
  const float x=a.weight/sum,y=b.weight/sum;
  return {x*a.along+y*b.along,x*a.across+y*b.across,.5f*sum,a.layers*x+b.layers*y};
}

GraftPoint graft_stretch(Vec3 axis,Vec3 a,Vec3 b,Vec3 u,Vec3 v){
  // 把静止面的单位切向量写成两条边的线性组合，再在当前三角形上求长。
  // 对法线恰好沿主轴的面用面积比，避免顶部的切线方向不定。
  const auto n=cross(a,b);
  const float area=length(n),current=length(cross(u,v));
  if(!(area>1.e-12f&&current>1.e-12f))return {};
  const auto normal=n*(1/area),side=cross(normal,axis);
  const float transverse=length(side);
  if(transverse<.05f){
    const float scale=std::sqrt(current/area);
    return {scale,scale};
  }
  const auto across=side*(1/transverse);
  const auto dual_a=cross(b,normal)*(1/area),dual_b=cross(normal,a)*(1/area);
  auto stretch=[&](Vec3 d){return length(u*dot(dual_a,d)+v*dot(dual_b,d));};
  return {stretch(cross(across,normal)),stretch(across)};
}

namespace {
float bell(float d){
  const float t=std::max(0.f,1-d*d);
  return t*t;
}
float band(float step,float width){return 1-smooth(.28f*width,.9f*width,step);}
struct Folds {
  float main,small;
};
Folds male_folds(Vec3 p,float shaft,float lower,const GraftPoint &m,float step,float density,uint32_t seed){
  // 只比较两个方向的应变。等比缩小不会让表面进入受压状态。
  const float strain=(m.across-m.along)/(m.along+m.across);
  const float compressed=smooth(.055f,.23f,strain);
  const float taut=smooth(.015f,.20f,-strain);
  // 受拉时仍保留部分细沟。局部等比缩放的幅度已在最终位移中计算。
  const float retention=1-.56f*taut;
  const float d=step/m.scale(),axial=step/m.along;
  const float gathered=compressed*smooth(7,25,p.x)*(1-smooth(32,46,p.x));
  const float roll=surface_field(p*.081f,seed+31);
  float main=(.006f+.010f*shaft+.049f*lower)*retention*roll*band(d,4);
  // 只在靠近末端且实际收拢的区域出现宽褶，普通伸展状态保留细小分支。
  if(gathered>0)main+=.132f*gathered*skin_furrows({p.x,p.y*.48f,p.z*.55f},axial,.69f,seed+43);
  if(lower>0)main+=.108f*lower*skin_furrows(p,d,.56f,seed+48);
  // 加深已有的短沟，位置和密度不变。
  const float depth=(.012f+.034f*shaft+.046f*lower+.040f*gathered)*retention;
  return {main,depth*skin_furrows(p,d,density,seed+53)};
}
// 在基型的纵向坐标上插值。相邻段共享切线，游离缘不会在控制点处折断。
Vec3 rim_point(const GraftFrame &frame,float t){
  const auto &r=frame.rim;
  if(t<=r.front().x)return r.front();
  if(t>=r.back().x)return r.back();
  size_t i=1;
  while(t>r[i].x)++i;
  const auto a=r[i-1],b=r[i],l=r[i>1?i-2:0],h=r[std::min(i+1,r.size()-1)];
  const float span=b.x-a.x,s=(t-a.x)/span;
  return a+(b-a)*(s*s*(3-2*s))+(b-l)*(s*(1-s)*(1-s)*span/(b.x-l.x))-
         (h-a)*(s*s*(1-s)*span/(h.x-a.x));
}
struct FemaleRegions {
  float outer=0,inner=0,hood=0,glans=0;
  Vec3 from_rim{};
};
FemaleRegions female_regions(const GraftFrame &frame,Vec3 q,const GraftPoint &m){
  const bool gp=frame.kind==GraftKind::golden_palace;
  const float t=q.x,x=std::abs(q.y);
  FemaleRegions r;
  // 真实面组优先。官方附件的 Hip 共用一个槽，在基型上估计外侧和前端过渡。
  if(m.layers.x<0||!gp){
    r.glans=smooth(0,1,m.layers.z);
    const float skin=1-r.glans;
    const float outer=gp?smooth(4,8,x):smooth(2.25f,3.85f,x);
    const float hood=gp?smooth(44,52,t):smooth(34,38.5f,t);
    r.outer=skin*outer;
    r.hood=skin*(1-outer)*hood;
    r.inner=skin*(1-outer)*(1-hood);
  }else{
    // 交界处一起平滑并归一化，保证两层相接时不会凭空混入第三个区域。
    const auto [outer,hood,glans]=m.layers;
    const float a=smooth(0,1,outer),b=smooth(0,1,hood),c=smooth(0,1,glans);
    const float inner=smooth(0,1,1-outer-hood-glans),sum=a+b+c+inner;
    r.outer=a/sum;r.hood=b/sum;r.glans=c/sum;r.inner=inner/sum;
  }
  if(r.inner>0){
    const auto edge=rim_point(frame,t);
    r.from_rim=Vec3{t,x,q.z}-edge;
    const float distance=length(r.from_rim);
    // 靠近中线的接触面和向内回折处平滑退出。距离只约束薄褶，不压低外侧。
    r.inner*=smooth(.03f,gp?1.9f:.65f,x)*(1-smooth(1.6f,gp?5.4f:4.2f,distance));
  }
  if(!gp){
    r.outer*=1-smooth(2.f,8.5f,q.z);
    r.hood*=(1-smooth(-2.7f,.15f,q.z))*(1-smooth(44,50,t));
  }
  return r;
}

// 局部坐标已按分区的长轴压缩。texture-statistics 的四个倍频程中，
// 16–32 px 的平均能量最大。用连续的宽褶承载短沟和细碎起伏，避免
// 整片都由等宽的胞元边界主导。毫米尺度沿用附件的造型尺度。
float folded_surface(Vec3 p,float step,float density,uint32_t seed){
  const float d=step*density;
  const float broad=band(d,.60f);
  if(!(density>0)||!broad)return 0;
  p=p*density;
  // 两种尺度的偏转产生局部折返。步长只控制各层振幅，不改变路径。
  const float bend=surface_field(p*.28f,seed);
  const float drift=surface_field(p*.63f,seed+1);
  const float detail=surface_field(p*1.35f,seed+2);
  const Vec3 q{1.21f*p.x+.86f*bend+.081f*detail,.44f*p.y-.21f*p.x+.21f*drift,.69f*p.z+.17f*bend};
  const float roll=surface_field(q,seed+3);
  const float cover=smooth(-.54f,.55f,drift+.27f*bend);
  float h=broad*(.52f+.37f*cover)*roll;
  if(const float weight=band(d,.30f)){
    // 沟底圆钝，宽度随位置变化。次级斜纹只在局部穿过主褶。
    const float cut=bell((roll+.24f)/(.33f+.09f*detail));
    h+=weight*(.11f*detail-.42f*cover*cut);
  }
  if(const float weight=band(d,.16f)){
    const Vec3 side{p.x*.60f-.36f*p.z,1.96f*p.y+.50f*p.x+1.09f*drift,p.z*1.35f};
    const float fine=surface_field(side,seed+4);
    h+=weight*(.36f-.23f*cover)*fine;
  }
  if(const float weight=band(d,.08f)){
    // 颗粒随褶肩偏转，在交汇处疏密变化，避免连续的等距点阵。
    const Vec3 dots{p.x*8.1f+detail,p.y*13.8f+2.3f*roll,p.z*10.f+1.9f*drift};
    const float grain=surface_field(dots,seed+5);
    h+=weight*(.036f*grain+.09f*(1-cover)*smooth(.30f,.83f,grain));
  }
  return h;
}

Folds female_folds(Vec3 q,const FemaleRegions &r,float d,float density,uint32_t seed,const Profile &p){
  float main=0,small=0;
  if(r.outer>0){
    // 外侧宽缓起伏上散布短沟，保留原有体积和皮肤纹理。
    const float roll=surface_field({q.x*.078f,q.y*.14f,q.z*.11f},seed+67);
    main+=r.outer*float(p.labia_majora_relief_um)*band(d,3.6f)*roll;
    const Vec3 outer{.96f*q.x,q.y-.18f*q.x,.94f*q.z};
    small+=r.outer*float(p.labia_majora_furrows_um)*folded_surface(outer,d,density,seed+73);
  }
  if(r.inner>0){
    // 游离缘沿原曲线产生不等长起伏，侧面短褶沿局部横截面延伸。两侧不镜像复制。
    const auto key=seed+(q.y<0?83u:137u);
    const float radius=std::abs(float(p.labia_minora_rim_width_mm));
    const float drift=detail_field(.23f*q.x,1.25f,key);
    const float turn=detail_field(.51f*q.x+.32f*drift,2.65f,key+1);
    if(radius>0){
      const float rim=bell(length(r.from_rim)/radius);
      const float shape=.56f*drift+.30f*turn+
        .14f*band(d,.48f)*detail_field(1.06f*q.x+.28f*turn,3.1f,key+2);
      main+=r.inner*float(p.labia_minora_rim_um)*rim*band(d,std::min(1.6f,radius))*shape;
    }
    const Vec3 local{q.x+.28f*drift+.18f*turn,.52f*r.from_rim.y,.46f*r.from_rim.z};
    small+=r.inner*float(p.labia_minora_folds_um)*folded_surface(local,d,density,key+3);
  }
  if(r.hood>0){
    // 顺着前端包皮的弧度取样，不把短褶延伸到被覆盖的另一层。
    const Vec3 arch{q.x+.12f*q.y*q.y,.64f*q.y,.74f*q.z};
    const float fold=.65f*folded_surface(arch,d,.68f,seed+92)+
                     .35f*band(d,1.8f)*surface_field(arch*.31f,seed+98);
    main+=r.hood*float(p.clitoral_hood_folds_um)*fold;
  }
  if(r.glans>0&&density>0){
    const float weight=band(d*density,.54f);
    if(weight>0)small+=r.glans*float(p.clitoral_glans_relief_um)*weight*surface_field(q*(1.08f*density),seed+103);
  }
  return {.001f*main,.001f*small};
}

// 皮肤镜可见的细小色差只传给材质。毛细血管的颜色和反光不能用来推算表面高度。
// 较宽的浅表起伏可以影响着色，反向没有依赖关系。
ir::Vec2 surface_appearance(Vec3 q,float d,float mask,bool male,uint32_t seed,
                            float vessel,float main,float small,const Profile &p){
  if(!p.genital_pigment&&!p.genital_roughness)return {};
  const float variation=surface_field(q*.13f,seed+109)*band(d,4.3f);
  const float fine=surface_field(q*.28f,seed+174)*band(d,2.4f);
  float pigment=.025f*variation+(male?.082f:.025f)*vessel-.20f*main-.14f*small;
  float roughness=.013f*fine-(male?.029f:.009f)*vessel+.085f*main+.15f*small;
  if(d<.19f){
    const float speckle=surface_field(q*1.86f,seed+207);
    const float tint=surface_field(q*.63f,seed+269)+.11f*speckle;
    pigment+=band(d,.21f)*(.018f*bell(tint/.14f)*smooth(-.38f,.53f,variation)-.009f*speckle);
    roughness+=band(d,.17f)*.006f*speckle;
  }
  return {pigment*mask*float(p.genital_pigment),roughness*mask*float(p.genital_roughness)};
}
}
GraftPattern::GraftPattern(const GraftFrame &frame,const Profile &p):frame_(frame){
  if(!p.genital_mode||frame.kind==GraftKind::none){frame_.kind=GraftKind::none;return;}
  seed_=mix_bits(uint32_t(int32_t(std::round(std::fmod(p.genital_seed,1.e8))))+0xb7c85u+uint32_t(frame.kind)*779);
  const bool male=frame.kind==GraftKind::g8_male;
  for(unsigned i=0;i<paths_.size();++i){
    auto r=[&](unsigned k){return random01(seed_+17*i+k);};
    const float centre=male?(int(i)-1)*21.f:(i==0?-11.f:11.f);
    paths_[i]={centre+(r(0)-.5f)*5,6.28f*r(1),.18f*(r(2)-.5f),
               (male?1.f:13.f)+10*r(3),11+9*r(4),r(5)>.5f?1.f:-1.f,
               (.82f+.32f*r(6))*(male&&i==1?1.85f:1.16f)};
  }
  // 取振幅的保守上界，只扩大涉及附件的基面。用户倍率不截断。
  // 短褶有四层，叠加时可能超过单层的振幅。包皮主褶中也包含这一组。
  const double main=male?.21:.001*std::max({1.2*std::abs(p.labia_majora_relief_um),1.2*std::abs(p.labia_minora_rim_um),
                                           1.6*std::abs(p.clitoral_hood_folds_um)});
  const double fine=male?.10:.001*std::max({1.8*std::abs(p.labia_majora_furrows_um),1.8*std::abs(p.labia_minora_folds_um),
                                           1.2*std::abs(p.clitoral_glans_relief_um)});
  margin_=float(std::abs(p.strength)*((male?.24:.012)*std::abs(p.genital_veins)+
    main*std::abs(p.genital_folds)+fine*std::abs(p.genital_mid_folds)));
}
float GraftPattern::vessels(float u,float t,float step,float width)const{
  if(!(width>0))return 0;
  float result=0;
  const int count=frame_.kind==GraftKind::g8_male?3:2;
  for(int i=0;i<count;++i){
    const auto &v=paths_[i];
    const float bend=detail_field(.048f*t,v.phase,seed_+i);
    const float fine=detail_field(.119f*t,v.phase,seed_+17+i);
    const float x=u-(v.centre+v.drift*t+1.02f*bend+.14f*fine);
    const float w=width*v.width*(1+.12f*bend);
    auto ridge=[&](float offset,float radius){
      return band(step,radius)*(.62f*bell(offset/radius)+.38f*bell(offset/(1.84f*radius)));
    };
    // 支线从母线切向出发，在接点平滑汇合，避免叠出凸结。
    float h=ridge(x,w);
    for(float sign:{-1.f,1.f}){
      const float q=(t-v.branch-sign*5)/v.extent;
      if(q<=0||q>=1)continue;
      const float offset=sign*v.side*q*q*(10-4*q);
      const float taper=smooth(0,.32f,q)*(1-smooth(.44f,1,q));
      h+=(1-h)*.51f*taper*ridge(x-offset,w*(.42f+.34f*taper));
    }
    result=std::max(result,h);
  }
  return result;
}

GraftSample GraftPattern::sample(Vec3 rest_mm,float step,const GraftPoint &m,const Profile &p)const{
  if(!*this||m.weight<=0||m.along<=0||m.across<=0)return {};
  const auto delta=rest_mm-frame_.origin;
  const float x=dot(delta,frame_.across),t=dot(delta,frame_.along),z=dot(delta,cross(frame_.along,frame_.across));
  const float side=std::abs(x);
  const bool male=frame_.kind==GraftKind::g8_male;
  const Vec3 q{t,x,z};
  FemaleRegions regions;
  float mask=1,vascular=0,u=x,shaft=0,lower=0;
  if(male){
    // 以静止面周向弧长定位纵向路径，角度的断点位于无血管的背侧。
    shaft=smooth(-15,-3,t)*(1-smooth(22,38,t));
    lower=(1-smooth(-31,-18,z))*(1-smooth(0,11,t));
    mask=1-smooth(43,58,t);
    vascular=shaft*smooth(-14,-3,z);
    if(vascular>0)u=19.f*std::atan2(x,z);
  }else{
    regions=female_regions(frame_,q,m);
    mask=smooth(-18,-6,t)*(1-smooth(49,70,t))*(1-smooth(16,26,side));
    vascular=regions.outer*smooth(-5,12,t)*(1-smooth(38,60,t));
  }
  mask*=smooth(0,1,m.weight);
  if(mask<=0)return {};

  // 坐标只来自基型。局部拉伸改变物理高度和可分辨频带，不重排路径、分支或短褶。
  const float scale=m.scale(),d=step/scale;
  const float vein=vascular>0?vessels(u,t,step/m.across,std::abs(float(p.genital_vein_width)))*vascular:0;
  const float density=std::abs(float(p.genital_fold_density));
  const auto [main,creases]=male?male_folds(q,shaft,lower,m,step,density,seed_):female_folds(q,regions,d,density,seed_,p);
  // 隆起处的短沟逐渐变浅，避免形成横切血管的深槽。窄的表皮纹理仍连续通过。
  const float small=creases*(1-(male?.59f:.29f)*smooth(.08f,.84f,vein));
  const float height=vein*(male?.225f:.010f)*float(p.genital_veins)+
    main*float(p.genital_folds)+small*float(p.genital_mid_folds);
  auto tint=surface_appearance(q,d,mask,male,seed_,vein,main,small,p);
  float skin=1;
  if(!male){
    // 原有外表面沟槽在薄褶上减弱。局部色差、反光只写材质通道。
    skin=std::lerp(1.f,.32f*regions.outer+.18f*regions.inner+.15f*regions.hood+.06f*regions.glans,mask);
    const float common=regions.outer+regions.hood;
    tint.x*=common+regions.glans+regions.inner*float(p.labia_minora_pigment);
    tint.y*=common+regions.inner+regions.glans*float(p.clitoral_glans_roughness);
  }
  return {height*scale*mask,tint,skin};
}
}
