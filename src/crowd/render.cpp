#include "crowd/render.h"
#include "crowd/math.h"
#include <numbers>

namespace dfv::crowd {
namespace {
using ir::Mesh;
void tri(Mesh &m,uint32_t a,uint32_t b,uint32_t c,uint32_t material){
  ir::Triangle t;t.vertices={a,b,c};t.material_slot=material;t.source_polygon=uint32_t(m.triangles.size());m.triangles.push_back(t);
}
// 无需外部内容库的中景模板。高度归一，四肢分别建模以保留空隙和轮廓。
Mesh silhouette(bool female,bool child){
  Mesh mesh;
  auto part=[&](Vec3 a,Vec3 b,float rx,float ry,float top,uint32_t slot){
    const auto start=uint32_t(mesh.positions.size());
    for(int k=0;k<2;++k)for(int j=0;j<4;++j){
      const float angle=(j+.5f)*std::numbers::pi_v<float>*.5f;
      const float s=k?top:1;
      mesh.positions.push_back((k?b:a)+Vec3{std::cos(angle)*rx*s,std::sin(angle)*ry*s,0});
    }
    for(int j=0;j<4;++j){
      const auto x=start+j,y=start+(j+1)%4;
      tri(mesh,x,y,x+4,slot);tri(mesh,x+4,y,y+4,slot);
    }
    tri(mesh,start,start+2,start+1,slot);tri(mesh,start,start+3,start+2,slot);
    tri(mesh,start+4,start+5,start+6,slot);tri(mesh,start+4,start+6,start+7,slot);
  };
  const float neck=child?.29f:.34f,hip=child?-.06f:-.015f,shoulder=female?.112f:.133f;
  for(float side:{-1.f,1.f}){
    const float foot=side*.067f;
    part({foot,-.022f,-.5f},{foot,0,-.458f},.049f,.097f,.92f,0);
    part({foot,0,-.465f},{side*.049f,0,hip+.04f},.043f,.060f,1.54f,2);
    part({side*.151f,-.023f,hip-.10f},{side*(shoulder+.015f),0,neck-.105f},.028f,.039f,1.25f,1);
    part({side*(shoulder+.015f),0,neck-.125f},{side*(shoulder-.018f),0,neck-.025f},.048f,.062f,.9f,3);
  }
  part({0,0,hip},{0,0,neck},.137f,.088f,female?1.04f:1.24f,3);
  part({0,-.008f,neck-.006f},{0,0,.466f},child?.088f:.073f,.092f,1.10f,1);
  part({0,0,.44f},{0,.005f,.50f},child?.105f:.088f,.101f,.70f,4);
  if(female)part({0,.047f,neck-.04f},{0,.043f,.46f},.083f,.039f,1.14f,4);
  return mesh;
}
struct Candidate {
  uint32_t index,source;
  float x,y,z,px,area_scale,pullback,area;
  bool in_view;
  uint32_t population,first_mark=0,marks=0;
  bool marks_only=false;
};
struct Mark {uint32_t index,source;float radius,pullback;bool multicolor;};
constexpr size_t triangle_budget=600000;
constexpr size_t preview_limit=8192;
// 仅压缩分箱坐标，绘制仍用人物的真实位置。为快速连滚再留一层稀疏采样，
// 每轴最多占用 1.364 个画面宽度的分箱预算。面积换算用于保持各圈的覆盖率。
float bin_coordinate(float p,float extent,float radius,float &area_scale){
  const float edge=.5f*detail_extent*extent,outer=.5f*near_extent*extent;
  const float d=std::abs(p);
  if(d<=edge)return p;
  if(d>edge+radius)area_scale*=d>outer+radius?outer_stride:near_stride;
  const float near_part=(std::min(d,outer)-edge)/near_stride;
  const float far_part=std::clamp(d-outer,0.f,.5f*preview_extent*extent-outer)/outer_stride;
  return std::copysign(edge+near_part+far_part,p);
}
}
Person Stats::person(const Config &c,const Placement &placement,uint32_t index)const{
  if(layout)return layout->person(c,placement,index);
  return placement.place(frame->people.at(index),appearance(c,index).height);
}

static Stats draw_impl(const Library &library,const Config &c,const Frame *frame,const Layout *layout,
                       const ir::Camera &camera,const Placement &placement,Mesh &out,FaceRanges *ranges,bool preview=false){
  const auto &world=placement.world;
  const Vec3 ground_normal{world.value[8],world.value[9],world.value[10]};
  const size_t n=frame?frame->people.size():layout->size();
  Stats stats;stats.total=n;stats.preview=preview;
  const size_t triangle_limit=preview?preview_limit*5:triangle_budget;
  size_t budget=std::min(size_t(c.draw_limit),triangle_limit/5);
  // 大群中有近景成员时，预先为立体人物腾出三角形，避免全被远景轮廓占用。
  const size_t close_budget=std::min(budget,preview?preview_limit/2:triangle_budget/8);
  const auto view=ir::inverse(camera.transform)*world;
  const auto local_camera=ir::inverse(world)*camera.transform;
  const auto eye=local_camera.point({});
  const Vec3 forward{local_camera.value[2],local_camera.value[6],local_camera.value[10]};
  const auto facing=[&](Vec3 center,float pullback){return unit_vector(eye-center-forward*pullback);};
  const float focal=.5f*std::min(camera.width,camera.height)/std::tan(camera.fov*.5f);
  const float scale=std::cbrt(float(std::abs(ir::linear_determinant(world))));
  std::vector<Layout::Sample> samples;
  if(layout)samples=layout->visible(c,placement,camera,std::min<size_t>(4*budget,240000));
  stats.sampled=layout?samples.size():n;
  const auto person=[&](uint32_t source){
    if(layout)return samples[source].person;
    const auto &p=frame->people[source];
    return placement.projected?placement.place(p,appearance(c,source).height):p;
  };
  std::vector<Candidate> visible;
  visible.reserve(stats.sampled);
  ir::Bounds screen;
  bool grouped=false,has_close=false,has_transition=false;
  size_t represented=0;
  for(uint32_t j=0;j<stats.sampled;++j){
    const uint32_t i=layout?samples[j].index:j;
    const float h=appearance(c,i).height;
    const auto body=layout?samples[j].person:placement.place(frame->people[j],h);
    const auto p=view.point(body.center);
    const float size=h*scale;
    const float z=std::max(p.z,size*.0005f),x=focal*p.x/z,y=focal*p.y/z,px=focal*size/z;
    if(n>close_budget&&(p.z<-.6f*size||std::abs(x)>.5f*preview_extent*camera.width+px||
                                  std::abs(y)>.5f*preview_extent*camera.height+px))continue;
    // 相机背后的深度也会被钳到近裁面。即使人数未达到绘制上限，也不能
    // 让这些投影尺寸极大的成员排在真正可见的近景人物前面。
    const bool in_view=p.z>0&&std::abs(x)<=.5f*detail_extent*camera.width+.35f*px&&
                              std::abs(y)<=.5f*detail_extent*camera.height+.56f*px;
    if(in_view&&px>=20)has_close=true;
    has_transition|=px>=4&&px<30;
    if(!in_view)stats.partial_view=true;
    const uint32_t population=layout?samples[j].population:1;
    float sx=x,sy=y,area_scale=1,pullback=0,area=0;
    if(n>close_budget){
      sx=bin_coordinate(x,float(camera.width),px,area_scale);
      sy=bin_coordinate(y,float(camera.height),px,area_scale);
      if(area_scale>1){
        // 外圈色点朝向刚好能看到它的相机位置。若对着当前的近相机，
        // 拉远后下沿的面会过度倾斜，背对方向光而发黑。
        pullback=z*(2*std::max(std::abs(x)/camera.width,std::abs(y)/camera.height)-1);
      }
      // 同一次放置同时得到覆盖面积，避免对定格帧重复投影和查询身高。
      const float top=std::abs(dot(body.axis,facing(body.center,pullback)));
      const float side=std::sqrt(std::max(0.f,1-top*top));
      area=population*px*px*(.036f*top+.155f*side);
    }
    represented+=population;
    grouped|=population>1;
    visible.push_back({i,j,sx,sy,z,px,area_scale,pullback,area,in_view,population});screen.add({sx,sy,0});
  }
  stats.partial_view|=represented<n;
  if(has_close)budget=close_budget;
  std::vector<Mark> marks;
  size_t bodies=visible.size(),large_marks=0;
  if(visible.size()>budget||grouped){
    // 过渡区一个格子最多需要一个五面轮廓和四个补点。先预留这部分，
    // 否则优先升级中景模型后，剩余预算不足会在远处整带漏出地面。
    if(has_transition)budget=std::min(budget,triangle_limit/9);
    const auto b=screen.minimum;
    const float width=std::max(1.f,screen.maximum.x-b.x),height=std::max(1.f,screen.maximum.y-b.y);
    const auto cols=size_t(std::clamp(std::sqrt(budget*width/height),1.f,float(budget)));
    const auto rows=budget/cols;
    struct Bin {int sample=-1,alternate=-1;float area=0;};
    struct Tile {int nearest=-1,primary_bin=-1;uint32_t population=0;Bin bins[4];};
    std::vector<Tile> tiles(cols*rows);
    for(int i=0;i<int(visible.size());++i){
      const auto &p=visible[i];
      const auto x=std::min(cols*2-1,size_t((p.x-b.x)*(cols*2)/width));
      const auto y=std::min(rows*2-1,size_t((p.y-b.y)*(rows*2)/height));
      auto &tile=tiles[(y/2)*cols+x/2];
      tile.population+=p.population;
      const auto score=[&](int k){return focal/visible[k].px+(1.15f/4294967296.f)*random_bits(visible[k].index);};
      auto &slot=tile.nearest;
      const int quadrant=int((x&1)+2*(y&1));
      if(slot<0||(visible[slot].in_view!=p.in_view?p.in_view:score(slot)>score(i))){
        slot=i;tile.primary_bin=quadrant;
      }
      auto &bin=tile.bins[quadrant];
      bin.area+=p.area;
      if(bin.sample<0||random_bits(p.index)<random_bits(visible[bin.sample].index)){
        bin.alternate=bin.sample;bin.sample=i;
      }else if(bin.alternate<0)bin.alternate=i;
    }
    std::vector<Candidate> reduced;reduced.reserve(budget);
    const float tile_area=width*height/(cols*rows);
    bodies=0;
    for(auto &tile:tiles)if(tile.nearest>=0){
      auto &item=reduced.emplace_back(visible[tile.nearest]);
      ++bodies;
      if(tile.population<2||item.px>=30.f)continue;
      // 主人物进入轮廓档后只扣除他本人的面积，其他成员仍然参与遮挡。
      // 各成员错开切换，避免同一排全在一个像素阈值处改变形状。
      const float threshold=4.f+random_bits(item.index^0x5973u)*(5.f/4294967296.f);
      if(item.px>=threshold){
        auto &bin=tile.bins[tile.primary_bin];
        bin.area=std::max(0.f,bin.area-item.area/item.population);
        if(bin.sample==tile.nearest&&item.population==1)bin.sample=bin.alternate;
      }
      int occupied=0;
      float projected=0;
      for(const auto &bin:tile.bins)if(bin.sample>=0&&bin.area>0){
        ++occupied;projected+=bin.area/visible[bin.sample].area_scale;
      }
      if(!occupied)continue;
      // 光追会实际计算色点之间的重叠，提前按遮挡率压缩一次会导致远景漏地。
      // 分散站立的多人合并到少数位置后会额外互相遮挡。仅在投影密集时
      // 补偿这种重叠，保留稀疏区的原面积，极密时平滑限制到平均四层。
      const float overlap=1+.4f*std::clamp(projected/tile_area-.25f,0.f,1.f);
      const float limit_per_mark=4.f*tile_area/occupied;
      const float fade=std::clamp((30.f-item.px)/12.f,0.f,1.f);
      item.marks_only=item.px<threshold;
      if(item.marks_only)--bodies;
      item.first_mark=uint32_t(marks.size());
      for(const auto &bin:tile.bins)if(bin.sample>=0&&bin.area>0){
        const auto &p=visible[bin.sample];
        const float raw=bin.area*overlap;
        const float ratio=raw/(limit_per_mark*p.area_scale);
        const float area=fade*raw/std::sqrt(1+ratio*ratio);
        const float radius=std::sqrt(area/1.2990381f)*p.z/(focal*scale);
        const bool multicolor=!preview&&p.in_view&&p.population>1&&area>9;
        if(multicolor)++large_marks;
        marks.push_back({p.index,p.source,radius,p.pullback,multicolor});++item.marks;
      }
    }
    visible.swap(reduced);
  }
  // 先为每个保留的人形和色点分配三角形，再按投影大小升级。
  if(n<=budget&&!visible.empty()&&!has_close){
    // 全部使用远景轮廓时保持原编号顺序。按最近成员的深度换算 1/5 像素的局部距离。
    const float z=std::min_element(visible.begin(),visible.end(),[](const auto &a,const auto &b){return a.z<b.z;})->z;
    stats.subpixel_tolerance=.2f*z/(focal*scale);
  }else if(has_close)std::sort(visible.begin(),visible.end(),[](const auto &a,const auto &b){
    if(a.in_view!=b.in_view)return a.in_view;
    return a.px!=b.px?a.px>b.px:a.index<b.index;
  });
  static const Mesh mid[]={silhouette(false,false),silhouette(true,false),silhouette(false,true),silhouette(true,true)};
  size_t spare=triangle_limit-bodies*5-marks.size();
  // 大色点内部再分色，不增加覆盖面积。均匀分配可用名额，给近景留出升级空间。
  const auto split_marks=std::min(large_marks,spare/(has_close?12:3));
  size_t split_credit=0;
  spare-=split_marks*3;
  stats.marks=marks.size();
  out.positions.clear();out.triangles.clear();out.smooth=false;
  out.positions.reserve(std::min(triangle_budget,visible.size()*(preview?12:18)));
  out.triangles.reserve(std::min(triangle_budget,visible.size()*(preview?5:50)));
  if(ranges){ranges->clear();ranges->reserve(visible.size()+marks.size());}
  for(const auto &item:visible){
    if(item.marks){
      for(uint32_t k=0;k<item.marks;++k){
        const auto &mark=marks[item.first_mark+k];
        if(ranges)ranges->emplace_back(uint32_t(out.triangles.size()),mark.index);
        const auto p=person(mark.source);
        const auto dir=facing(p.center,mark.pullback);
        const auto right=unit_vector(cross(p.axis,dir),unit_vector(cross({0,1,0},dir),{1,0,0}));
        const auto up=cross(dir,right);
        const auto member=appearance(c,mark.index);
        const auto bits=member.style;
        const auto start=uint32_t(out.positions.size());
        // 斜视时沿人物站立方向拉长轮廓，俯视时保留随机朝向的肩部。
        // 两轴反向缩放，保持遮挡面积与朝向无关。
        const float top=std::abs(dot(p.axis,dir));
        const float stretch=1.f+.65f*(1-top*top);
        const float angle=(random_bits(bits)*(2.f/4294967296.f)-1.f)*(.12f+3.f*top*top*top);
        const Vec3 a=(right*std::sin(angle)-up*std::cos(angle))*(mark.radius*stretch);
        const Vec3 b=cross(dir,a)*(.8660254f/(stretch*stretch));
        const auto center=p.center-a*(.2f*(1-top));
        // 代表多人的色点可能比本人高。沿视线把地下的顶点移回脚底平面，
        // 使有地面网格时仍保留相同的屏幕轮廓。贴地视角限制位移。
        auto vertex=[&](Vec3 v){
          if(c.project_ground){
            const float vertical=dot(ground_normal,p.axis);
            const float below=-dot(ground_normal,v-p.center)-.5f*member.height*vertical;
            if(below>0){
              const auto ray=eye-forward*mark.pullback-v;
              const float rise=dot(ground_normal,ray);
              if(rise>2*below&&rise>.05f*std::sqrt(dot(ground_normal,ground_normal)*dot(ray,ray)))
                v=v+ray*(below/rise);
              else v=v+p.axis*(below/vertical);
            }
          }
          out.positions.push_back(v);
        };
        vertex(center+a);
        vertex(center-a*.5f+b);
        vertex(center-a*.5f-b);
        const auto hair=21+(bits>>19)%4,pants=5+(bits>>8)%4,shirt=9+(bits>>12)%12;
        if(mark.multicolor&&(split_credit+=split_marks)>=large_marks){
          split_credit-=large_marks;
          for(uint32_t j=0;j<3;++j)
            out.positions.push_back((out.positions[start+j]+out.positions[start+(j+1)%3])*.5f);
          tri(out,start,start+3,start+5,pants);
          tri(out,start+1,start+4,start+3,shirt);
          tri(out,start+2,start+5,start+4,hair);
          tri(out,start+3,start+4,start+5,9+(bits>>24)%12);
        }else tri(out,start,start+1,start+2,(bits&3)==0?hair:(bits&3)==1?pants:shirt);
      }
      if(item.marks_only)continue;
    }
    if(ranges)ranges->emplace_back(uint32_t(out.triangles.size()),item.index);
    const auto p=person(item.source);
    const auto [type,h,bits]=appearance(c,item.index);
    const uint32_t slots[]={0,1+(bits>>4)%4,5+(bits>>8)%4,9+(bits>>12)%12,21+(bits>>19)%4};
    const Mesh *model=nullptr;
    // 导航中优先保住前排的立体轮廓，内容库未就绪时直接用内置模型。
    if(item.in_view&&c.use_library&&item.px>=85&&stats.detailed<(preview?5:100)&&(!preview||library.available())){
      const auto &detail=library.models()[type];
      if(detail.triangles.size()>5&&detail.triangles.size()-5<=spare){model=&detail;++stats.detailed;}
    }
    if(item.in_view&&!model&&item.px>=20&&mid[type].triangles.size()-5<=spare){
      model=&mid[type];++stats.medium;
    }
    const auto start=uint32_t(out.positions.size());
    const Vec3 up=p.axis;
    const auto put=[&](Vec3 v){out.positions.push_back(p.center+v*h);};
    if(model){
      spare-=model->triangles.size()-5;
      const float angle=float(random_bits(bits))/4294967296.f*6.2831853f;
      const Vec3 reference=std::abs(up.z)<.95f?Vec3{0,0,1}:Vec3{0,1,0};
      const auto basis=unit_vector(cross(reference,up));
      const auto right=basis*std::cos(angle)+cross(up,basis)*std::sin(angle);
      const auto forward=cross(up,right);
      for(auto v:model->positions)put(right*v.x+forward*v.y+up*v.z);
      for(const auto &t:model->triangles)tri(out,start+t.vertices[0],start+t.vertices[1],start+t.vertices[2],slots[t.material_slot]);
    }else{
      // 远景按视线和身体轴向构造分色轮廓。俯视时也要有肩膀和头顶的面积。
      const auto dir=facing(p.center,item.pullback);
      const auto right=unit_vector(cross(up,dir),unit_vector(cross(up,{0,1,0}),{1,0,0}));
      const auto front=cross(right,up);
      constexpr float w=.14f;
      auto v=[&](float x,float z,float y=0){put(right*(x*w)+up*z+front*y);};
      v(-1,.316f,-.076f);v(1,.316f,-.076f);v(.72f,-.046f,.072f);v(-.72f,-.046f,.072f);
      v(-.62f,-.5f);v(.62f,-.5f);v(0,-.038f,.07f);
      v(-.48f,.337f,.077f);v(.48f,.337f,.077f);v(0,.50f,-.073f);
      tri(out,start,start+3,start+1,slots[3]);tri(out,start+1,start+3,start+2,slots[3]);
      tri(out,start+3,start+4,start+6,slots[2]);tri(out,start+6,start+5,start+2,slots[2]);
      tri(out,start+7,start+8,start+9,slots[dot(up,dir)>.42f?4:1]);
    }
  }
  stats.drawn=visible.size();stats.triangles=out.triangles.size();
  if(out.positions.empty())out.positions.push_back({});
  return stats;
}

Stats draw(const Library &lib,const Config &c,const Frame &frame,const ir::Camera &camera,
           const ir::Transform &world,Mesh &out,FaceRanges *ranges){
  // 调用方提供的完整帧已经放置在正确的地面上。
  Placement placement(c,world);placement.projected=false;
  return draw_impl(lib,c,&frame,nullptr,camera,placement,out,ranges);
}
Stats build(const Library &lib,const Config &c,const ir::Camera &camera,const ir::Transform &world,
            float ground_height,Mesh &out,FaceRanges &ranges,const Stats &cached,bool preview){
  auto frame=c.settled;
  std::shared_ptr<const Layout> layout;
  if(!frame){
    if(c.procedural||count(c)>max_simulated)
      layout=cached.layout?cached.layout:std::make_shared<const Layout>(c);
    else frame=cached.frame?cached.frame:std::make_shared<const Frame>(generate(c));
  }
  auto result=draw_impl(lib,c,frame.get(),layout.get(),camera,Placement(c,world,ground_height),out,&ranges,preview);
  result.frame=std::move(frame);result.layout=std::move(layout);
  return result;
}

bool Runtime::install(const std::string &id,ir::Mesh &mesh,ir::Mesh &next,Stats stats,FaceRanges &ranges){
  auto &entry=entries_.at(id);
  report[id]=stats;
  // 始终和已显示的几何比较，连续小幅旋转不会累积屏幕误差。
  if(mesh.positions.size()==next.positions.size()&&entry.ranges==ranges&&mesh.triangles==next.triangles){
    const float tolerance=stats.subpixel_tolerance;
    const auto close=[&](auto a,auto b){const auto d=a-b;return dot(d,d)<=tolerance*tolerance;};
    if(std::equal(mesh.positions.begin(),mesh.positions.end(),next.positions.begin(),close))return false;
  }
  entry.ranges.swap(ranges);mesh.positions.swap(next.positions);mesh.triangles.swap(next.triangles);
  return true;
}
int Runtime::person_at(const std::string &id,int triangle)const{
  const auto entry=entries_.find(id);
  if(entry==entries_.end()||triangle<0||size_t(triangle)>=report.at(id).triangles)return -1;
  const auto &ranges=entry->second.ranges;
  const auto it=std::upper_bound(ranges.begin(),ranges.end(),uint32_t(triangle),
    [](uint32_t face,const auto &range){return face<range.first;});
  return it==ranges.begin()?-1:int(std::prev(it)->second);
}
Stats Runtime::cached(const std::string &id,const Config &c)const{
  const auto it=entries_.find(id);
  if(it==entries_.end()||!it->second.built)return {};
  const auto &old=it->second.config;
  if(old.settled||!same_distribution(old,c))return {};
  if(!report.at(id).layout&&!same_size(old,c))return {};
  return report.at(id);
}
Stats ViewRequest::evaluate(const Library &library,const Config &c,const ir::Camera &camera,
                            const ir::Transform &world,float ground,ir::Mesh &mesh,FaceRanges &ranges,const Stats &cached){
  hit=bool(batch);
  Stats stats;
  if(hit){
    mesh.positions=batch->positions;mesh.triangles=batch->triangles;mesh.smooth=false;
    ranges=batch->ranges;stats=batch->stats;
  }else{
    stats=build(library,c,camera,world,ground,mesh,ranges,cached);
    const size_t required=mesh.positions.size()*sizeof(ir::Vec3)+mesh.triangles.size()*sizeof(ir::Triangle)+ranges.size()*sizeof(FaceRanges::value_type);
    if(required<=limit&&!mesh.triangles.empty()){
      auto result=std::make_shared<ViewBatch>();
      result->positions=mesh.positions;result->triangles=mesh.triangles;
      result->ranges=ranges;result->stats=stats;batch=std::move(result);
    }
  }
  bytes=mesh.positions.size()*sizeof(ir::Vec3)+mesh.triangles.size()*sizeof(ir::Triangle)+ranges.size()*sizeof(FaceRanges::value_type);
  return stats;
}
runtime::CacheUsage Runtime::cache_usage()const{
  runtime::CacheUsage total;
  for(const auto &[_,entry]:entries_)total+=entry.cache.usage();
  return total;
}
ViewRequest Runtime::request(const std::string &id,const Config &c,const ir::Transform &world,const Library &lib,
                             float ground,const ir::Camera &camera)const{
  ViewRequest result;result.limit=pool_->limit();
  if(auto it=entries_.find(id);it!=entries_.end()){
    const auto &e=it->second;
    if(e.built&&e.config==c&&e.transform==world&&e.library.get()==&lib&&e.ground==ground)
      result.batch=e.cache.find(camera);
  }
  return result;
}
void Runtime::remember(const std::string &id,const Config &c,const ir::Transform &world,std::shared_ptr<const Library> lib,
                      float ground,const ir::Camera &camera,const ViewRequest &result){
  auto &entry=entries_[id];
  entry.cache.bind(pool_,id,true);
  if(entry.config!=c||entry.transform!=world||entry.library!=lib||entry.ground!=ground)
    entry.cache.clear("人群设置、位置、人物库或地面变化");
  entry.cache.commit(camera,result.batch,result.bytes,result.hit);
  entry.library=std::move(lib);entry.ground=ground;
  entry.config=c;entry.transform=world;entry.built=true;entry.hidden=false;
}
bool Runtime::changed(const Groups &groups,const ir::Scene &scene,const ir::Delta &delta){
  bool dirty=false;
  for(const auto &instance:scene.instances){
    const auto it=groups.find(instance.id);if(it==groups.end())continue;
    auto &entry=entries_[instance.id];
    if(!instance.visible){entry.hidden=true;continue;}
    if(!entry.built||entry.hidden||entry.config!=it->second||entry.transform!=instance.transform||
       std::any_of(delta.meshes.begin(),delta.meshes.end(),[&](const auto &m){return m.index==instance.mesh;}))
      dirty=true;
  }
  return dirty;
}
bool Runtime::update(const Libraries &libraries,const Groups &groups,ir::Scene &scene,bool camera_changed,ir::Delta *delta,float ground_height) {
  if(libraries.empty())return false;
  bool changed=false;
  for(const auto &instance:scene.instances){
    const auto found=libraries.find(instance.id);
    if(found==libraries.end())continue;
    const auto &c=groups.at(instance.id);
    auto &entry=entries_[instance.id];
    // 隐藏期间保留最后一个有效帧。重新显示时按最新相机和配置重建一次。
    if(!instance.visible){entry.hidden=true;continue;}
    auto &mesh=scene.meshes.at(instance.mesh);
    const bool overwritten=delta&&std::any_of(delta->meshes.begin(),delta->meshes.end(),[&](const auto &m){return m.index==instance.mesh;});
    if(entry.built&&!entry.hidden&&!overwritten&&entry.config==c&&entry.transform==instance.transform&&
       entry.library==found->second&&entry.ground==ground_height&&!camera_changed)continue;
    auto view=request(instance.id,c,instance.transform,*found->second,ground_height,scene.camera);
    report[instance.id]=view.evaluate(*found->second,c,scene.camera,instance.transform,ground_height,mesh,entry.ranges,cached(instance.id,c));
    remember(instance.id,c,instance.transform,found->second,ground_height,scene.camera,view);
    if(delta){
      std::erase_if(delta->meshes,[&](const auto &m){return m.index==instance.mesh;});
      delta->meshes.push_back({instance.mesh,mesh.positions});
      // 即使三角形数相等，各面也可能已换人。仅重建这张网格的拾取和高亮面表。
      delta->masks.push_back({instance.mesh,mesh.hidden_polygons});
    }
    changed=true;
  }
  return changed;
}
}
