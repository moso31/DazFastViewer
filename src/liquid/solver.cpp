#include "liquid/solver.h"
#include <ppl.h>

namespace dfv::liquid {
namespace {
struct Node {
  Cell cell;
  std::array<int,6> neighbors{-1,-1,-1,-1,-1,-1};
  std::array<double,3> speed{},before{},weight{},next{};
  std::array<bool,3> wall{};
  double fill=0,color=0;
  Vec3 gradient{},normal{};
};
struct Stencil {std::array<int,8> nodes;std::array<float,8> weights;};
class Grid {
  double h_;
  std::unordered_map<Cell,int,CellHash> indices_;
  std::vector<int> dense_;
  Cell origin_{};
  int stride_y_=0,stride_z_=0;
  std::vector<Node> nodes_;
  std::vector<std::array<Stencil,3>> stencils_;
  void prepare_indices(const std::vector<Particle> &particles) {
    if(particles.empty())return;
    Cell lo=cell_at(particles.front().position*(1/h_)),hi=lo;
    for(const auto &p:particles) {
      const auto c=cell_at(p.position*(1/h_));
      lo={std::min(lo.x,c.x),std::min(lo.y,c.y),std::min(lo.z,c.z)};
      hi={std::max(hi.x,c.x),std::max(hi.y,c.y),std::max(hi.z,c.z)};
    }
    // 两层余量覆盖交错面插值和相邻单元查询。相距很远的液团仍使用稀疏表。
    const size_t nx=size_t(hi.x-lo.x)+5,ny=size_t(hi.y-lo.y)+5,nz=size_t(hi.z-lo.z)+5;
    const size_t limit=std::clamp<size_t>(particles.size()*12,512,4*1024*1024);
    if(nx<=limit/ny&&nx*ny<=limit/nz) {
      origin_={lo.x-2,lo.y-2,lo.z-2};
      stride_y_=int(nx);stride_z_=int(nx*ny);
      dense_.assign(nx*ny*nz,-1);
    }else indices_.reserve(particles.size());
  }
  int offset(Cell c) const {
    return (c.x-origin_.x)+(c.y-origin_.y)*stride_y_+(c.z-origin_.z)*stride_z_;
  }
  int add(Cell cell) {
    const int next=int(nodes_.size());
    if(dense_.empty()) {
      auto [it,fresh]=indices_.try_emplace(cell,next);
      if(!fresh)return it->second;
    }else{
      int &slot=dense_[offset(cell)];
      if(slot>=0)return slot;
      slot=next;
    }
    nodes_.emplace_back().cell=cell;
    return next;
  }
  int index(Cell cell) const {
    if(!dense_.empty())return dense_[offset(cell)];
    const auto it=indices_.find(cell);
    return it==indices_.end()?-1:it->second;
  }
  void deposit(const Particle &p,std::array<Stencil,3> &stencils) {
    const Vec3 grid=p.position*(1/h_);
    nodes_[add(cell_at(grid))].fill+=p.volume/(h_*h_*h_);
    for(int axis=0;axis<3;++axis) {
      const Vec3 f=grid-Vec3{axis==0?0.f:.5f,axis==1?0.f:.5f,axis==2?0.f:.5f};
      const Cell base=cell_at(f); const Vec3 frac=f-position(base,1);
      auto &s=stencils[axis];
      for(int k=0;k<8;++k) {
        const Cell o=corners[k]; const int id=add(base+o);
        const float w=(o.x?frac.x:1-frac.x)*(o.y?frac.y:1-frac.y)*(o.z?frac.z:1-frac.z);
        s.nodes[k]=id; s.weights[k]=w;
        auto &n=nodes_[id];
        const double mass_weight=w*p.volume;
        n.speed[axis]+=component(p.velocity,axis)*mass_weight; n.weight[axis]+=mass_weight;
      }
    }
  }
  void diffuse(double nu_dt) {
    const double alpha=nu_dt/(h_*h_);
    if(alpha<=0)return;
    const int iterations=alpha<.01?1:12;
    for(int it=0;it<iterations;++it) {
      for(auto &n:nodes_)for(int a=0;a<3;++a) {
        if(n.weight[a]==0||n.wall[a])continue;
        double sum=0;int count=0;
        for(int j:n.neighbors)if(j>=0&&nodes_[j].weight[a]>0) {sum+=nodes_[j].speed[a];++count;}
        n.next[a]=(n.before[a]+alpha*sum)/(1+alpha*count);
      }
      for(auto &n:nodes_)for(int a=0;a<3;++a)if(n.weight[a]>0&&!n.wall[a])n.speed[a]=n.next[a];
    }
  }
  void capillarity(double coefficient) {
    if(coefficient==0)return;
    for(auto &n:nodes_) {
      n.color=2*std::min(1.,n.fill);
      for(int j:n.neighbors) if(j>=0)n.color+=std::min(1.,nodes_[j].fill);
      n.color/=8;
    }
    for(auto &n:nodes_) {
      std::array<float,3> g{};
      for(int a=0;a<3;++a) {
        const int lo=n.neighbors[2*a],hi=n.neighbors[2*a+1];
        g[a]=float(((hi<0?0:nodes_[hi].color)-(lo<0?0:nodes_[lo].color))/(2*h_));
      }
      n.gradient={g[0],g[1],g[2]}; n.normal=unit(n.gradient)*(-1);
    }
    for(auto &n:nodes_) {
      double curvature=0;
      for(int a=0;a<3;++a) {
        const int lo=n.neighbors[2*a],hi=n.neighbors[2*a+1];
        curvature+=((hi<0?0:component(nodes_[hi].normal,a))-(lo<0?0:component(nodes_[lo].normal,a)))/(2*h_);
      }
      for(int a=0;a<3;++a)if(!n.wall[a]) n.speed[a]+=coefficient*curvature*component(n.gradient,a);
    }
  }
  void pressure(double dt) {
    struct Row {int node,count;std::array<int,6> adjacent;double rhs;};
    std::vector<Row> rows;rows.reserve(nodes_.size());
    const int air=int(nodes_.size());
    std::vector<double> pressures(nodes_.size()+1,0.);
    for(size_t i=0;i<nodes_.size();++i) {
      const auto &n=nodes_[i];if(n.fill<=0)continue;
      double divergence=0;
      for(int a=0;a<3;++a)divergence+=nodes_[n.neighbors[2*a+1]].speed[a]-n.speed[a];
      // 粒子压缩偏差只在拥挤时修正，每步限制回推速度。
      Row row{};row.node=int(i);row.rhs=.2*std::clamp(n.fill-1.15,0.,1.)*h_/dt-divergence;
      for(int k=0;k<6;++k) {
        const int j=n.neighbors[k];
        const bool blocked=k%2?nodes_[j].wall[k/2]:n.wall[k/2];
        row.adjacent[k]=blocked?air:j;
        if(!blocked)++row.count;
      }
      rows.push_back(row);
    }
    for(int it=0;it<45;++it) {
      double max_change=0;
      for(const auto &row:rows) {
        double sum=0;
        for(int j:row.adjacent)sum+=pressures[j];
        const double next=row.count?(row.rhs+sum)/row.count:0;
        auto &value=pressures[row.node];
        max_change=std::max(max_change,std::abs(next-value));value=next;
      }
      if(max_change<1e-5)break;
    }
    for(size_t i=0;i<nodes_.size();++i) {
      auto &n=nodes_[i];
      for(int a=0;a<3;++a) {
        const int left=n.neighbors[2*a];
        if(n.wall[a])n.speed[a]=0;
        else n.speed[a]+=(left<0?0:pressures[left])-pressures[i];
      }
    }
  }
public:
  template<class Walls>
  Grid(double h,const std::vector<Particle> &particles,Walls walls):h_(h),stencils_(particles.size()) {
    prepare_indices(particles);nodes_.reserve(particles.size());
    for(size_t i=0;i<particles.size();++i)deposit(particles[i],stencils_[i]);
    const size_t occupied=nodes_.size();
    for(size_t i=0;i<occupied;++i)if(nodes_[i].fill>0) {
      const Cell cell=nodes_[i].cell;
      for(Cell d:directions)add(cell+d);
    }
    for(auto &n:nodes_) {
      for(int k=0;k<6;++k)n.neighbors[k]=index(n.cell+directions[k]);
      n.wall=walls(n.cell);
      for(int a=0;a<3;++a) {
        if(n.weight[a]>0)n.speed[a]/=n.weight[a];
        n.before[a]=n.speed[a];
        if(n.wall[a])n.speed[a]=0;
      }
    }
  }
  void solve(std::vector<Particle> &particles,const System &s,const Boundaries &b,double dt) {
    diffuse(dt*s.viscosity/s.density);
    capillarity(dt*s.tension/s.density);
    pressure(dt);
    const double radius=.38*s.particle_spacing();
    auto move=[&](size_t i) {
      auto &p=particles[i]; std::array<float,3> values{};
      for(int a=0;a<3;++a) {
        double pic=0,delta=0;
        const auto &stencil=stencils_[i][a];
        for(int k=0;k<8;++k) {
          const auto &n=nodes_[stencil.nodes[k]]; const double w=stencil.weights[k];
          pic+=w*n.speed[a]; delta+=w*(n.speed[a]-n.before[a]);
        }
        values[a]=float(.95*(component(p.velocity,a)+delta)+.05*pic);
      }
      p.velocity={values[0],values[1],values[2]};
      const Vec3 old=p.position;
      p.position=old+p.velocity*dt;
      b.contact(old,p.position,p.velocity,radius,s.adhesion,dt);
    };
    if(particles.size()>=(b.has_mesh()?256u:4096u)) {
      const size_t block=particles.size()<1024?64:256;
      Concurrency::parallel_for(size_t(0),(particles.size()+block-1)/block,[&](size_t k){
        const size_t end=std::min(particles.size(),(k+1)*block);
        for(size_t i=k*block;i<end;++i)move(i);
      });
    }else for(size_t i=0;i<particles.size();++i)move(i);
  }
};
}
std::array<bool,3> Solver::walls(Cell cell) {
  const auto center=position(cell,h_)+Vec3{.5f,.5f,.5f}*h_;
  if(!boundaries_.has_mesh()) {
    const bool below=boundaries_.ground&&center.z<boundaries_.height;
    return {below,below,boundaries_.ground&&float(center.z-float(h_))<boundaries_.height};
  }
  auto it=walls_.find(cell);
  if(it!=walls_.end())return it->second;
  std::array<bool,3> mask;
  for(int a=0;a<3;++a)mask[a]=boundaries_.blocked(center,center+position(directions[2*a],h_));
  if(walls_.size()>=262144)walls_.clear();
  walls_.emplace(cell,mask);
  return mask;
}
void Solver::advance(State &state,const System &s,const ir::Transform &world,const std::function<bool()> &cancel) {
  const auto &b=boundaries_;
  if(state.system_id!=s.id) throw std::invalid_argument("液体状态与对象身份不匹配");
  if(h_!=2*s.particle_spacing()) throw std::invalid_argument("液体粒距已改变，请重置后重算");
  double left=1/fps;
  const double h=h_,phase=double(s.seed%65521)*.0143;
  double source_speed=0;
  for(const auto &src:s.sources)if(src.enabled&&src.emitter()) {
    const auto t=source_frame(src,world);
    const double area=length(cross(vector(t,{src.size.x,0,0}),vector(t,{0,src.size.y,0})))*(src.shape==Shape::disk?pi/4:1);
    if(!(area>0))throw std::runtime_error("液体喷口截面积为零");
    source_speed=std::max(source_speed,(src.use_flow?src.flow_ml_s*1e-6/area:src.speed)/std::cos(src.spread_degrees*pi/180));
  }
  const double capillary=s.tension>0?.45*std::sqrt(s.density*h*h*h/s.tension):left;
  while(left>1e-12) {
    if(cancel&&cancel())throw std::runtime_error("液体模拟已取消");
    double vmax=source_speed;
    for(const auto &p:state.particles)vmax=std::max(vmax,length(p.velocity));
    const double dt=std::min({left,capillary,.65*h/std::max(.01,vmax+std::abs(b.gravity)*left)});
    if(!std::isfinite(dt)||dt<1e-10)throw std::runtime_error("液体时间步过小，请检查速度、尺寸和物性");
    emit_particles(state,s,world,dt);
    const double time=(state.frame+1)/fps-left;
    for(auto &p:state.particles) {
      p.velocity.z-=float(b.gravity*dt);
      if(s.turbulence>0) {
        const auto q=p.position*(2*pi/s.turbulence_scale);
        const Vec3 eddy{float(std::sin(q.y+time+phase)),float(std::sin(q.z-time+phase*2)),float(std::sin(q.x+time-phase))};
        p.velocity=p.velocity+eddy*(s.turbulence*dt);
      }
    }
    Grid(h,state.particles,[this](Cell cell){return walls(cell);}).solve(state.particles,s,b,dt);
    left-=dt;
  }
  ++state.frame;
}
void advance(State &state,const System &s,const ir::Transform &world,const Boundaries &b,const std::function<bool()> &cancel) {
  Solver(b,s.particle_spacing()).advance(state,s,world,cancel);
}
}
