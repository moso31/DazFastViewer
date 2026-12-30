// 碰撞检测和网格共用同一条下垂曲线。长度和半径在对象空间用米计算。
using FilamentPath=std::array<Vec3,15>;
FilamentPath filament_path(const Detail &out,uint32_t a,uint32_t b,float radius){
  FilamentPath path;
  const Vec3 p=out.positions[a],q=out.positions[b];
  const auto sag=Vec3{0,-.021f*length(q-p),0};
  for(uint32_t i=0;i<path.size();++i){
    const float t=float(i)/(path.size()-1),u=1-t;
    const float flare=std::pow(std::abs(1-2*t),6.f);
    const auto meniscus=out.normals[a]*u+out.normals[b]*t;
    path[i]=p*u+q*t+sag*(4*t*u)+meniscus*(radius*flare*(2.1f-3.5f*flare));
  }
  return path;
}
void filament_tube(Detail &out,SampleTable *table,uint32_t slot,uint32_t seed,const FilamentPath &path,float radius){
  constexpr uint32_t sides=8,rings=uint32_t(std::tuple_size_v<FilamentPath>);
  const auto first=uint32_t(out.positions.size());
  if(table)table->strands.push_back({seed,first,uint32_t(out.faces.size()),true});
  const Vec3 axis=unit(path.back()-path.front());
  const auto x=unit(cross(axis,std::abs(axis.x)<.8f?Vec3{1,0,0}:Vec3{0,1,0}));
  const auto y=cross(axis,x);
  const float bead=.27f+.46f*random01(seed+5);
  for(uint32_t i=0;i<rings;++i){
    const float t=float(i)/(rings-1);
    const float flare=std::pow(std::abs(1-2*t),6.f);
    const float drop=(t-bead)*12;
    const float r=radius*(.78f+3.1f*flare+.82f*std::exp(-drop*drop));
    const auto row=uint32_t(out.positions.size());
    for(uint32_t j=0;j<sides;++j){
      const float angle=2*std::numbers::pi_v<float>*j/sides;
      out.positions.push_back(path[i]+(x*std::cos(angle)+y*std::sin(angle))*r);
      if(!i)continue;
      const auto m=row+j,n=row+(j+1)%sides;
      out.faces.push_back({{m-sides,n-sides,m},{},slot,Zone::none,true});
      out.faces.push_back({{n-sides,n,m},{},slot,Zone::none,true});
    }
  }
  const auto last=first+(rings-1)*sides;
  for(uint32_t j=1;j+1<sides;++j){
    out.faces.push_back({{first,first+j+1,first+j},{},slot,Zone::none,true});
    out.faces.push_back({{last,last+j,last+j+1},{},slot,Zone::none,true});
  }
  ++out.filaments;
}

// 先在沿丝方向的包围盒中筛掉不相交的面，再逐段与最终置换后的三角形求交。
// 两端的弯月面嵌入附着面，略过该段的贴壁部分。
bool bridge_clear(const Detail &out,size_t skin_faces,const FilamentPath &path,float radius,
                  std::vector<uint8_t> &codes,std::stop_token stop){
  const auto start=path.front(),delta=path.back()-start,axis=unit(delta);
  const auto side=unit(cross(axis,std::abs(axis.y)<.95f?Vec3{0,1,0}:Vec3{1,0,0}));
  const auto up=cross(side,axis);
  const float span=length(delta),pad=4*radius,sag=.025f*span+pad;
  for(size_t i=0;i<codes.size();++i){
    const auto d=out.positions[i]-start;
    const float x=dot(d,axis),y=dot(d,side),z=dot(d,up);
    codes[i]=uint8_t((x< -pad)|((x>span+pad)<<1)|((y< -sag)<<2)|((y>sag)<<3)|((z< -sag)<<4)|((z>sag)<<5));
  }
  for(size_t i=0;i<skin_faces;++i){
    if(!(i&16383)&&stop.stop_requested())return false;
    const auto [a,b,c]=out.faces[i].vertices;
    if(codes[a]&codes[b]&codes[c])continue;
    const auto o=out.positions[a],e=out.positions[b]-o,f=out.positions[c]-o;
    for(size_t k=1;k<path.size();++k){
      const auto d=path[k]-path[k-1],h=cross(d,f),r=path[k-1]-o;
      const float det=dot(e,h);
      if(std::abs(det)<1.e-19f)continue;
      const float u=dot(r,h)/det;
      if(u<0||u>1)continue;
      const auto q=cross(r,e);
      const float v=dot(d,q)/det;
      if(v<0||u+v>1)continue;
      const float t=dot(f,q)/det;
      if(t>=(k==1?.24f:0.f)&&t<=(k+1==path.size()?.76f:1.f))return false;
    }
  }
  return true;
}

