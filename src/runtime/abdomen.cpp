#include "runtime/abdomen.h"
#include "diagnostics/load_profile.h"
#include <ppl.h>
#include <cmath>

namespace dfv::runtime {
namespace {
using V=ir::Vec3;
using Points=std::vector<V>;
using Face=std::array<uint32_t,3>;
V operator+(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
V operator-(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
V operator*(V p,float s){return {p.x*s,p.y*s,p.z*s};}
float dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float length(V p){return std::sqrt(dot(p,p));}
V unit(V p){return p*(1/std::max(1e-9f,length(p)));}
float ramp(float a,float b,float t){
  const float x=std::clamp((t-a)/(b-a),0.f,1.f);
  return x*x*(3-2*x);
}
struct Axis {
  V center,up;
  float height;
  V radial(V p) const {
    const auto d=p-center;
    return unit(d-up*dot(d,up));
  }
};

// 上下腹面组构成一个开口带。沿两条真实边界反向封口，避免把坐姿下的大腿、
// 上臂或胸部算进体积。局部原点也避免角色整体平移造成大数相减。
struct Band {
  std::vector<Face> faces;
  std::array<std::vector<uint32_t>,2> rings;
  bool close(const Points &base){
    std::map<std::pair<uint32_t,uint32_t>,int> edges;
    for(auto f:faces)for(int i=0;i<3;++i){
      const auto a=f[i],b=f[(i+1)%3];
      edges[std::minmax(a,b)]+=a<b?1:-1;
    }
    std::map<uint32_t,uint32_t> next;
    for(const auto &[edge,count]:edges)if(count){
      auto [a,b]=edge;
      if(count<0)std::swap(a,b);
      if(std::abs(count)!=1||!next.emplace(a,b).second)return false;
    }
    for(auto &ring:rings){
      if(next.empty())return false;
      auto v=next.begin()->first;
      do{
        auto it=next.find(v);
        if(it==next.end())return false;
        ring.push_back(v);v=it->second;next.erase(it);
      }while(v!=ring.front());
      if(ring.size()<3)return false;
    }
    if(!next.empty())return false;
    if(axis(base).up.z<0)std::swap(rings[0],rings[1]);
    return axis(base).up.z>.8f;
  }
  static V center(const Points &p,const std::vector<uint32_t> &ring){
    V c{};
    for(auto v:ring)c=c+(p[v]-p[ring.front()]);
    return p[ring.front()]+c*(1.f/float(ring.size()));
  }
  Axis axis(const Points &p) const {
    const auto a=center(p,rings[0]),b=center(p,rings[1]);
    return {(a+b)*.5f,unit(b-a),length(b-a)};
  }
  double volume(const Points &p) const {
    const auto origin=axis(p).center;
    double sum=0;
    for(auto [a,b,c]:faces)sum+=dot(p[a]-origin,cross(p[b]-origin,p[c]-origin));
    for(const auto &ring:rings){
      const auto cap=center(p,ring)-origin;
      auto prev=ring.back();
      for(auto v:ring){sum+=dot(cap,cross(p[v]-origin,p[prev]-origin));prev=v;}
    }
    return std::abs(sum)/6;
  }
};

// 坐姿下，腹部下缘与髋部可能已挤得很近。只对即将压塌的三角面投影
// 有向面积约束。梯度沿参考面的切平面，不用抹平表面来换取顶点间距。
void separate_faces(const std::vector<Face> &faces,const Points &rest,const std::vector<float> &mobility,Points &p){
  for(int iteration=0;iteration<48;++iteration){
    bool compressed=false;
    for(auto [a,b,c]:faces){
      const float wa=mobility[a],wb=mobility[b],wc=mobility[c];
      if(wa+wb+wc<=0)continue;
      const auto n=cross(rest[b]-rest[a],rest[c]-rest[a]);
      const float norm2=dot(n,n),area=dot(n,cross(p[b]-p[a],p[c]-p[a]));
      if(area>=.085f*norm2)continue;
      const auto da=cross(p[b]-p[c],n),db=cross(p[c]-p[a],n),dc=cross(p[a]-p[b],n);
      const float denom=wa*dot(da,da)+wb*dot(db,db)+wc*dot(dc,dc);
      if(denom<=0)continue;
      const float lambda=(.085f*norm2-area)/denom;
      p[a]=p[a]+da*(lambda*wa);
      p[b]=p[b]+db*(lambda*wb);
      p[c]=p[c]+dc*(lambda*wc);
      compressed|=area<.075f*norm2;
    }
    if(!compressed)break;
  }
}
}

struct AbdomenCorrection::Topology {
  Band band;
  Skin skin;
  int lower=-1,upper=-1;
  std::vector<int> local;
  std::vector<uint32_t> vertices;
  std::vector<Face> support;
  struct Sample {float height,front;};
  std::vector<Sample> samples;
  double aspect=0;
  float bind_height=0;

  bool bind(const ir::Mesh &mesh,const Skin &body){
    for(int j=0;j<int(body.joints.size());++j){
      const auto &joint=body.joints[j];
      if(joint.name=="abdomenLower"||joint.id=="abdomenLower")lower=j;
      if(joint.name=="abdomenUpper"||joint.id=="abdomenUpper"||joint.id=="abdomen2")upper=j;
    }
    if(lower<0||upper<0||body.joints[upper].parent!=lower||body.weights.size()!=mesh.positions.size())return false;
    std::vector<bool> abdomen,torso;
    for(auto group:mesh.polygon_groups){
      for(auto &c:group)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
      const bool waist=group=="abdomen"||group=="abdomenlower"||group=="abdomenupper"||group=="abdomen2";
      abdomen.push_back(waist);
      torso.push_back(waist||group=="hip"||group=="pelvis"||group=="chest"||group=="chestlower");
    }
    Points base;
    local.assign(mesh.positions.size(),-1);
    for(const auto &f:mesh.triangles)if(f.polygon_group<torso.size()&&torso[f.polygon_group]){
      auto face=f.vertices;
      for(auto &v:face){
        if(v>=local.size())return false;
        if(local[v]<0){
          local[v]=int(vertices.size());vertices.push_back(v);
          base.push_back(mesh.positions[v]);skin.weights.push_back(body.weights[v]);
        }
        v=uint32_t(local[v]);
      }
      support.push_back(face);
      if(abdomen[f.polygon_group])band.faces.push_back(face);
    }
    if(!band.close(base))return false;
    const auto axis=band.axis(base);
    bind_height=axis.height;
    aspect=band.volume(base)/std::pow(bind_height,3);
    if(!(aspect>0))return false;
    for(auto p:base)samples.push_back({(p.z-axis.center.z)/bind_height,-axis.radial(p).y});
    skin.joints=body.joints;skin.method=body.method;
    return true;
  }

  // 只在求值器副本里解除腹部前屈、侧弯、扭转及其驱动的 JCM。保留骨盆、腿、胸、体型、
  // 骨长和缩放。只读本次已经激活的差值，不因构造参考姿势唤醒新的资源。
  Points reference(const Target &target,const FormulaGraph &graph,const FormulaRuntime &formulas,
                   std::vector<JointPose> pose,const Points &source) const {
    Points rest;rest.reserve(vertices.size());
    for(auto v:vertices)rest.push_back(source[v]);
    for(int j:{lower,upper})pose[j].rotation_degrees={std::min(0.f,pose[j].rotation_degrees.x),0,0};
    auto straight=formulas;
    for(uint32_t c=0;c<graph.channels.size();++c){
      const auto &b=graph.channels[c].binding;
      if(b.property!=Property::rotation||(b.index!=lower&&b.index!=upper))continue;
      for(auto e:graph.incoming[c])straight.set_enabled(e,false);
      straight.set(c,b.axis==0?pose[b.index].rotation_degrees.x:0);
    }
    straight.evaluate();
    for(size_t m=0;m<target.morphs.size();++m){
      const auto &morph=target.morphs[m];const int c=graph.morph_channels[m];
      if(c<0||!morph.evaluable||!morph.offset_count()||formulas.values()[c]==0)continue;
      const float delta=float(straight.values()[c])-float(formulas.values()[c]);
      if(delta==0)continue;
      for(const auto &d:morph.data())if(local[d.vertex]>=0){
        auto &p=rest[local[d.vertex]];p=p+d.delta*delta;
      }
    }
    return deform(skin,pose,rest);
  }

  bool solve(const Target &target,const FormulaGraph &graph,const FormulaRuntime &formulas,
             const std::vector<JointPose> &pose,const Points &source,Points &positions,Points &offsets) const;
};

bool AbdomenCorrection::Topology::solve(const Target &target,const FormulaGraph &graph,const FormulaRuntime &formulas,
    const std::vector<JointPose> &pose,const Points &source,Points &positions,Points &offsets) const {
  const float flexion=std::max(0.f,pose[lower].rotation_degrees.x)+std::max(0.f,pose[upper].rotation_degrees.x);
  if(flexion<=6)return false;
  diagnostics::Scope scope("abdomen_compression");
  const auto rest=reference(target,graph,formulas,pose,source);
  const auto axis=band.axis(rest);
  if(!(axis.height>1e-6f))return false;
  // 用当前腰腹的等效半径 / 高度相对于基型的增幅识别厚度。统一缩放不参与。
  const double neutral=band.volume(rest);
  const float fullness=float(std::sqrt(neutral/(aspect*std::pow(axis.height,3))));
  const float strength=ramp(1.06f,1.42f,fullness)*ramp(6,32,flexion);
  if(!(strength>0))return false;

  const size_t n=rest.size();
  Points raw(n),motion(n);
  std::vector<float> area(n);
  for(size_t i=0;i<n;++i){raw[i]=positions[vertices[i]];motion[i]=raw[i]-rest[i];}
  for(auto [a,b,c]:support){
    const float w=length(cross(rest[b]-rest[a],rest[c]-rest[a]));
    area[a]+=w;area[b]+=w;area[c]+=w;
  }
  // 沿脊柱方向把集中在一两排边上的压缩摊开。对参考表面上的位移做面积加权，
  // 保留肚脐等静态细节，也不让局部加密的控制点左右整体轮廓。
  const float inv_h2=1/(axis.height*axis.height);
  Points smooth=raw;
  std::vector<float> mobility(n);
  auto distribute=[&](size_t i){
    const auto [z,front]=samples[i];
    const float influence=ramp(-1,-.55f,z)*ramp(.50f,.10f,z)*ramp(-.52f,.38f,front);
    if(influence<=0)return;
    mobility[i]=influence;
    // 上下腹一起深屈时，腹中段需要更长的过渡，髋部保留原来的影响半径。
    const float span=1+.34f*ramp(43,70,flexion)*ramp(-.6f,-.15f,z);
    const float axial=2.6f-1/(span*span);
    V mean{};float total=0;
    for(size_t j=0;j<n;++j){
      const auto d=rest[j]-rest[i];const float along=dot(d,axis.up);
      const float w=1-(2.6f*dot(d,d)-axial*along*along)*inv_h2;
      if(w<=0)continue;
      const float weight=w*w*w*w*area[j];
      mean=mean+motion[j]*weight;total+=weight;
    }
    if(total>0)smooth[i]=raw[i]+(mean*(1/total)-motion[i])*influence;
  };
  if(n>=1024)Concurrency::parallel_for(size_t(0),(n+63)/64,[&](size_t block){
    for(size_t i=block*64;i<std::min(n,(block+1)*64);++i)distribute(i);
  });
  else for(size_t i=0;i<n;++i)distribute(i);

  // 体积差通过宽而连续的径向位移返还给腹前和腰侧。侧腰容纳更多挤出的
  // 组织，上下边缘渐消。限制极端姿势的外扩，避免反复叠加或无限膨胀。
  const auto bent=band.axis(smooth);
  if(!(bent.height>1e-6f))return false;
  Points outward(n);
  for(size_t i=0;i<n;++i){
    const auto [z,front]=samples[i];
    const float h=dot(rest[i]-axis.center,axis.up)/axis.height;
    const float profile=ramp(-.75f,-.075f,h)*ramp(.5f,-.1f,z)*ramp(-.95f,-.6f,z);
    outward[i]=bent.radial(smooth[i])*(profile*ramp(-.8f,.05f,front)*(1-.4f*front));
  }
  const double target_volume=std::max(neutral,band.volume(raw));
  Points result(n);
  auto expand=[&](float distance){
    for(size_t i=0;i<n;++i)result[i]=smooth[i]+outward[i]*distance;
    return band.volume(result);
  };
  float low=0,high=.18f*axis.height;
  if(expand(0)>=target_volume)high=0;
  else if(expand(high)<target_volume)low=high;
  for(int step=0;step<12&&low<high;++step){
    const float mid=(low+high)*.5f;
    if(expand(mid)<target_volume)low=mid;else high=mid;
  }
  expand((low+high)*.5f);
  separate_faces(support,rest,mobility,result);
  offsets.resize(n);
  float peak=0;
  for(size_t i=0;i<n;++i){
    offsets[i]=(result[i]-raw[i])*strength;
    const float distance=length(offsets[i]);
    if(!std::isfinite(distance))return false;
    peak=std::max(peak,distance);
  }
  // 极限姿势按同一比例限幅，避免单个顶点越界时整段修正突然消失。
  if(peak>.5f*axis.height)for(auto &offset:offsets)offset=offset*(.5f*axis.height/peak);
  for(size_t i=0;i<n;++i)positions[vertices[i]]=raw[i]+offsets[i];
  return true;
}

AbdomenCorrection::AbdomenCorrection(size_t actor,const ir::Scene &scene,const std::vector<Target> &targets,
    const Skin &skin,const ConformRuntime &conform){
  const auto &body=scene.instances[targets[actor].instance];
  if(body.graft_source>=0||body.shell_source>=0)return;
  auto topology=std::make_shared<Topology>();
  if(!topology->bind(scene.meshes[body.mesh],skin))return;
  topology_=topology;
  for(const auto &link:conform.links())if(link.source==actor){
    const auto &target=targets[link.follower];const auto &instance=scene.instances[target.instance];
    if(instance.graft_source>=0||instance.shell_source>=0||target.content_type.starts_with("Follower/Hair")||
       !scene.meshes[instance.mesh].graft_vertex_pairs.empty())continue;
    Garment garment{link.follower,target.instance};
    for(uint32_t v=0;v<link.surface.size();++v){
      const auto &b=link.surface[v];
      if(b.distance>=.40f*topology->bind_height)continue;
      for(auto u:b.vertices){
        const int i=topology->local[u];
        if(i>=0&&topology->samples[i].height>-1&&topology->samples[i].height<.5f&&topology->samples[i].front>-.8f){
          garment.vertices.push_back(v);break;
        }
      }
    }
    if(!garment.vertices.empty())garments_.push_back(std::move(garment));
  }
}

bool AbdomenCorrection::set_enabled(bool enabled){
  if(!topology_||enabled_==enabled)return false;
  enabled_=enabled;
  return true;
}

void AbdomenCorrection::evaluate(ir::Scene &scene,ir::Delta &delta,const Target &target,const FormulaGraph &graph,
    const FormulaRuntime &formulas,const std::vector<JointPose> &pose,const Points &source,
    const ConformRuntime &conform,const std::vector<bool> &required){
  if(!topology_)return;
  auto edit=[&](uint32_t mesh){
    return std::find_if(delta.meshes.begin(),delta.meshes.end(),[&](const auto &e){return e.index==mesh;});
  };
  const auto body=scene.instances[target.instance].mesh;
  if(auto it=edit(body);it!=delta.meshes.end()){
    const bool active=!offsets_.empty();
    if(enabled_&&topology_->solve(target,graph,formulas,pose,source,it->positions,offsets_))scene.meshes[body].positions=it->positions;
    else offsets_.clear();
    if(active||!offsets_.empty())for(auto &g:garments_)g.pending=true;
  }
  // 服装仅传递新增的蒙皮后位移。碰撞、刚性约束和细分仍由原管线处理。
  // 身体独立变化或隐藏后恢复时，也必须从衣物原始蒙皮结果重算。
  for(auto &g:garments_){
    const auto &link=*conform.link(g.follower);
    if(!required[g.instance])continue;
    const auto mesh=scene.instances[g.instance].mesh;
    auto it=edit(mesh);
    if(it!=delta.meshes.end()){
      g.skinned=std::make_shared<const Points>(it->positions);
      if(offsets_.empty()){g.pending=false;continue;}
    }else{
      if(!g.pending||!g.skinned)continue;
      delta.meshes.push_back({mesh,*g.skinned});it=delta.meshes.end()-1;
    }
    if(!offsets_.empty()){
      const auto &m=link.source_to_follower.value;
      for(auto v:g.vertices){
        const auto &b=link.surface[v];const auto w=b.barycentric;
        auto offset=[&](int k){const auto i=topology_->local[b.vertices[k]];return i<0?V{}:offsets_[i];};
        const auto d=(offset(0)*w.x+offset(1)*w.y+offset(2)*w.z)*ramp(.4f,.1f,b.distance/topology_->bind_height);
        auto &p=it->positions[v];
        p=p+V{m[0]*d.x+m[1]*d.y+m[2]*d.z,m[4]*d.x+m[5]*d.y+m[6]*d.z,m[8]*d.x+m[9]*d.y+m[10]*d.z};
      }
    }
    scene.meshes[mesh].positions=it->positions;g.pending=false;
  }
}
}
