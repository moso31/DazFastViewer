#pragma once
#include "skin/micro_surface.h"

namespace dfv::skin {
// 顶点编号只在当前视图内有效。地址表把它映射到可跨视图共享的只读页，
// 每个记录保留位置、着色法线与未乘边缘权重的位移，不量化高倍下的坐标。
struct SampleTable {
  struct Edge {uint32_t head=0,other=0,next=0;};
  struct Height {
    float step=0,mix=0,value=0;
    bool operator==(const Height &)const=default;
  };
  struct Record {Vec3 position,normal;Height height;};
  static constexpr uint32_t page_size=128;
  using Page=std::array<Record,page_size>;
  Profile profile;
  LodSettings lod;
  size_t base_vertices=0,base_faces=0;
  // 每个基面一棵先序二分树。0 为叶节点，非零记录中点编号与切分边。
  // 缝合仅针对最终显示的叶面，不能把过渡三角形当作下一次细分的依据。
  std::vector<uint32_t> cuts;
  struct Strand {uint32_t seed,vertex,face;bool filament=false;};
  std::vector<Strand> strands;
  std::vector<Edge> edges;
  std::vector<uint32_t> address;
  std::vector<std::shared_ptr<const Page>> pages;
  const Record &at(size_t vertex)const{
    const auto a=address[vertex];
    return (*pages[a/page_size])[a%page_size];
  }
  static uint32_t find(const std::vector<Edge> &table,uint32_t a,uint32_t b){
    const auto other=std::min(a,b);
    for(auto i=table[std::max(a,b)].head;i;i=table[i].next)if(table[i].other==other)return i;
    return 0;
  }

  // Cycles 上传只需要索引、材质和平滑标记。共享顶点通常只有一对 UV，
  // 只把接缝上不同的角单列，保持原始浮点精度并避免逐三角形重复保存。
  static constexpr uint32_t smooth_bit=1u<<31;
  struct Triangle {std::array<uint32_t,3> vertices;uint32_t flags;};
  struct Seam {uint32_t corner;ir::Vec2 uv;};
  // 打包前即可判断必需的数据量。接缝、页内空位和容器余量在打包后按实际值计入。
  static size_t minimum_bytes(size_t vertices,size_t faces,size_t skin,size_t splits,bool normals){
    return vertices*(sizeof(Record)+sizeof(uint32_t)+sizeof(ir::Vec2))+
           faces*sizeof(Triangle)+skin*(sizeof(Edge)+(normals?sizeof(Vec3):0))+splits*sizeof(uint32_t);
  }
  std::vector<Triangle> triangles;
  std::vector<ir::Vec2> uv;
  std::vector<Seam> seams;
  void pack_faces(const Detail &detail,std::stop_token stop){
    triangles.reserve(detail.faces.size());
    uv.resize(detail.positions.size());
    std::vector<uint8_t> assigned(uv.size());
    for(const auto &f:detail.faces){
      if(!(triangles.size()&16383)&&stop.stop_requested())return;
      const auto start=uint32_t(3*triangles.size());
      triangles.push_back({f.vertices,f.slot|(f.smooth?smooth_bit:0u)});
      for(int j=0;j<3;++j){
        const auto v=f.vertices[j];
        if(!assigned[v]){assigned[v]=1;uv[v]=f.uv[j];}
        else if(uv[v]!=f.uv[j])seams.push_back({start+j,f.uv[j]});
      }
    }
  }
  size_t bytes()const{
    return cuts.capacity()*sizeof(uint32_t)+strands.capacity()*sizeof(Strand)+
      edges.capacity()*sizeof(Edge)+address.capacity()*sizeof(uint32_t)+
      pages.capacity()*sizeof(pages.front())+pages.size()*sizeof(Page)+
      triangles.capacity()*sizeof(Triangle)+uv.capacity()*sizeof(ir::Vec2)+seams.capacity()*sizeof(Seam);
  }
};
}
