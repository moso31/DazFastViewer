#include "crowd/model.h"
#include "crowd/math.h"
#include <tuple>
#include "crowd/layout.h"
#include <nlohmann/json.hpp>
#include <bit>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace dfv::crowd {
using J=nlohmann::json;
std::shared_ptr<const Mask> make_mask(std::string name,int w,int h,std::vector<uint8_t> pixels,MaskPreset preset,uint32_t variation) {
  if(w<1||h<1||w>2048||h>2048||pixels.size()!=size_t(w)*h)throw std::runtime_error("人群遮罩尺寸无效");
  const auto weight=std::accumulate(pixels.begin(),pixels.end(),uint64_t(0));
  return std::make_shared<const Mask>(Mask{std::move(name),w,h,std::move(pixels),weight,preset,variation});
}
size_t count(const Config &c) {
  const auto &mask=c.procedural?noise_preview(c):c.mask;
  const double coverage=mask?double(mask->weight)/(255.*mask->pixels.size()):1.;
  const double volume=c.width*c.depth*(c.project_ground?1.:c.height);
  return size_t(std::round(std::min<double>(c.limit,volume*c.density*coverage)));
}
void validate(const Config &c) {
  // 保证在单精度坐标下仍能分辨厘米级的接触距离。
  auto valid=[](double v,double a,double b){return v>=a&&v<=b;};
  if(!valid(c.width,.001,100000)||!valid(c.depth,.001,100000)||!valid(c.height,.001,100000)||
     !valid(c.density,0,1.e12)||c.limit<0||c.limit>max_people||c.seed<0||
     !valid(c.radius,.01,.5)||!valid(c.gravity,0,1000)||c.steps<1||c.steps>100000||
     c.draw_limit<1||c.draw_limit>max_people)throw std::runtime_error("人群参数无效");
  if(!valid(c.frequency,.000001,1.e6)||!valid(c.threshold,0,1)||!valid(c.contrast,0,1.e6)||
     !valid(c.edge_fade,0,.5)||c.octaves<1||c.octaves>10)throw std::runtime_error("人群分形噪声参数无效");
  if(!valid(c.person_scale,min_scale,max_scale))throw std::runtime_error("默认人物倍率无效");
  for(const auto &[index,scale]:c.scale_overrides)
    if(index>=max_people||!valid(scale,min_scale,max_scale))throw std::runtime_error("人物编号或倍率无效");
  if(c.settled&&(c.settled->people.size()>max_simulated||c.settled->people.size()!=count(c)))
    throw std::runtime_error("人群帧与体积人数不匹配");
}
bool same_distribution(const Config &a,const Config &b) {
  return a.width==b.width&&a.depth==b.depth&&a.project_ground==b.project_ground&&
         (a.project_ground||a.height==b.height)&&a.density==b.density&&
         a.seed==b.seed&&a.limit==b.limit&&a.children==b.children&&a.procedural==b.procedural&&
         (a.procedural?(a.frequency==b.frequency&&a.octaves==b.octaves&&
             a.threshold==b.threshold&&a.contrast==b.contrast&&a.edge_fade==b.edge_fade):a.mask==b.mask);
}
bool same_size(const Config &a,const Config &b){
  return a.person_scale==b.person_scale&&a.scale_overrides==b.scale_overrides;
}
void update_pose(const Config &previous,Config &next){
  if(next.mask&&next.mask==previous.mask&&next.mask->preset!=MaskPreset::image){
    const auto kind=next.mask->preset;
    const bool random=kind==MaskPreset::noise||kind==MaskPreset::clusters;
    if(random?next.seed!=previous.seed:(next.width!=previous.width||next.depth!=previous.depth))
      next.mask=preset_mask(kind,next,random?0:next.mask->variation);
  }
  if(!same_distribution(previous,next)){next.settled.reset();return;}
  if(!previous.settled||same_size(previous,next))return;
  // 已模拟的姿态也以自身脚底为支点，保留身体朝向和其他成员的位置。
  auto frame=std::make_shared<Frame>(*previous.settled);
  for(uint32_t i=0;i<frame->people.size();++i){
    const float dh=appearance(next,i).height-appearance(previous,i).height;
    auto &p=frame->people[i];p.center=p.center+p.axis*(.5f*dh);
  }
  next.settled=std::move(frame);
}
uint32_t random_bits(uint32_t x){
  x^=x>>16;x*=0x7feb352dU;x^=x>>15;x*=0x846ca68bU;return x^(x>>16);
}
static double unit(uint32_t x){return (random_bits(x)+.5)/4294967296.;}
// 二维梯度噪声。每层改变梯度种子并将频率加倍，避免各层在整数 UV 上同步过零。
double noise_density(const Config &c,double u,double v){
  constexpr double d=.7071067811865476;
  constexpr double directions[8][2]={{1,0},{-1,0},{0,1},{0,-1},{d,d},{d,-d},{-d,d},{-d,-d}};
  const auto smooth=[](double t){return t*t*t*(t*(6*t-15)+10);};
  double signal=0,weight=0,amplitude=1,frequency=c.frequency;
  for(int level=0;level<c.octaves;++level){
    const auto seed=random_bits(uint32_t(c.seed)+0x9e3779b9u*level);
    const double x=u*frequency+unit(seed),y=v*frequency+unit(seed+1);
    const auto ix=uint32_t(x),iy=uint32_t(y);
    const double dx=x-ix,dy=y-iy;
    const auto grad=[&](unsigned i,unsigned j){
      const auto &g=directions[random_bits(seed^((ix+i)*73856093u)^((iy+j)*19349663u))&7];
      return g[0]*(dx-i)+g[1]*(dy-j);
    };
    const double a=smooth(dx),b=smooth(dy);
    signal+=amplitude*std::lerp(std::lerp(grad(0,0),grad(1,0),a),std::lerp(grad(0,1),grad(1,1),a),b);
    weight+=amplitude;amplitude*=.5;frequency*=2;
  }
  const double value=std::clamp(.5+signal/weight,0.,1.);
  const double density=std::clamp((value-c.threshold)*c.contrast,0.,1.);
  if(c.edge_fade==0)return density;
  // 在阈值和对比度之后衰减，满密度区也能渐隐。两个轴独立过渡，四角会更稀疏。
  // 借原始噪声让过渡带沿边起伏。偏移在两端为零，限制在 ±1 可保证曲线单调且不越界。
  const double bias=std::clamp(4*(value-.5),-1.,1.);
  const auto fade=[&](double t){
    const double x=std::clamp(std::min(t,1.-t)/c.edge_fade,0.,1.);
    return smooth(x+bias*x*(1.-x));
  };
  return density*fade(u)*fade(v);
}
std::shared_ptr<const Mask> noise_preview(const Config &c){
  // 固定的分层积分用于人数和缩略图，结果与相机、绘制预算和后台细分深度无关。
  auto key=std::tuple{c.seed,c.frequency,c.octaves,c.threshold,c.contrast,c.edge_fade};
  static thread_local decltype(key) last{};
  static thread_local std::shared_ptr<const Mask> preview;
  if(preview&&last==key)return preview;
  constexpr int side=80;
  std::vector<uint8_t> pixels(side*side);
  for(uint32_t i=0;i<pixels.size();++i){
    const double u=(i%side+unit(i*2))/side,v=(i/side+unit(i*2+1))/side;
    pixels[i]=uint8_t(std::round(255*noise_density(c,u,v)));
  }
  preview=make_mask("柏林分形噪声",side,side,std::move(pixels));last=key;
  return preview;
}
// 在俯视平面生成平滑的灰度密度场。低频决定成片留空的区域，高频打散边缘。
static double noise(double x,double y,uint32_t seed){
  const auto ix=int(std::floor(x)),iy=int(std::floor(y));
  const auto sample=[&](int a,int b){return unit(seed^uint32_t(a)*73856093u^uint32_t(b)*19349663u);};
  const auto ease=[](double t){return t*t*(3-2*t);};
  const double s=ease(x-ix),t=ease(y-iy);
  return std::lerp(std::lerp(sample(ix,iy),sample(ix+1,iy),s),std::lerp(sample(ix,iy+1),sample(ix+1,iy+1),s),t);
}
std::shared_ptr<const Mask> preset_mask(MaskPreset kind,const Config &c,uint32_t variation){
  const char *name;
  switch(kind){
    case MaskPreset::circle:name="圆形";break;
    case MaskPreset::rounded:name="圆角矩形";break;
    case MaskPreset::noise:name="随机噪声";break;
    case MaskPreset::clusters:name="自然聚集";break;
    default:throw std::runtime_error("未知的俯视遮罩预设");
  }
  constexpr int side=256;
  std::vector<uint8_t> pixels(side*side);
  const auto seed=random_bits(uint32_t(c.seed)+variation*0x9e3779b9u);
  const auto ramp=[](double v){return std::clamp(v,0.,1.);};
  // 极细长体积也至少保留中央几个有效像素。
  const double span=std::max(std::min(c.width,c.depth),std::max(c.width,c.depth)*4/side);
  for(int j=0;j<side;++j)for(int i=0;i<side;++i){
    const double u=(i+.5)/side,v=(j+.5)/side;
    const double x=std::abs(u-.5),y=std::abs(v-.5);
    double density;
    if(kind==MaskPreset::circle||kind==MaskPreset::rounded){
      const double radius=kind==MaskPreset::circle?.49:.19;
      const double dx=kind==MaskPreset::circle?x*c.width/span:std::max(0.,(x-.5)*c.width/span+radius+.02);
      const double dy=kind==MaskPreset::circle?y*c.depth/span:std::max(0.,(y-.5)*c.depth/span+radius+.02);
      density=ramp((radius-std::sqrt(dx*dx+dy*dy))/.025);
    }else{
      const double field=.60*noise(u*6,v*6,seed)+.27*noise(u*14,v*14,seed+1)+.13*noise(u*38,v*38,seed+2);
      if(kind==MaskPreset::noise)density=ramp((field-.37)*3.7);
      else{
        // 多个略有偏移的聚集中心，中间自然留出空地和通道。
        constexpr double centers[][4]={{.23,.27,.25,.22},{.69,.22,.255,.16},{.79,.59,.19,.24},{.43,.72,.24,.23},{.15,.75,.11,.14},{.45,.43,.13,.115}};
        double strength=0;
        uint32_t k=seed;
        for(const auto &p:centers){
          const double dx=(u-p[0]+(unit(++k)-.5)*.11)/p[2];
          const double dy=(v-p[1]+(unit(++k)-.5)*.11)/p[3];
          strength=std::max(strength,1-dx*dx-dy*dy);
        }
        density=ramp((strength-.16)*1.35+(field-.5)*2.25)*ramp(strength*6)*ramp((.48-std::max(x,y))*17);
      }
    }
    pixels[size_t(j)*side+i]=uint8_t(std::round(255*density));
  }
  return make_mask(name,side,side,std::move(pixels),kind,variation);
}
static Appearance base_appearance(const Config &c,uint32_t i){
  const uint32_t bits=random_bits(i+uint32_t(c.seed)*0x9e3779b9u);
  const bool child=c.children&&bits%5==0;
  const int model=int((bits>>7)&1)+(child?2:0);
  const float height=(child?1.21f:(model?1.65f:1.76f))+.20f*(float(bits>>16)/65535.f-.5f);
  return {model,height,bits};
}
Appearance appearance(const Config &c,uint32_t i){
  auto a=base_appearance(c,i);
  a.height*=float(c.scale(i));return a;
}
Placement::Placement(const Config &c,const ir::Transform &transform,float height)
    :projected(c.project_ground),world(transform),ground(height){
  if(projected){
    const auto inv=ir::inverse(world).value;
    vertical={inv[2],inv[6],inv[10]};axis=unit_vector(vertical);
  }
}
Person Placement::place(Person p,float h)const{
  if(!projected)return p;
  const auto foot=p.center-p.axis*(.5f*h);
  return {foot+vertical*(ground-world.point(foot).z)+axis*(.5f*h),axis};
}
Frame generate(const Config &c,const ir::Transform &world,float ground_height){
  validate(c);
  Frame frame;
  const size_t n=count(c);
  if(!n)return frame;
  if(n>max_simulated)throw std::runtime_error("逐人模拟和定格最多支持 100 万人，请降低人数或使用程序化布置");
  const Placement placement(c,world,ground_height);
  frame.people.resize(n);
  if(c.procedural){
    const Layout layout(c);
    for(uint32_t i=0;i<n;++i)frame.people[i]=layout.person(c,placement,i);
    return frame;
  }
  const auto *mask=c.mask.get();
  if(mask&&mask->weight==255*mask->pixels.size())mask=nullptr;
  std::vector<uint64_t> cdf;
  if(mask){
    cdf.reserve(mask->pixels.size());
    uint64_t weight=0;
    for(auto value:mask->pixels)cdf.push_back(weight+=value);
  }
  // 各层分开抖动。即使数量达到上限也覆盖整个长条，不从体积的一端截断。
  const size_t layers=c.project_ground?1:std::min(n,size_t(std::max(1.,std::floor(c.height/1.87))));
  const double dz=c.height/layers;
  for(size_t layer=0;layer<layers;++layer){
    const size_t first=n*layer/layers,m=n*(layer+1)/layers-first;
    const size_t cols=size_t(std::clamp(std::round(std::sqrt(m*c.width/c.depth)),1.,double(m)));
    const size_t rows=(m+cols-1)/cols;
    for(size_t j=0;j<m;++j){
      const uint32_t i=uint32_t(first+j),key=uint32_t(c.seed)*1664525u+i*7;
      const double rx=unit(key+1),ry=unit(key+2);
      double x,y;
      if(mask){
        // 对亮度积分做分层采样。全黑像素的积分区间为空，无须反复拒绝随机点。
        const uint64_t value=uint64_t((j+unit(key+3))*mask->weight/m);
        const size_t pixel=std::upper_bound(cdf.begin(),cdf.end(),value)-cdf.begin();
        x=(pixel%mask->width+rx)/mask->width;
        y=1.-(pixel/mask->width+ry)/mask->height;
      }else{
        const size_t cell=size_t((j+.5)*cols*rows/m);
        x=(cell%cols+.20+.60*rx)/cols;
        y=(cell/cols+.20+.60*ry)/rows;
      }
      // 布局与个人尺寸分开，改倍率不重新抽样站位、层数或遮罩。
      const float h=base_appearance(c,i).height;
      const double bottom=layer*dz+(layers==1?0.:unit(key+4)*std::max(0.,dz-h));
      const float height=h*float(c.scale(i));
      frame.people[i]=placement.place({{float((x-.5)*c.width),float((y-.5)*c.depth),float(bottom+.5*height)}},height);
    }
  }
  return frame;
}