// 管腔不是同侧褶隙。以基型深度和周向角选择相向的两壁，落在原始顶点上，
// 即使一端在画外或某段起伏很浅，也能随姿态附着。跨壁丝不在入口和外皮生成。
void wall_bridges(Detail &out,SampleTable *table,std::span<const Vertex> base,const GraftFrame &frame,
                  const LocalRelief &relief,const View &view,uint32_t slot,const Profile &p,float diameter,
                  std::stop_token stop){
  const float limit=.001f*float(p.wall_bridge_span_mm);
  if(limit<=diameter*10)return;
  const auto depth=cross(frame.along,frame.across);
  struct Site {uint32_t index;float z,x,y;};
  std::vector<Site> sites;
  for(uint32_t i=0;i<base.size();++i){
    const auto &v=base[i];
    if(!v.graft||relief.points[v.graft-1].inner<.98f)continue;
    const auto r=v.rest-frame.origin;
    const float z=dot(r,depth),x=dot(r,frame.across),y=dot(r,frame.along)-15.f;
    const float radius=std::sqrt(x*x+y*y);
    if(z>=10&&z<=75&&radius>5)sites.push_back({i,z,x/radius,y/radius});
  }
  if(sites.size()<2)return;
  auto anchor=[&](float z,float angle){
    const float x=std::cos(angle),y=std::sin(angle);
    float best=20;uint32_t id=UINT32_MAX;
    for(auto s:sites){
      const float dz=s.z-z;
      if(std::abs(dz)>4.5f)continue;
      const float cost=dz*dz+300*(1-s.x*x-s.y*y);
      if(cost<best){best=cost;id=s.index;}
    }
    return id;
  };
  const auto skin_faces=out.faces.size(),skin_vertices=out.positions.size();
  std::vector<uint8_t> codes;
  const auto salt=relief.graft.wall_seed()+1731;
  // 增加密度时只追加深度样本，已有附着点不随滑块跳动。
  const float count=std::min(40.f,10.f*float(p.wall_strand_density));
  for(uint32_t i=0;i<count;++i){
    if(stop.stop_requested())return;
    const auto seed=mix_bits(salt+17*i);
    if(i+random01(seed+1)>=count)continue;
    const float z=15+55*std::fmod(random01(salt)+.618034f*i,1.f);
    const float angle=6.2831853f*random01(seed+2);
    const auto a=anchor(z,angle),b=anchor(z+6*(random01(seed+4)-.5f),angle+1.94f+1.95f*random01(seed+3));
    if(a==UINT32_MAX||b==UINT32_MAX)continue;
    const auto chord=out.positions[b]-out.positions[a];
    const float dist=length(chord);
    if(dist>limit||dist<std::max(.002f,10*diameter))continue;
    const auto axis=chord*(1/dist);
    if(dot(base[a].deformed,base[b].deformed)>.15f||dot(out.normals[a],axis)<.12f||dot(out.normals[b],axis)>-.12f)continue;
    const float radius=diameter*(.8f+.48f*random01(seed+6));
    const auto path=filament_path(out,a,b,radius);
    if(std::none_of(path.begin(),path.end(),[&](Vec3 point){
      const auto eye=view.project(point+out.origin);
      return view.sees(eye,dist*42)&&view.step(eye)<.32f;
    }))continue;
    codes.resize(skin_vertices);
    if(bridge_clear(out,skin_faces,path,radius,codes,stop))filament_tube(out,table,slot,seed,path,radius);
  }
}

