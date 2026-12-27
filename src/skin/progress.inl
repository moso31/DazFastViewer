// 从最终二分树取一个较浅的切面。临时网格有自己的连续编号和缝合表，
// source 记录它在最终网格中的顶点编号。这里只查已有的边，不构造新中点。
struct ProgressMesh {
  const Surface &base;
  const View &view;
  const std::vector<Vertex> &points;
  const std::vector<EdgeLink> &edges;
  std::stop_token stop;
  Focus focus;
  const LocalRelief &relief;
  size_t limit;
  std::vector<EdgeLink> links;
  std::vector<uint32_t> source;
  Detail frame;

  bool visit(const Face &f,int depth,float margin){
    if(stop.stop_requested())return false;
    if(f.zone!=Zone::none&&depth<38){
      const auto [i,j,k]=f.vertices;
      const SplitEdge e(points[source[i]].view,points[source[j]].view,points[source[k]].view);
      if(e.visible(view,margin)&&e.size>focus.step(view,e.centre,e.size,margin)){
        const auto a=f.vertices[e.side],b=f.vertices[(e.side+1)%3];
        if(const auto m=SampleTable::find(edges,source[a],source[b])){
          auto id=SampleTable::find(links,a,b);
          if(!id){
            if(source.size()>=limit)return false;
            const auto hi=std::max(a,b);
            id=uint32_t(source.size());source.push_back(m);
            links.push_back({0,std::min(a,b),links[hi].head});links[hi].head=id;
          }
          for(const auto &child:divide(f,e.side,id))if(!visit(child,depth+1,margin))return false;
          return true;
        }
      }
    }
    frame.faces.push_back(f);return true;
  }

  bool collect(size_t budget,size_t last){
    const auto n=base.positions.size();
    limit=n+budget;
    source.reserve(limit);links.reserve(limit);frame.faces.reserve(base.faces.size()+2*budget);
    // 给斜面、多层表面和共边留余量，减少刚好超限时的重复遍历。
    focus.expand(budget*3/4,2,view);
    // 保持一个完整的、无裂缝的视野。过密时放宽整个切面，绝不截断一半的脸或手指。
    for(int attempt=0;attempt<3&&!stop.stop_requested();++attempt){
      source.resize(n);std::iota(source.begin(),source.end(),0u);
      links.assign(n,{});frame.faces.clear();
      bool done=true;
      for(const auto &f:base.faces){
        const auto [a,b,c]=f.vertices;
        if(!visit(f,0,relief.face(f.zone,points[a],points[b],points[c]))){done=false;break;}
      }
      if(done){
        if(source.size()-n<last+last/2)return false;
        stitch(frame,links,stop);
        std::vector<EdgeLink>().swap(links);
        return !stop.stop_requested();
      }
      focus.scale*=1.38f;focus.outer*=1.38f;
    }
    return false;
  }
};
