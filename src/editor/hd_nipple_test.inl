  bool hd_physics_test_=false;
  int hd_test_host_=-1,hd_test_graft_=-1,hd_test_other_=-1;
  std::vector<uint64_t> hd_test_meshes_;
  std::vector<uint64_t> hd_test_adopted_meshes_;
  std::vector<std::vector<runtime::JointPose>> hd_test_raw_,hd_test_input_;
  runtime::HdGraftShape hd_test_adopted_;
  runtime::HdGraftShape hd_test_follow_shape_;
  double hd_test_follow_kg_=0;
  std::shared_ptr<const std::vector<ir::Vec3>> hd_test_surface_;
  std::array<size_t,2> hd_test_tip_vertices_{};
  ir::Transform hd_standing_world_;
  runtime::Properties hd_original_host_;
  runtime::PhysicsOptions hd_original_environment_;
  uint64_t hd_test_revision_=0,hd_test_frame_=0,hd_test_holds_=0;
  nlohmann::json hd_test_report_;
  std::vector<double> measure_hd_skin_motion(const std::vector<ir::Vec3> &before,const std::vector<ir::Vec3> &after,
                                             const ir::Mesh &mesh,const ir::Transform &world,ir::Vec3 front,nlohmann::json &out){
    using namespace dfv::liquid;
    const int s=document_->formulas.graphs.at(hd_test_graft_).skin;
    const auto &skin=document_->skeletons.skins.at(s);
    // 独立按测试资产的骨骼核对分区，焊缝不能掩盖胸壁内部的移动。
    std::vector<bool> seam(before.size()),surface(before.size());
    for(auto pair:mesh.graft_vertex_pairs)seam.at(pair[0])=true;
    for(const auto &tri:mesh.triangles)if(mesh.material_slots.at(tri.material_slot)!="Inner")
      for(auto v:tri.vertices)surface[v]=true;
    ir::Bounds bounds;for(auto p:mesh.positions)bounds.add(p);
    const auto tip=(mesh.positions[hd_test_tip_vertices_[0]]-mesh.positions[hd_test_tip_vertices_[1]])*.5;
    const double radius=std::abs(tip.x),height=(mesh.positions[hd_test_tip_vertices_[0]].z+mesh.positions[hd_test_tip_vertices_[1]].z)*.5;
    std::vector<double> weights(before.size());
    size_t visible_wall=0,sternum_samples=0;
    double sternum_inward=0;
    struct Region {size_t count=0,moved=0;double sum=0,maximum=0,inward=0;};
    std::array<Region,4> regions{};
    Region bridge{};
    for(size_t i=0;i<before.size();++i){
      double breast=0,total=0;
      for(auto [j,w]:skin.weights.at(i)){
        const auto &name=skin.joints.at(j).name;
        if(name=="lPectoral"||name=="rPectoral"||name.starts_with("Left Breast ")||name.starts_with("Right Breast "))breast+=w;
        total+=w;
      }
      const double weight=weights[i]=total>0?breast/total:0;
      if(seam[i])continue;
      const auto p=mesh.positions[i];
      const bool anterior=p.y<bounds.maximum.y-.34*(bounds.maximum.y-bounds.minimum.y);
      const bool may_slide=surface[i]&&anterior&&p.z>height-.65*radius&&(std::abs(p.x)<radius||p.z>height+.08*radius);
      auto &region=weight==0&&may_slide?bridge:regions[weight==0?0:weight<.1?1:weight<.5?2:3];
      const auto delta=vector(world,after[i]-before[i])*1000.;
      const double mm=length(delta);
      ++region.count;region.moved+=mm>.01;region.sum+=mm;region.maximum=std::max(region.maximum,mm);
      region.inward=std::max(region.inward,-dot(delta,front));
      if(surface[i]&&weight==0&&!may_slide)++visible_wall;
      // 单独检查胸骨两侧 3.5 cm 内可见的低权重皮肤，均值不足以发现局部深坑。
      if(surface[i]&&weight<.1&&std::abs(p.x)<.035){
        ++sternum_samples;sternum_inward=std::max(sternum_inward,-dot(delta,front));
      }
    }
    if(!visible_wall||!sternum_samples)throw std::runtime_error("测试附件缺少可见胸壁或胸骨过渡区");
    out["visible_chest_wall_vertices"]=visible_wall;
    out["formerly_fixed_transition"]={{"vertices",bridge.count},{"moved_over_0.01_mm",bridge.moved},{"max_mm",bridge.maximum}};
    out["sternum_transition"]={{"vertices",sternum_samples},{"max_inward_mm",sternum_inward}};
    constexpr const char *names[]={"chest_wall","transition_under_0.1","transition_0.1_to_0.5","pectoral_0.5_up"};
    for(size_t i=0;i<regions.size();++i){
      const auto &r=regions[i];if(!r.count)throw std::runtime_error("测试附件缺少预期的胸部蒙皮权重");
      out["skin_motion"][names[i]]={{"vertices",r.count},{"moved_over_0.01_mm",r.moved},{"mean_mm",r.sum/r.count},
        {"max_mm",r.maximum},{"max_inward_mm",r.inward}};
    }
    if(regions[0].maximum>=.001)throw std::runtime_error("扩散区域之外的零权重胸壁偏离了蒙皮姿势");
    if(!bridge.moved)throw std::runtime_error("上缘和中线的原零权重表皮未能随组织滑动");
    for(size_t i=1;i<regions.size();++i)
      if(regions[i].sum/regions[i].count<=regions[i-1].sum/regions[i-1].count)
        throw std::runtime_error("从胸壁到乳房的物理位移没有渐进增加");
    if(regions[3].moved<.96*regions[3].count)throw std::runtime_error("大部分胸肌组织没有参与解算");
    return weights;
  }
  #include "editor/hd_nipple_profile_test.inl"
  #include "editor/hd_nipple_posture_test.inl"
  void measure_hd_surface(const RenderStatus &state){
    const auto &scene=document_->loaded.scene;const auto &instance=scene.instances[document_->catalog.targets[hd_test_graft_].instance];
    const auto &mesh=scene.meshes[instance.mesh];const auto &before=*hd_test_surface_,&after=*state.hd_graft_surfaces.at(hd_test_graft_);
    const auto &world=state.target_world.at(hd_test_graft_);
    prepare_hd_sections(mesh);
    const auto tissue=measure_hd_skin_motion(before,after,mesh,world,dfv::liquid::unit(dfv::liquid::vector(world,{0,-1,0})),hd_test_report_);
    auto require=[](bool ok,const char *msg){if(!ok)throw std::runtime_error(msg);};
    std::vector<bool> pinned(before.size());for(auto pair:mesh.graft_vertex_pairs)pinned.at(pair[0])=true;
    std::vector<double> drop(before.size());size_t moved=0;double seam_motion=0;
    for(size_t v=0;v<drop.size();++v){
      const auto a=world.point(before[v]),b=world.point(after[v]);drop[v]=1000.*(a.z-b.z);
      const double mm=1000.*std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);
      if(pinned[v])seam_motion=std::max(seam_motion,mm);else moved+=mm>.01;
    }
    hd_test_report_["vertices"]=before.size();
    hd_test_report_["moved_over_0.01_mm"]=moved;hd_test_report_["seam_motion_mm"]=seam_motion;
    require(seam_motion<.001,"附件与宿主的焊缝发生移动");
    const auto &tips=hd_test_tip_vertices_;ir::Bounds bounds;
    for(auto point:mesh.positions)bounds.add(point);
    double front=std::numeric_limits<double>::infinity(),slice=0;
    for(const auto &tri:mesh.triangles){
      if(mesh.material_slots.at(tri.material_slot)!="HD Nipples L")continue;
      for(auto v:tri.vertices){const auto p=mesh.positions[v];if(p.y<front){front=p.y;slice=p.x;}}
    }
    struct Region{double area=0,weighted=0;void add(double a,double z){area+=a;weighted+=a*z;}};
    std::array<Region,2> breast,lower,inner;double volume_before=0,volume_after=0;
    auto volume_term=[](ir::Vec3 a,ir::Vec3 b,ir::Vec3 c,ir::Vec3 origin){
      const double x=a.x-origin.x,y=a.y-origin.y,z=a.z-origin.z;
      const double u=b.x-origin.x,v=b.y-origin.y,w=b.z-origin.z;
      const double i=c.x-origin.x,j=c.y-origin.y,k=c.z-origin.z;
      return x*(v*k-w*j)+y*(w*i-u*k)+z*(u*j-v*i);
    };
    const auto origin=before[mesh.graft_vertex_pairs.front()[0]];
    nlohmann::json profile=nlohmann::json::array();
    auto front_axis=world.value;const auto forward_length=std::hypot(front_axis[1],front_axis[5]);
    for(const auto &tri:mesh.triangles){
      const auto [a,b,c]=tri.vertices;const auto &material=mesh.material_slots.at(tri.material_slot);
      const auto pa=world.point(before[a]),pb=world.point(before[b]),pc=world.point(before[c]);
      const double ux=pb.x-pa.x,uy=pb.y-pa.y,uz=pb.z-pa.z,vx=pc.x-pa.x,vy=pc.y-pa.y,vz=pc.z-pa.z;
      const double area=std::hypot(uy*vz-uz*vy,uz*vx-ux*vz,ux*vy-uy*vx),dz=(drop[a]+drop[b]+drop[c])/3;
      const auto &qa=mesh.positions[a],&qb=mesh.positions[b],&qc=mesh.positions[c];const int side=qa.x+qb.x+qc.x>0?0:1;
      if(material=="Inner"){inner[side].add(area,dz);continue;}
      volume_before+=volume_term(before[a],before[b],before[c],origin);volume_after+=volume_term(after[a],after[b],after[c],origin);
      const double depth=(bounds.maximum.y-(qa.y+qb.y+qc.y)/3)/(bounds.maximum.y-bounds.minimum.y);
      if(material=="Breast"){
        // Breast 材质也覆盖胸壁。用三角面的胸肌权重测量乳房主体与下缘的下坠。
        const double tissue_area=area*(tissue[a]+tissue[b]+tissue[c])/3;
        breast[side].add(tissue_area,dz);
        if((qa.z+qb.z+qc.z)/3<mesh.positions[tips[side]].z)lower[side].add(tissue_area,dz);
      }
      if(side||depth<.42||forward_length<1e-6)continue;
      nlohmann::json segment=nlohmann::json::array();
      for(int k=0;k<3;++k){const auto v=tri.vertices[k],w=tri.vertices[(k+1)%3];const auto x=mesh.positions[v].x,y=mesh.positions[w].x;
        if((x<slice)==(y<slice))continue;const double t=(slice-x)/(y-x);
        auto point=[&](const auto &p){const auto start=world.point(p[v]),end=world.point(p[w]);
          const double px=start.x+t*(end.x-start.x),py=start.y+t*(end.y-start.y);
          return std::array{-(front_axis[1]*px+front_axis[5]*py)/forward_length*100.,(start.z+t*(end.z-start.z))*100.};};
        segment.push_back({point(before),point(after)});
      }
      if(segment.size()==2)profile.push_back(std::move(segment));
    }
    std::ofstream(output_/"hd-graft-profile.json")<<profile.dump();
    double forward=-std::numeric_limits<double>::infinity(),front_height=0;
    for(const auto &segment:profile)for(const auto &end:segment){
      const double x=end[0][0];if(x>forward){forward=x;front_height=end[0][1];}
    }
    double upper_reversal_mm=0;
    for(const auto &segment:profile){
      const auto top=segment[0][0][1]>segment[1][0][1]?0:1;
      const auto &a=segment[top],&b=segment[1-top];
      const double dx=b[0][0].get<double>()-a[0][0].get<double>();
      const double dz=b[0][1].get<double>()-a[0][1].get<double>();
      if(b[0][1].get<double>()>front_height+.4&&dx>.005&&dz<-.5*dx)
        upper_reversal_mm=std::max(upper_reversal_mm,10*(b[1][1].get<double>()-a[1][1].get<double>()));
    }
    hd_test_report_["upper_profile_reversal_mm"]=upper_reversal_mm;
    require(upper_reversal_mm<.3,"直立时原先连续向下的上胸轮廓出现局部折返");
    for(int s=0;s<2;++s){
      require(breast[s].area>0&&lower[s].area>0&&inner[s].area>0,"测试附件缺少胸部主体、下缘或内层");
      const double body=breast[s].weighted/breast[s].area,pole=lower[s].weighted/lower[s].area,inside=inner[s].weighted/inner[s].area;
      hd_test_report_[s?"right":"left"]={{"breast_drop_mm",body},{"lower_drop_mm",pole},{"inner_drop_mm",inside},{"tip_drop_mm",drop[tips[s]]}};
      require(record_hd_contour(s,before,after,world,hd_test_report_[s?"right":"left"]),"重力使乳头根部向回折或中心凹入");
      require(std::abs(inside)<.001,"绑定到 Chest Lower 的内部支撑面发生移动");
      require(body>2&&pole>2&&drop[tips[s]]>3,"实际乳房主体或下缘没有随重力下坠");
    }
    const double change=std::abs((volume_after-volume_before)/volume_before);
    hd_test_report_["enclosed_volume_change_percent"]=100*change;
    require(change<.012,"带固定边界的胸部表面发生明显体积损失");
  }
  void hd_test_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>480000){finish_test(false,"HD nipples 场景验证超时");return;}
    if(loading_||!document_||state.generation!=snapshot_.generation||!state.frames)return;
    try{
      auto require=[](bool ok,const char *message){if(!ok)throw std::runtime_error(message);};
      require(state.edit_error.empty()&&state.error.empty(),(state.edit_error+state.error).c_str());
      auto click=[&](const char *id){auto *b=hd_panel_->findChild<QPushButton *>(id);require(b&&b->isEnabled(),"附件操作按钮未启用");b->click();};
      auto *header=hd_panel_->findChild<QToolButton *>("HdNippleCollapse");
      const bool displayed=state.applied_revision==snapshot_.revision&&state.presented_revision==snapshot_.revision&&!state.ragdoll_clay&&!state.pose_restoring;
      if(test_stage_==0){
        if(!displayed||state.mesh_hashes.empty())return;
        for(size_t t=0;t<document_->catalog.targets.size();++t){
          if(!growth_character(*document_,t))continue;
          bool found=false;
          for(auto g:geograft_targets(*document_,t))if(hd_graft(int(g))){hd_test_host_=int(t);hd_test_graft_=int(g);found=true;break;}
          if(!found)hd_test_other_=int(t);
        }
        require(hd_test_host_>=0&&hd_test_other_>=0,"测试场景需包含带 HD nipples 的角色与未安装该附件的角色");
        choose(hd_test_other_);require(hd_panel_->isHidden(),"无附件的角色显示了局部物理组");
        choose(hd_test_host_);require(!hd_panel_->isHidden()&&hd_selected_==hd_test_graft_&&!header->isChecked(),"宿主缺少默认收起的附件物理组");
        auto *parent=ragdoll_panel_->findChild<QToolButton *>("RagdollCollapse");
        require(ragdoll_panel_->isAncestorOf(hd_panel_)&&!parent->isChecked()&&!header->isVisible(),"胸部附件物理没有归入默认收起的物理组");
        parent->click();header->click();parent->click();require(!header->isVisible()&&header->isChecked(),"收起父组丢失了子组展开状态");
        parent->click();choose(hd_test_graft_);require(parent->isVisible()&&header->isVisible()&&ragdoll_panel_->controls()->isHidden(),"直接选附件时父组或人体控件状态错误");require(selected_==hd_test_graft_&&hd_selected_==selected_&&header->isChecked(),"直接选择附件未绑定同一组");
        for(auto g:geograft_targets(*document_,hd_test_host_))if(int(g)!=hd_test_graft_){
          choose(int(g));require(hd_panel_->isHidden(),"其他 Geograft 被识别为 HD nipples");
        }
        choose(hd_test_host_);require(!snapshot_.values[hd_test_host_].ragdoll.enabled&&ragdolls_.empty(),"局部物理意外开启人体布娃娃");
        hd_test_meshes_=state.mesh_hashes;hd_test_raw_=snapshot_.poses;hd_test_input_=state.input_poses;hd_test_surface_=state.hd_graft_surfaces.at(hd_test_graft_);
        hd_standing_world_=state.target_world.at(hd_test_graft_);hd_original_host_=snapshot_.values[hd_test_host_];hd_original_environment_=project_.physics;
        hd_test_revision_=snapshot_.revision;click("HdNippleRun");choose(hd_test_other_);++test_stage_;return;
      }
      const auto t=document_->catalog.targets[hd_test_graft_].instance;
      const auto mesh=document_->loaded.scene.instances[t].mesh;const auto it=hd_previews_.find(hd_test_graft_);
      if(test_stage_==11||test_stage_==12){if(displayed)hd_posture_tick(state);return;}
      if(test_stage_==1){
        if(!displayed||it==hd_previews_.end()||it->second.busy())return;
        if(it->second.frame==420){
          const auto &surface=*state.hd_graft_surfaces.at(hd_test_graft_);
          const auto &world=state.target_world.at(hd_test_graft_);
          for(size_t side=0;side<hd_sections_.size();++side)
            require(record_hd_contour(side,*hd_test_surface_,surface,world,hd_test_report_["standing_frame_420"][side?"right":"left"]),"直立长时间解算后乳头出现凹陷");
          click("HdNippleReset");++test_stage_;return;
        }
        require(it->second.frame==20&&snapshot_.revision==hd_test_revision_+1,"默认 20 帧没有一次性完成");
        require(snapshot_.poses==hd_test_raw_&&ragdolls_.empty()&&!snapshot_.values[hd_test_host_].ragdoll.enabled,"局部预览改写了原始姿势或启动了人体物理");
        require(state.input_poses==hd_test_input_,"全表面解算修改了骨骼通道");
        auto hashes=hd_test_meshes_;require(state.mesh_hashes.at(mesh)!=hashes.at(mesh),"HD nipples 的实际蒙皮网格没有改变");
        hashes.at(mesh)=state.mesh_hashes.at(mesh);require(state.mesh_hashes==hashes,"局部物理影响到其他网格");
        const auto seam=std::find_if(state.graft_seams.begin(),state.graft_seams.end(),[&](const auto &s){return s.follower==t;});
        require(seam!=state.graft_seams.end()&&seam->pairs>0&&seam->max_gap_m<.0001,"附件与身体的焊接点有可测间隙");
        hd_test_report_={{"host",document_->catalog.targets[hd_test_host_].label},{"graft",document_->catalog.targets[hd_test_graft_].label},
          {"changed_joints",0},{"other_meshes_unchanged",hashes.size()-1},{"seam_pairs",seam->pairs},{"max_seam_gap_m",seam->max_gap_m},{"batch_scene_updates",snapshot_.revision-hd_test_revision_}};
        measure_hd_surface(state);
        choose(hd_test_graft_);auto settings=snapshot_.values.at(hd_test_graft_).hd_nipples;
        settings.frames=400;change_hd_nipples(settings);click("HdNippleRun");return;
      }
      if(test_stage_==2){
        if(!displayed)return;require(state.mesh_hashes==hd_test_meshes_&&state.input_poses==hd_test_input_,"重置没有恢复原始网格与姿势");
        auto *frequency=hd_panel_->findChild<QDoubleSpinBox *>("HdNippleFrequency");QScrollArea *scroll=nullptr;
        for(auto *w=hd_panel_->parentWidget();w&&!scroll;w=w->parentWidget())scroll=qobject_cast<QScrollArea *>(w);
        require(scroll&&hd_panel_->findChildren<QScrollArea *>().empty(),"附件参数没有使用属性页的外层滚动条");
        scroll->ensureWidgetVisible(frequency);auto *bar=scroll->verticalScrollBar();const int before=bar->value();
        const auto origin=frequency->rect().center();
        auto wheel=[&](int delta){QWheelEvent e(origin,frequency->mapToGlobal(origin),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(frequency,&e);};
        const double original=frequency->value();wheel(before<bar->maximum()?-120:120);
        require(frequency->value()==original&&bar->value()!=before,"未点击附件参数时滚轮没有翻页");
        scroll->ensureWidgetVisible(frequency);auto *line=frequency->findChild<QLineEdit *>();auto pos=line->rect().center();
        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){QMouseEvent e(type,pos,line->mapToGlobal(pos),Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(line,&e);}
        wheel(120);require(frequency->value()>original,"点击附件参数后滚轮不能调节数值");
        choose(hd_test_host_);
        ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollMass")->setValue(280);
        choose(hd_test_graft_);
        hd_panel_->findChild<QDoubleSpinBox *>("HdNippleFrames")->setValue(4);
        hd_panel_->findChild<QCheckBox *>("HdNipplePlay")->click();hd_test_revision_=snapshot_.revision;
        click("HdNippleRun");++test_stage_;return;
      }
      if(test_stage_==3){
        require(it!=hd_previews_.end(),"播放期间局部预览消失");if(it->second.busy()||!displayed)return;
        require(it->second.frame==4&&snapshot_.revision==hd_test_revision_+4,"动画未逐帧发布四个姿势");
        require(it->second.body_mass==280&&ragdolls_.empty(),"单独播放附件未采用宿主质量");
        hd_test_report_["playback_scene_updates"]=snapshot_.revision-hd_test_revision_;
        choose(hd_test_host_);ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollMass")->setValue(1000000.25);
        choose(hd_test_graft_);
        click("HdNippleStep");++test_stage_;return;
      }
      if(test_stage_==4){
        if(!displayed||it==hd_previews_.end()||it->second.busy())return;
        require(it->second.frame==5&&it->second.body_mass==1000000.25,"修改全身质量后单帧未从当前预览继续");
        hd_test_adopted_=it->second.shown;hd_test_adopted_meshes_=state.mesh_hashes;
        click("HdNippleAdopt");require(snapshot_.values[hd_test_graft_].hd_graft_shape==hd_test_adopted_&&hd_previews_.empty(),"采用的姿势与预览不同");
        history_->finish_gesture();history_->undo();require(!snapshot_.values[hd_test_graft_].hd_graft_shape.offsets&&snapshot_.poses==hd_test_raw_,"撤销采用附件形变失败");
        history_->redo();require(snapshot_.values[hd_test_graft_].hd_graft_shape==hd_test_adopted_,"重做采用附件形变失败");
        const auto path=output_/"hd-nipples.dufex";save_scene_extension(path,*document_,snapshot_);
        choose(hd_test_host_);click("HdNippleRun");++test_stage_;return;
      }
      if(test_stage_==5){
        if(it==hd_previews_.end()||!it->second.frame)return;
        require(it->second.remaining>0,"没有在逐帧运行期间暂停");hd_test_frame_=it->second.frame;click("HdNipplePause");++test_stage_;return;
      }
      if(!displayed)return;
      if(test_stage_==6){
        if(it!=hd_previews_.end()&&it->second.busy())return;
        require(it!=hd_previews_.end()&&it->second.frame==hd_test_frame_&&ragdolls_.empty(),"暂停后附件继续推进");
        hd_test_report_["paused_frame"]=hd_test_frame_;++test_stage_;load(output_/"hd-nipples.dufex");return;
      }
      if(test_stage_==7){
        const auto &value=snapshot_.values.at(hd_test_graft_);
        require(value.hd_graft_shape==hd_test_adopted_&&value.hd_nipples.frames==4&&value.hd_nipples.play_frames&&snapshot_.poses==hd_test_raw_&&state.mesh_hashes==hd_test_adopted_meshes_,"重新打开 DUFEX 后实际网格、已采用形变或设置不一致");
        hd_test_report_["adopt_undo_redo_save"]=true;choose(hd_test_host_);
        require(snapshot_.values[hd_test_host_].ragdoll.mass==1000000.25,"DUFEX 未保留手动全身质量");
        snapshot_.values[hd_test_graft_].hd_graft_shape={};
        snapshot_.values[hd_test_host_].transform.general_scale*=20;
        ragdoll_panel_->findChild<QCheckBox *>("RagdollFollowWeight")->click();
        change_hd_nipples(runtime::HdNippleSettings{});test_stage_=13;return;
      }
      if(test_stage_==13){
        auto mass=ragdoll_mass(hd_test_host_);if(!mass)return;
        require(*mass>100000,"放大角色后联动体重仍受十万上限限制");hd_test_follow_kg_=*mass;
        choose(hd_test_graft_);click("HdNippleRun");choose(hd_test_other_);test_stage_=14;return;
      }
      if(test_stage_==14||test_stage_==15){
        if(it==hd_previews_.end()||it->second.busy())return;
        require(it->second.frame==20&&std::abs(it->second.body_mass-hd_test_follow_kg_)<1e-6&&ragdolls_.empty(),"附件未取得目标角色的全身质量");
        choose(hd_test_host_);
        if(test_stage_==14){
          hd_test_follow_shape_=it->second.shown;click("HdNippleReset");
          ragdoll_panel_->findChild<QCheckBox *>("RagdollFollowWeight")->click();
          auto body=snapshot_.values[hd_test_host_].ragdoll;body.mass=hd_test_follow_kg_;change_ragdoll(body);
          click("HdNippleRun");test_stage_=15;return;
        }
        require(it->second.shown==hd_test_follow_shape_,"相同公斤数的手动质量与联动体重产生了不同形变");
        hd_test_report_["attachment_mass"]={{"manual_kg",1000000.25},{"scale_multiplier",20},{"follow_kg",hd_test_follow_kg_},{"identical_shape",true}};
        click("HdNippleReset");snapshot_.values[hd_test_host_]=hd_original_host_;
        snapshot_.values[hd_test_host_].transform.rotation_degrees.x+=180;
        project_.physics.ground=false;
        auto settings=runtime::HdNippleSettings{};settings.frames=360;change_hd_nipples(settings);send();test_stage_=8;return;
      }
      const auto &world=state.target_world.at(hd_test_graft_);const auto points=state.hd_graft_surfaces.at(hd_test_graft_);
      if(test_stage_==8){
        require(world.value[10]*hd_standing_world_.value[10]<0,"试验角色未翻转");hd_test_surface_=points;
        hd_test_holds_=state.ragdoll_holds;
        click("HdNippleRun");++test_stage_;return;
      }
      if(it==hd_previews_.end()||it->second.busy())return;
      if(test_stage_==9){
        require(it->second.frame==360,"长时解算未达到指定帧数");
        require(state.ragdoll_holds>hd_test_holds_&&!state.ragdoll_render_paused,"胸部批量解算未暂停并恢复光追");
        hd_test_report_["batch_render_pause_resume"]=true;
        for(auto v:hd_test_tip_vertices_){
          const double mm=1000.*(world.point(hd_test_surface_->at(v)).z-world.point(points->at(v)).z);
          hd_test_report_["inverted_world_drop_mm"].push_back(mm);require(mm>3,"翻转角色后组织没有依世界重力下垂");
        }
        for(size_t side=0;side<hd_sections_.size();++side)
          require(record_hd_contour(side,*hd_test_surface_,*points,world,hd_test_report_["inverted_frame_360"][side?"right":"left"]),"倒置时乳头根部折返或中心凹入");
        hd_test_surface_=points;auto settings=snapshot_.values[hd_test_graft_].hd_nipples;
        settings.frames=60;change_hd_nipples(settings);click("HdNippleRun");++test_stage_;return;
      }
      require(it->second.frame==420,"继续运行未达到第 420 帧");double drift=0;
      for(size_t i=0;i<points->size();++i){const auto a=world.point((*hd_test_surface_)[i]),b=world.point((*points)[i]);drift=std::max(drift,1000.*std::hypot(a.x-b.x,a.y-b.y,a.z-b.z));}
      hd_test_report_["max_drift_360_to_420_mm"]=drift;require(drift<.5,"胸部组织在长时静置后仍明显下沉");
      start_hd_posture();
    }catch(const std::exception &e){finish_test(false,e.what());}
  }