void wall_filaments(Detail &out,SampleTable *table,std::span<const Vertex> vertices,size_t base,const GraftFrame &frame,const LocalRelief &relief,
                    const View &view,uint32_t slot,const Profile &p,std::stop_token stop){
  const float diameter=float(p.wall_strand_diameter_um)*1.e-6f,span=float(p.wall_strand_span_mm)*.001f;
  if(!(diameter>0&&p.wall_strand_density>0&&p.wall_strength&&p.strength))return;
  if(p.wall_bridge_span_mm>0)
    wall_bridges(out,table,vertices.first(base),frame,relief,view,slot,p,diameter,stop);
  if(!(span>diameter*6)||stop.stop_requested())return;
  // 以基型网格为随机域，保留小格内较高的顶点。候选数量不跟着细分倍增。
  constexpr float pitch=.38f;
  auto cell=[](Vec3 v,float step){
    return std::array<int,3>{int(std::floor(v.x/step)),int(std::floor(v.y/step)),int(std::floor(v.z/step))};
  };
  auto key=[](const std::array<int,3> &c){
    return (uint64_t(c[0])&0x1fffff)|((uint64_t(c[1])&0x1fffff)<<21)|((uint64_t(c[2])&0x1fffff)<<42);
  };
  std::unordered_map<uint64_t,uint32_t> sites;
  for(uint32_t i=0;i<vertices.size();++i){
    if(!(i&8191)&&stop.stop_requested())return;
    const auto &v=vertices[i];
    if(!v.graft||relief.points[v.graft-1].inner<.98f||v.height==0||view.step(v.view)>.23f)continue;
    const auto eye=view.project(out.positions[i]+out.origin);
    if(!view.sees(eye,span*1000))continue;
    const auto k=key(cell(v.rest,pitch));
    auto [it,fresh]=sites.try_emplace(k,i);
    if(!fresh&&v.height>vertices[it->second].height)it->second=i;
  }
  if(sites.empty())return;
  auto clear=[&](uint32_t a,uint32_t b){
    // 在静止壁面沿两端之间的路径找最近实点，再用变形后的法向检验谷深。
    for(float t:{.5f,.25f,.75f}){
      const auto r=vertices[a].rest*(1-t)+vertices[b].rest*t;
      const auto [x,y,z]=cell(r,pitch);
      float best=3*pitch*pitch;
      uint32_t id=UINT32_MAX;
      for(int i=x-1;i<=x+1;++i)for(int j=y-1;j<=y+1;++j)for(int k=z-1;k<=z+1;++k){
        const auto it=sites.find(key({i,j,k}));
        if(it==sites.end())continue;
        const auto delta=vertices[it->second].rest-r;
        if(const float d=dot(delta,delta);d<best){best=d;id=it->second;}
      }
      if(id==UINT32_MAX)return false;
      const auto line=out.positions[a]*(1-t)+out.positions[b]*t;
      const float gap=dot(line-out.positions[id],unit(vertices[id].deformed));
      if(gap<diameter+.022f*length(out.positions[a]-out.positions[b]))return false;
    }
    return true;
  };
  const float bucket=std::max(1.f,span*1000);
  std::unordered_map<uint64_t,std::vector<uint32_t>> nearby;
  std::vector<std::pair<uint32_t,uint32_t>> anchors;
  for(auto [k,i]:sites){
    if(vertices[i].height<.00008f)continue;
    const auto seed=mix_bits(uint32_t(k)^mix_bits(uint32_t(k>>32))^relief.graft.wall_seed());
    nearby[key(cell(vertices[i].rest,bucket))].push_back(i);
    if(random01(seed)<.006*p.wall_strand_density)anchors.emplace_back(seed,i);
  }
  std::sort(anchors.begin(),anchors.end());
  std::unordered_set<uint32_t> used;
  for(auto [seed,a]:anchors){
    if(out.filaments>=256||stop.stop_requested())return;
    if(used.contains(a))continue;
    const auto [x,y,z]=cell(vertices[a].rest,bucket);
    const auto start=out.positions[a];
    float best=0;
    uint32_t end=UINT32_MAX;
    for(int i=x-1;i<=x+1;++i)for(int j=y-1;j<=y+1;++j)for(int k=z-1;k<=z+1;++k){
      const auto it=nearby.find(key({i,j,k}));
      if(it==nearby.end())continue;
      for(auto b:it->second){
        const auto chord=out.positions[b]-start;
        const float dist=length(chord);
        if(dist>span||dist<std::max(.0011f,diameter*6)||used.contains(b))continue;
        const auto axis=chord*(1/dist);
        const float facing=std::min(dot(axis,out.normals[a]),-dot(axis,out.normals[b]));
        if(facing<.12f||dot(vertices[a].deformed,vertices[b].deformed)<.52f)continue;
        const float score=facing*(.65f+.35f*dist/span);
        if(score<=best||!view.sees(view.project(start+chord*.5f+out.origin),dist*500)||!clear(a,b))continue;
        best=score;end=b;
      }
    }
    if(end==UINT32_MAX)continue;
    used.insert(a);used.insert(end);
    const float radius=diameter*(.39f+.22f*random01(seed+3));
    filament_tube(out,table,slot,seed,filament_path(out,a,end,radius),radius);
  }
}