// DUFEX 内嵌灰度和定格后的姿态，避免依赖外部遮罩，也不保存百万份网格。
static std::string hex(const uint8_t *bytes,size_t size) {
  constexpr char digits[]="0123456789abcdef";
  std::string result(size*2,'0');
  for(size_t i=0;i<size;++i){result[2*i]=digits[bytes[i]>>4];result[2*i+1]=digits[bytes[i]&15];}
  return result;
}
static void decode(const std::string &s,uint8_t *destination,size_t n){
  if(s.size()!=2*n)throw std::runtime_error("人群数据长度错误");
  auto digit=[](char c)->int{
    if(c>='0'&&c<='9')return c-'0';
    if(c>='a'&&c<='f')return c-'a'+10;
    throw std::runtime_error("人群数据编码无效");
  };
  for(size_t i=0;i<n;++i)destination[i]=uint8_t(digit(s[2*i])*16+digit(s[2*i+1]));
}
static_assert(sizeof(Person)==24&&std::is_trivially_copyable_v<Person>&&std::endian::native==std::endian::little);
J json(const Config &c){
  validate(c);
  J j={{"width",c.width},{"depth",c.depth},{"height",c.height},{"density",c.density},{"limit",c.limit},
       {"seed",c.seed},{"radius",c.radius},{"gravity",c.gravity},{"steps",c.steps},{"draw_limit",c.draw_limit},
       {"children",c.children},{"use_library",c.use_library}};
  j["person_scale"]=c.person_scale;
  j["project_ground"]=c.project_ground;
  j["distribution"]=c.procedural?"perlin":"uv";
  j["noise"]={{"frequency",c.frequency},{"octaves",c.octaves},{"threshold",c.threshold},{"contrast",c.contrast},
              {"edge_fade",c.edge_fade}};
  if(!c.scale_overrides.empty()){
    auto &values=j["individual_scales"]=J::array();
    for(const auto &[index,s]:c.scale_overrides)values.push_back({index,s});
  }
  if(const auto &m=c.mask)j["mask"]={{"name",m->name},{"width",m->width},{"height",m->height},{"gray8",hex(m->pixels.data(),m->pixels.size())}};
  if(c.mask&&c.mask->preset!=MaskPreset::image){j["mask"]["preset"]=int(c.mask->preset);j["mask"]["variation"]=c.mask->variation;}
  if(const auto &f=c.settled){
    j["frame"]=f->number;
    j["pose_f32le"]=hex(reinterpret_cast<const uint8_t *>(f->people.data()),f->people.size()*sizeof(Person));
  }
  return j;
}
Config from_json(const J &j){
  Config c;
  j.at("width").get_to(c.width);j.at("depth").get_to(c.depth);j.at("height").get_to(c.height);
  j.at("density").get_to(c.density);j.at("limit").get_to(c.limit);j.at("seed").get_to(c.seed);
  j.at("radius").get_to(c.radius);j.at("gravity").get_to(c.gravity);j.at("steps").get_to(c.steps);
  j.at("draw_limit").get_to(c.draw_limit);j.at("children").get_to(c.children);j.at("use_library").get_to(c.use_library);
  c.person_scale=j.value("person_scale",1.);
  c.project_ground=j.value("project_ground",false);
  const auto mode=j.value("distribution",std::string("uv"));
  if(mode!="uv"&&mode!="perlin")throw std::runtime_error("未知的人群分布模式");
  c.procedural=mode=="perlin";
  if(j.contains("noise")){
    const auto &noise=j.at("noise");
    noise.at("frequency").get_to(c.frequency);noise.at("octaves").get_to(c.octaves);
    noise.at("threshold").get_to(c.threshold);noise.at("contrast").get_to(c.contrast);
    // 旧定格帧和单人倍率依赖原分布的编号，保留这些场景的原有人数和位置。
    const bool keep_layout=c.procedural&&(j.contains("pose_f32le")||j.contains("individual_scales"));
    c.edge_fade=noise.value("edge_fade",keep_layout?0.:c.edge_fade);
  }
  if(j.contains("individual_scales")){
    const auto &values=j.at("individual_scales");
    if(!values.is_array()||values.size()>max_people)throw std::runtime_error("人物倍率列表无效");
    for(const auto &entry:values){
      if(!entry.is_array()||entry.size()!=2||!entry.at(0).is_number_integer()||
         entry.at(0).get<uint64_t>()>=max_people||
         !c.scale_overrides.emplace(entry.at(0).get<uint32_t>(),entry.at(1).get<double>()).second)
        throw std::runtime_error("人物编号重复或越界");
    }
  }
  validate(c);
  if(j.contains("mask")){
    const auto &m=j.at("mask");const int w=m.at("width"),h=m.at("height");
    if(w<=0||h<=0||w>2048||h>2048)throw std::runtime_error("人群遮罩超出尺寸");
    std::vector<uint8_t> pixels(size_t(w)*h);
    decode(m.at("gray8").get_ref<const std::string &>(),pixels.data(),pixels.size());
    const int preset=m.value("preset",0);
    if(preset<0||preset>int(MaskPreset::clusters))throw std::runtime_error("人群遮罩预设无效");
    c.mask=make_mask(m.at("name"),w,h,std::move(pixels),MaskPreset(preset),m.value("variation",0u));
  }
  if(j.contains("pose_f32le")){
    const auto n=count(c);
    if(n>max_simulated)throw std::runtime_error("人群定格超出 100 万人的模拟上限");
    auto f=std::make_shared<Frame>();f->number=j.at("frame");f->people.resize(n);
    decode(j.at("pose_f32le").get_ref<const std::string &>(),reinterpret_cast<uint8_t *>(f->people.data()),f->people.size()*sizeof(Person));
    for(const auto &[p,a]:f->people)if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||
       !(std::abs(a.x*a.x+a.y*a.y+a.z*a.z-1)<.001f))throw std::runtime_error("人群姿态数据无效");
    c.settled=std::move(f);
  }
  return c;
}
}
