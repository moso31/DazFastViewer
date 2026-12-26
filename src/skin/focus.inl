// 预览只在每个屏幕分区中心测一次基面深度。最近的高精度区域优先，
// 条件相近时偏向画面中心。始终在同一张连续网格上细分，不拼接屏幕截图。
struct Focus {
  int n=0;
  std::vector<float> depth;
  std::vector<size_t> visible;
  float x=.5f,y=.5f,focus_depth=0,radius2=1,scale=1;
  bool locate(const Surface &s,const View &v,const std::vector<Vertex> &points,
              int tiles,std::stop_token stop){
    n=tiles;depth.assign(n*n,std::numeric_limits<float>::infinity());
    auto project=[&](Vec3 p){
      const float iz=1/p.z;
      return Vec3{(.5f+.5f*p.x*iz/v.hx)*n,(.5f+.5f*p.y*iz/v.hy)*n,iz};
    };
    for(size_t index=0;index<s.faces.size();++index){
      const auto &face=s.faces[index];
      if(stop.stop_requested())return false;
      if(face.zone==Zone::none)continue;
      const auto [i,j,k]=face.vertices;
      const auto p=points[i].view,q=points[j].view,r=points[k].view;
      if(v.outside(p)&v.outside(q)&v.outside(r))continue;
      visible.push_back(index);
      if(std::min({p.z,q.z,r.z})<.001f)continue;
      const auto a=project(p),b=project(q),c=project(r);
      const auto lo=[&](float p,float q,float r){return int(std::clamp(std::ceil(std::min({p,q,r})-.5f),0.f,float(n)));};
      const auto hi=[&](float p,float q,float r){return int(std::clamp(std::floor(std::max({p,q,r})-.5f),-1.f,float(n-1)));};
      const int left=lo(a.x,b.x,c.x),right=hi(a.x,b.x,c.x);
      if(left>right)continue;
      const int top=lo(a.y,b.y,c.y),bottom=hi(a.y,b.y,c.y);
      const auto u=b-a,w=c-a;
      const float area=u.x*w.y-u.y*w.x;
      if(std::abs(area)<1.e-10f)continue;
      for(int t=top;t<=bottom;++t)for(int l=left;l<=right;++l){
        const float dx=l+.5f-a.x,dy=t+.5f-a.y;
        const float s1=(dx*w.y-dy*w.x)/area,s2=(dy*u.x-dx*u.y)/area;
        if(s1<0||s2<0||s1+s2>1)continue;
        const float z=1/(a.z+s1*u.z+s2*w.z);
        if(z>0)depth[t*n+l]=std::min(depth[t*n+l],z);
      }
    }
    float best=std::numeric_limits<float>::infinity();
    for(int t=0;t<n;++t)for(int l=0;l<n;++l){
      const float z=depth[t*n+l];
      if(!std::isfinite(z))continue;
      const float dx=(l+.5f)/n-.5f,dy=(t+.5f)/n-.5f;
      const float score=v.step({0,0,z})*(1+1.7f*(dx*dx+dy*dy));
      if(score<best){best=score;x=dx+.5f;y=dy+.5f;focus_depth=z;}
    }
    return std::isfinite(best);
  }
  void expand(size_t budget,int pass,const View &v){
    const float radius=std::min(.85f,(1.25f/n)*(1<<pass));
    radius2=radius*radius;
    scale=radius*std::sqrt(5.f*std::max(v.hx,v.hy)/std::min(v.hx,v.hy)/float(budget));
  }
  float step(const View &v,Vec3 p,float size)const{
    if(p.z<.001f)return size;
    const float u=.5f+.5f*p.x/(p.z*v.hx),w=.5f+.5f*p.y/(p.z*v.hy);
    const int i=int(std::clamp(u*n,0.f,float(n-1))),j=int(std::clamp(w*n,0.f,float(n-1)));
    const float z=depth[j*n+i];
    // 只在预览中略过前层后面的细分，给轮廓、斜面与横跨多个分区的三角形留余量。
    if(p.z>z*1.14f+.4f+size*1.25f)return size;
    const float dx=u-x,dy=w-y;
    return v.span(p.z)*scale*(1+(dx*dx+dy*dy)/radius2);
  }
};
