#include "skin/breast.h"
#include "skin/relief.h"

namespace dfv::skin {
void locate_breasts(std::array<BreastFrame,2> &frames,const ir::Mesh &mesh,std::span<const Vec3> ref){
  // 先核对控制笼与面组，不能把任意名为 Body 的衣物或其它版本的附件套入本表。
  const auto has=[&](const char *group){return std::find(mesh.polygon_groups.begin(),mesh.polygon_groups.end(),group)!=mesh.polygon_groups.end();};
  const bool native=ref.size()==16556&&mesh.source_polygon_count==16368&&figure(mesh)&&has("lPectoral")&&has("rPectoral");
  const bool hd=ref.size()==7828&&mesh.source_polygon_count==7716&&mesh.graft_target_vertices==16556&&
    has("Left Breast 3")&&has("Right Breast 3");
  if(!native&&!hd)return;
  // 中心、外、内、上、下。取相隔约 16 毫米的点定向，避开端面的小起伏。
  struct Anchors {unsigned centre,outer,inner,upper,lower;};
  constexpr Anchors body[]={{6569,3913,3911,3903,3896},{12949,10400,10398,10390,10383}};
  constexpr Anchors attachment[]={{1931,879,891,2098,483},{5847,4797,4809,4803,6044}};
  for(int side=0;side<2;++side){
    if(!hd&&frames[side].hd)continue;
    const auto &a=hd?attachment[side]:body[side];
    const auto origin=ref[a.centre]*1000;
    const auto across=unit(ref[a.outer]-ref[a.inner]);
    const auto along=unit(ref[a.upper]-ref[a.lower]);
    if((side? -origin.x:origin.x)<=0||length(cross(across,along))<.5f)continue;
    frames[side]={origin,across,unit(along-across*dot(along,across)),hd};
  }
}

namespace {
constexpr float tau=6.28318530718f;
float square(float x){return x*x;}
float bell(float r2){return square(std::max(0.f,1-r2));}
float filter(float step,float width){return 1-smooth(.34f,.95f,step/width);}
// 以 0 为中性值，正负参数给出互为倒数的缩放。负值不会让截面折返。
float ratio(float x){
  const float k=std::hypot(1.f,x)+std::abs(x);
  return x<0?1/k:k;
}

// 在静止面的局部坐标里取样。相邻网格共用角点值，横跨材质缝时不依赖贴图。
float field(float x,float y,uint32_t seed){
  const float u=std::floor(x),v=std::floor(y);
  constexpr uint32_t dx=0x8da6b343u,dy=0xd8163841u;
  const auto k=seed+uint32_t(int(u))*dx+uint32_t(int(v))*dy;
  const float a=smooth(0,1,x-u),b=smooth(0,1,y-v);
  return 2*std::lerp(std::lerp(random01(k),random01(k+dx),a),
                     std::lerp(random01(k+dy),random01(k+dx+dy),a),b)-1;
}
// 短沟两旁带缓坡，正负截面积相抵。缩放只改变取样坐标，主沟、乳管口和贴图都不动。
float middle_folds(float x,float y,float t,float tip,float radius,float step,bool full,uint32_t seed,const Profile &p){
  if(!p.nipple_mid_folds||!p.nipple_fold_density||(!full&&!tip))return 0;
  const float scale=std::abs(float(p.nipple_fold_density))*4.35f/radius;
  const float weight=filter(step*scale,.36f);
  if(!weight)return 0;
  x*=scale;y*=scale;
  const float u=field(.69f*x,.75f*y,seed+407),v=field(.82f*y,-.76f*x,seed+413);
  auto pleat=[](float phase){
    const float d=phase-std::floor(phase+.5f);
    return .4f*bell(square(d/.45f))-bell(square(d/.18f));
  };
  float h=0;
  if(tip){
    const float a=.87f*x+.47f*y+.43f*u+.17f*v;
    const float b=.82f*y-.64f*x+.36f*v-.18f*u;
    h=tip*(full?1.f:.36f)*(.15f*pleat(a)*smooth(-.69f,.44f,v)+.12f*pleat(b)*smooth(-.41f,.68f,-u));
  }
  if(full){
    const float wrap=bell(square((t-.98f)/.46f));
    const float arc=t*radius*scale+.53f*u+.26f*v;
    h+=wrap*.19f*pleat(arc)*smooth(-.68f,.37f,v-.43f*u);
  }
  return h*weight*float(p.nipple_mid_folds);
}
// 较大的皮丘由走向不连续的浅褶分隔。细纹跨过皮丘，近看才逐渐显出最小的颗粒。
// 各层按自身的尺度做采样过滤，远处仍保留能分辨的起伏和相应的材质变化。
float texture_height(float x,float y,float r,float step,float compression,uint32_t seed,const Profile &p){
  if(step>=.95f)return 0;
  const float a=field(.48f*x,.48f*y,seed),b=field(.56f*y,-.56f*x,seed+51);
  const float warp=float(p.chest_warp);
  const float u=x+.42f*a*warp,v=y+.48f*b*warp;
  const float lobe=field(.86f*u+.37f*v,1.12f*v-.31f*u,seed+23);
  const float cross=field(1.36f*v-.63f*u,1.63f*u+.58f*v,seed+91);
  const float arc=.67f*r+warp*(.81f*a+.56f*b+.20f*lobe+.11f*cross);
  const float valley=bell(square((arc-std::floor(arc+.5f))/(.165f+.043f*b)));
  const float broken=smooth(-.54f,.46f,lobe-.82f*b+.41f*cross);
  float h=float(p.chest_depth)*(.146f*lobe*filter(step,1.f)+
    (.087f*cross-.12f*valley*broken*(1+.32f*compression))*filter(step,.53f));
  if(step<.39f&&p.chest_fine!=0){
    const float w=float(p.chest_fine_warp);
    const float fine=field(2.86f*x+.94f*y+.66f*w*cross,2.34f*y-.83f*x+.78f*w*lobe,seed+132);
    const float cut=field(1.71f*x-2.35f*y+.57f*w*a,2.69f*x+1.98f*y+.73f*w*cross,seed+210);
    h+=float(p.chest_fine)*filter(step,.41f)*(.062f*fine-.056f*bell(square(cut/.33f))*(.56f+.44f*lobe));
  }
  if(step<.16f&&p.chest_grain!=0){
    const float w=float(p.chest_grain_warp);
    h+=float(p.chest_grain)*.019f*filter(step,.16f)*field(x*7.3f+w*b,y*8.7f+w*cross,seed+314);
  }
  return h;
}
}
float BreastPattern::Spot::distance2(float u,float v)const{
  const float a=u-x,b=v-y;
  return square((cosine*a+sine*b)/rx)+square((cosine*b-sine*a)/ry);
}
BreastPattern::Spot BreastPattern::duct(double i,const Profile &p)const{
  // 中央褶有一个偏心开口，其余按面积向外散开。位置与闭合程度无关。
  const auto key=seed_+uint32_t(std::fmod(i,4294967296.))*53u;
  const float angle=float(std::fmod(i*2.3999632297,tau))+.8f*(random01(key+1)-.5f);
  const float r=i==0?.045f:.54f*float(std::sqrt((i+random01(key+2)*.85)/count_));
  const float tilt=angle+.9f*(random01(key+3)-.5f);
  const float open=1/(1+std::max(0.f,float(p.duct_closure))*1.10f*square(random01(key+4)));
  const float size=(.245f+.105f*random01(key+5))*std::abs(float(p.duct_size));
  return {radius_*r*std::cos(angle),radius_*r*std::sin(angle),size,size*(.69f+.25f*random01(key+6))*open,
          std::cos(tilt),std::sin(tilt),(.225f+.115f*random01(key+7))*open};
}
BreastPattern::BreastPattern(const BreastFrame &frame,const Profile &p,unsigned side):frame_(frame){
  if(!frame||p.breast_mode==0)return;
  full_=p.breast_mode==3||(p.breast_mode==1&&!frame.hd);
  if(full_){
    stretch_x_+=.5f*std::max(0.f,float(p.nipple_oval));
    stretch_y_+=.5f*std::max(0.f,-float(p.nipple_oval));
    tip_bias_=ratio(2.2f*float(p.nipple_tip))-1;
    shoulder_=ratio(1.15f*float(p.nipple_shoulder));
  }
  radius_=4.35f*std::abs(float(p.nipple_radius));
  areola_=full_?18.f*std::abs(float(p.areola_radius)):0;
  seed_=mix_bits(uint32_t(int32_t(std::round(std::fmod(p.breast_seed,1.e8))))+0xba3693u+side*191u);
  const float angle=random01(seed_)*tau;
  cosine_=std::cos(angle);sine_=std::sin(angle);
  count_=std::max(0.,std::round(p.duct_count));
  for(size_t i=0;i<ducts_.size()&&i<count_;++i)ducts_[i]=duct(double(i),p);
  if(areola_>0&&p.gland_width!=0){
    gland_count_=9+mix_bits(seed_+40)%8;
    for(unsigned j=0;j<gland_count_;++j){
      const auto key=seed_+1207+17*j;
      const float theta=(j+.68f*random01(key))*tau/gland_count_;
      const float r=std::lerp(.39f,.89f,random01(key+1))*areola_;
      const float size=(.82f+.85f*random01(key+2))*std::abs(float(p.gland_width));
      const float c=std::cos(theta),s=std::sin(theta);
      glands_[j]={r*c,r*s,size,size*(.72f+.49f*random01(key+3)),c,s,.22f+.32f*random01(key+4)};
    }
  }
}
float BreastPattern::reach()const{return std::max(areola_*1.12f,radius_*1.46f*std::max(stretch_x_,stretch_y_));}
float BreastPattern::contour(float q)const{
  if(q>=1)return 0;
  if(q<=0)return 1;
  if(tip_bias_!=0)q/=1+tip_bias_*square(1-q)*(1-q);
  if(shoulder_!=1)q/=q+shoulder_*(1-q);
  return bell(q)*(1+.35f*q);
}

BreastPattern::Extent BreastPattern::extent(Vec3 point,float radius,const Profile &p)const{
  Extent e;
  if(!reach())return e;
  const auto d=point-frame_.origin;
  if(dot(d,d)>square(1.6f*reach()+radius))return e;
  const float distance=std::sqrt(square(dot(d,frame_.across))+square(dot(d,frame_.up)));
  const float r=distance/std::max(stretch_x_,stretch_y_)-radius;
  if(gland_count_&&distance-radius<1.12f*areola_&&distance+radius>.99f*radius_)e.detail=.54f*std::abs(float(p.gland_height));
  if(radius_>0&&r<(full_?1.44f:.83f)*radius_){
    if(full_){
      // 以包围球到中心的最短距离估算最高轮廓，留出偏心和椭圆项的余量。
      const float t=std::max(0.f,r/radius_);
      const float q=square(std::max(0.f,.97f*t-.095f*t*t-.036f)/1.30f);
      e.crown=1.18f*float(p.nipple_height)*contour(q);
      e.detail+=1.18f*std::abs(float(p.nipple_height))*(.18f*std::abs(float(p.nipple_base))+
        std::abs(float(p.nipple_indent))*bell(q/.185f));
      e.detail+=.48f*std::abs(float(p.nipple_root_folds));
    }
    e.detail+=.85f*std::abs(float(p.nipple_folds));
    if(p.nipple_fold_density)e.detail+=.24f*std::abs(float(p.nipple_mid_folds));
    if(count_&&p.duct_size!=0&&r<.83f*radius_)e.detail+=.34f*std::abs(float(p.duct_depth));
  }
  if(r<reach())e.detail+=.40f*std::abs(float(p.chest_depth))+.12f*std::abs(float(p.chest_fine))+.019f*std::abs(float(p.chest_grain));
  e.crown*=float(p.strength);e.detail*=std::abs(float(p.strength));
  return e;
}

BreastSample BreastPattern::sample(Vec3 point,float step,float compression,const Profile &p)const{
  BreastSample result;
  const auto delta=point-frame_.origin;
  const float extent=reach();
  if(!extent||dot(delta,delta)>square(1.6f*extent))return result;
  const float a=dot(delta,frame_.across),b=dot(delta,frame_.up);
  const float x0=cosine_*a+sine_*b,y0=cosine_*b-sine_*a,r=std::sqrt(x0*x0+y0*y0);
  if(r>=extent)return result;
  const float x=cosine_*(a/stretch_x_)+sine_*(b/stretch_y_);
  const float y=cosine_*(b/stretch_y_)-sine_*(a/stretch_x_);
  const float t=radius_>0?std::sqrt(x*x+y*y)/radius_:2.f;
  const float tip=1-smooth(.48f,.83f,t);
  float pigment=0,rough=0;
  if(areola_>0){
    const float border=r/areola_+.031f*std::sin(.62f*x0+.27f*y0)*std::cos(.51f*y0);
    const float mask=1-smooth(.79f,1.065f,border);
    result.coverage=mask;
    pigment=mask*(.15f+.038f*std::sin(.75f*x0)*std::cos(.94f*y0));
    rough=-.035f*mask;
    if(mask&&t>.99f)for(unsigned j=0;j<gland_count_;++j){
      const auto &spot=glands_[j];
      const float d2=spot.distance2(x0,y0);
      if(d2>=1)continue;
      const float w=mask*smooth(.99f,1.4f,t)*filter(step,spot.rx)*float(p.gland_height);
      const float mound=w*bell(d2),pit=w*bell(12*d2)*filter(step,.31f*spot.rx);
      result.height+=spot.depth*(mound-.39f*pit);
      pigment+=.24f*pit-.15f*mound;
      rough-=.17f*mound;
    }
  }
  if(t<1.44f){
    // 截面从中心就开始弯曲，斜率在根部连续归零。轻微的偏心、长短轴差异随静止面转动。
    const float u=x/radius_,v=y/radius_;
    const float shape=square(u*(.99f+.054f*v)+.043f*v*v-.036f)+square(v*(1.04f-.049f*u)+.026f*u);
    const float q=shape/square(1.30f);
    const float crown=contour(q);
    result.coverage=std::max(result.coverage,full_?crown:tip);
    if(full_){
      const float base=.18f*float(p.nipple_base)*bell(square((q-.68f)/.32f));
      const float indent=float(p.nipple_indent)*bell(q/.185f);
      result.height+=1.18f*float(p.nipple_height)*(crown+base-indent)*filter(step,radius_);
      pigment+=.064f*crown;
      rough-=.06f*crown;
    }
    float folds=middle_folds(x,y,t,tip,radius_,step,full_,seed_,p);
    if(p.nipple_folds!=0||(full_&&p.nipple_root_folds!=0)){
      // 侧壁短褶与根部环褶保留不连续性。HD 的形态已包含侧壁及根部。
      const float phase=.65f*std::sin(1.6f*x+.52f*y)+.4f*std::sin(1.26f*y);
      if(full_&&t>.44f&&p.nipple_root_folds!=0){
        const float theta=std::atan2(y,x);
        const float flank=bell(square((t-.83f)/.39f));
        const float side=flank*square(.5f+.5f*std::cos(9*theta+1.18f*phase+.69f*std::sin(4*theta)));
        const float root=bell(square((t-1.16f+.068f*phase)/.17f))*(.54f+.46f*std::sin(5*theta+phase));
        folds+=(.074f*flank-.195f*side-.225f*root)*(1+.34f*compression)*filter(step,.68f)*float(p.nipple_root_folds);
      }
      if(tip&&p.nipple_folds!=0){
        // 大小不一的起伏由弯曲的浅沟分隔，短褶沿各自的曲线渐隐。
        // 宽缓起伏与小尺度纹理分别过滤，拉远时仍保留可分辨的结构。
        const float a=x+.22f*std::sin(1.9f*y+phase),b=y+.20f*std::sin(2.1f*x+.72f*phase)+.11f*phase;
        // 起伏横跨整个端面，沟底比入口窄，拉远后仍能看到两侧的体积。
        const float lobes=.154f*std::sin(1.96f*a+1.04f*b)+.126f*std::cos(2.32f*b-.64f*a+.72f*phase);
        const auto groove=[](float d){return .68f*bell(d*d)+.32f*bell(.30f*d*d);};
        const float crease=groove((b+.11f*std::sin(3.6f*a))/(.47f+.075f*phase))*bell(square((a+.23f)/3.30f));
        const float branch=groove((a-.42f*b+.20f*std::sin(2.32f*b)-.57f)/.42f)*bell(square((b-.99f)/1.56f));
        const float short_fold=groove((a+.43f*b+.93f+.20f*std::sin(3.4f*b+phase))/.38f)*bell(square((b+1.13f)/1.39f));
        // 沟槽相接时平滑合并，避免切换深度时产生法线折线。
        const float channels=std::sqrt(square(.34f*crease)+square(.29f*branch)+square(.23f*short_fold));
        const float fine=.046f*std::sin(5.25f*a+phase)*std::cos(4.6f*b-1.4f*a);
        const float scale=full_?1.f:.32f;
        folds+=scale*tip*(lobes*filter(step,1.f)-channels*filter(step,.62f)+fine*filter(step,.26f))*float(p.nipple_folds);
      }
    }
    result.height+=folds;
    pigment-=folds*.55f;
    if(tip&&count_&&p.duct_size!=0&&p.duct_depth!=0){
      // 一般数量预存布局。增加数量时只计算半径可能相交的索引。
      // 开口的短轴可能小于一个网格步长。扩展采样核并按面积补偿深度，
      // 不让一次采样落在两点之间就把整个开口丢掉。
      const float footprint2=square(.72f*step);
      const float margin=1.65f*std::sqrt(square(.35f*float(p.duct_size))+footprint2);
      const float visibility=filter(step,.54f*radius_/float(std::sqrt(count_)));
      if(visibility){
        const float local_r=t*radius_;
        const double first=std::max(0.,std::floor(count_*square(std::max(0.f,(local_r-margin)/(.54f*radius_))))-1);
        const double last=std::min(count_,std::ceil(count_*square((local_r+margin)/(.54f*radius_)))+1);
        auto add=[&](const Spot &spot){
          const float dx=x-spot.x,dy=y-spot.y;
          if(dx*dx+dy*dy>=margin*margin)return;
          const float xx=square(spot.rx)+footprint2,yy=square(spot.ry)+footprint2;
          const float d2=square(spot.cosine*dx+spot.sine*dy)/xx+square(spot.cosine*dy-spot.sine*dx)/yy;
          if(.38f*d2>=1)return;
          const float depth=spot.depth*spot.rx*spot.ry/std::sqrt(xx*yy);
          const float pit=tip*visibility*depth*(.56f*bell(d2)+.44f*bell(.38f*d2))*float(p.duct_depth)*(full_?1.f:.40f);
          result.height-=pit;
          pigment+=1.45f*pit;rough-=.52f*pit;
        };
        add(ducts_[0]);
        for(double i=std::max(1.,first);i<last;++i)add(i<ducts_.size()?ducts_[size_t(i)]:duct(i,p));
      }
    }
  }
  if(result.coverage>0){
    // 侧面由纵褶主导，细纹与其平滑交叠。旧 HD 的端面只补充一层浅纹。
    const float scale=full_?1-.38f*bell(square((t-.79f)/.48f)):.23f;
    const float h=texture_height(x0,y0,r,step,compression,seed_,p)*result.coverage*scale;
    result.height+=h;
    pigment-=.68f*h;
    rough-=.28f*h;
  }
  result.complexion={pigment*float(p.areola_pigment),rough*float(p.areola_roughness)};
  return result;
}
}
