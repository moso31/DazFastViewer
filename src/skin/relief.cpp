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
    }else if(zone==Zone::genital){
      coarse=p.genital_depth;coarse_warp=p.genital_warp;fine=p.genital_fine;fine_warp=p.genital_fine_warp;
      grain=p.genital_grain;grain_warp=p.genital_grain_warp;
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
float skin_lines(Vec3 p,float d,float strength,const Lines &profile){
  p=p+profile.origin;
  // 宽而浅的皮丘之间有较窄的主沟。主沟的分支不等长，细纹在另一个方向穿过。
  const float a=noise(p*.72f),b=noise(p*1.13f+Vec3{9,2,4}),c=noise(p*3.2f);
  const float e=noise(p*2.1f+Vec3{15,2,0}),q=noise(p*6.8f);
  const Vec3 warped=p+Vec3{a*.18f+.036f*e,b*.23f+.038f*c,.10f*(b-a)+.024f*(c-e)}*float(profile.coarse_warp);
  float h=0;
  if(d<.24f&&profile.coarse>0){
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
  if(d<.09f&&profile.fine>0){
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
  const float x=std::abs(s.p.x),y=-s.p.y,z=s.p.z;
  const float nx=std::copysign(1.f,s.p.x)*s.normal.x;
  // G8 基型掌面向下、向内，手指沿斜向伸展。用最近的甲板岛定位每个指趾的纹心。
  Vec3 origin=foot?Vec3{225,0,0}:Vec3{545,-24,1050};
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
  float over(float lower,float amount)const{
    return lower*(1-cover*std::min(1.f,amount))-depth*amount;
  }
};
void creases(Crease &large,Crease &mid,const Sample &s,bool foot,bool digit,
             float u,float v,float key,float n,float m){
  const auto &p=s.profile;
  const float long_warp=noise(.115f*u,.087f*v,key);
  const float ripple=noise(u*2.7f,v*3.1f,key+7);
  const float jitter=float(p.fold_warp)*(.54f*long_warp+.138f*n+.052f*m+.014f*ripple);
  const float breadth=.89f+.23f*long_warp+.14f*n+.052f*m;
  const float depth=1+.19f*n+.12f*m+.024f*ripple;
  if(p.folds>0){
    auto major=[&](float x,float width,float size,float length=1.f){
      // 受挤压的一侧靠得更紧。主褶有宽缓的肩和渐细的端点。
      const float skew=1+.19f*std::tanh(x/width*3)*(.55f+long_warp);
      large.add(x,width*breadth*skew,size*depth,length,s.d);
    };
    if(digit){
      const float joint=u+.041f*v*v+jitter;
      for(float centre:{-10.7f,-26.8f,-42.f}){
        major(joint-centre,.58f,.145f);
        major(joint-centre+1.3f+.1f*n,.29f,.058f);
      }
    }else if(foot){
      const float t=u-.13f*v-.003f*v*v+jitter;
      for(float c:{45.f,50.f,56.f,59.f,65.f})major(t-c+.44f*wave(.027f*v+c),.65f,.19f);
      major(periodic((t+1.4f*wave(.021f*v))/6.7f)*6.7f,.46f,.064f,line(u+7,49));
    }else{
      major(u-14+.21f*v-.004f*v*v+jitter,.64f,.191f,line(v+7,50));
      major(u-4-.26f*v-.002f*v*v+jitter,.58f,.178f,line(v-9,52));
      major(std::hypot(u+11,v-39)-32+jitter,.79f,.206f,line(u+10,45));
      major(.65f*u+.72f*v+8+jitter,.38f,.085f,line(v,34));
    }
  }
  if(p.secondary<=0||s.d>.38f)return;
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
    const float amount=height*strength*(.86f+.38f*large.bank);
    mid.add((a-row-offset)*spacing,width,amount,tail*(1-smooth(.36f,.5f,std::abs(a-row))),s.d,.76f*strength);
  };
  const float scale=digit?.92f:1.f;
  branch(.42f*u+.91f*v,.91f*u-.42f*v,13.f*scale,3.2f*scale,31+key,.065f);
  branch(.95f*u-.31f*v,.31f*u+.95f*v,8.f*scale,2.95f*scale,94+key,.049f);
  branch(.75f*u-.66f*v,.66f*u+.75f*v,5.8f*scale,4.2f*scale,178+key,.038f);
}
// 掌侧和跖侧分层塑形，背面只保留浅沟。
float friction(Zone zone,const Sample &s){
  const bool foot=zone==Zone::sole||zone==Zone::toe,digit=zone==Zone::finger||zone==Zone::toe;
  const auto [u,v,volar,origin]=chart(s,foot,digit);
  const float weight=smooth(.02f,.62f,volar);
  const float dorsal=skin_lines(s.p,s.d,.67f,s.profile);
  if(weight==0)return dorsal;
  const auto &p=s.profile;
  const float seed=shift(p).x;
  const float period=(digit?(foot?.473f:.426f):(foot?.54f:.49f))*std::max(.2f,float(p.ridge_spacing));
  // 各指趾采用有开口的回环流线。沿纹路缓慢弯折，局部叠加不等距、偏斜和窄沟。
  const float key=seed+std::abs(s.p.x)*.022f+s.p.z*.009f;
  const float n=noise(u*.43f,v*.47f,key+3),m=noise(u*1.14f,v*.94f,key+1);
  const float warp=float(p.ridge_warp);
  const float x=u+warp*(.24f*n+.066f*m+.015f*noise(u*4.4f,v*4.7f,key));
  const float y=v+warp*(.25f*noise(v*.52f,u*.37f,key+6)+.052f*noise(v*1.14f,u*1.15f,key+3));
  const float a=x+2+.25f*y+.47f*wave(y*.11f+key*.13f);
  const float b=y+.21f*x+.34f*wave(.08f*x+key*.3f);
  const float bend_back=std::min(0.f,b);
  const float radius=std::sqrt(.95f*a*a+1.21f*bend_back*bend_back+.004f);
  const float curve=digit?radius+.135f*a+.081f*b+.062f*wave(.27f*radius+.08f*y):
    foot?.83f*x+.51f*y+3.6f*wave(.012f*y+.003f*x):.51f*x+.85f*y+2.1f*wave(.018f*x-.008f*y);
  Crease large,mid;
  creases(large,mid,s,foot,digit,u,v,key,n,m);
  const float near_fold=std::max(large.bank,.78f*mid.bank);
  const float breaks=float(p.ridge_breaks);
  const float local=noise(u*1.6f,v*1.8f,key+15);
  const float disturbed=std::min(1.f,breaks*(.12f+.83f*near_fold+.54f*smooth(.36f,.86f,n)));
  // 纹脊大体连续。沟肩局部偏转并分出短支，部分纹脊在沟壁前终止。
  const float phase=curve/period+(digit?.42f:0)+warp*.12f*noise(curve*1.65f,y*.35f,key)+
                    disturbed*(.22f*local+.14f*m);
  const float split=disturbed*smooth(-.24f,.56f,local-.5f*n);
  const float gap=disturbed*smooth(-.06f,.66f,m-.56f*local);
  const float width=std::clamp(.285f+warp*(.033f*n+.027f*m),.17f,.40f);
  const float trench=line(periodic(phase-.5f),width);
  const float branch=line(periodic(phase+.17f*m-.13f*n),.196f)*split;
  const float crown=.5f+.5f*std::cos(tau*phase);
  // 每个周期不足四个细分采样时逐渐滤掉脊顶与窄沟，避免远处的棋盘高光。
  const float footprint=s.d*(1+.36f*warp+.25f*disturbed)/period;
  const float relief=1-smooth(.094f,.312f,footprint);
  const float grooves=1-smooth(.046f,.18f,footprint);
  float h=(digit?.069f:.063f)*relief*(crown*(1.38f-.38f*crown)-.55f);
  h-=(foot?.035f:.029f)*grooves*std::max(trench,1.3f*branch);
  h*=float(p.ridges)*(1-.84f*gap)*std::max(.16f,1+warp*(.17f*n+.11f*m));
  // 沿脊计算弧长，按脊和孔位扰动间距、直径、横向偏移和深浅。
  if(s.d<.15f&&crown>.32f&&p.pore_density>0&&p.pore_width>0){
    const float row=std::floor(phase+.5f);
    const float dist=.46f/float(p.pore_density);
    const float arc=digit?std::atan2(a,-bend_back)*std::max(.1f,(row-.42f)*period)+std::copysign(std::max(0.f,b),a):
                           foot?.83f*y-.51f*x:.85f*x-.51f*y;
    const float t=arc/dist+variation(row+seed)*3;
    const float i=std::floor(t+.5f),z=row*101+i+seed;
    const float w=float(p.pore_warp);
    const float r=(.044f+.018f*variation(z))*float(p.pore_width);
    const float along=(t-i+w*.25f*(variation(z+36)-.5f))*dist;
    const float across=(phase-row)*period+w*.046f*(variation(z+64)-.5f);
    const float pore=std::hypot(across,along*(.92f+.26f*variation(z+27)))/r;
    const float amount=std::max(0.f,1+w*(1.45f*variation(z+19)-.86f));
    const float visibility=smooth(.32f,.8f,crown)*(1-smooth(.31f,.5f,std::abs(t-i)))*(1-gap)*(1-split);
    h+=float(p.pore_depth)*amount*visibility*(1-smooth(.27f,.86f,s.d/r))*
       (.0035f*line(pore-1,.44f)-.030f*line(pore,1.1f));
  }
  const float bend=1+1.15f*s.compression;
  const float layers=mid.over(h,float(p.secondary)*(1+.35f*s.compression));
  // 主沟内不叠加汗孔和纹脊，但保留连续的表皮细纹，避免沟底像一条抹平的带子。
  const float surface=large.over(layers,float(p.folds)*bend)+.34f*dorsal;
  return std::lerp(dorsal,std::max(-.55f,surface),weight);
}
}
// 整手/整足取景。使用静止表面上较大的皮丘与关节褶皱，跳过毛囊、细脊和极细纹。
float mid_height_mm(Zone zone,const Sample &s){
  if(zone==Zone::none)return 0;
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
  if(lines.coarse>0){
    const float furrow=network({w.x*.20f,w.y*.31f+w.x*.11f,w.z*.255f},.16f);
    h=float(lines.coarse)*band(s.d,3.4f)*(.025f*a+.036f*b-(.117f+.032f*a)*(furrow-.43f));
  }
  if(lines.fine>0&&s.d<1.7f){
    const auto r=q+Vec3{a,b,-a}*(.41f*float(lines.fine_warp));
    const float across=.267f*r.x-.235f*r.y-.163f*r.z;
    const float groove=line(periodic(across),.22f)*smooth(-.54f,.47f,b);
    const float grain=noise({r.x*.82f+r.z*.32f,r.y*.58f,r.z*.69f});
    h+=float(lines.fine)*band(s.d,1.88f)*(.070f*grain-.075f*(groove-.15f));
  }
  h*=strength;
  if(!digit&&!pad)return h;
  const auto [u,v,volar,origin]=chart(s,foot,digit);
  const float weight=smooth(.02f,.62f,volar);
  const float key=lines.origin.x+std::abs(s.p.x)*.022f+s.p.z*.009f;
  const float n=noise(u*.43f,v*.47f,key+3),m=noise(u*1.14f,v*.94f,key+1);
  const float bend=1+1.15f*s.compression;
  if(digit&&weight<1&&p.folds>0){
    // 指背的短弧以关节为中心，向指侧渐隐。两侧副褶长度、弧度不同。
    Crease back;back.filtered=true;
    const bool thumb=!foot&&origin.y< -80.f;
    // 甲板到掌心的投影长度近似各指长，横向补偿手指在基型上的扇形展开。
    const float scale=foot?.64f:thumb?1.19f:std::clamp((.705f*(origin.x-545)-.709f*(origin.z-1050))/104,.78f,1.16f);
    const float y=v+u*(foot?0.f:thumb?-.30f:std::clamp(.19f+.003f*origin.y,.055f,.29f));
    const float t=u+.022f*y*y+float(p.fold_warp)*(.45f*a+.24f*b+.12f*n);
    for(float centre:{-17.3f*scale,-38.7f*scale,-67.5f*scale}){
      const float x=t-centre;
      back.add(x,.80f,.215f,line(y,11),s.d);
      back.add(x-2.1f+.08f*y,.64f,.12f,line(y-1.3f,8),s.d);
      back.add(x+2.6f-.016f*y*y,.61f,.10f,line(y+1,9),s.d);
    }
    h=back.over(h,(1-weight)*float(p.folds)*bend);
  }
  if(weight>0){
    Crease large,mid;large.filtered=true;
    creases(large,mid,s,foot,digit,u,v,key,n,m);
    h=std::lerp(h,large.over(mid.over(h,float(p.secondary)),float(p.folds)*bend),weight);
  }
  return std::clamp(h,-.55f,.36f);
}
float follicle_depth_mm(float radius,float distance){
  if(radius<=0)return 0;
  const float q=distance/radius;
  return radius*(.16f*line(q-1.16f,.73f)-.68f*line(q,.97f)-.17f*line(q,2.6f));
}
float height_mm(Zone zone,const Sample &s){
  switch(zone){
    case Zone::none:return 0;
    case Zone::palm:case Zone::sole:case Zone::toe:case Zone::finger:return friction(zone,s);
    case Zone::fingernail:case Zone::toenail:return nail(zone,s);
    case Zone::abdomen:return skin_lines(s.p,s.d,.36f,s.profile);
    case Zone::limb:return skin_lines(s.p,s.d,.84f,s.profile);
    case Zone::chest:case Zone::areola:case Zone::genital:{
      const Lines lines(s.profile,zone);
      const auto q=s.p+lines.origin;
      const float w=float(lines.coarse_warp)*(.34f*noise(q*.67f)+.08f*noise(q*2.f));
      const float amount=float(lines.coarse)*band(s.d,.36f);
      if(zone==Zone::genital)return skin_lines(s.p,s.d,.32f,lines)-amount*.021f*line(periodic(q.x*1.18f+w),.155f);
      if(zone==Zone::areola)return skin_lines(s.p,s.d,.64f,lines)+amount*.038f*smooth(.14f,.67f,noise(q*1.4f+Vec3{w,w,-w}));
      return skin_lines(s.p,s.d,.52f,lines)+amount*.006f*noise(q*1.34f+Vec3{w,-w,w});
    }
    default:return skin_lines(s.p,s.d,.59f,s.profile);
  }
}
}
