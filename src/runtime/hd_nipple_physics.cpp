#include "runtime/hd_nipple_physics.h"
#include "liquid/math.h"
#include <algorithm>
#include <limits>
#include <map>
#include <numeric>

namespace dfv::runtime {
namespace {
using namespace dfv::liquid;
constexpr double dt=1./120.;
double smooth(double x){x=std::clamp(x,0.,1.);return x*x*(3-2*x);}
ir::Vec3 offset(const HdGraftShape &s,size_t i){return s.offsets?s.offsets->at(i):ir::Vec3{};}
double volume6(const std::vector<std::array<uint32_t,3>> &faces,const std::vector<ir::Vec3> &points){
  double v=0;for(auto [a,b,c]:faces)v+=dot(points[a],cross(points[b],points[c]));return v;
}
}
void validate_hd_nipples(const HdNippleSettings &s){
  if(s.frames<1||!std::isfinite(s.frequency_hz)||s.frequency_hz<=0||!std::isfinite(s.damping_ratio)||s.damping_ratio<0)
    throw std::runtime_error("胸部附件解算需要正的帧数与回弹频率，以及非负阻尼比");
}
void validate_hd_graft_shape(const HdGraftShape &s,const ir::Mesh &mesh){
  if(!s.offsets)return;
  if(s.offsets->size()!=mesh.positions.size()||mesh.graft_vertex_pairs.empty())
    throw std::runtime_error("保存的胸部形变与 Geograft 拓扑不一致");
  for(auto p:*s.offsets)if(!finite(p))throw std::runtime_error("胸部附件顶点形变必须是有限值");
  for(auto pair:mesh.graft_vertex_pairs)if(s.offsets->at(pair[0])!=ir::Vec3{})throw std::runtime_error("胸部附件接缝必须保持焊接");
}

HdGraftTopology::HdGraftTopology(const ir::Mesh &mesh){
  const auto &points=mesh.positions;const size_t n=points.size();
  if(!n||mesh.triangles.empty()||mesh.graft_vertex_pairs.empty())throw std::runtime_error("附件缺少表面或宿主接缝");
  std::vector<uint32_t> parent(n);std::iota(parent.begin(),parent.end(),0u);
  auto root=[&](uint32_t v){while(parent[v]!=v){parent[v]=parent[parent[v]];v=parent[v];}return v;};
  std::vector<bool> pinned(n);for(auto pair:mesh.graft_vertex_pairs)pinned.at(pair[0])=true;
  struct Edge {uint32_t opposite=0;int faces=0;};
  std::map<std::pair<uint32_t,uint32_t>,Edge> edges;
  std::vector<std::vector<uint32_t>> adjacent_faces(n);
  for(const auto &tri:mesh.triangles){
    const auto &f=tri.vertices;
    for(auto v:f)if(v>=n)throw std::runtime_error("附件三角面顶点越界");
    if(f[0]==f[1]||f[1]==f[2]||f[0]==f[2])continue;
    for(int k=0;k<3;++k){
      const auto a=f[k],b=f[(k+1)%3],opposite=f[(k+2)%3];
      adjacent_faces[a].push_back(uint32_t(faces_.size()));parent[root(a)]=root(b);
      auto &edge=edges[std::minmax(a,b)];
      if(edge.faces==0){edge.opposite=opposite;links_.push_back({a,b,.78f});}
      else if(edge.faces==1&&opposite!=edge.opposite)links_.push_back({edge.opposite,opposite,.24f});
      ++edge.faces;
    }
    faces_.push_back(f);
  }
  std::vector<bool> attached(n),can_enclose(n,true);
  for(size_t i=0;i<n;++i)if(pinned[i])attached[root(uint32_t(i))]=true;
  for(const auto &[ends,edge]:edges)if(edge.faces!=2&&(edge.faces!=1||!pinned[ends.first]||!pinned[ends.second]))can_enclose[root(ends.first)]=false;
  std::map<uint32_t,size_t> volume_index;
  std::vector<uint32_t> outer;
  for(uint32_t v=0;v<n;++v){
    const auto r=root(v);if(!attached[r]||adjacent_faces[v].empty())continue;
    outer.push_back(v);
    if(can_enclose[r]){
      auto [it,inserted]=volume_index.try_emplace(r,volumes_.size());if(inserted)volumes_.emplace_back();
      volumes_[it->second].vertices.push_back(v);
    }
  }
  if(outer.empty())throw std::runtime_error("附件接缝未连接到表面");
  for(auto f:faces_)if(auto it=volume_index.find(root(f[0]));it!=volume_index.end())volumes_[it->second].faces.push_back(f);

  // 产品的两个 Inner 网格与皮肤没有共边。将每个内层粒子连接到最近皮肤面上的三个粒子，提供厚度与剪切支撑。
  for(uint32_t v=0;v<n;++v)if(!attached[root(v)]){
    double nearest=std::numeric_limits<double>::infinity();uint32_t vertex=outer.front();
    for(auto w:outer){const auto d=points[w]-points[v];const double dist=dot(d,d);if(dist<nearest){nearest=dist;vertex=w;}}
    double best=std::numeric_limits<double>::infinity();auto face=adjacent_faces[vertex].front();
    for(auto f:adjacent_faces[vertex]){
      const auto [a,b,c]=faces_[f];const auto d=(points[a]+points[b]+points[c])*(1./3)-points[v];
      const double dist=dot(d,d);if(dist<best){best=dist;face=f;}
    }
    for(auto w:faces_[face])links_.push_back({v,w,.48f});
  }

  ir::Bounds bounds;for(auto p:points)bounds.add(p);const double span=std::max(1e-6,double(bounds.extent()));
  const double depth=std::max(1e-6,double(bounds.maximum.y-bounds.minimum.y));
  mobility_.resize(n);support_vertex_.resize(n);support_length2_.resize(n);
  for(size_t v=0;v<n;++v)if(!pinned[v]){
    double d2=std::numeric_limits<double>::infinity();
    for(auto pair:mesh.graft_vertex_pairs){
      const auto d=points[v]-points[pair[0]];const double distance=dot(d,d);
      if(distance<d2){d2=distance;support_vertex_[v]=pair[0];}
    }
    support_length2_[v]=d2+.015*.015*span*span;
    // DAZ 附件静止坐标的前方为 -Y。胸壁附近支撑较强，凸出的乳房组织自由度逐渐增加。
    const double anterior=smooth(((bounds.maximum.y-points[v].y)/depth-.20)/.73);
    mobility_[v]=float(std::max(.001,smooth(std::sqrt(d2)/(.23*span))*(.09+.91*anterior)));
  }
}

HdGraftSimulation::HdGraftSimulation(std::shared_ptr<const HdGraftTopology> topology,std::span<const ir::Vec3> posed,
    const Skin *skin,const std::vector<JointPose> &pose,ir::Transform world,const HdGraftShape &base,const HdGraftShape &displayed,
    double gravity,const HdNippleSettings &settings,std::optional<double> ground_height):topology_(std::move(topology)),base_(base),gravity_(gravity),damping_(settings.damping_ratio){
  validate_hd_nipples(settings);const size_t n=posed.size();
  if(!n||n!=topology_->mobility_.size()||!std::isfinite(gravity)||gravity<0)throw std::runtime_error("附件当前网格或重力无效");
  auto matrices=skin?vertex_transforms(*skin,pose):std::vector<ir::Transform>{};
  if(skin&&matrices.size()!=n)throw std::runtime_error("胸部蒙皮权重与网格不匹配");
  if(ground_height){
    if(!std::isfinite(*ground_height))throw std::runtime_error("胸部支撑面的高度无效");
    ground_=*ground_height-world.point(posed.front()).z;
  }
  // 消去世界平移，远离场景原点时也能计算相邻表面之间的毫米级位移。
  world.value[3]=world.value[7]=world.value[11]=0;const auto origin=world.point(posed.front());
  rest_.resize(n);position_.resize(n);velocity_.resize(n);previous_.resize(n);gradient_.resize(n);to_bind_.resize(n);
  inverse_mass_.resize(n);frequency_squared_.resize(n);travel_squared_.resize(n);ir::Bounds bounds;
  for(size_t i=0;i<n;++i){
    const auto frame=skin?world*matrices[i]:world;to_bind_[i]=ir::inverse(frame);
    position_[i]=world.point(posed[i])-origin;
    rest_[i]=position_[i]-vector(frame,offset(displayed,i)-offset(base,i));bounds.add(rest_[i]);
  }
  for(auto [a,b,c]:topology_->faces_){
    const auto area=length(cross(rest_[b]-rest_[a],rest_[c]-rest_[a]))/6.;
    for(auto v:{a,b,c})inverse_mass_[v]+=area;
  }
  const auto mean=std::accumulate(inverse_mass_.begin(),inverse_mass_.end(),0.)/n;
  const double omega=2*pi*settings.frequency_hz,span=std::max(1e-6,double(bounds.extent()));
  for(size_t i=0;i<n;++i){
    const double mobility=topology_->mobility_[i];
    if(!mobility){inverse_mass_[i]=0;continue;}
    // 当前 Morph、角色缩放和姿势改变了支撑跨度。同材质的较厚组织单位面积质量更大，自振频率随跨度减小。
    const auto reach=rest_[i]-rest_[topology_->support_vertex_[i]];
    const double scale2=(dot(reach,reach)+.015*.015*span*span)/topology_->support_length2_[i];
    inverse_mass_[i]=1/(std::max({inverse_mass_[i],.05*mean,1e-12})*std::sqrt(scale2));
    frequency_squared_[i]=omega*omega/(mobility*scale2);travel_squared_[i]=.24*.24*span*span*mobility;
    if(!std::isfinite(frequency_squared_[i])||!std::isfinite(damping_*std::sqrt(frequency_squared_[i])))throw std::runtime_error("附件弹性参数超出数值范围");
  }
  for(auto [a,b,s]:topology_->links_){
    const double sum=inverse_mass_[a]+inverse_mass_[b],len=length(rest_[a]-rest_[b]);if(!sum||len<1e-8)continue;
    links_.push_back({a,b,float(len),float(s*inverse_mass_[a]/sum),float(s*inverse_mass_[b]/sum)});
  }
  for(const auto &part:topology_->volumes_)rest_volume_.push_back(volume6(part.faces,rest_));
  build_bending_rings(span);
  if(gravity_==0&&base==displayed)quiet_frames_=8;
}

void HdGraftSimulation::build_bending_rings(double span){
  std::vector<std::vector<Neighbor>> neighbors(rest_.size());
  for(const auto &face:topology_->faces_){
    for(int k=0;k<3;++k){
      const auto center=face[k],a=face[(k+1)%3],b=face[(k+2)%3];
      const auto edge_a=rest_[a]-rest_[center],edge_b=rest_[b]-rest_[center];
      const double len_a=length(edge_a),len_b=length(edge_b);
      if(len_a<1e-8||len_b<1e-8)continue;
      // 均值坐标按当前姿势中的面角与边长分配弯曲支撑，避免密集的乳晕拓扑在稀疏表面上形成折痕。
      const auto normal=length(cross(edge_a,edge_b));
      const double half_angle=normal/std::max(1e-18,len_a*len_b+dot(edge_a,edge_b));
      neighbors[center].push_back({a,float(half_angle/len_a)});
      neighbors[center].push_back({b,float(half_angle/len_b)});
    }
  }
  const double radius2=.022*.022*span*span;
  for(size_t i=0;i<rest_.size();++i){
    const auto &neighbors_of_vertex=neighbors[i];
    ring_start_.push_back(ring_.size());
    double total=0,weighted_length2=0;
    for(auto neighbor:neighbors_of_vertex){
      const auto edge=rest_[neighbor.vertex]-rest_[i];
      total+=neighbor.weight;
      weighted_length2+=neighbor.weight*dot(edge,edge);
    }
    if(total==0)continue;
    // 相同空间尺度的弯曲在疏密网格上得到相近的支撑，粗网格仍能随重力下坠。
    const double strength=.85*radius2/(radius2+weighted_length2/total);
    for(auto neighbor:neighbors_of_vertex){
      neighbor.weight=float(strength*neighbor.weight/total);
      ring_.push_back(neighbor);
    }
  }
  ring_start_.push_back(ring_.size());
}

void HdGraftSimulation::preserve_curvature(){
  for(size_t i=0;i<rest_.size();++i)gradient_[i]=position_[i]-rest_[i];
  for(size_t i=0;i<rest_.size();++i)if(inverse_mass_[i]){
    ir::Vec3 bend{};
    for(size_t j=ring_start_[i];j<ring_start_[i+1];++j){
      const auto &neighbor=ring_[j];
      bend=bend+(gradient_[neighbor.vertex]-gradient_[i])*neighbor.weight;
    }
    // 约束相对于初始曲面的弯曲，保留已雕刻的细节与整体位移。
    position_[i]=position_[i]+bend;
  }
}

void HdGraftSimulation::preserve_volume(size_t index){
  const auto &component=topology_->volumes_[index];double volume=0,denominator=0;
  for(auto v:component.vertices)gradient_[v]={};
  for(auto [a,b,c]:component.faces){
    const auto bc=cross(position_[b],position_[c]);volume+=dot(position_[a],bc);
    gradient_[a]=gradient_[a]+bc;gradient_[b]=gradient_[b]+cross(position_[c],position_[a]);gradient_[c]=gradient_[c]+cross(position_[a],position_[b]);
  }
  for(auto v:component.vertices)denominator+=inverse_mass_[v]*dot(gradient_[v],gradient_[v]);
  if(denominator<1e-18)return;
  const double lambda=(rest_volume_[index]-volume)/denominator;
  for(auto v:component.vertices)position_[v]=position_[v]+gradient_[v]*(inverse_mass_[v]*lambda);
}

bool HdGraftSimulation::advance(){
  if(quiet_frames_>=8)return true;
  double max_motion2=0;
  for(int sub=0;sub<2;++sub){
    previous_=position_;
    for(size_t i=0;i<position_.size();++i)if(inverse_mass_[i]){
      const auto u=position_[i]-rest_[i];
      // 体积组织在大应变时变硬。很软的设置仍有渐进支撑，避免持续重力把表面拉成长条。
      const double travel=std::sqrt(travel_squared_[i]);
      const double k=frequency_squared_[i]+9.81*dot(u,u)/(travel_squared_[i]*travel);
      auto v=velocity_[i]-u*(k*dt);v.z-=float(gravity_*dt);
      position_[i]=position_[i]+v*(dt/(1+2*damping_*std::sqrt(k)*dt+k*dt*dt));
    }
    auto project=[this](const Link &l){
      const auto d=position_[l.b]-position_[l.a];const double len=length(d);if(len<1e-10)return;
      const auto correction=d*(1-l.length/len);
      position_[l.a]=position_[l.a]+correction*l.weight_a;position_[l.b]=position_[l.b]-correction*l.weight_b;
    };
    for(const auto &l:links_)project(l);
    for(auto l=links_.rbegin();l!=links_.rend();++l)project(*l);
    preserve_curvature();
    for(size_t i=0;i<rest_volume_.size();++i)preserve_volume(i);
    for(size_t i=0;i<position_.size();++i){
      // 只约束可动组织。若原始姿势已经埋入地面，阻止进一步穿入，同时尊重角色固定的胸壁。
      if(ground_&&inverse_mass_[i])position_[i].z=std::max(position_[i].z,std::min(float(*ground_),rest_[i].z));
      const auto delta=position_[i]-previous_[i];velocity_[i]=delta*(1/dt);
      max_motion2=std::max(max_motion2,dot(delta,delta));
    }
  }
  quiet_frames_=max_motion2<1e-12?quiet_frames_+1:0;return quiet_frames_>=8;
}

HdGraftShape HdGraftSimulation::shape()const{
  auto points=std::make_shared<std::vector<ir::Vec3>>(rest_.size());bool deformed=false;
  for(size_t i=0;i<rest_.size();++i)if(inverse_mass_[i]){
    auto &p=(*points)[i];p=offset(base_,i)+vector(to_bind_[i],position_[i]-rest_[i]);
    if(!finite(p))throw std::runtime_error("胸部附件解算产生了无效的顶点");
    deformed|=p!=ir::Vec3{};
  }
  return deformed?HdGraftShape{std::move(points)}:HdGraftShape{};
}
}
