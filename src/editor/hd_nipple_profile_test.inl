  struct HdSectionPoint {double radius,fraction;uint32_t a,b;};
  using HdSection=std::vector<HdSectionPoint>;
  std::array<std::array<HdSection,8>,2> hd_sections_;

  void prepare_hd_sections(const ir::Mesh &mesh){
    using namespace dfv::liquid;
    const auto &target=document_->catalog.targets.at(hd_test_graft_);
    for(size_t side=0;side<hd_sections_.size();++side){
      const std::string suffix=side?"Nipples-Length-R":"Nipples-Length-L";
      const std::string slot=side?"HD Nipples R":"HD Nipples L";
      const auto morph=std::find_if(target.morphs.begin(),target.morphs.end(),[&](const auto &m){return m.id.ends_with(suffix)&&m.has_offsets();});
      if(morph==target.morphs.end())throw std::runtime_error("缺少定位乳头中心的长度 Morph");
      std::set<std::pair<uint32_t,uint32_t>> edges;
      std::vector<bool> skin(mesh.positions.size());
      for(const auto &tri:mesh.triangles)if(mesh.material_slots.at(tri.material_slot)==slot){
        for(int k=0;k<3;++k){
          const auto v=tri.vertices[k];skin[v]=true;
          edges.insert(std::minmax(v,tri.vertices[(k+1)%3]));
        }
      }
      const auto offsets=morph->data();double largest=0;
      for(auto [v,d]:offsets)if(skin[v])largest=std::max(largest,length(d));
      std::vector<uint32_t> cap;ir::Vec3 center{},outward{};
      for(auto [v,d]:offsets)if(skin[v]&&length(d)>.95*largest){
        cap.push_back(v);center=center+mesh.positions[v];outward=outward+d;
      }
      if(cap.empty())throw std::runtime_error("长度 Morph 未驱动乳头外表面");
      center=center*(1./cap.size());outward=unit(outward);
      hd_test_tip_vertices_[side]=*std::min_element(cap.begin(),cap.end(),[&](auto a,auto b){return length(mesh.positions[a]-center)<length(mesh.positions[b]-center);});
      const auto lateral=unit(ir::Vec3{1,0,0}-outward*outward.x),upper=cross(outward,lateral);
      auto &sections=hd_sections_[side];
      for(size_t k=0;k<sections.size();++k){
        const double angle=pi*k/sections.size();
        const auto along=lateral*std::cos(angle)+upper*std::sin(angle),across=cross(outward,along);
        auto &section=sections[k];section.clear();
        for(auto [a,b]:edges){
          const auto p=mesh.positions[a]-center,q=mesh.positions[b]-center;
          const double x=dot(p,across),y=dot(q,across);if((x<0)==(y<0))continue;
          const double t=x/(x-y),radius=dot(p+(q-p)*t,along);
          section.push_back({radius,t,a,b});
        }
        std::sort(section.begin(),section.end(),[](const auto &a,const auto &b){return a.radius<b.radius;});
        if(section.empty()||section.front().radius>=-.020||section.back().radius<=.020)throw std::runtime_error("局部网格未覆盖乳头两侧的参照皮肤");
      }
    }
  }

  struct HdContour {double fold_mm=0,crown_mm=0;};
  // 固定的解剖区域中，对应三角面的二面角变化直接反映解算新产生的棱线。
  std::array<double,2> hd_transition_folds(const ir::Mesh &mesh,const std::vector<ir::Vec3> &before,
      const std::vector<ir::Vec3> &after,const ir::Transform &world)const{
    using namespace dfv::liquid;
    const auto a=mesh.positions[hd_test_tip_vertices_[0]],b=mesh.positions[hd_test_tip_vertices_[1]];
    const auto middle=(a+b)*.5;const double radius=.5*std::abs(a.x-b.x);
    std::map<std::pair<uint32_t,uint32_t>,std::array<ir::Vec3,2>> adjacent;
    std::array<std::vector<double>,2> folds;
    for(const auto &face:mesh.triangles){
      if(mesh.material_slots[face.material_slot]=="Inner")continue;
      const auto [i,j,k]=face.vertices;
      auto normal=[&](const auto &p){return unit(cross(vector(world,p[j]-p[i]),vector(world,p[k]-p[i])));};
      const std::array normals{normal(before),normal(after)};
      for(int e=0;e<3;++e){
        const auto v=face.vertices[e],w=face.vertices[(e+1)%3];const auto p=(mesh.positions[v]+mesh.positions[w])*.5;
        const double outer=std::abs(p.x-middle.x)/radius-1,height=(p.z-middle.z)/radius;
        const bool upper=height>.25&&outer>-.66&&outer<.35;
        const bool medial=outer<-.58&&height>-.49&&height<.65;
        if(p.y>-.015||(!upper&&!medial))continue;
        const auto [it,first]=adjacent.try_emplace(std::minmax(v,w),normals);if(first)continue;
        auto angle=[&](size_t f){return std::acos(std::clamp(dot(it->second[f],normals[f]),-1.,1.));};
        const double increase=std::max(0.,angle(1)-angle(0))*180/pi;
        if(upper)folds[0].push_back(increase);
        if(medial)folds[1].push_back(increase);
      }
    }
    std::array<double,2> result{};
    for(size_t i=0;i<folds.size();++i){
      auto &edges=folds[i];if(edges.empty())throw std::runtime_error("测试附件缺少上缘或胸骨过渡区的共享边");
      auto p=edges.begin()+size_t(.95*(edges.size()-1));std::nth_element(edges.begin(),p,edges.end());result[i]=*p;
    }
    return result;
  }
  HdContour hd_contour(size_t side,const std::vector<ir::Vec3> &points,const ir::Transform &world)const{
    using namespace dfv::liquid;
    const auto &sections=hd_sections_[side];std::array<ir::Vec3,8> tangents;
    HdContour result;ir::Vec3 crown{};
    for(size_t k=0;k<sections.size();++k){
      const auto &section=sections[k];
      auto vertex=[&](const HdSectionPoint &s){return world.point(points[s.a]+(points[s.b]-points[s.a])*s.fraction);};
      auto at=[&](double r){
        const auto b=std::lower_bound(section.begin(),section.end(),r,[](const auto &p,double radius){return p.radius<radius;});
        const auto &a=*std::prev(b);const auto start=vertex(a);
        return start+(vertex(*b)-start)*((r-a.radius)/(b->radius-a.radius));
      };
      // 两端皮肤随姿势建立局部切线，平移、转身与整体下垂都不会被计为折痕。
      const auto axis=unit(at(.020)-at(-.020));tangents[k]=axis;
      crown=crown+(at(0)-(at(-.0035)+at(.0035))*.5);
      for(double sign:{-1.,1.}){
        const auto start=at(sign*.003);double peak=0;
        auto sample=[&](ir::Vec3 p){
          const double x=1000*sign*dot(p-start,axis);
          peak=std::max(peak,x);result.fold_mm=std::max(result.fold_mm,peak-x);
        };
        for(size_t j=0;j<section.size();++j){
          const auto &p=section[sign>0?j:section.size()-1-j];
          if(sign*p.radius>.003&&sign*p.radius<.012)sample(vertex(p));
        }
        sample(at(sign*.012));
      }
    }
    result.crown_mm=1000*dot(crown,unit(cross(tangents[0],tangents[sections.size()/2])))/sections.size();
    return result;
  }

  bool record_hd_contour(size_t side,const std::vector<ir::Vec3> &before,const std::vector<ir::Vec3> &after,
                         const ir::Transform &world,nlohmann::json &out)const{
    const auto initial=hd_contour(side,before,world),solved=hd_contour(side,after,world);
    out["initial_root_fold_mm"]=initial.fold_mm;out["root_fold_mm"]=solved.fold_mm;
    out["initial_crown_mm"]=initial.crown_mm;out["crown_mm"]=solved.crown_mm;
    return solved.fold_mm<initial.fold_mm+.15&&(initial.crown_mm<=0||solved.crown_mm>0);
  }
