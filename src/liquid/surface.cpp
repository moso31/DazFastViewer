#include "liquid/solver.h"
#include <unordered_map>

namespace dfv::liquid {
namespace {
constexpr float isovalue=.5f;
struct Sample {
  float density=0,peak=0;
  int vertex=-1;
};
class SurfaceGrid {
  Cell origin_{};
  int stride_y_=0,stride_z_=0;
  std::vector<Sample> dense_;
  struct Brick {std::array<Sample,64> samples;};
  std::unordered_map<Cell,Brick,CellHash> bricks_;
  Cell last_key_{};
  Brick *last_=nullptr;
  static Cell brick_key(Cell c){return {c.x>>2,c.y>>2,c.z>>2};}
  static int local(Cell c){return (c.x&3)+4*(c.y&3)+16*(c.z&3);}
  Brick &brick(Cell key) {
    if(!last_||key!=last_key_){last_=&bricks_.try_emplace(key).first->second;last_key_=key;}
    return *last_;
  }
  size_t index(Cell c) const {
    return size_t(c.x-origin_.x+(c.y-origin_.y)*stride_y_+(c.z-origin_.z)*stride_z_);
  }
public:
  SurfaceGrid(const std::vector<Particle> &particles,double step,int padding) {
    Cell lo=cell_at(particles.front().position*(1/step)),hi=lo;
    for(const auto &p:particles) {
      const Cell c=cell_at(p.position*(1/step));
      lo={std::min(lo.x,c.x),std::min(lo.y,c.y),std::min(lo.z,c.z)};
      hi={std::max(hi.x,c.x),std::max(hi.y,c.y),std::max(hi.z,c.z)};
    }
    const size_t nx=size_t(hi.x-lo.x)+2*padding+1,ny=size_t(hi.y-lo.y)+2*padding+1,nz=size_t(hi.z-lo.z)+2*padding+1;
    const size_t limit=std::clamp<size_t>(particles.size()*80,4096,2*1024*1024);
    if(nx<=limit/ny&&nx*ny<=limit/nz) {
      origin_={lo.x-padding,lo.y-padding,lo.z-padding};
      stride_y_=int(nx);stride_z_=int(nx*ny);
      dense_.resize(nx*ny*nz);
    }
  }
  Sample &at(Cell c) {return dense_.empty()?brick(brick_key(c)).samples[local(c)]:dense_[index(c)];}
  Sample *row(Cell c,int &count) {
    if(dense_.empty())count=std::min(count,4-(c.x&3));
    return &at(c);
  }
  float density(Cell c) {
    if(!dense_.empty())return dense_[index(c)].density;
    const auto key=brick_key(c);
    if(!last_||key!=last_key_) {
      const auto it=bricks_.find(key);if(it==bricks_.end())return 0;
      last_=&it->second;last_key_=key;
    }
    return last_->samples[local(c)].density;
  }
};
using Quad=std::array<uint32_t,4>;

// 在弯折较大的边上增加共享顶点，沿端点切平面估计曲面。平坦处保留原来的两个三角形。
void triangulate(ir::Mesh &mesh,const std::vector<Quad> &faces,const std::vector<Cell> &cells,double step,bool smooth) {
  auto &points=mesh.positions;
  std::vector<Vec3> normals;
  std::vector<std::array<int,3>> midpoints;
  if(smooth) {
    normals.resize(points.size());midpoints.resize(points.size(),{-1,-1,-1});
    for(const auto &q:faces) {
      const auto n=cross(points[q[2]]-points[q[0]],points[q[3]]-points[q[1]]);
      for(auto v:q)normals[v]=normals[v]+n;
    }
    for(auto &n:normals)n=unit(n);
  }
  auto curved_point=[&](Vec3 center,Vec3 correction) {
    const double limit=.25*step,l=length(correction);
    return center+correction*(l>limit?limit/l:1.);
  };
  auto triangle=[&](uint32_t a,uint32_t b,uint32_t c){
    auto &t=mesh.triangles.emplace_back();t.vertices={a,b,c};t.source_polygon=uint32_t(mesh.triangles.size()-1);
  };
  mesh.triangles.reserve(faces.size()*(smooth?4:2));
  for(auto q:faces) {
    std::array<uint32_t,8> perimeter;int count=0;
    if(smooth)for(int k=0;k<4;++k) {
      const uint32_t a=q[k],b=q[(k+1)%4];perimeter[count++]=a;
      if(dot(normals[a],normals[b])>=.8)continue;
      // 每个对偶网格顶点只需记录三个正轴方向的边，邻面复用同一个中点。
      const auto ca=cells[a],cb=cells[b];
      const int axis=ca.x!=cb.x?0:ca.y!=cb.y?1:2;
      const bool lower=ca.x<cb.x||ca.y<cb.y||ca.z<cb.z;
      int &id=midpoints[lower?a:b][axis];
      if(id<0) {
        const Vec3 edge=points[b]-points[a];
        const Vec3 offset=(normals[b]*dot(edge,normals[b])-normals[a]*dot(edge,normals[a]))*.175;
        const auto midpoint=curved_point(points[a]+edge*.5,offset);
        id=int(points.size());points.push_back(midpoint);
      }
      perimeter[count++]=uint32_t(id);
    }
    if(count>4) {
      const Vec3 p=points[q[0]];
      const Vec3 center=p+((points[q[1]]-p)+(points[q[2]]-p)+(points[q[3]]-p))*.25;
      Vec3 offset{};for(auto i:q)offset=offset+normals[i]*dot(points[i]-center,normals[i]);
      const uint32_t id=uint32_t(points.size());points.push_back(curved_point(center,offset*.175));
      for(int k=0;k<count;++k)triangle(perimeter[k],perimeter[(k+1)%count],id);
    }else{
      if(smooth) {
        const auto a=points[q[0]]-points[q[2]],b=points[q[1]]-points[q[3]];
        if(dot(b,b)<dot(a,a))std::rotate(q.begin(),q.begin()+1,q.end());
      }
      triangle(q[0],q[1],q[2]);triangle(q[0],q[2],q[3]);
    }
  }
}
}

ir::Mesh surface(const State &state,double spacing,const ir::Transform &world_to_mesh,bool smooth_connections) {
  ir::Mesh mesh;mesh.id=state.system_id+"/mesh";mesh.material_slots={"液面"};
  if(state.particles.empty()){mesh.positions.emplace_back();return mesh;}
  const double step=spacing*(smooth_connections?.70:1.),radius=spacing*(smooth_connections?1.85:1.65);
  const double parcel=spacing*spacing*spacing;
  const double radius_squared=radius*radius;
  const float reach=float(radius/step);
  SurfaceGrid grid(state.particles,step,int(std::ceil(reach))+3);
  std::vector<Cell> inside;
  for(const auto &p:state.particles) {
    const Vec3 lattice=p.position*(1/step),extent{reach,reach,reach};
    const Cell lo=cell_at(lattice-extent),hi=cell_at(lattice+extent);
    // 稍宽的核保持单粒子等值半径约为 0.75 倍粒距，只有多个贡献重叠时增强连接。
    const double gain=(smooth_connections?.85:1.)*p.volume/parcel;
    for(int z=lo.z;z<=hi.z;++z)for(int y=lo.y;y<=hi.y;++y) {
      const double dy=float(y*step)-p.position.y,dz=float(z*step)-p.position.z;
      const double yz=dy*dy+dz*dz;if(yz>=radius_squared)continue;
      for(int x=lo.x;x<=hi.x;) {
        int count=hi.x-x+1;auto *row=grid.row({x,y,z},count);
        for(int i=0;i<count;++i) {
          const double dx=float((x+i)*step)-p.position.x;
          const double w=1-(dx*dx+yz)/radius_squared;if(w<=0)continue;
          auto &v=row[i];const float previous=v.density,weight=float(w*w*w*gain);
          v.density+=weight;
          if(smooth_connections){v.density+=.55f*std::min(v.peak,weight);v.peak=std::max(v.peak,weight);}
          if(previous<isovalue&&v.density>=isovalue)inside.push_back({x+i,y,z});
        }
        x+=count;
      }
    }
  }

  std::vector<Cell> candidates;
  for(const auto c:inside)for(const auto d:corners) {
    const Cell base{c.x-d.x,c.y-d.y,c.z-d.z};auto &v=grid.at(base);
    if(v.vertex==-1){v.vertex=-2;candidates.push_back(base);}
  }
  std::vector<Cell> vertices;
  for(Cell cell:candidates) {
    std::array<float,8> v;
    for(int c=0;c<8;++c)v[c]=grid.density(cell+corners[c]);
    Vec3 sum{};int count=0;
    for(int axis=0;axis<3;++axis)for(int a=0;a<8;++a) {
      const int bit=1<<axis;
      if(a&bit)continue;
      const int b=a|bit;
      if((v[a]>=isovalue)==(v[b]>=isovalue))continue;
      const double t=(isovalue-v[a])/(v[b]-v[a]);
      sum=sum+position(corners[a],step)+position(directions[2*axis+1],t*step);++count;
    }
    if(count==0)continue;
    grid.at(cell).vertex=int(vertices.size());vertices.push_back(cell);
    mesh.positions.push_back(position(cell,step)+sum*(1./count));
  }
  std::vector<Quad> faces;faces.reserve(vertices.size());
  for(uint32_t i=0;i<vertices.size();++i) {
    const Cell c=vertices[i];const bool filled=grid.density(c)>=isovalue;
    for(int a=0;a<3;++a) {
      if(filled==(grid.density(c+directions[2*a+1])>=isovalue))continue;
      const Cell u=directions[2*((a+1)%3)],v=directions[2*((a+2)%3)];
      Quad face{i,uint32_t(grid.at(c+u).vertex),uint32_t(grid.at(c+u+v).vertex),uint32_t(grid.at(c+v).vertex)};
      if(!filled)std::swap(face[1],face[3]);
      faces.push_back(face);
    }
  }
  triangulate(mesh,faces,vertices,step,smooth_connections);
  for(auto &p:mesh.positions)p=world_to_mesh.point(p);
  for(auto &tri:mesh.triangles)for(int k=0;k<3;++k){
    const auto &p=mesh.positions[tri.vertices[k]];tri.uv[k]={p.x,p.y};
  }
  if(mesh.positions.empty())mesh.positions.emplace_back();
  return mesh;
}
}
