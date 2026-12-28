#include "skin/relief.h"
#include <numbers>

namespace dfv::skin {
namespace {
constexpr float tau=2*std::numbers::pi_v<float>;
float sq(float x){return x*x;}
float wave(float x){return std::sin(tau*x);}
float line(float x,float width){return sq(std::max(0.f,1-sq(x/width)));}
float periodic(float x){return x-std::floor(x+.5f);}
float band(float d,float size){return 1-smooth(.32f*size,.9f*size,d);}
float variation(float x){
  const float a=std::floor(x);
  return std::lerp(random01(uint32_t(int(a))),random01(uint32_t(int(a)+1)),smooth(0,1,x-a));
}

uint32_t cell(int x,int y,int z){
  return uint32_t(x)*0x8da6b343u^uint32_t(y)*0xd8163841u^uint32_t(z)*0xcb1ab31fu;
}
}
float surface_field(Vec3 p,uint32_t seed){
  // 将立方晶格分成四面体。只需四个角的梯度；在支撑半径处值和斜率都退到零。
  const float skew=(p.x+p.y+p.z)/3;
  const int i=int(std::floor(p.x+skew)),j=int(std::floor(p.y+skew)),k=int(std::floor(p.z+skew));
  const float offset=float(i+j+k)/6;
  const Vec3 d{p.x-i+offset,p.y-j+offset,p.z-k+offset};
  const int x=(d.x>=d.y)+(d.x>=d.z),y=(d.y>d.x)+(d.y>=d.z),z=3-x-y;
  auto corner=[&](int a,int b,int c,float shift){
    const Vec3 r{d.x-a+shift,d.y-b+shift,d.z-c+shift};
    const float t=.5f-dot(r,r);
    if(t<=0)return 0.f;
    const auto h=mix_bits(seed+cell(i+a,j+b,k+c));
    const auto plane=(h>>2)%3;
    const float s=plane==0?r.y:r.x,v=plane==2?r.y:r.z;
    return t*t*t*t*((h&1?s:-s)+(h&2?v:-v));
  };
  return 70.f*(corner(0,0,0,0)+corner(x==2,y==2,z==2,1.f/6)+corner(x>0,y>0,z>0,1.f/3)+corner(1,1,1,.5f));
}
namespace {
// 取最近、次近距离的差。按两粒种子的间距归一化会在次近种子切换时产生垂直断层。
float network(Vec3 p,float width){
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=int(std::floor(p.z));
  const Vec3 q{p.x-x,p.y-y,p.z-z};
  float a=10,b=10;
  auto visit=[&](int i,int j,int k){
    const uint32_t h=mix_bits(cell(x+i,y+j,z+k));
    const Vec3 delta={i+.12f+float(h&1023)*.000743f-q.x,
                      j+.12f+float((h>>10)&1023)*.000743f-q.y,
                      k+.12f+float((h>>20)&1023)*.000743f-q.z};
    const float r=dot(delta,delta);
    if(r<a){b=a;a=r;}
    else if(r<b)b=r;
  };
  for(int i=-1;i<=1;++i)for(int j=-1;j<=1;++j)for(int k=-1;k<=1;++k)visit(i,j,k);
  // 种子离晶格边界至少 0.119。只在第二圈有可能更近时扩展搜索，跨格仍连续。
  if(b>1.119f*1.119f)
    for(int i=-2;i<=2;++i)for(int j=-2;j<=2;++j)for(int k=-2;k<=2;++k)
      if(std::abs(i)==2||std::abs(j)==2||std::abs(k)==2)visit(i,j,k);
  const float distance=.62f*(std::sqrt(b)-std::sqrt(a));
  // 沟壁有宽缓的肩和较窄的深槽，避免主次沟在斜光下只形成一片浅灰。
  return .45f*line(distance,width)+.28f*line(distance,1.9f*width)+.27f*line(distance,.56f*width);
}
}
float skin_furrows(Vec3 p,float step,float density,uint32_t seed){
  if(!(density>0)||step*density>=.45f)return 0;
  // 只保留局部皮丘间的分叉，随组织走向断开。避免画出一根根独立的弧形刻线。
  const auto q=p*(.64f*density)+Vec3{random01(seed),random01(seed+1),random01(seed+2)}*24;
  const float patch=surface_field(q*.72f,seed+3);
  const float fade=band(step*density,.50f)*smooth(-.26f,.43f,patch);
  if(!fade)return 0;
  const float u=surface_field(q*1.14f,seed+4),v=surface_field(q*1.31f,seed+5);
  const auto offset=Vec3{u,v,patch}*.072f;
  const float width=.103f+.027f*u;
  return fade*(.14f-network(q+offset,width));
}
namespace {
// 在静止局部坐标中扭曲采样位置。晶格种子固定，改相机或姿势不会让纹路游动。
float noise(Vec3 p){
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=int(std::floor(p.z));
  const float a=smooth(0,1,p.x-x),b=smooth(0,1,p.y-y),c=smooth(0,1,p.z-z);
  auto row=[&](int j,int k){return std::lerp(random01(cell(x,j,k)),random01(cell(x+1,j,k)),a);};
  return 2*std::lerp(std::lerp(row(y,z),row(y+1,z),b),std::lerp(row(y,z+1),row(y+1,z+1),b),c)-1;
}
float noise(float a,float b,float seed){return noise({a,b,seed});}
Vec3 shift(const Profile &p){
  auto k=uint32_t(std::abs(p.seed));
  if(!k)return {};
  return {random01(k)*53,random01(k+110)*51,random01(k+320)*47};
}
struct Lines {
  Vec3 origin;
  double coarse,coarse_warp,fine,fine_warp,grain,grain_warp;
  Lines(const Profile &p,Zone zone=Zone::body):origin(shift(p)){
    if(zone==Zone::chest||zone==Zone::areola){
      coarse=p.chest_depth;coarse_warp=p.chest_warp;fine=p.chest_fine;fine_warp=p.chest_fine_warp;
      grain=p.chest_grain;grain_warp=p.chest_grain_warp;
    }else{
      coarse=p.coarse;coarse_warp=p.coarse_warp;fine=p.fine;fine_warp=p.fine_warp;
      grain=p.grain;grain_warp=p.grain_warp;
    }
  }
};
float grain(Vec3 p,float d,const Lines &profile){
  if(d>=.054f||profile.grain==0)return 0;
  float h=0;
  const float warp=float(profile.grain_warp);
  const float t=p.x*14.2f+p.y*8.4f-p.z*7.4f+warp*(.43f*noise(p*6.7f)+.18f*noise(p*16));
  h-=.0043f*band(d,.06f)*line(periodic(t),.185f)*(.65f+.5f*noise(p*4.6f));
  if(d<.026f)h-=.0021f*band(d,.029f)*network(p*28.f,.12f);
  if(d<.005f)h+=.00038f*band(d,.005f)*noise(p*185.f);
  return h*float(profile.grain);
}
// 外部附件的表皮采用稀疏分叉的细沟，不沿固定轴重复。
// 沟的间距和方向由局部场决定。中远景和近景沿用同一组特征。
float genital_surface(const Sample &s){
  const auto &p=s.profile;
  const auto pos=s.p+shift(p);
  const float d=s.d;
  if(d>=1.35f)return 0;
  const float soft=surface_field(pos*.39f,377);
  float h=.006f*band(d,1.5f)*soft*float(p.genital_depth);
  if(d>=.32f)return h;
  const float a=surface_field(pos*1.21f,147),b=surface_field(pos*1.76f,53);
  const Vec3 twist{a,b,soft};
  if(p.genital_depth){
    const auto q=pos+twist*(.087f*float(p.genital_warp));
    const float cut=network(q*1.03f,.147f);
    const float w=smooth(-.48f,.31f,a+.25f*soft);
    h+=float(p.genital_depth)*band(d,.35f)*(.0036f*b-.012f*cut*w);
  }
  if(d<.11f&&p.genital_fine){
    const auto q=pos+twist*(.052f*float(p.genital_fine_warp));
    const float f=surface_field(q*2.43f,196),g=surface_field(q*3.7f,27);
    h+=float(p.genital_fine)*band(d,.12f)*(.0036f*g-.011f*line(f,.21f)*smooth(-.58f,.46f,g+b));
  }
  if(d<.044f&&p.genital_grain){
    const auto q=pos+twist*(.021f*float(p.genital_grain_warp));
    h+=float(p.genital_grain)*band(d,.048f)*(.0031f*surface_field(q*9.1f,723)-.0021f*network(q*12.f,.15f));
  }
  return h;
}
float skin_lines(Vec3 p,float d,float strength,const Lines &profile){
  p=p+profile.origin;
  // 宽而浅的皮丘之间有较窄的主沟。主沟的分支不等长，细纹在另一个方向穿过。
  const float a=noise(p*.72f),b=noise(p*1.13f+Vec3{9,2,4}),c=noise(p*3.2f);
  const float e=noise(p*2.1f+Vec3{15,2,0}),q=noise(p*6.8f);
  const Vec3 warped=p+Vec3{a*.18f+.036f*e,b*.23f+.038f*c,.10f*(b-a)+.024f*(c-e)}*float(profile.coarse_warp);
  float h=0;
  if(d<.24f&&profile.coarse!=0){
    const float branch=network({warped.x*1.19f,warped.y*1.97f+.72f*warped.x,warped.z*1.83f},.113f+.025f*q);
    const float t=warped.x*.86f-warped.y*1.54f+warped.z*1.29f;
    const float u=warped.x*1.51f+warped.y*.31f-warped.z*.41f;
    const float first=line(periodic(t),.155f+.042f*b);
    const float second=line(periodic(u),.12f+.028f*a);
    const float furrow=first*(.16f+.58f*smooth(-.41f,.32f,e+.38f*q))+
      second*.48f*smooth(-.04f,.51f,c-.62f*b);
    const float pillow=.007f*(a+.63f*e)+.006f*(c+.58f*q)-.004f*std::cos(t*tau);
    h+=float(profile.coarse)*band(d,.26f)*(pillow-(.042f+.012f*a+.008f*q)*branch-.050f*furrow);
  }
  if(d<.09f&&profile.fine!=0){
    const float w=float(profile.fine_warp);
    const float f=p.x*2.16f-p.y*3.8f+p.z*3.41f+w*(.97f*a+.52f*e+.21f*q);
    const float g=p.x*4.85f-p.y*.89f-p.z*1.84f+w*(.86f*b+.31f*c+.20f*q);
    const float detail=(.24f+.58f*smooth(-.32f,.47f,c))*line(periodic(f),.174f+.05f*q)+
      .68f*smooth(-.27f,.50f,e)*line(periodic(g),.16f+.025f*b)+
      .57f*network((p+(warped-p)*(.7f*w))*5.1f,.109f);
    h-=float(profile.fine)*band(d,.105f)*.024f*detail;
  }
  return strength*h+grain(p,d,profile);
}

struct Chart {
  float u,v,volar;
  Vec3 origin;
};
Chart chart(const Sample &s,bool foot,bool digit){
  if(s.pad){
    const auto &h=*s.pad;
    const auto delta=s.p-h.origin;
    return {dot(delta,h.along),dot(delta,h.across),dot(s.normal,h.volar),h.origin};
  }
  const float x=std::abs(s.p.x),y=-s.p.y,z=s.p.z;
  const float nx=std::copysign(1.f,s.p.x)*s.normal.x;
  // G8 基型掌面向下、向内，手指沿斜向伸展。用最近的甲板岛定位每个指趾的纹心。
  Vec3 origin=foot?(digit?Vec3{225,0,0}:Vec3{241,-46,0}):Vec3{545,-24,1050};
  float nearest=1.e12f;
  if(digit)for(auto c:s.nail_centres){
    const Vec3 offset=s.p-c;const float r=dot(offset,offset);
    if(r<nearest){nearest=r;origin={std::abs(c.x),c.y,c.z};}
  }
  const float dx=x-origin.x,dy=y+origin.y,dz=z-origin.z;
  if(foot)return {.959f*dy+.283f*dx,.959f*dx-.283f*dy,-s.normal.z,origin};
  if(digit&&origin.y< -80.f)return {.69f*dy-.72f*dz,dx*.91f-.29f*(dy+dz),-.84f*nx-.40f*s.normal.z+.36f*s.normal.y,origin};
  return {.705f*dx-.709f*dz,dy-.105f*(dx-dz),-.709f*nx-.705f*s.normal.z,origin};
}
float nail(Zone zone,const Sample &s){
  const bool foot=zone==Zone::toenail;
  const auto [u,v,volar,origin]=chart(s,foot,true);
  const float width=foot?.285f:.19f;
  const auto &p=s.profile;
  const float t=v+shift(p).x+float(p.coarse_warp)*(.024f*wave(.13f*u+.12f*v)+.013f*wave(.07f*u-.31f*v));
  const float streak=t/width+.32f*variation(4.2f*t)+.17f*variation(2.6f*t+.06f*u);
  // 宽的纵嵴之上叠窄丝纹，游离缘有更明显的横向薄层。
  float h=(foot?.008f:.0045f)*band(s.d,width)*(.66f*wave(streak)+.34f*wave(t/(1.72f*width)+.028f*u))*(.45f+variation(t*6.7f));
  h*=float(p.coarse);
  h+=float(p.fine)*.0024f*band(s.d,.055f)*(variation(t*38+float(p.fine_warp)*.2f*wave(.14f*u+t))-.5f);
  h+=float(p.grain)*.0009f*band(s.d,.018f)*(variation(t*118+float(p.grain_warp)*.3f*wave(t*6))-.5f);
  const float edge=smooth(-.85f,-.23f,volar);
  h+=float(p.fine)*edge*.0026f*band(s.d,.072f)*wave((foot?s.p.z:.709f*std::abs(s.p.x)+.705f*s.p.z)*14+float(p.fine_warp)*.4f*wave(v*.37f));
  return h+.38f*grain(s.p,s.d,s.profile);
}
// 各层保存独立的沟形和覆盖范围。交叉处用强褶的截面替换下层，避免谷底相加。
struct Crease {
  float depth=0,cover=0,bank=0;
  bool filtered=false;
  void add(float x,float width,float amplitude,float envelope,float d,float occlusion=1){
    if(amplitude<=0||envelope<=0)return;
    // 整手取景时保留主褶位置和截面积，采样变稀时加宽、减浅，避免细沟时隐时现。
    if(filtered){
      const float radius=std::sqrt(width*width+1.4f*d*d);
      amplitude*=width/radius;
      width=radius;
    }
    const float t=std::abs(x)/width;
    if(t>2.6f)return;
    const float resolved=filtered?1.f:band(d,width);
    const float profile=.52f*line(t,1.27f)+.28f*line(t,.55f)+.20f*line(t,2.1f);
    depth=std::max(depth,amplitude*envelope*profile*resolved);
    const float mask=occlusion*smooth(0,.62f,envelope)*resolved;
    cover=std::max(cover,mask*(1-smooth(.18f,1.72f,t)));
    bank=std::max(bank,mask*line(t-1.34f,1.26f));
  }
  float exposed(float amount)const{return 1-cover*std::min(1.f,std::abs(amount));}
  float over(float lower,float amount)const{return lower*exposed(amount)-depth*amount;}
};
float fold_strength(const Sample &s){
  return float(s.profile.folds)*(1+1.15f*s.compression);
}
// 只按部位和用户种子取样。同一条褶线的参数沿全长不变，和视距、细分序号无关。
uint32_t hand_seed(const Sample &s,bool digit,bool ridges=false){
  const unsigned finger=digit?(s.pad?s.pad->digit:1u):0u;
  const auto global=mix_bits(uint32_t(int(s.profile.seed)));
  const auto local=ridges?mix_bits(uint32_t(int(s.profile.ridge_seed))+0xbb67ae85u):
                          mix_bits(uint32_t(int(s.profile.fold_seed))+0x6a09e667u);
  return mix_bits(global^local^mix_bits(finger+(s.p.x<0?16u:0u)));
}
uint32_t foot_seed(const Sample &s,bool digit,bool ridges=false){
  const unsigned toe=digit?(s.pad?s.pad->digit:1u):0u;
  const unsigned side=s.p.x<0?16u:0u;
  const auto local=ridges?mix_bits(uint32_t(int(s.profile.foot_ridge_seed))+0x3c6ef372u):
                          mix_bits(uint32_t(int(s.profile.foot_fold_seed))+0xa54ff53au);
  return mix_bits(mix_bits(uint32_t(int(s.profile.seed)))^local^mix_bits(toe+side+32));
}
// 足底主褶定位在跖垫近端和足弓。趾腹的关节纹在趾根终止。
struct SolePaths {
  float ball,outer,arch;
  SolePaths(float u,float v,uint32_t seed=0,float shape=0){
    auto r=[&](unsigned i){return random01(seed+i)-.5f;};
    ball=u-(17-.20f*v-.0068f*v*v+shape*(4*r(1)+.10f*v*r(2)));
    outer=u-(4-.44f*v-.0028f*v*v+shape*(5*r(4)+.12f*v*r(5)));
    arch=u-(-39+.43f*v+.006f*v*v+shape*(6*r(7)+.15f*v*r(8)));
  }
};
struct PalmPaths {
  float distal,proximal,thenar;
  PalmPaths(float u,float v,uint32_t seed=0,float shape=0){
    auto r=[&](unsigned k){return random01(seed+k)-.5f;};
    distal=u-(17+.34f*v+.0044f*v*v+shape*(3*r(1)+.11f*v*r(2)));
    proximal=u-(4+.41f*v-.0035f*v*v+shape*(3*r(5)+.13f*v*r(6)));
    // 大鱼际褶从虎口下方弯向腕部，按曲线法向距离控制沟宽，避免急弯处拉宽。
    const float t=u+23+shape*4*r(9);
    thenar=(v-5-shape*4*r(10)-t*t*(.015f+.00011f*t))/std::sqrt(1+sq(t*(.03f+.00033f*t)));
  }
};
void pad_creases(Crease &large,const Sample &s,bool foot,bool digit,float u,float v,
                  float long_warp,float n,float m,float ripple,bool dorsal=false){
  large.filtered=true;
  const auto seed=(foot?foot_seed(s,digit):hand_seed(s,digit))^(dorsal?0x85ebca6bu:0u);
  const float shape=float(s.profile.fold_warp);
  const float warp=shape*((digit?.26f:.53f)*long_warp+.082f*n+.026f*m+.004f*ripple);
  const float breadth=(1+.16f*long_warp+.11f*n+.05f*m)*(1+.092f*s.compression);
  const float depth=.96f+.15f*long_warp+.14f*n+.07f*m;
  auto fold=[&](float x,float width,float size,float envelope){
    if(envelope<=0)return;
    x+=warp;
    if(std::abs(x)>5.2f*width+3.2f*s.d)return;
    const float skew=1+.16f*std::tanh(x/width*2)*(.65f+long_warp);
    large.add(x,width*breadth*skew*(.68f+.32f*envelope),size*depth,envelope,s.d);
  };
  if(digit){
    // 面组不完整的试片用相对甲面的近似位置，仍然在两侧收尾。
    constexpr PadChart fallback{{},{},{},{},{{{-67,0,10},{-39,0,9},{-17,0,8}}}};
    constexpr PadChart fallback_thumb{{},{},{},{},{{{},{-49,0,12},{-22,0,10}}}};
    constexpr PadChart fallback_toe{{},{},{},{},{{{},{-32,0,13},{-18,0,12}}},1,1,{},true};
    const auto &finger=s.pad?*s.pad:foot?fallback_toe:s.nail_centres.size()==1&&s.nail_centres[0].y< -80?fallback_thumb:fallback;
    const bool thumb=!finger.joints[0].radius;
    for(int i=0;i<3;++i){
      const auto [centre,side,radius]=finger.joints[i];
      if(radius<=0)continue;
      const float y=(v-side)/radius;
      if(std::abs(y)>=1.04f)continue;
      const bool base=i==0||(thumb&&i==1);
      const auto key=mix_bits(seed+i+1);
      auto r=[&](unsigned k){return random01(key+k);};
      const float x=u-(dorsal?centre:finger.crease_centre(i))-.17f*radius*(r(0)-.5f);
      if(std::abs(x)>15+(3+.12f*radius)*std::abs(shape)+3.2f*s.d)continue;
      const float bow=(dorsal?-.13f:foot?(base?.085f:-.052f):base?.064f:i==1?-.037f:.03f)+shape*.12f*(r(1)-.5f);
      const float arc=x-radius*y*(bow*y+shape*.09f*(r(2)-.5f));
      // 指根在指蹼前急转向侧面。提早收浅，避免深褶在切线附近投出突兀的三角阴影。
      const float edge=1-smooth(base?.43f:.64f,base?.96f:1.04f,std::abs(y));
      const float span=.71f+.38f*r(3);
      const float taper=edge*(1-smooth(.46f,1.f,std::abs(y+.34f*(r(4)-.5f))/span));
      const float main_depth=dorsal?(foot?.123f:.195f):foot?(base?.166f:thumb?.144f:i==1?.114f:.079f):
                             base?.15f:i==1?.167f:.132f;
      fold(arc,.65f+.19f*r(5),main_depth*(.86f+.26f*r(6)),taper);
      // 每个关节独立抽取副褶数量。短褶可以只占一侧，也可以穿过主褶或和它合流。
      const int count=foot?(thumb?1+int(4*r(7)):base?1+int(2*r(7)):int(3*r(7))):
                      base?1+int(3*r(7)):i==1||thumb?1+int(4*r(7)):int(3*r(7));
      const float first=r(8)<.5f?-1.f:1.f;
      for(int j=0;j<count;++j){
        auto pick=[&](unsigned k){return r(16+16*j+k);};
        const bool paired=j==0&&pick(0)<(i==1?.82f:.48f);
        const float half=paired?.65f+.35f*pick(1):.25f+.42f*pick(1);
        const float centre_y=(2*pick(2)-1)*(1.07f-half);
        const float t=(y-centre_y)/half;
        if(std::abs(t)>=1)continue;
        const float sign=j%2?-first:first;
        const bool crossing=!paired&&pick(3)<.38f;
        const float gap=crossing?.25f+.72f*pick(4):1.65f+1.15f*pick(4)+(j>=2?1.28f:0);
        const float slope=crossing?std::copysign(1.6f+pick(5),pick(6)-.5f):1.9f*(pick(5)-.5f);
        const float gap_scale=foot?std::clamp(radius/11.f,.57f,1.13f):1;
        const float path=gap_scale*(sign*gap+shape*t*(slope+(pick(7)-.5f)*1.35f*t));
        const float end=edge*(1-smooth(.28f+.30f*pick(8),1.f,std::abs(t)));
        const float strength=(paired?.106f:.067f)*(foot&&!thumb?.73f:1.f);
        fold(arc-path,.43f+.21f*pick(9),strength*(.79f+.46f*pick(10)),end);
      }
    }
    return;
  }
  // 掌宽归一化只用于主褶的路径，沟宽和表皮纹脊仍按毫米采样。v 正向为拇指侧。
  const float scale=s.pad?s.pad->scale:1.f;
  u*=scale;v*=scale;
  auto r=[&](unsigned k){return random01(seed+k);};
  auto branches=[&](float x,float y,unsigned index){
    const unsigned key=mix_bits(seed+index);
    const int count=1+int(4*random01(key));
    for(int j=0;j<count;++j){
      auto pick=[&](unsigned k){return random01(key+1+8*j+k);};
      const float span=7+13*pick(0),t=(y-36*(pick(1)-.5f))/span;
      if(std::abs(t)>=1)continue;
      const float gap=(1.1f+1.8f*pick(2))*std::copysign(1.f,pick(3)-.5f);
      const float bend=shape*t*(10*(pick(4)-.5f)+3*t*(pick(5)-.5f));
      fold((x-gap-bend)/scale,.39f+.22f*pick(6),.059f+.034f*pick(7),line(t,1));
    }
  };
  if(foot){
    const auto [ball,outer,arch]=SolePaths(u,v,seed,shape);
    fold(ball/scale,.83f,.137f,smooth(-51,-36,v)*(1-smooth(-9+7*r(3),8+7*r(6),v)));
    fold(outer/scale,.74f,.105f,smooth(-14,12,v)*(1-smooth(30,47,v)));
    branches(ball,v+23,2);branches(outer,v-21,5);
    const int count=3+int(5*r(10));
    for(int j=0;j<count;++j){
      const unsigned id=12+8*j;
      const float centre=64*(r(id)-.5f),span=12+24*r(id+1),t=(v-centre)/span;
      if(std::abs(t)>=1)continue;
      const float offset=23-69*(j+.6f*r(id+2))/count;
      const float curve=arch-offset+shape*t*(12*(r(id+3)-.5f)+4*t*(r(id+4)-.5f));
      fold(curve/scale,.37f+.27f*r(id+5),.054f+.045f*r(id+6),line(t,1));
    }
    return;
  }
  const auto [distal,proximal,thenar]=PalmPaths(u,v,seed,shape);
  fold(distal/scale,.85f,.157f,smooth(-45,-31,v)*(1-smooth(6+6*r(3),20+9*r(4),v)));
  branches(distal,v+9,1);
  fold(proximal/scale,.80f,.153f,smooth(-36+9*r(7),-12+6*r(8),v)*(1-smooth(31,46,v)));
  branches(proximal,v-6,2);
  fold(thenar/scale,.91f,.172f,smooth(-56,-14,u)*(1-smooth(9,16,u)));
  branches(thenar,u+19,3);
}
void creases(Crease &large,Crease &mid,const Sample &s,bool foot,bool digit,
             float u,float v,float key,float n,float m){
  const auto &p=s.profile;
  const float long_warp=noise(.115f*u,.087f*v,key);
  const float ripple=noise(u*2.7f,v*3.1f,key+7);
  if(p.folds!=0)pad_creases(large,s,foot,digit,u,v,long_warp,n,m,ripple);
  if(p.secondary==0||s.d>.82f)return;
  mid.filtered=true;
  const float visible=1-smooth(.26f,.82f,s.d);
  // 不等长的弧段在不同方向交汇。每条弧线单独取角度、宽度和端点，越靠近主褶支线越深。
  const float w=float(p.secondary_warp);
  auto branch=[&](float along,float across,float span,float spacing,float seed,float height){
    const float a=(across+w*(.72f*long_warp+.185f*n+.065f*m+.014f*ripple))/spacing;
    const float row=std::floor(a+.5f),t=along/span+variation(row+seed)*3;
    const float id=std::floor(t+.5f),k=seed+row*71+id;
    const float local=t-id,tail=line(local,.24f+.24f*variation(k));
    const float offset=.36f*(variation(k+9)-.5f)+w*local*(.82f*(variation(k+5)-.5f)+.46f*local);
    const float width=(.086f+.112f*variation(k+4))*(.66f+.34f*tail+.12f*n);
    const float density=smooth(.14f,.78f,variation(k+7)+.18f*n+.25f*large.bank);
    // 指趾螺纹中心很少出现横褶，接近关节时再逐渐加深。
    const float strength=density*(digit?.27f+.58f*smooth(3,11,-u):1.f);
    const float amount=height*strength*(.86f+.38f*large.bank)*visible;
    mid.add((a-row-offset)*spacing,width,amount,tail*(1-smooth(.36f,.5f,std::abs(a-row))),s.d,.76f*strength*visible);
  };
  const float scale=digit?.92f:1.f;
  branch(.42f*u+.91f*v,.91f*u-.42f*v,13.f*scale,3.2f*scale,31+key,.065f);
  branch(.95f*u-.31f*v,.31f*u+.95f*v,8.f*scale,2.95f*scale,94+key,.049f);
  branch(.75f*u-.66f*v,.66f*u+.75f*v,5.8f*scale,4.2f*scale,178+key,.038f);
}
// 距离用毫米，强弱为相对指腹的倍率。分区只决定变化趋势，保持跨区的纹脊连续。
struct Ridges {float curve,gain;};
// 三叉点上方绕过指趾垫，向下逐渐转为纵纹。平滑最近两个中心之间的交界。
// 极角从指趾尖方向量起，用半角公式求 r*cos(3θ/2)，避免负轴消差。
float pad_flow(float distance,float next,float y,float scale){
  const float blend=.1f+12*smooth(-11,5,y);
  distance-=.25f*blend*sq(std::max(0.f,1-(next-distance)/blend));
  const float x=distance*scale;
  const float radius=std::sqrt(x*x+y*y+.0001f);
  const float half=y<0?x/std::sqrt(2*radius*(radius-y)):std::sqrt(.5f*(1+y/radius));
  return (2*y-radius)*half;
}
Ridges palm_ridges(const Sample &s,float u,float v,uint32_t seed){
  constexpr PadChart fallback{};
  const auto &palm=s.pad?*s.pad:fallback;
  u*=palm.scale;v*=palm.scale;
  auto r=[&](unsigned i){return random01(seed+i)-.5f;};
  // 纵向纹流在大鱼际内侧随主褶转弯。掌心和小鱼际依次减少转向，保留掌缘的纵纹。
  const float thenar=smooth(1,30,v),hypothenar=1-smooth(-35,-10,v);
  const float bend=(15+5*r(0))*(1-smooth(-24,14,u))-(11+4*r(1))*smooth(0,33,-u-24);
  const float lower=1-smooth(0,22,u);
  const float edge=hypothenar*(3+2*r(16))*wave(.009f*u+r(17));
  const float across=v+bend*(.26f+.74f*smooth(-40,28,v))+.78f*wave(.014f*u+.009f*v+r(2))+
                     lower*(edge+(.9f+.56f*r(18))*wave(.012f*u-.016f*v+r(19)));
  // 三叉点在各指根的掌侧。相邻纹区共用同一个纵向坐标，在交界处取等距值。
  float distance=1.e6f,next=1.e6f,level=0,root_gain=0;
  for(unsigned j=0;j<4;++j){
    const auto root=palm.roots[j];
    const float delta=std::abs(across-root.y);
    next=std::min(next,std::max(distance,delta));
    distance=std::min(distance,delta);
    const float t=j?smooth(std::min(root.y-.1f,palm.roots[j-1].y),root.y,across):1;
    level=std::lerp(level,root.x-9+3*r(4+j),t);
    root_gain=std::lerp(root_gain,.84f+.32f*r(8+j),t);
  }
  const float y=u-level;
  const float upper=smooth(-23,-2,y);
  const float curve=pad_flow(distance,next,y,.90f+.08f*r(12))*(.69f+.16f*upper)/palm.scale;
  float gain=std::lerp(.53f+.17f*r(13),.82f+.32f*r(14),thenar);
  gain=std::lerp(gain,.82f+.32f*r(15),hypothenar);
  gain=std::lerp(gain,root_gain,upper);
  return {curve,.72f*gain*(1+.12f*noise(.063f*u,.071f*v,93*r(20)))};
}
Ridges sole_ridges(const Sample &s,float u,float v,uint32_t seed){
  constexpr PadChart fallback{};
  const auto &sole=s.pad?*s.pad:fallback;
  u*=sole.scale;v*=sole.scale;
  auto r=[&](unsigned i){return random01(seed+i)-.5f;};
  // 从外缘沿足弓延伸的纵纹在足跟连续转弯。相位用距离而非分区图叠加。
  const float heel=smooth(64,116,-u),inner=1-smooth(-31,9,v);
  const float arch=(1-smooth(-68,4,u))*smooth(-129,-54,u);
  const float turn=std::max(0.f,-u-54-7*r(0));
  const float shift=58+12*r(1);
  const float across=v+arch*(6+3*r(2))*(.3f+inner)+.89f*wave(.012f*u+.005f*v+r(3));
  const float path=std::hypot(across+shift,turn)-shift+.64f*wave(.009f*u+.013f*v+r(25));
  // 趾根往后进入跖垫，拇趾球宽一些。以相邻趾根的插值确定每个转折点的高度。
  float distance=1.e6f,next=1.e6f,level=0,gain=0;
  for(unsigned j=0;j<5;++j){
    const auto root=sole.toes[j];
    const float delta=std::abs(path-root.y);
    next=std::min(next,std::max(distance,delta));
    distance=std::min(distance,delta);
    const float t=j?smooth(std::min(root.y-.1f,sole.toes[j-1].y),root.y,path):1;
    level=std::lerp(level,root.x-(j==0?20.f:13.f)+5*r(4+j),t);
    gain=std::lerp(gain,(j==0?.79f:.66f)+.24f*r(9+j),t);
  }
  const float y=u-level;
  const float phase=pad_flow(distance,next,y,.96f+.06f*r(15))*(.70f+.13f*smooth(-26,2,y));
  const float fore=smooth(-43,-4,y);
  float strength=std::lerp(.63f+.15f*r(26),.27f+.1f*r(27),arch*inner);
  strength=std::lerp(strength,.65f+.18f*r(28),heel);
  strength=std::lerp(strength,gain,fore);
  return {(phase*(.93f+.085f*r(30)))/sole.scale,strength*(1+.09f*noise(.04f*u,.066f*v,r(31)))};
}
struct RidgeField {
  float phase,gain,n,m,disturbed,split,gap;
  Crease large,mid;
};
RidgeField ridge_field(const Sample &s,bool foot,bool digit,float u,float v,float key,float period,uint32_t layout){
  const auto &p=s.profile;
  // 各指趾采用有开口的回环流线。沿纹路缓慢弯折，局部叠加不等距、偏斜和窄沟。
  const float n=noise(u*.43f,v*.47f,key+3),m=noise(u*1.14f,v*.94f,key+1);
  const float warp=float(p.ridge_warp);
  const float x=u+warp*(.24f*n+.066f*m+.015f*noise(u*4.4f,v*4.7f,key));
  const float y=v+warp*(.25f*noise(v*.52f,u*.37f,key+6)+.052f*noise(v*1.14f,u*1.15f,key+3));
  auto param=[&](unsigned i){return random01(layout+i)-.5f;};
  const float a=x+2+(foot?.25f:.14f+.19f*param(0))*y+.47f*wave(y*.11f+key*.13f);
  const float b=y+(foot?.21f:.15f+.20f*param(1))*x+.34f*wave(.08f*x+key*.3f);
  const float bend_back=std::min(0.f,b);
  const float radius=std::sqrt(.95f*a*a+1.21f*bend_back*bend_back+.004f);
  Ridges ridges{};
  if(digit){
    ridges={radius+.135f*a+.081f*b+.062f*wave(.27f*radius+.08f*y),1};
    if(!foot){
      // 以甲面与指根间的实际距离控制衰减，短小指和拇指也能保留清楚的末节回环。
      const auto h=s.pad;
      const float reach=h?-h->joints[h->joints[0].radius?0:1].u:65.f;
      const float base=smooth(.14f,.96f,-u/std::max(1.f,reach));
      ridges.gain=std::lerp(1+.20f*param(2),.42f+.23f*param(3),base);
      ridges.curve*=1.04f+.08f*param(4)-.055f*base;
    }
    else{
      const auto h=s.pad;
      const bool big=!h||h->digit==1;
      const float reach=h&&h->plantar?-h->joints[h->joints[0].radius?0:1].u:32.f;
      const float base=smooth(.2f,1.f,-u/std::max(1.f,reach));
      const float dx=x+(big?8.f:4.6f)+2.3f*param(0)+(.12f+.18f*param(1))*y+.58f*wave(.063f*y+param(8));
      const float dy=y+.14f*x+1.9f*param(2)+.37f*wave(.045f*x+param(9));
      const float bend=std::min(0.f,dy+param(3)*2);
      const float loop=std::sqrt(dx*dx+1.12f*bend*bend+.01f);
      const float whorl=std::sqrt(dx*dx+.94f*dy*dy+.01f);
      ridges.curve=(std::lerp(loop,whorl,.43f+.78f*param(4))+.08f*dx+.05f*dy+
                    .071f*wave(.23f*loop+.08f*y))*(1+.093f*param(5));
      ridges.gain=std::lerp((big?.98f:.84f)+.23f*param(6),.43f+.17f*param(7),base);
    }
  }else if(foot)ridges=sole_ridges(s,x,y,layout);
  else ridges=palm_ridges(s,x,y,layout);
  const float curve=ridges.curve;
  Crease large,mid;
  creases(large,mid,s,foot,digit,u,v,key,n,m);
  const float near_fold=std::max(large.bank,.78f*mid.bank);
  const float breaks=float(p.ridge_breaks);
  const float local=noise(u*1.6f,v*1.8f,key+15);
  const float disturbed=breaks*(.12f+.83f*near_fold+.54f*smooth(.36f,.86f,n));
  // 纹脊大体连续。沟肩局部偏转并分出短支，部分纹脊在沟壁前终止。
  const float phase=curve/period+(digit?.42f:0)+warp*.12f*noise(curve*1.65f,y*.35f,key)+
                    disturbed*(.22f*local+.14f*m);
  // 分支覆盖率与断口覆盖率是遮罩，偏转量仍由完整的倍率决定。
  const float split=std::min(1.f,std::abs(disturbed)*smooth(-.24f,.56f,local-.5f*n));
  const float gap=std::min(1.f,std::abs(disturbed)*smooth(-.06f,.66f,m-.56f*local));
  return {phase,ridges.gain,n,m,disturbed,split,gap,large,mid};
}
// 用基型表面的毫米坐标量孔径。只在孔心取纹脊相位，整枚汗孔共用同一个脊顶权重。
// 直接用纹脊相位与极角量孔径会在回环中心、分叉和掌垫转弯处把孔拉成长缝。
float sweat_pores(const Sample &s,bool foot,bool digit,float u,float v,float key,float period,uint32_t layout){
  const auto &p=s.profile;
  if(p.pore_depth==0||p.pore_density<=0||p.pore_width<=0)return 0;
  const float width=float(p.pore_width),warp=float(p.pore_warp);
  if(s.d>=.86f*.062f*width)return 0;
  // 交错的候选点阵中约四分之一落在脊顶。默认每条脊上平均约 0.46 mm 一个孔。
  constexpr float dy=.8660254f;
  const float pitch=std::sqrt(.25f*period*.46f/(dy*float(p.pore_density)));
  if(pitch<=s.d)return 0;
  const float x=(.8f*u+.6f*v)/pitch,y=(.8f*v-.6f*u)/pitch;
  constexpr float jitter=.18f;
  const float reach=1.44f*.062f*width/pitch+jitter;
  float h=0;
  for(int j=int(std::ceil((y-reach)/dy));j<=(y+reach)/dy;++j){
    const float row=x-.5f*(j&1);
    for(int i=int(std::ceil(row-reach));i<=row+reach;++i){
      const auto seed=mix_bits(cell(i,j,0)^layout);
      const float dx=(row-i-jitter*(2*random01(seed)-1))*pitch;
      const float dv=(y-j*dy-jitter*(2*random01(seed+1)-1))*pitch;
      const float r=(.044f+.018f*random01(seed+2))*width;
      const float d2=dx*dx+dv*dv;
      if(d2>sq(1.44f*r)||s.d>=.86f*r)continue;
      const float du0=.8f*dx-.6f*dv,dv0=.6f*dx+.8f*dv;
      float centre_key=key;
      if(s.pad){
        const auto offset=s.pad->along*du0+s.pad->across*dv0;
        centre_key+=(std::abs(s.p.x-offset.x)-std::abs(s.p.x))*.022f-offset.z*.009f;
      }
      const auto centre=ridge_field(s,foot,digit,u-du0,v-dv0,centre_key,period,layout);
      const float crown=1-smooth(.09f,.16f,std::abs(periodic(centre.phase)));
      if(crown==0)continue;
      const float angle=tau*random01(seed+3);
      const float axis=dx*std::cos(angle)+dv*std::sin(angle);
      const float ellipse=1+std::abs(warp)*(.03f+.15f*random01(seed+4));
      const float pore=std::sqrt(d2+(ellipse*ellipse-1)*axis*axis)/r;
      const float amount=std::max(0.f,1+warp*(1.45f*random01(seed+5)-.86f));
      const float visibility=crown*(1-centre.gap)*(1-centre.split)*(1-smooth(.27f,.86f,s.d/r));
      const float section=.0035f*line(pore-1,.44f)-.030f*line(pore,1.1f);
      h+=amount*visibility*pore_height_mm(section,p);
    }
  }
  return h;
}
// 掌侧和跖侧分层塑形，背面只保留浅沟。
float friction(Zone zone,const Sample &s,RidgeBump *bump,bool shade_only=false){
  const bool foot=zone==Zone::sole||zone==Zone::toe,digit=zone==Zone::finger||zone==Zone::toe;
  const auto [u,v,volar,origin]=chart(s,foot,digit);
  // 指趾侧缘跨过切线后再完全淡出，避免侧面出现一条笔直的分界。
  const float weight=smooth(-.19f,.65f,volar);
  const float dorsal=shade_only?0:skin_lines(s.p,s.d,.67f,s.profile);
  if(weight==0&&!bump)return dorsal;
  const auto &p=s.profile;
  const float period=ridge_period(zone,p),warp=float(p.ridge_warp);
  const float key=shift(p).x+std::abs(s.p.x)*.022f+s.p.z*.009f;
  const auto layout=foot?foot_seed(s,digit,true):hand_seed(s,digit,true);
  const auto [phase,gain,n,m,disturbed,split,gap,large,mid]=ridge_field(s,foot,digit,u,v,key,period,layout);
  // 几何采样已覆盖的部分不再做凹凸。以纹脊在屏幕上的像素数滤掉远景和斜面混叠。
  const float footprint=s.d*(1+.36f*std::abs(warp)+.25f*std::abs(disturbed))/period;
  const float relief=1-smooth(.094f,.312f,footprint);
  const float variation_scale=gain*(1-.84f*gap)*std::max(0.f,1+warp*(.17f*n+.11f*m));
  const float primary=fold_strength(s);
  const float secondary=float(p.secondary)*(1+.35f*s.compression);
  if(bump){
    const float missing=1-(1-bump->middle)*relief;
    const float screen=smooth(1.65f,3.35f,period/std::max(1.e-6f,bump->pixel_mm));
    const float mask=large.exposed(primary)*mid.exposed(secondary);
    const float depth=(zone==Zone::finger?.000020f:.000022f)*float(p.ridges*p.ridge_mid)*variation_scale*mask*weight;
    bump->value={tau*phase,depth*missing*screen};
    if(shade_only||weight==0)return dorsal;
  }
  const float width=std::max(.0001f,.285f+warp*(.033f*n+.027f*m));
  const float trench=line(periodic(phase-.5f),width);
  const float branch=line(periodic(phase+.17f*m-.13f*n),.196f)*split;
  const float crown=.5f+.5f*std::cos(tau*phase);
  // 每个周期不足四个细分采样时逐渐滤掉脊顶与窄沟，避免远处的棋盘高光。
  const float grooves=1-smooth(.046f,.18f,footprint);
  float h=(digit?.069f:.063f)*relief*(crown*(1.38f-.38f*crown)-.55f);
  h-=(foot?.035f:.029f)*grooves*std::max(trench,1.3f*branch);
  h*=float(p.ridges)*variation_scale;
  h+=sweat_pores(s,foot,digit,u,v,key,period,layout);
  const float layers=mid.over(h,secondary);
  // 主沟内不叠加汗孔和纹脊，但保留连续的表皮细纹，避免沟底像一条抹平的带子。
  const float surface=large.over(layers,primary)+.34f*dorsal;
  return std::lerp(dorsal,surface,weight);
}
}
// 用未扭曲的主线分配网格，给两侧的偏移和支线留出余量。换种子不改变细分布局。
float palm_fold_distance(const PadChart &palm,Vec3 point){
  const auto delta=(point-palm.origin)*palm.scale;
  const float u=dot(delta,palm.along),v=dot(delta,palm.across);
  const auto [distal,proximal,thenar]=PalmPaths(u,v);
  return std::min({std::max(std::abs(distal),v-20),std::max(std::abs(proximal),-v-28),
                   std::max({std::abs(thenar),u-16,-u-50})})/palm.scale;
}
float sole_fold_distance(const PadChart &sole,Vec3 point){
  const auto delta=(point-sole.origin)*sole.scale;
  const float u=dot(delta,sole.along),v=dot(delta,sole.across);
  const auto [ball,outer,arch]=SolePaths(u,v);
  return std::min(std::max(std::abs(ball),v-10),std::max(std::abs(outer),-v-14))/sole.scale;
}
// 整手/整足取景。使用静止表面上较大的皮丘与关节褶皱，跳过毛囊、细脊和极细纹。
float mid_height_mm(Zone zone,const Sample &s){
  if(zone==Zone::none)return 0;
  if(zone==Zone::genital)return genital_surface(s);
  const auto &p=s.profile;
  const Lines lines(p,zone);
  const bool foot=zone==Zone::sole||zone==Zone::toe;
  const bool digit=zone==Zone::finger||zone==Zone::toe;
  const bool pad=zone==Zone::palm||zone==Zone::sole;
  if(zone==Zone::fingernail||zone==Zone::toenail){
    const auto [u,v,volar,origin]=chart(s,zone==Zone::toenail,true);
    const float t=v+lines.origin.x+.23f*float(lines.coarse_warp)*noise(.12f*u,.27f*v,3);
    return .024f*float(lines.coarse)*band(s.d,2.2f)*(variation(.83f*t)-.5f);
  }
  const auto q=s.p+lines.origin;
  const float a=noise(q*.18f),b=noise(q*.37f+Vec3{5,11,3});
  const auto w=q+Vec3{.74f*a,.62f*b,.46f*(a-b)}*float(lines.coarse_warp);
  const float strength=digit||pad?1.f:zone==Zone::limb?.73f:zone==Zone::abdomen?.30f:.48f;
  float h=0;
  if(lines.coarse!=0){
    const float furrow=network({w.x*.20f,w.y*.31f+w.x*.11f,w.z*.255f},.16f);
    h=float(lines.coarse)*band(s.d,3.4f)*(.025f*a+.036f*b-(.117f+.032f*a)*(furrow-.43f));
  }
  if(lines.fine!=0&&s.d<1.7f){
    const auto r=q+Vec3{a,b,-a}*(.41f*float(lines.fine_warp));
    const float across=.267f*r.x-.235f*r.y-.163f*r.z;
    const float groove=line(periodic(across),.22f)*smooth(-.54f,.47f,b);
    const float grain=noise({r.x*.82f+r.z*.32f,r.y*.58f,r.z*.69f});
    h+=float(lines.fine)*band(s.d,1.88f)*(.070f*grain-.075f*(groove-.15f));
  }
  h*=strength;
  if(!digit&&!pad)return h;
  const auto [u,v,volar,origin]=chart(s,foot,digit);
  const float weight=smooth(-.19f,.65f,volar);
  const float key=lines.origin.x+std::abs(s.p.x)*.022f+s.p.z*.009f;
  const float n=noise(u*.43f,v*.47f,key+3),m=noise(u*1.14f,v*.94f,key+1);
  const float primary=fold_strength(s);
  if(digit&&weight<1&&p.folds!=0){
    // 指背的短弧以关节为中心，向指侧渐隐。两侧副褶长度、弧度不同。
    Crease back;
    pad_creases(back,s,foot,true,u,v,a,n,m,b,true);
    h=back.over(h,(1-weight)*primary);
  }
  if(weight>0){
    Crease large,mid;large.filtered=true;
    creases(large,mid,s,foot,digit,u,v,key,n,m);
    // 掌面和指腹以屈褶为主，减弱普通皮肤的粗沟，避免形成密集的多边形网格。
    const float surface=h*(digit?.32f:.46f);
    h=std::lerp(h,large.over(mid.over(surface,float(p.secondary)),primary),weight);
  }
  return h;
}
float follicle_depth_mm(float radius,float distance){
  if(radius<=0)return 0;
  const float q=distance/radius;
  return radius*(.16f*line(q-1.16f,.73f)-.68f*line(q,.97f)-.17f*line(q,2.6f));
}
void ridge_bump(Zone zone,const Sample &s,RidgeBump &bump){
  friction(zone,s,&bump,true);
}
float height_mm(Zone zone,const Sample &s,RidgeBump *bump){
  switch(zone){
    case Zone::none:return 0;
    case Zone::palm:case Zone::sole:case Zone::toe:case Zone::finger:return friction(zone,s,bump);
    case Zone::fingernail:case Zone::toenail:return nail(zone,s);
    case Zone::abdomen:return skin_lines(s.p,s.d,.36f,s.profile);
    case Zone::limb:return skin_lines(s.p,s.d,.84f,s.profile);
    case Zone::genital:return genital_surface(s);
    case Zone::chest:case Zone::areola:{
      const Lines lines(s.profile,zone);
      const auto q=s.p+lines.origin;
      const float w=float(lines.coarse_warp)*(.34f*noise(q*.67f)+.08f*noise(q*2.f));
      const float amount=float(lines.coarse)*band(s.d,.36f);
      if(zone==Zone::areola)return skin_lines(s.p,s.d,.64f,lines)+amount*.038f*smooth(.14f,.67f,noise(q*1.4f+Vec3{w,w,-w}));
      return skin_lines(s.p,s.d,.52f,lines)+amount*.006f*noise(q*1.34f+Vec3{w,-w,w});
    }
    default:return skin_lines(s.p,s.d,.59f,s.profile);
  }
}
}
