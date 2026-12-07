#include "runtime/hd_nipple_physics.h"
#include "liquid/lattice.h"
#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <queue>
#include <string_view>
#include <unordered_map>

namespace dfv::runtime {
namespace {
using namespace dfv::liquid;
constexpr double dt=1./120.;
constexpr double root_transition=.4,full_stiffness_hz=2.;
double smooth(double x){x=std::clamp(x,0.,1.);return x*x*(3-2*x);}
ir::Vec3 offset(const HdGraftShape &s,size_t i){return s.offsets?s.offsets->at(i):ir::Vec3{};}
double volume6(const std::vector<std::array<uint32_t,3>> &faces,const std::vector<ir::Vec3> &points){
  double v=0;for(auto [a,b,c]:faces)v+=dot(points[a],cross(points[b],points[c]));return v;
}
}
double hd_graft_participation(double pectoral_fraction,double geometric_mobility){
  const double tissue=smooth(pectoral_fraction);
  const double mobility=tissue*geometric_mobility;
  // 从根部的半响应平滑过渡到原曲线，综合权重达到 0.4 时两条曲线的值与斜率一致。
  const double root_scale=std::lerp(.5,1.,smooth(mobility/root_transition));
  return tissue*root_scale;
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
  for(uint32_t v=0;v<n;++v){
    const auto r=root(v);if(!attached[r]||adjacent_faces[v].empty())continue;
    surface_vertices_.push_back(v);
    if(can_enclose[r]){
      auto [it,inserted]=volume_index.try_emplace(r,volumes_.size());if(inserted)volumes_.emplace_back();
      volumes_[it->second].vertices.push_back(v);
    }
  }
  if(surface_vertices_.empty())throw std::runtime_error("附件接缝未连接到表面");
  surface_.resize(n);
  for(const auto &[ends,edge]:edges)if(attached[root(ends.first)]){
    const auto [a,b]=ends;const float distance=float(length(points[a]-points[b]));
    surface_[a].edges.push_back({b,distance});surface_[b].edges.push_back({a,distance});
  }
  for(auto f:faces_)if(auto it=volume_index.find(root(f[0]));it!=volume_index.end())volumes_[it->second].faces.push_back(f);

  // 产品的两个 Inner 网格与皮肤没有共边。将每个内层粒子连接到最近皮肤面上的三个粒子，提供厚度与剪切支撑。
  for(uint32_t v=0;v<n;++v)if(!attached[root(v)]){
    double nearest=std::numeric_limits<double>::infinity();uint32_t vertex=surface_vertices_.front();
    for(auto w:surface_vertices_){const auto d=points[w]-points[v];const double dist=dot(d,d);if(dist<nearest){nearest=dist;vertex=w;}}
    double best=std::numeric_limits<double>::infinity();auto face=adjacent_faces[vertex].front();
    for(auto f:adjacent_faces[vertex]){
      const auto [a,b,c]=faces_[f];const auto d=(points[a]+points[b]+points[c])*(1./3)-points[v];
      const double dist=dot(d,d);if(dist<best){best=dist;face=f;}
    }
    for(auto w:faces_[face])links_.push_back({v,w,.48f});
    if(auto it=volume_index.find(root(vertex));it!=volume_index.end())volumes_[it->second].vertices.push_back(v);
  }

  ir::Bounds bounds;for(auto p:points)bounds.add(p);const double span=std::max(1e-6,double(bounds.extent()));
  const double depth=std::max(1e-6,double(bounds.maximum.y-bounds.minimum.y));
  const auto center=bounds.center();
  mobility_.resize(n);left_fraction_.resize(n);
  for(size_t v=0;v<n;++v){
    left_fraction_[v]=float(smooth(.5+(points[v].x-center.x)/(.12*span)));
    auto &p=surface_[v];p.x=points[v].x;p.z=points[v].z;
    if(pinned[v])continue;
    double d2=std::numeric_limits<double>::infinity();
    for(auto pair:mesh.graft_vertex_pairs){
      const auto d=points[v]-points[pair[0]];
      d2=std::min(d2,dot(d,d));
    }
    // DAZ 附件静止坐标的前方为 -Y。胸壁附近支撑较强，凸出的乳房组织自由度逐渐增加。
    const double forward=(bounds.maximum.y-points[v].y)/depth,distance=std::sqrt(d2);
    const double anterior=smooth((forward-.20)/.73);
    mobility_[v]=float(std::max(.001,smooth(distance/(.23*span))*(.09+.91*anterior)));
    p.weld_distance=float(distance);p.front=float(smooth((forward-.36)/.20));
  }
  for(auto [a,b,c]:faces_)if(attached[root(a)]){
    const double area=length(cross(points[b]-points[a],points[c]-points[a]))*.5;
    for(auto v:{a,b,c})surface_[v].area+=float(area/3);
    const double left=(left_fraction_[a]+left_fraction_[b]+left_fraction_[c])/3.;
    reference_area_[0]+=area*left;reference_area_[1]+=area*(1-left);
  }
  // 体积压力作用在组织尺度。插值权重固定在参考形状，角色转身或皮肤接触时不会切换压力格点。
  for(auto &part:volumes_){
    std::unordered_map<Cell,uint32_t,CellHash> nodes;
    for(auto v:part.vertices){
      const auto p=(points[v]-center)*(10/span);
      const auto base=cell_at(p);const auto frac=p-position(base,1);
      auto &sample=part.samples.emplace_back();sample.vertex=v;
      for(size_t k=0;k<std::size(corners);++k){
        const auto c=corners[k];
        sample.nodes[k]=nodes.try_emplace(base+c,uint32_t(nodes.size())).first->second;
        sample.weights[k]=(c.x?frac.x:1-frac.x)*(c.y?frac.y:1-frac.y)*(c.z?frac.z:1-frac.z);
      }
    }
    part.node_count=nodes.size();
  }
}

HdGraftTopology::SkinField HdGraftTopology::skin_field(const Skin *skin)const{
  const size_t n=mobility_.size();
  SkinField field{std::vector<float>(n,1.f),std::vector<float>(n,1.f),std::vector<float>(n)};
  if(!skin)return field;
  std::vector<int> side_of_joint(skin->joints.size(),-1);
  bool has_chest=false;
  for(size_t i=0;i<skin->joints.size();++i){
    const auto &joint=skin->joints[i];
    auto named=[&](std::string_view name){return joint.id==name||joint.name==name;};
    if(named("lPectoral"))side_of_joint[i]=0;
    else if(named("rPectoral"))side_of_joint[i]=1;
    else if(joint.parent>=0)side_of_joint[i]=side_of_joint[joint.parent];
    has_chest|=side_of_joint[i]>=0||named("chestLower")||named("chestUpper");
  }
  if(!has_chest)return field;
  struct Center {double x=0,z=0,area=0;};
  std::array<Center,2> centers{};
  std::vector<double> raw(n);
  for(size_t i=0;i<n;++i){
    std::array<double,2> breast{};double total=0;
    for(auto [j,w]:skin->weights[i]){
      total+=w;if(side_of_joint[j]>=0)breast[side_of_joint[j]]+=w;
    }
    if(total>0){
      raw[i]=(breast[0]+breast[1])/total;
      // 由每侧胸肌实际覆盖的表面积定位组织中心，避免乳头处的密集顶点偏移中心。
      for(size_t s=0;s<2;++s){
        const double w=breast[s]/total,w2=w*w,area=surface_[i].area*w2*w2;
        centers[s].x+=area*surface_[i].x;centers[s].z+=area*surface_[i].z;centers[s].area+=area;
      }
    }else raw[i]=-1; // 缺少任何蒙皮影响的点不接受相邻组织的权重。
    field.authored[i]=field.participation[i]=float(hd_graft_participation(raw[i],mobility_[i]));
  }
  for(auto &c:centers){
    if(c.area<=0)return field;
    c.x/=c.area;c.z/=c.area;
  }
  if(centers[0].x>centers[1].x)std::swap(centers[0],centers[1]);
  const double middle=(centers[0].x+centers[1].x)*.5,radius=(centers[1].x-centers[0].x)*.5;
  if(radius<1e-6)return field;
  // 沿连续外表面的边按实际长度扩散。焊缝、背面以及与皮肤分离的内壳不会成为传播路径。
  const double reach=1.9*radius;
  std::vector<double> spread=raw;
  std::priority_queue<std::pair<double,uint32_t>> pending;
  for(auto v:surface_vertices_)if(surface_[v].front>0&&raw[v]>0)pending.emplace(raw[v],v);
  while(!pending.empty()){
    const auto [weight,v]=pending.top();pending.pop();
    if(weight<spread[v])continue;
    for(const auto &[next,distance]:surface_[v].edges){
      const double candidate=weight-distance/reach;
      if(surface_[next].front>0&&raw[next]>=0&&candidate>spread[next]){
        spread[next]=candidate;pending.emplace(candidate,next);
      }
    }
  }
  for(auto v:surface_vertices_){
    if(raw[v]<0)continue;
    const auto &p=surface_[v];
    const double x=(p.x-middle)/radius,outer=std::abs(x)-1;
    const double z=std::lerp(centers[0].z,centers[1].z,smooth(.5+x));
    const double height=(p.z-z)/radius;
    const double upper=smooth((height-.18)/.34)*smooth((.56-outer)/.30);
    const double inner=smooth((-outer-.04)/.46)*smooth((height+.50)/.32);
    const double band=(upper+inner-upper*inner)*p.front*smooth((p.weld_distance/radius-.10)/.48);
    const double weight=std::lerp(raw[v],spread[v],band);
    field.participation[v]=float(hd_graft_participation(weight,mobility_[v]));
    field.bend[v]=float(band*(2-band)*(1-smooth((raw[v]-.45)/.50)));
  }
  return field;
}

HdGraftSimulation::HdGraftSimulation(std::shared_ptr<const HdGraftTopology> topology,std::span<const ir::Vec3> posed,
    const Skin *skin,const std::vector<JointPose> &pose,ir::Transform world,const HdGraftShape &base,const HdGraftShape &displayed,
    double gravity,const HdNippleSettings &settings,std::optional<double> ground_height,double body_mass_kg):topology_(std::move(topology)),base_(base),gravity_(gravity),damping_(settings.damping_ratio){
  validate_hd_nipples(settings);const size_t n=posed.size();
  if(!valid_body_mass(body_mass_kg))throw std::runtime_error("胸部附件需要有效的角色全身质量");
  inverse_relative_mass_=reference_body_mass_kg/body_mass_kg;
  if(!n||n!=topology_->mobility_.size()||!std::isfinite(gravity)||gravity<0)throw std::runtime_error("附件当前网格或重力无效");
  auto matrices=skin?vertex_transforms(*skin,pose):std::vector<ir::Transform>{};
  if(skin&&matrices.size()!=n)throw std::runtime_error("胸部蒙皮权重与网格不匹配");
  auto tissue=topology_->skin_field(skin);participation_=std::move(tissue.participation);
  // 用角色自身的长度单位演算，世界旋转、镜像和各轴的相对比例都保留。
  const double length_unit=std::cbrt(std::abs(ir::linear_determinant(world)));
  if(!(length_unit>0)||!std::isfinite(length_unit))throw std::runtime_error("胸部附件世界缩放无效");
  const auto origin=posed.front();
  if(ground_height){
    if(!std::isfinite(*ground_height))throw std::runtime_error("胸部支撑面的高度无效");
    const auto &m=world.value;
    ground_=((*ground_height-m[11])-double(m[8])*origin.x-double(m[9])*origin.y-double(m[10])*origin.z)/length_unit;
  }
  world.value[3]=world.value[7]=world.value[11]=0;
  for(auto &v:world.value)v=float(v/length_unit);
  rest_.resize(n);position_.resize(n);velocity_.resize(n);previous_.resize(n);gradient_.resize(n);to_bind_.resize(n);
  inverse_mass_.resize(n);frequency_squared_.resize(n);travel_squared_.resize(n);ir::Bounds bounds;
  for(size_t i=0;i<n;++i){
    const auto frame=skin?world*matrices[i]:world;to_bind_[i]=ir::inverse(frame);
    position_[i]=vector(world,posed[i]-origin);
    rest_[i]=position_[i]-vector(frame,offset(displayed,i)-offset(base,i));bounds.add(rest_[i]);
  }
  std::vector<double> mass(n);
  for(auto [a,b,c]:topology_->faces_){
    const auto area=length(cross(rest_[b]-rest_[a],rest_[c]-rest_[a]))/6.;
    for(auto v:{a,b,c})mass[v]+=area;
  }
  const auto mean=std::accumulate(mass.begin(),mass.end(),0.)/n;
  // 频率以 70 kg 角色标定。同种材料下，弹簧的固有频率按 sqrt(k/m) 变化。
  const double omega=2*pi*settings.frequency_hz*std::sqrt(inverse_relative_mass_),span=std::max(1e-6,double(bounds.extent()));
  // 低频时同时释放组织拉伸和剪切，让受载的网格能够改变形状。体积压力与局部曲率仍单独求解。
  const double material_scale=std::lerp(.4,1.,smooth(settings.frequency_hz/full_stiffness_hz));
  // 隐式弹簧的单步校正比例为 k*dt²/(m+k*dt²)。把参考质量下的校正比例换算为当前负载。
  const auto loaded_projection=[ratio=body_mass_kg/reference_body_mass_kg](double s){return s/(s+ratio*(1-s));};
  // 剪切传递让相邻表皮与内层共同运动。加重只改变弹性负载，仍保持组织间的连接。
  shear_=.35*material_scale;
  constexpr double support_omega=2*pi*full_stiffness_hz;
  const double omega2=omega*omega,root_omega2=std::max(omega2,support_omega*support_omega);
  // 由各侧整片皮肤的面积变化估计组织跨度平方，胸骨附近连续过渡。局部雕刻随同一片组织下坠。
  std::array<double,2> posed_area{};
  for(auto v:topology_->surface_vertices_){
    const double left=topology_->left_fraction_[v];
    posed_area[0]+=mass[v]*left;posed_area[1]+=mass[v]*(1-left);
  }
  std::array<double,2> area_scale;
  for(size_t side=0;side<2;++side)area_scale[side]=(posed_area[side]+1e-16)/(topology_->reference_area_[side]+1e-16);
  for(size_t i=0;i<n;++i){
    const double mobility=topology_->mobility_[i]*double(participation_[i]);
    const double scale2=std::lerp(area_scale[1],area_scale[0],double(topology_->left_fraction_[i]));
    mass[i]=std::max({mass[i],.05*mean,1e-12})*std::sqrt(scale2);
    if(!mobility){position_[i]=rest_[i];continue;}
    inverse_mass_[i]=participation_[i]/mass[i];
    // 胸壁附着区保留支撑，可动权重达到过渡末端后完全使用用户设置的回弹频率。
    frequency_squared_[i]=std::lerp(root_omega2,omega2,smooth(mobility/root_transition))/(mobility*scale2);
    if(tissue.authored[i]<participation_[i]){
      // 新增的活动范围用于沿胸廓滑动，贴近和离开胸壁时均保留原有的法向支撑。
      const double native=topology_->mobility_[i]*double(tissue.authored[i]);
      double strength=1.;
      if(native>0){
        const double native_k=std::lerp(root_omega2,omega2,smooth(native/root_transition))/native;
        const double extra=std::max(0.,native_k-frequency_squared_[i]*scale2)*dt*dt;
        const double keep=1/(1+extra);
        strength=1-keep*keep; // 合并两次法向松弛，强支撑时连续趋于贴合。
      }
      const auto &m=to_bind_[i].value; // 逆转置把绑定空间的胸前法向变换到当前姿势。
      chest_support_.push_back({uint32_t(i),unit(ir::Vec3{-m[4],-m[5],-m[6]}),float(strength)});
    }
    travel_squared_[i]=.24*.24*span*span*mobility;
    if(!std::isfinite(frequency_squared_[i])||!std::isfinite(damping_*std::sqrt(frequency_squared_[i])))throw std::runtime_error("附件弹性参数超出数值范围");
  }
  for(auto [a,b,s]:topology_->links_){
    const double sum=inverse_mass_[a]+inverse_mass_[b],len=length(rest_[a]-rest_[b]);if(!sum||len<1e-8)continue;
    const double reference=s*material_scale,strength=loaded_projection(reference);
    links_.push_back({a,b,float(len),float(inverse_mass_[a]/sum),float(inverse_mass_[b]/sum),
      float(strength),float(std::max(0.,reference-strength))});
  }
  for(const auto &part:topology_->volumes_){
    auto &state=volume_state_.emplace_back();state.rest_volume=volume6(part.faces,rest_);state.nodes.resize(part.node_count);
    for(const auto &sample:part.samples)for(size_t k=0;k<sample.nodes.size();++k)
      state.nodes[sample.nodes[k]].inverse_mass+=sample.weights[k]*mass[sample.vertex];
    for(auto &node:state.nodes)if(node.inverse_mass>0)node.inverse_mass=1/node.inverse_mass;
  }
  build_bending_rings(span,tissue.bend);
  if(gravity_==0&&base==displayed)quiet_frames_=8;
}

void HdGraftSimulation::build_bending_rings(double span,std::span<const float> transition){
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
    const double ordinary=.85*radius2/(radius2+weighted_length2/total)*participation_[i];
    // 上缘及胸骨两侧的连续表皮分摊相邻三角面的弯曲，即使局部胸肌蒙皮原为零。
    const double strength=std::lerp(ordinary,std::max(ordinary,.90),double(transition[i]));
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

void HdGraftSimulation::project_tissue(size_t index){
  const auto &component=topology_->volumes_[index];
  auto &state=volume_state_[index];
  auto clear_nodes=[&]{for(auto &node:state.nodes)node.value={};};
  auto distribute=[&](const auto &sample,ir::Vec3 field){
    for(size_t k=0;k<sample.nodes.size();++k){
      auto &value=state.nodes[sample.nodes[k]].value;
      value=value+field*sample.weights[k];
    }
  };
  auto interpolate=[&](const auto &sample){
    ir::Vec3 field{};
    for(size_t k=0;k<sample.nodes.size();++k)field=field+state.nodes[sample.nodes[k]].value*sample.weights[k];
    return field;
  };
  // 内外层共同承担剪切。阻尼抑制相邻粒子的相对运动，共同下坠的速度和原始雕刻都得以保留。
  const double viscosity=(1-shear_)*std::min(1.,damping_);
  clear_nodes();
  for(const auto &sample:component.samples){
    const auto v=sample.vertex;
    if(!inverse_mass_[v])continue;
    gradient_[v]=(position_[v]-rest_[v])*shear_+(position_[v]-previous_[v])*viscosity;
    // 格点按组织质量插值，胸壁支撑只改变约束响应。
    const double mass=participation_[v]/inverse_mass_[v];
    distribute(sample,gradient_[v]*mass);
  }
  for(auto &node:state.nodes)node.value=node.value*node.inverse_mass;
  for(const auto &sample:component.samples){
    const auto v=sample.vertex;
    if(inverse_mass_[v])position_[v]=position_[v]+(interpolate(sample)-gradient_[v])*participation_[v];
  }
  double volume=0,denominator=0;
  for(auto v:component.vertices)gradient_[v]={};
  for(auto [a,b,c]:component.faces){
    const auto bc=cross(position_[b],position_[c]);volume+=dot(position_[a],bc);
    gradient_[a]=gradient_[a]+bc;gradient_[b]=gradient_[b]+cross(position_[c],position_[a]);gradient_[c]=gradient_[c]+cross(position_[a],position_[b]);
  }
  // 同一组权重把真实表面的体积梯度汇集到组织格点，再把压力位移分回皮肤，保留乳头与乳晕的局部曲率。
  clear_nodes();
  for(const auto &sample:component.samples){
    const auto v=sample.vertex;
    distribute(sample,gradient_[v]*(topology_->mobility_[v]*participation_[v]));
  }
  for(const auto &node:state.nodes)denominator+=node.inverse_mass*dot(node.value,node.value);
  if(denominator<1e-18)return;
  const double lambda=(state.rest_volume-volume)/denominator;
  for(auto &node:state.nodes)node.value=node.value*(node.inverse_mass*lambda);
  for(const auto &sample:component.samples){
    const auto v=sample.vertex;
    if(inverse_mass_[v])position_[v]=position_[v]+interpolate(sample)*(topology_->mobility_[v]*participation_[v]);
  }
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
      const double strain2=dot(u,u)/travel_squared_[i];
      // 大幅拉伸时由绷紧的组织承载，极重角色仍保留渐进的行程支撑。
      const double k=frequency_squared_[i]+(9.81/travel)*strain2*std::max(inverse_relative_mass_,strain2);
      auto v=velocity_[i]-u*(k*dt);v.z-=float(gravity_*dt);
      position_[i]=position_[i]+v*(dt/(1+2*damping_*std::sqrt(k)*dt+k*dt*dt));
    }
    auto project=[this](const Link &l){
      const auto d=position_[l.b]-position_[l.a];const double len=length(d);if(len<1e-10)return;
      // 大负载可以带动整片组织。局部边长变化 5%～30% 时逐步恢复纤维支撑，防止表皮过度拉伸或挤皱。
      double strength=l.stiffness;
      if(l.strain_support>0){
        const double strain=std::abs(len-l.length)/l.length;
        strength+=l.strain_support*smooth((strain-.05)/.25);
      }
      const auto correction=d*((1-l.length/len)*strength);
      position_[l.a]=position_[l.a]+correction*l.share_a;position_[l.b]=position_[l.b]-correction*l.share_b;
    };
    for(const auto &l:links_)project(l);
    for(auto l=links_.rbegin();l!=links_.rend();++l)project(*l);
    preserve_curvature();
    for(size_t i=0;i<volume_state_.size();++i)project_tissue(i);
    for(auto [v,front,strength]:chest_support_){
      const double normal_offset=dot(rest_[v]-position_[v],front);
      position_[v]=position_[v]+front*(strength*normal_offset);
    }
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
  for(size_t i=0;i<rest_.size();++i){
    auto &p=(*points)[i];p=offset(base_,i);
    if(inverse_mass_[i])p=p+vector(to_bind_[i],position_[i]-rest_[i]);
    if(!finite(p))throw std::runtime_error("胸部附件解算产生了无效的顶点");
    deformed|=p!=ir::Vec3{};
  }
  return deformed?HdGraftShape{std::move(points)}:HdGraftShape{};
}
}
