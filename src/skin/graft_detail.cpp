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
  if(kind==GraftKind::none||group>=mesh.polygon_groups.size()||slot>=mesh.material_slots.size())return none;
  // Golden Palace 的阴道内壁使用独立材质，所在面原本不参与皮肤分区。
  if(kind==GraftKind::golden_palace&&mesh.material_slots[slot]=="GP_Vagina")return vagina;
  // 2254 的前端有两个夹在同一连续曲面里的异材质面。只补这两个源面，保留同槽的其它分区。
  if(kind==GraftKind::golden_palace&&mesh.polygon_groups[group]=="Clitoris"&&
     mesh.material_slots[slot]=="GP_Rectum"&&(id==2227||id==2228))return hood;
  if(zone==Zone::none)return none;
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
  // 同属 Hip 的 GP_Torso 等外围面不能跟随中央褶皱倍率。
  if(name=="Hip")return pelvis;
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
    case GraftArea::minora:case GraftArea::pelvis:return {};
    case GraftArea::hood:return {0,1,0};
    case GraftArea::glans:return {0,0,1};
    // 入口两侧使用同一套外皮权重。内壁改由有符号的曲面距离控制。
    case GraftArea::vagina:return {};
    default:return {-1,0,0};
  }
}

GraftPoint graft_midpoint(const GraftPoint &a,const GraftPoint &b){
  // 到保护边的距离始终线性插值，包括权重为零的另一端。
  const float edge=(a.edge_mm+b.edge_mm)*.5f;
  const float pelvis=(a.pelvis_mm+b.pelvis_mm)*.5f;
  const float inverse=(a.inverse_clearance+b.inverse_clearance)*.5f;
  // 共边的分区和伸缩未定义。按有效覆盖量插值，使同一点经不同路径二分后结果相同。
  if(a.weight==b.weight)
    return {.5f*(a.along+b.along),.5f*(a.across+b.across),a.weight,(a.layers+b.layers)*.5f,(a.inner+b.inner)*.5f,edge,pelvis,inverse};
  const float sum=a.weight+b.weight;
  const float x=a.weight/sum,y=b.weight/sum;
  return {x*a.along+y*b.along,x*a.across+y*b.across,.5f*sum,a.layers*x+b.layers*y,a.inner*x+b.inner*y,edge,pelvis,inverse};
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
  float stretch=0,pebble=0,junction=0,vestibule=0;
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
  // 大阴唇到小阴唇的过渡带、前庭和外阴皮肤的个体差异各自独立取样。
  const float layered=m.layers.x<0?1.f:std::clamp(r.outer+r.inner,0.f,1.f);
  const float span=gp?smooth(-3.f,6.f,t)*(1-smooth(49.f,62.f,t))
                     :smooth(-2.f,6.f,t)*(1-smooth(32.f,43.f,t));
  const float lateral=gp?smooth(2.2f,4.2f,x)*(1-smooth(7.2f,11.5f,x))
                        :smooth(.8f,1.6f,x)*(1-smooth(2.6f,4.4f,x));
  r.stretch=lateral*span*layered;
  const float pebbleBand=gp?smooth(3.f,6.f,x)*(1-smooth(14.f,21.f,x))
                           :smooth(1.2f,2.4f,x)*(1-smooth(6.f,10.f,x));
  r.pebble=pebbleBand*span*layered;
  if(gp){
    const float dx=t-15.2f, distance=std::sqrt(dx*dx+x*x);
    r.vestibule=(1-smooth(8.5f,16.f,distance))*smooth(1.6f,3.4f,distance)*layered;
  }
  r.junction=r.hood*smooth(40.f,47.f,t)*(1-smooth(64.f,72.f,t))*(1-smooth(2.2f,5.2f,x));
  if(!gp){
    // G8 的深层面组在基型上不参与外皮定位，浅表附加纹理随深度一起退出。
    const float depth=1-smooth(2.f,8.5f,q.z);
    r.stretch*=depth;r.pebble*=depth;r.junction*=depth;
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

// 大小阴唇之间受牵拉的表皮：细褶沿局部张力方向拉长，再由多层噪声扭曲。
float stretch_skin(Vec3 q,float d,uint32_t seed){
  const float broad=band(d,1.9f);
  if(!broad)return 0;
  const float warp=surface_field(q*.23f,seed+11);
  const float drift=surface_field(q*.57f,seed+12);
  const float fine=surface_field(q*1.37f,seed+13);
  const float patch=smooth(-.48f,.42f,surface_field(q*.17f,seed+14)+.25f*warp);
  const Vec3 line{
    q.x*.31f+.88f*warp+.26f*drift,
    q.y*1.06f-.52f*warp+.24f*drift+.08f*fine,
    q.z*.58f+.34f*warp
  };
  const float fibre=surface_field(line,seed+15);
  const float crease=bell((fibre+.10f)/(.34f+.14f*drift));
  float h=broad*(.36f*fibre*(.45f+.55f*patch)+.22f*crease*(.30f+.70f*patch));
  if(const float w=band(d,.62f))h+=w*.12f*fine*patch;
  return h;
}

// 阴道口外侧前庭的向心收束：放射状褶线与斜向牵拉混合，避免规则同心环。
float gathered_skin(Vec3 q,float d,uint32_t seed){
  const float broad=band(d,2.f);
  if(!broad)return 0;
  const float dx=q.x-15.2f,dy=q.y;
  const float r=std::sqrt(dx*dx+dy*dy)+.001f;
  const float ux=dx/r,uy=dy/r;
  const float swirl=surface_field({ux*1.35f,uy*1.35f,r*.17f},seed+21);
  const float pull=surface_field({ux*2.2f,uy*2.2f,r*.29f},seed+22);
  const float angle=swirl*1.1f;
  const float cs=std::cos(angle),sn=std::sin(angle);
  const float rx=ux*cs-uy*sn,ry=uy*cs+ux*sn;
  const float gather=surface_field({rx*3.45f+.45f*pull,ry*3.45f-.35f*swirl,r*.24f+.55f*pull},seed+23);
  const float cross=surface_field({ux*1.7f,uy*1.7f,r*.63f+.7f*swirl},seed+24);
  float h=broad*(.38f*gather+.22f*pull*(1-smooth(-.1f,.6f,gather)));
  if(const float w=band(d,1.05f))
    h-=w*.18f*bell((gather+.08f)/(.36f+.12f*cross))*(.55f+.45f*smooth(-.4f,.5f,pull));
  if(const float w=band(d,.60f))h+=w*.09f*cross;
  return h;
}

// 成片出现、强弱不均的毛囊性小隆起。随中型褶皱密度和采样精度淡出。
float pebbled_skin(Vec3 q,float d,float density,uint32_t seed){
  if(!(density>0))return 0;
  const float e=d*density;
  const float broad=band(e,.60f);
  if(!broad)return 0;
  const float patch=surface_field(q*.19f,seed+41);
  const float patch2=surface_field(q*.43f,seed+42);
  const float cover=smooth(-.02f,.46f,patch+.32f*patch2);
  if(!cover)return 0;
  const Vec3 p{q.x*1.62f+.55f*patch,q.y*1.84f+.38f*patch2,q.z*1.35f+.30f*patch};
  const float lump=surface_field(p,seed+43);
  const float fine=surface_field(p*2.17f,seed+44);
  float h=broad*cover*(.30f*smooth(.14f,.68f,lump)+.10f*lump*smooth(-.15f,.55f,fine));
  if(const float w=band(e,.19f))h+=w*cover*.045f*fine;
  return h;
}

// 阴蒂上方支点附近的分束牵拉褶。
float junction_skin(Vec3 q,float d,uint32_t seed){
  const float broad=band(d,2.2f);
  if(!broad)return 0;
  const float warp=surface_field({q.x*.21f,q.y*.29f,q.z*.24f},seed+51);
  const float drift=surface_field({q.x*.53f,q.y*.61f,q.z*.47f},seed+52);
  const float dx=q.x-47.f,dy=q.y;
  const float r=std::sqrt(dx*dx+dy*dy)+.001f;
  const float ux=dx/r,uy=dy/r;
  const float twist=surface_field({ux*1.15f,uy*1.15f,r*.18f},seed+53);
  const float ca=std::cos(twist*.9f),sa=std::sin(twist*.9f);
  const float rx=ux*ca-uy*sa,ry=uy*ca+ux*sa;
  const float fan=surface_field({rx*3.15f+.55f*drift,ry*3.15f-.45f*warp,r*.25f+.65f*drift},seed+54);
  const float cut=bell((fan+.08f)/(.36f+.13f*warp));
  float h=broad*(.44f*fan-.26f*cut*(.45f+.55f*smooth(-.35f,.5f,drift)));
  if(const float w=band(d,.62f))h+=w*.16f*surface_field({q.x*.78f,q.y*1.06f,q.z*.86f},seed+55);
  return h;
}

// 使用基型毫米空间的三维单元。褶皱越过侧壁接缝、折返和封闭端时不需要切换 UV 或极角。
struct WallCell {float ridge,cap;};
WallCell wall_cell(Vec3 p,uint32_t seed,float sharpness){
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=int(std::floor(p.z));
  const Vec3 q{p.x-x,p.y-y,p.z-z};
  float a=10,b=10,c=10;
  auto visit=[&](int i,int j,int k){
    const auto h=mix_bits(seed+uint32_t(x+i)*0x8da6b343u+uint32_t(y+j)*0xd8163841u+uint32_t(z+k)*0xcb1ab31fu);
    const Vec3 delta{i+.14f+float(h&1023)*.000704f-q.x,
                     j+.14f+float((h>>10)&1023)*.000704f-q.y,
                     k+.14f+float((h>>20)&1023)*.000704f-q.z};
    const float d=dot(delta,delta);
    if(d<a){c=b;b=a;a=d;}
    else if(d<b){c=b;b=d;}
    else c=std::min(c,d);
  };
  for(int k=-1;k<=1;++k)for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i)visit(i,j,k);
  // 最远的候选可能跨过相邻晶格。仅展开能进入前三的邻格。
  if(c>1.139f*1.139f)
    for(int k=-2;k<=2;++k)for(int j=-2;j<=2;++j)for(int i=-2;i<=2;++i)
      if(std::abs(i)==2||std::abs(j)==2||std::abs(k)==2)visit(i,j,k);
  const float centre=std::sqrt(a+.055f);
  const float w=std::min(1.f,std::exp((centre-std::sqrt(b+.055f))*sharpness)+
                             std::exp((centre-std::sqrt(c+.055f))*sharpness));
  const float edge=4*w/((1+w)*(1+w));
  return {edge,std::sqrt(std::max(0.f,1-1.22f*a)*(1.01f-.88f*edge))};
}

struct WallBand {
  double width_mm,height_um,net,pleat,sac;
  bool macro=false;
  double extent()const{
    if(!width_mm)return 0;
    return std::abs(height_um)*std::max({std::abs(net),std::abs(pleat),std::abs(sac)});
  }
  float sample(Vec3 q,float step,float variation,uint32_t seed)const{
    const float width=std::abs(float(width_mm));
    if(!(width>0)||!height_um||step>=.32f*width||!(net||pleat||sac))return 0;
    const float d=step/width;
    const float resolved=1-smooth(.085f,.32f,d),fine=1-smooth(.043f,.15f,d);
    const auto p=q*(1/width);
    const float a=surface_field(p*.29f,seed),b=surface_field(p*.37f,seed+1);
    const float v=surface_field(p*.55f,seed+2),w=surface_field(p*.63f,seed+3);
    // 大片区域在三种形态间缓变。三个增益在线性混合后单独起效，关闭某一种不会放大其余两种。
    const float n=std::exp(3.1f*a),l=std::exp(3.1f*b),s=std::exp(-2.25f*(a+b));
    const float sum=n+l+s;
    auto weight=[&](float x){return std::lerp(1.f/3,x/sum,variation);};
    const float drift=fine*.036f*surface_field(p*1.76f,seed+4);
    const Vec3 warped{p.x+.24f*a+.15f*v+drift,p.y+.30f*b-.13f*w-drift,
                      p.z+.32f*v+.16f*w+drift};
    // 网脊的三个近邻在交点处平滑汇合。囊顶采用更宽的圆肩，褶沿由同一弯曲场牵引。
    const float sharpness=macro?4.6f+2.1f*fine+.8f*v:5.6f+3.8f*fine+1.3f*v;
    const auto cell=wall_cell({warped.x,warped.y,.86f*warped.z},seed+5,sharpness);
    const float t=6.2831853f*(warped.z+.28f*warped.x-.13f*warped.y+.19f*b);
    const float wave=std::cos(t+.47f*std::sin(t+.8f*a));
    const float roll=std::sqrt(.51f+.5f*wave);
    const float lip=.5f+.5f*std::cos(2*t+.7f+1.3f*w);
    const float mesh=.91f*cell.ridge+.22f*roll-.13f;
    const float pleats=.92f*roll+.22f*fine*lip-.16f*cell.ridge;
    const float bulb=1.18f*cell.cap+.08f*roll-.12f;
    const float nw=float(net)*weight(n),lw=float(pleat)*weight(l),sw=float(sac)*weight(s);
    float h=nw*mesh+lw*pleats+sw*bulb;
    // 大褶用较宽的肩部，并按各形态自身的权重扣除基线。关闭本层时无残留偏移。
    if(macro)h=2.35f*h-.20f*(nw+lw+sw);
    const float patch=1+.26f*variation*w;
    return float(height_um)*resolved*patch*h;
  }
};
struct WallBands {
  WallBand cm,mm,micro,grain;
  explicit WallBands(const Profile &p):
    cm{10*p.wall_cm_width,p.vaginal_folds_um,p.wall_cm_net,p.wall_cm_pleat,p.wall_cm_sac,true},
    mm{p.genital_fold_density?p.wall_mm_width/p.genital_fold_density:0,p.vaginal_wrinkles_um,
       p.wall_mm_net,p.wall_mm_pleat,p.wall_mm_sac},
    micro{.001*p.wall_micro_width_um,p.wall_micro_height_um,p.wall_micro_net,p.wall_micro_pleat,p.wall_micro_sac},
    grain{.001*p.wall_grain_width_um,p.wall_grain_height_um,p.wall_grain_net,p.wall_grain_pleat,p.wall_grain_sac}{}
};
// 入口前后共享同一混合场。曲面距离限制连通范围，局部横截面再剔除远侧骨盆和两端。
float wall_mix(Vec3 q,const GraftPoint &m,const Profile &p){
  const float core=smooth(0,1,m.inner);
  if(core==1||m.edge_mm<=.8f||p.wall_outer_mix==0)return core;
  const float edge=smooth(.8f,.8f+std::max(.25f,std::abs(float(p.wall_fade_mm))),m.edge_mm);
  const float central=(1-smooth(5.5f,12.f,std::abs(q.y)))*smooth(-1.f,5.f,q.x)*(1-smooth(54.f,70.f,q.x));
  const float outward=1-.52f*smooth(0,5.5f,-m.inner);
  return std::lerp(std::clamp(float(p.wall_outer_mix),0.f,1.f)*edge*central*outward,1.f,core);
}
struct InnerFolds {float main=0,small=0,micro=0;};
InnerFolds inner_folds(Vec3 q,float d,float core,uint32_t seed,const Profile &p){
  const float strength=.001f*float(p.wall_strength);
  if(!strength)return {};
  const WallBands bands(p);
  const float variation=float(p.wall_variation);
  const float tube=core*smooth(4.f,17.f,q.z)*(1-smooth(70.f,84.f,q.z));
  const float end=smooth(70.f,82.f,q.z);
  const float dx=q.y-.4f,dy=q.x-(15.f+4.2f*end);
  const float r=std::sqrt(dx*dx+dy*dy+1.f);
  const float intro=(1-smooth(9.f,18.f,q.z))*(1-smooth(9.f,17.f,r));
  // 越出入口越浅，大褶先减弱。微米层仍沿同一坐标延续到外缘。
  float main=(.09f+.91f*tube)*bands.cm.sample(q,d,variation,seed);
  if((intro||end)&&d<2.4f){
    const float warp=surface_field(q*.215f,seed+60);
    const auto ray=Vec3{dx/r,dy/r,0};
    const float radial=surface_field({ray.x*2.95f+.48f*warp,ray.y*2.95f-.33f*warp,.3f*r+.15f*q.z},seed+61);
    main+=band(d,2.6f)*radial*(intro*(.5f+.5f*core)*float(p.vaginal_introitus_um)+end*smooth(1.f,3.2f,r)*float(p.cervical_folds_um));
  }
  const float small=(.48f+.52f*core)*bands.mm.sample(q,d,variation,seed+100);
  const float micro=bands.micro.sample(q,d,variation,seed+200)+bands.grain.sample(q,d,variation,seed+300);
  return {strength*main,strength*small,strength*micro};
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
  // 大、小阴唇过渡带的拉伸纹理，前庭向阴道口的向心收束，阴蒂上方支点牵拉和成片毛囊性小隆。
  if(r.stretch>0)main+=r.stretch*float(p.labia_stretch_um)*stretch_skin(q,d,seed+151);
  if(r.junction>0)main+=r.junction*float(p.clitoral_junction_um)*junction_skin(q,d,seed+157);
  if(r.vestibule>0)main+=r.vestibule*float(p.vaginal_introitus_um)*.24f*gathered_skin(q,d,seed+163);
  if(r.pebble>0)small+=r.pebble*float(p.labia_pebble_um)*pebbled_skin(q,d,density,seed+167);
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
  wall_seed_=mix_bits(uint32_t(int32_t(std::round(std::fmod(p.wall_seed,1.e8))))+0x716c2u);
  const bool male=frame.kind==GraftKind::g8_male;
  const bool gp=frame.kind==GraftKind::golden_palace;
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
                                            1.6*std::abs(p.clitoral_hood_folds_um),.8*std::abs(p.labia_stretch_um),
                                            1.0*std::abs(p.clitoral_junction_um),.25*std::abs(p.vaginal_introitus_um)});
  const double fine=male?.10:.001*std::max({1.8*std::abs(p.labia_majora_furrows_um),1.8*std::abs(p.labia_minora_folds_um),
                                            1.2*std::abs(p.clitoral_glans_relief_um),.8*std::abs(p.labia_pebble_um)});
  margin_=float(std::abs(p.strength)*((male?.24:.012)*std::abs(p.genital_veins)+
    main*std::abs(p.genital_folds)+fine*std::abs(p.genital_mid_folds)));
  if(gp){
    const WallBands bands(p);
    const double v=std::abs(p.wall_variation);
    const double bound=1.2*(1+.26*v)*(v<=1&&p.wall_variation>=0?1:std::abs(1-p.wall_variation)+v);
    const double ends=std::abs(p.vaginal_introitus_um)+std::abs(p.cervical_folds_um);
    wall_margin_=float(.001*std::abs(p.strength*p.wall_strength)*
      (std::abs(p.genital_folds)*(ends+2.1*bound*bands.cm.extent())+
       bound*(bands.mm.extent()*std::abs(p.genital_mid_folds)+bands.micro.extent()+bands.grain.extent())));
    transition_margin_=float(.001*std::abs(p.strength*p.wall_strength)*std::clamp(p.wall_outer_mix,0.,1.)*
      (std::abs(p.genital_folds)*(.5*std::abs(p.vaginal_introitus_um)+.09*2.1*bound*bands.cm.extent())+
       bound*(.48*bands.mm.extent()*std::abs(p.genital_mid_folds)+bands.micro.extent()+bands.grain.extent())));
    pelvis_margin_=transition_margin_*std::max(1.f,std::abs(float(p.wall_pelvis_strength)));
  }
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
  const float inside=frame_.kind==GraftKind::golden_palace?wall_mix(q,m,p):0.f;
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
  const float density=std::abs(float(p.genital_fold_density));
  float vein=0,main=0,creases=0,micro=0,aperture=1;
  InnerFolds inner{};
  if(male){
    vein=vascular>0?vessels(u,t,step/m.across,std::abs(float(p.genital_vein_width)))*vascular:0;
    const auto f=male_folds(q,shaft,lower,m,step,density,seed_);
    main=f.main;creases=f.small;
  }else{
    Folds outer{};
    // 共边两侧的几何位移与一阶导数同时归零。湿膜、色素和外皮纹理仍连续通过。
    if(m.edge_mm>0){
      const float width=std::clamp(.5f*std::abs(float(p.wall_fade_mm)),1.5f,6.f);
      aperture=smooth(0,width,10.f*std::abs(m.inner));
    }
    if(inside<1){
      // 黏膜内侧没有外皮血管，过渡带逐渐淡出。
      vein=vascular>0?vessels(u,t,step/m.across,std::abs(float(p.genital_vein_width)))*vascular*(1-inside):0;
      outer=female_folds(q,regions,d,density,seed_,p);
    }
    if(inside>0)inner=inner_folds(q,d,smooth(0,1,m.inner),wall_seed_,p);
    main=std::lerp(outer.main,inner.main,inside);
    creases=std::lerp(outer.small,inner.small,inside);
    micro=inside*inner.micro;
  }
  // 隆起处的短沟逐渐变浅，避免形成横切血管的深槽。窄的表皮纹理仍连续通过。
  const float attenuation=1-(male?.59f:.29f)*smooth(.08f,.84f,vein);
  const float small=creases*attenuation;
  float height=vein*(male?.225f:.010f)*float(p.genital_veins)+
    main*float(p.genital_folds)+small*float(p.genital_mid_folds)+micro;
  // 只改变已经混入的有机褶皱。保留外皮、湿膜和色素，边界内侧一毫米渐入。
  if(inside>0&&m.pelvis_mm>0&&p.wall_pelvis_strength!=1){
    const float folds=inner.main*float(p.genital_folds)+inner.small*attenuation*float(p.genital_mid_folds)+inner.micro;
    height+=folds*inside*smooth(0,1,m.pelvis_mm)*float(p.wall_pelvis_strength-1);
  }
  auto tint=surface_appearance(q,d,mask,male,seed_,vein,main*(1-.92f*inside),small*(1-.7f*inside)+micro,p);
  float skin=1;
  if(!male){
    // 内壁用自己的微米层代替外皮纹理。局部色差、反光只写材质通道。
    const float outerSkin=.32f*regions.outer+.18f*regions.inner+.15f*regions.hood+.06f*regions.glans;
    const float common=regions.outer+regions.hood;
    const float tintX=common+regions.glans+regions.inner*float(p.labia_minora_pigment);
    const float tintY=common+regions.inner+regions.glans*float(p.clitoral_glans_roughness);
    skin=std::lerp(1.f,outerSkin*(1-inside),mask);
    const float innerTint=1-.4f*inside;
    tint.x*=std::lerp(tintX,1.f,inside)*innerTint;
    tint.y*=std::lerp(tintY,1.f,inside)*innerTint;
    if(inside>0&&p.wall_wetness){
      const float film=.15f+.036f*surface_field(q*.51f,wall_seed_+410)+.034f*smooth(.15f,1.8f,main);
      tint.y-=inside*mask*float(p.wall_wetness)*film;
    }
  }
  float displacement=height*scale*mask*aperture;
  if(m.inverse_clearance>0){
    // 预留全局倍率。低于一半安全高度时保持原振幅，之后以连续斜率逼近上限。
    const float ratio=std::abs(displacement*float(p.strength))*m.inverse_clearance;
    if(ratio>.5f)displacement*=(1-.25f/ratio)/ratio;
  }
  return {displacement,tint,skin};
}
}
