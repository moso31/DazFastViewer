// 预览只在每个屏幕分区中心测一次基面深度。最近的高精度区域优先，
// 条件相近时偏向画面中心。始终在同一张连续网格上细分，不拼接屏幕截图。
struct Focus {
  int n=0;
  struct Hit {float z=std::numeric_limits<float>::infinity(),dx=0,dy=0;};
  std::vector<Hit> depth;
  std::vector<size_t> visible;
  float x=.5f,y=.5f,focus_depth=0,radius2=1,scale=1,outer=1;
  bool locate(const Surface &s,const View &v,const std::vector<Vertex> &points,
              int tiles,std::stop_token stop,const LocalRelief &relief){
    n=tiles;depth.assign(n*n,Hit{});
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
      const float margin=relief.face(face.zone,points[i],points[j],points[k]);
      if(v.outside(p,margin)&v.outside(q,margin)&v.outside(r,margin))continue;
      visible.push_back(index);
      auto hit=[&](int t,int l,float z){
        auto &d=depth[t*n+l];
        if(!(z<d.z))return;
        // 平面上的逆深度随屏幕坐标线性变化，记录相对分区中心的两个斜率。
        const auto normal=cross(q-p,r-p);
        const float distance=dot(normal,p);
        const float k=std::abs(distance)>1.e-12f?2*z/distance:0;
        d={z,k*v.hx*normal.x,k*v.hy*normal.y};
      };
      if(std::min({p.z,q.z,r.z})<.001f){
        // 贴着皮肤斜看时，大三角形可能穿过相机平面，不能对背后的顶点做透视除法。
        // 只对这种少见的跨面情形直接测分区中心射线与基面交点。
        if(std::max({p.z,q.z,r.z})<.001f)continue;
        const auto a=q-p,b=r-p;
        const auto h=cross(p,a);
        const float plane=dot(b,h);
        for(int t=0;t<n;++t)for(int l=0;l<n;++l){
          const Vec3 d{((2*l+1.f)/n-1)*v.hx,((2*t+1.f)/n-1)*v.hy,1};
          const auto u=cross(b,d);
          const float det=dot(a,u);
          if(std::abs(det)<1.e-12f)continue;
          const float s=-dot(p,u)/det,w=dot(d,h)/det;
          if(s<0||w<0||s+w>1)continue;
          const float z=plane/det;
          if(z>=.001f)hit(t,l,z);
        }
        continue;
      }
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
        if(z>0)hit(t,l,z);
      }
    }
    float best=std::numeric_limits<float>::infinity();
    for(int t=0;t<n;++t)for(int l=0;l<n;++l){
      const float z=depth[t*n+l].z;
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
    const float uniform=std::sqrt(std::max(v.hx,v.hy)/std::min(v.hx,v.hy)/float(budget));
    scale=radius*std::sqrt(5.f)*uniform;
    // 给刚进入画面的区域预留少量采样，限制分区边缘的最大间距。
    outer=3.2f*uniform;
  }
  float sampling_step(const View &v,Vec3 p)const{
    if(p.z<.001f)return 0;
    return sampling_step(v,p,.5f+.5f*p.x/(p.z*v.hx),.5f+.5f*p.y/(p.z*v.hy));
  }
  float sampling_step(const View &v,Vec3 p,float u,float w)const{
    const float dx=u-x,dy=w-y;
    const float outside=std::max({0.f,-u,u-1,-w,w-1});
    return v.span(p.z)*std::min(outer*(1+4*outside),scale*(1+(dx*dx+dy*dy)/radius2));
  }
  float step(const View &v,Vec3 p,float size,float margin)const{
    if(p.z<.001f)return p.z+size>.001f?v.span(focus_depth)*outer:size;
    const float u=.5f+.5f*p.x/(p.z*v.hx),w=.5f+.5f*p.y/(p.z*v.hy);
    const int i=int(std::clamp(u*n,0.f,float(n-1))),j=int(std::clamp(w*n,0.f,float(n-1)));
    // 斜视时分区边缘可能比中心远得多。只按同一命中面的斜率放宽遮挡，
    // 不借用邻区的背景深度，以免远处皮肤消耗前景的细分预算。
    const auto &d=depth[j*n+i];
    const float front=p.z-.4f-size*1.25f-margin;
    if(front>d.z*1.14f){
      const float ratio=1+d.dx*(u-(i+.5f)/n)+d.dy*(w-(j+.5f)/n);
      if(front*std::max(.33f,ratio)>d.z*1.14f)return size;
    }
    return sampling_step(v,p,u,w);
  }
};
