// 划分与预算预检共用屏幕误差和弦高计算，避免在弯曲的指尖低估实际跨度。
struct SplitEdge {
  Vec3 centre;
  int side=0;
  float size=0;
  SplitEdge(Vec3 a,Vec3 b,Vec3 c):centre((a+b+c)*(1.f/3)){
    auto test=[&](Vec3 d,int j){
      const auto r=dot(d,d);if(r>size){size=r;side=j;}
    };
    test(a-b,0);test(b-c,1);test(c-a,2);
    size=std::sqrt(size);
  }
  bool visible(const View &view,float margin)const{
    return view.sees(centre,.75f*size+.04f+.032f*std::max(0.f,centre.z),margin);
  }
};

// 两侧共享同一中点，用端点切平面限制高曲率及非皮肤边界的偏移。
Vec3 curved_midpoint(const View &view,Vec3 a,Vec3 b,Vec3 n0,Vec3 n1,Vec3 normal,float none,Vec3 &eye){
  const auto chord=b-a;
  const auto na=unit(n0),nb=unit(n1);
  const float bow=.125f*dot(chord,nb-na)*smooth(.5f,.92f,dot(na,nb))*(1-none);
  const auto correction=unit(normal)*bow;
  if(bow!=0)eye=eye+view.direction(correction);
  return a+chord*.5f+correction;
}

void skin_parallel(unsigned threads,auto &worker){
  std::vector<std::jthread> pool;
  for(unsigned i=1;i<threads;++i)pool.emplace_back([&]{
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
#endif
    worker();
  });
  worker();
}

unsigned skin_workers(){
  return unsigned(std::clamp(int(std::thread::hardware_concurrency())-3,1,12));
}

// 高预算下，先在栈上按基面分别试分，不分配完整的顶点、UV、纹心、邻接表。
// 只数严格位于单个基面内部的分点，忽略跨基面的共边及掌跖额外加密。
// 每个内部边最多被两侧各计一次。只有下界明显超预算才跳过这一轮，
// 临界情况仍由带共享边表的完整细分判定。
struct SplitProbe {
  struct Point {
    Vec3 pos,eye,normal;
    float none;
    unsigned boundary;
  };
  const Surface &surface;
  const View &view;
  const std::vector<Vertex> &vertices;
  Vec3 origin;
  std::stop_token stop;
  const LocalRelief &relief;
  std::vector<size_t> roots;

  void collect(){
    for(size_t i=0;i<surface.faces.size();++i){
      if(stop.stop_requested())return;
      const auto &face=surface.faces[i];
      // 内壁会按实际隆起二次筛选。这里不计入，保证预检仍给出新增中点下界。
      if(face.zone==Zone::none||face.graft_area==GraftArea::vagina)continue;
      const auto [a,b,c]=face.vertices;
      const SplitEdge edge(vertices[a].view,vertices[b].view,vertices[c].view);
      if(edge.visible(view,relief.face(face.zone,vertices[a],vertices[b],vertices[c]))&&edge.size>view.step(edge.centre))roots.push_back(i);
    }
    // 重叠的面可能引用完全相同的三个顶点。该情况下只计其中一个。
    const auto key=[&](size_t i){
      auto ids=surface.faces[i].vertices;
      std::sort(ids.begin(),ids.end());return ids;
    };
    std::sort(roots.begin(),roots.end(),[&](size_t a,size_t b){return key(a)<key(b);});
    roots.erase(std::unique(roots.begin(),roots.end(),[&](size_t a,size_t b){return key(a)==key(b);}),roots.end());
  }

  struct Counter {
    const View &view;
    const std::stop_token &stop;
    std::atomic_size_t &total;
    const size_t threshold;
    float spacing;
    size_t count=0;
    bool flush(){
      const auto previous=total.fetch_add(count,std::memory_order_relaxed);
      const auto sum=previous+count;count=0;
      return sum<=threshold&&!stop.stop_requested();
    }
    bool visit(std::array<const Point *,3> p,int depth,float factor,float margin){
      if(depth>=38)return true;
      const SplitEdge edge(p[0]->eye,p[1]->eye,p[2]->eye);
      if(!depth&&view.detail_span(edge.centre.z)>view.blend_start)
        factor=view.back_scale(edge.centre,p[0]->normal+p[1]->normal+p[2]->normal);
      if(edge.size<=view.step(edge.centre)*spacing*factor||!edge.visible(view,margin))return true;
      const auto side=edge.side,end=(side+1)%3;
      const auto &a=*p[side],&b=*p[end];
      Point m{{},(a.eye+b.eye)*.5f,(a.normal+b.normal)*.5f,(a.none+b.none)*.5f,a.boundary&b.boundary};
      if(!m.boundary&&++count>=2048&&!flush())return false;
      m.pos=curved_midpoint(view,a.pos,b.pos,a.normal,b.normal,m.normal,m.none,m.eye);
      p[end]=&m;
      if(!visit(p,depth+1,factor,margin))return false;
      p[end]=&b;p[side]=&m;
      return visit(p,depth+1,factor,margin);
    }
  };

  bool exceeds(float spacing,size_t budget)const{
    if(roots.empty())return false;
    const size_t threshold=2*budget+budget/20;
    std::atomic_size_t next=0,total=0;
    auto worker=[&]{
      Counter counter{view,stop,total,threshold,spacing};
      auto point=[&](uint32_t i,unsigned boundary){
        const auto &v=vertices[i];
        return Point{surface.positions[i]-origin,v.view,v.deformed,v.weight[0],boundary};
      };
      while(counter.flush()){
        const auto begin=next.fetch_add(8,std::memory_order_relaxed);
        if(begin>=roots.size())return;
        for(size_t j=begin;j<std::min(roots.size(),begin+8);++j){
          const auto [a,b,c]=surface.faces[roots[j]].vertices;
          const auto p=point(a,6),q=point(b,5),r=point(c,3);
          if(!counter.visit({&p,&q,&r},0,1,relief.face(surface.faces[roots[j]].zone,vertices[a],vertices[b],vertices[c])))return;
        }
      }
    };
    const auto threads=std::min<size_t>(skin_workers(),(roots.size()+7)/8);
    skin_parallel(unsigned(threads),worker);
    return total.load()>threshold;
  }
};
