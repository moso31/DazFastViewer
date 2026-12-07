  struct HdPosture {
    const char *name;
    char preset;
    float hip_pitch,actor_pitch;
    bool supported=false;
    double frequency_hz=runtime::HdNippleSettings{}.frequency_hz;
    int frames=120;
    double damping_ratio=runtime::HdNippleSettings{}.damping_ratio;
    double body_mass_kg=runtime::reference_body_mass_kg;
  };
  static constexpr HdPosture hd_postures_[]={
    {"supine",'C',0,0},{"prone",'A',0,0},{"side",'B',0,0},{"side",'B',0,180},
    {"reclined",'C',45,0},{"flat_supine",0,0,-90},{"prone_supported",'A',0,0,true},
    {"flat_supine_soft",0,0,-90,false,1.,420},{"supine_soft",'C',0,0,false,1.,420},
    {"flat_supine_low_frequency",0,0,-90,false,.0001,420},
    {"supine_low_frequency",'C',0,0,false,.0001,420},{"supine_low_damping",'C',0,0,false,.0001,420,.30},
    {"low_frequency_side",'B',0,180,false,.0001,420},{"low_frequency_side",'B',0,0,false,.0001,420},
    {"flat_supine_heavy",0,0,-90,false,.0001,420,.65,1000000}
  };
  size_t hd_posture_=0;
  bool hd_posture_oriented_=false;
  std::vector<uint64_t> hd_posture_meshes_;
  std::vector<std::vector<runtime::JointPose>> hd_posture_bones_;
  ir::Transform hd_chest_axes_;
  nlohmann::json hd_posture_profiles_;
  static int hd_joint(const runtime::Skin &skin,std::string_view name){
    const auto it=std::find_if(skin.joints.begin(),skin.joints.end(),[&](const auto &joint){return joint.name==name;});
    if(it==skin.joints.end())throw std::runtime_error("测试姿势缺少骨骼 "+std::string(name));
    return int(it-skin.joints.begin());
  }
  void start_hd_posture(){
    if(hd_posture_==std::size(hd_postures_)){
      if(!hd_test_report_["postures"].contains("left_side")||!hd_test_report_["postures"].contains("right_side"))
        throw std::runtime_error("左右侧卧没有分别得到验证");
      project_.physics=hd_original_environment_;finish_test(true);return;
    }
    const auto &trial=hd_postures_[hd_posture_];
    const auto &host=document_->catalog.targets.at(hd_test_host_);
    const int s=document_->formulas.graphs.at(hd_test_host_).skin;
    const auto &skin=document_->skeletons.skins.at(s);
    hd_previews_.clear();snapshot_.poses=hd_test_raw_;
    auto &properties=snapshot_.values.at(hd_test_host_);properties=hd_original_host_;
    properties.ragdoll.mass=trial.body_mass_kg;
    snapshot_.values.at(hd_test_graft_).hd_graft_shape={};
    if(trial.preset){
      const auto name=std::string("Base Pose Laying ")+trial.preset+".duf";
      const auto relative=std::filesystem::path("People/Genesis 8 Female/Poses/Base Poses")/name;
      auto root=std::find_if(roots_.begin(),roots_.end(),[&](const auto &r){return std::filesystem::is_regular_file(r/relative);});
      if(root==roots_.end())throw std::runtime_error("多姿势验收需要 Genesis 8 Starter Essentials 中的 "+name);
      auto applied=daz::apply_pose(daz::read_pose(*root/relative),skin,snapshot_.poses.at(s),host,properties);
      if(applied.report.at("applied_bone_channels").get<int>()<20)throw std::runtime_error("躺卧预设未应用到角色骨架");
      properties=std::move(applied.properties);snapshot_.poses[s]=std::move(applied.joints);
      snapshot_.poses[s][hd_joint(skin,"hip")].rotation_degrees.x+=trial.hip_pitch;
    }
    properties.transform.rotation_degrees.x+=trial.actor_pitch;
    project_.physics=hd_original_environment_;project_.physics.ground=false;
    auto settings=runtime::HdNippleSettings{};settings.frames=trial.frames;settings.frequency_hz=trial.frequency_hz;settings.damping_ratio=trial.damping_ratio;
    snapshot_.values.at(hd_test_graft_).hd_nipples=settings;
    hd_posture_oriented_=false;
    choose(hd_test_host_);send();test_stage_=11;
  }
  bool align_hd_posture(const HdPosture &trial){
    using namespace dfv::liquid;
    const std::string_view name=trial.name;
    const auto left=vector(hd_chest_axes_,{1,0,0}),front=vector(hd_chest_axes_,{0,-1,0}),up=vector(hd_chest_axes_,{0,0,1});
    ir::Vec3 toward_floor{};
    if(name.ends_with("side"))toward_floor=left*(trial.actor_pitch==0?-1:1);
    else if(name=="reclined")toward_floor=unit((front+up)*-1);
    else if(name.starts_with("flat_supine"))toward_floor=front*-1;
    else return false;
    if(toward_floor.z<-.998)return false;
    // 预设 B 的胸椎实际有明显扭转。保留全部骨骼通道，只旋转角色对象来建立明确的左右侧卧与 45° 半躺对照。
    const auto &host=document_->catalog.targets.at(hd_test_host_);
    const auto loaded=document_->loaded.scene.instances.at(host.instance).transform;
    auto &original=snapshot_.values.at(hd_test_host_).transform;
    const auto start=ir::inverse(runtime::parameter_transform(original,host,loaded));
    double best=-toward_floor.z;auto result=original;
    for(int pitch=-180;pitch<=180;pitch+=5)for(int roll=-180;roll<=180;roll+=5){
      auto candidate=original;candidate.rotation_degrees.x+=float(pitch);candidate.rotation_degrees.z+=float(roll);
      const auto delta=runtime::parameter_transform(candidate,host,loaded)*start;
      const double score=-unit(vector(delta,toward_floor)).z-1e-7*(std::abs(pitch)+std::abs(roll));
      if(score>best){best=score;result=candidate;}
    }
    original=result;send();return true;
  }
  void measure_hd_posture(const RenderStatus &state){
    using namespace dfv::liquid;
    const auto &trial=hd_postures_[hd_posture_];
    const auto &scene=document_->loaded.scene;
    const auto instance=document_->catalog.targets.at(hd_test_graft_).instance;
    const auto mesh_id=scene.instances.at(instance).mesh;
    const auto &mesh=scene.meshes.at(mesh_id);
    const auto world=state.target_world.at(hd_test_graft_);
    const auto &before=*hd_test_surface_,&after=*state.hd_graft_surfaces.at(hd_test_graft_);
    const auto left=vector(hd_chest_axes_,{1,0,0}),front=vector(hd_chest_axes_,{0,-1,0}),up=vector(hd_chest_axes_,{0,0,1});
    std::string key=trial.name;
    if(key.ends_with("side"))key.replace(key.size()-4,4,left.z<0?"left_side":"right_side");
    auto &out=hd_test_report_["postures"][key];
    out={{"preset",trial.preset?std::string("Base Pose Laying ")+trial.preset:"scene"},{"hip_pitch_delta_deg",trial.hip_pitch},
      {"actor_pitch_delta_deg",trial.actor_pitch},{"gravity_in_chest_axes",{{"left",-left.z},{"front",-front.z},{"up",-up.z}}}};
    const auto rotation=snapshot_.values.at(hd_test_host_).transform.rotation_degrees;
    const auto tissue=measure_hd_skin_motion(before,after,mesh,world,front,out);
    out["frequency_hz"]=trial.frequency_hz;out["damping_ratio"]=trial.damping_ratio;out["frames"]=trial.frames;
    out["body_mass_kg"]=hd_previews_.at(hd_test_graft_).body_mass;
    out["actor_rotation_deg"]={rotation.x,rotation.y,rotation.z};
    auto require=[&](bool ok,const char *reason){if(!ok)throw std::runtime_error(key+" "+reason);};
    const bool flat=key.starts_with("flat_supine"),supine=flat||key.starts_with("supine");
    if(supine){
      require(front.z>.52,"胸口没有面朝上");
      require(out["sternum_transition"]["max_inward_mm"].get<double>()<1.,"胸骨过渡区出现局部凹陷");
      const auto [upper,medial]=hd_transition_folds(mesh,before,after,world);
      out["added_fold_p95_degrees"]={{"upper",upper},{"medial",medial}};
      require(upper<18.&&medial<18.,"仰卧时上缘或胸前中线产生明显沟槽");
    }
    if(key=="prone"||key=="prone_supported")require(front.z<-.52,"胸口没有面朝下");
    if(flat)require(front.z>.98,"水平仰卧对照的胸口没有垂直向上");
    if(key.ends_with("_side"))require(std::abs(left.z)>.95,"躯干没有侧卧");
    if(key=="reclined")require(front.z>.62&&front.z<.79&&up.z>.62&&up.z<.79,"躯干没有以约 45° 半躺");
    auto hashes=state.mesh_hashes;hashes.at(mesh_id)=hd_posture_meshes_.at(mesh_id);
    require(hashes==hd_posture_meshes_&&state.input_poses==hd_posture_bones_&&ragdolls_.empty(),"附件模拟改变了其他网格或骨骼");
    ir::Bounds bind_bounds;for(auto p:mesh.positions)bind_bounds.add(p);
    const auto origin=before[mesh.graft_vertex_pairs.front()[0]];
    const bool transverse=key.ends_with("_side");
    const auto horizontal=transverse?left:front,vertical=transverse?front:up;
    const auto slice_coordinate=[transverse](ir::Vec3 p){return transverse?p.z:p.x;};
    const auto tip0=mesh.positions[hd_test_tip_vertices_[0]],tip1=mesh.positions[hd_test_tip_vertices_[1]];
    const double slice=transverse?(tip0.z+tip1.z)*.5:tip0.x;
    ir::Vec3 slice_origin{};for(auto pair:mesh.graft_vertex_pairs)slice_origin=slice_origin+world.point(before[pair[0]]);
    slice_origin=slice_origin*(1./mesh.graft_vertex_pairs.size());
    auto &profile=hd_posture_profiles_[key];
    profile={{"plane",transverse?"transverse":"sagittal"},{"gravity",{-horizontal.z,-vertical.z}},{"segments",nlohmann::json::array()}};
    double initial_volume=0,final_volume=0,seam_mm=0,penetration_mm=0;
    double strain_squared=0,strain_area=0;
    double lowest_surface=std::numeric_limits<double>::infinity();
    std::vector<bool> touched(after.size());
    for(auto pair:mesh.graft_vertex_pairs)seam_mm=std::max(seam_mm,1000.*length(world.point(after[pair[0]])-world.point(before[pair[0]])));
    std::array<double,2> area{},down{},anterior{},lateral{},cranial{};
    for(const auto &tri:mesh.triangles){
      const auto &material=mesh.material_slots.at(tri.material_slot);
      if(material=="Inner")continue;
      const auto [a,b,c]=tri.vertices;
      initial_volume+=dot(before[a]-origin,cross(before[b]-origin,before[c]-origin));
      final_volume+=dot(after[a]-origin,cross(after[b]-origin,after[c]-origin));
      for(auto i:tri.vertices){
        const double z=world.point(after[i]).z;lowest_surface=std::min(lowest_surface,z);
        if(trial.supported){
          const double gap=(z-project_.physics.ground_height)*1000.;
          penetration_mm=std::max(penetration_mm,-gap);if(gap<.15)touched[i]=true;
        }
      }
      const auto center=(mesh.positions[a]+mesh.positions[b]+mesh.positions[c])*(1./3);
      const double depth=(bind_bounds.maximum.y-center.y)/(bind_bounds.maximum.y-bind_bounds.minimum.y);
      if(depth>.35){
        // 始终连接相同的三角面边及插值位置，使模拟前后的曲线对应同一条组织剖线。
        nlohmann::json segment=nlohmann::json::array();
        for(int k=0;k<3;++k){
          const auto v=tri.vertices[k],w=tri.vertices[(k+1)%3];
          const double x=slice_coordinate(mesh.positions[v]),y=slice_coordinate(mesh.positions[w]);
          if((x<slice)==(y<slice))continue;
          const double fraction=(slice-x)/(y-x);
          auto project=[&](const auto &points){
            const auto point=world.point(points[v]+(points[w]-points[v])*fraction)-slice_origin;
            return std::array{100.*dot(point,horizontal),100.*dot(point,vertical)};
          };
          segment.push_back({project(before),project(after)});
        }
        if(segment.size()==2)profile["segments"].push_back(std::move(segment));
      }
      const double face_area2=length(cross(vector(world,before[b]-before[a]),vector(world,before[c]-before[a])));
      const double pectoral=(tissue[a]+tissue[b]+tissue[c])/3.;
      // 高权重表面的边长变化去掉了整体平移和转动，面积加权避免密集的乳头拓扑主导测量。
      if(pectoral>=.75)for(int k=0;k<3;++k){
        const auto v=tri.vertices[k],w=tri.vertices[(k+1)%3];
        const double start=length(vector(world,before[v]-before[w]));if(start<1e-6)continue;
        const double strain=length(vector(world,after[v]-after[w]))/start-1.;
        strain_squared+=face_area2*strain*strain;strain_area+=face_area2;
      }
      if(material!="Breast")continue;
      const int side=center.x>0?0:1;
      const auto weight=face_area2*pectoral;
      const auto shift=vector(world,after[a]-before[a]+after[b]-before[b]+after[c]-before[c])*(1000./3);
      area[side]+=weight;down[side]-=weight*shift.z;anterior[side]+=weight*dot(shift,front);
      lateral[side]+=weight*dot(shift,left);cranial[side]+=weight*dot(shift,up);
    }
    const double change=100*std::abs((final_volume-initial_volume)/initial_volume);
    require(strain_area>0,"缺少用于测量网格拉伸的胸肌区域");
    const double strain_percent=100*std::sqrt(strain_squared/strain_area);
    out["pectoral_rms_edge_strain_percent"]=strain_percent;
    if(key=="flat_supine_heavy"){
      const double normal=hd_test_report_["postures"].at("flat_supine_low_frequency").at("pectoral_rms_edge_strain_percent");
      require(out["body_mass_kg"]==trial.body_mass_kg&&strain_percent<2*normal,"大质量仰卧时局部表皮过度拉伸");
    }
    if(trial.frequency_hz<.001){
      const auto reference=flat?"flat_supine":supine?"supine":left.z<0?"left_side":"right_side";
      const double usual=hd_test_report_["postures"].at(reference).at("pectoral_rms_edge_strain_percent");
      require(strain_percent>3.25*usual,"极低频率下胸部组织自身的形变不足");
    }
    const auto weld=std::find_if(state.graft_seams.begin(),state.graft_seams.end(),[&](const auto &seam){return seam.follower==instance;});
    out["volume_change_percent"]=change;out["seam_motion_mm"]=seam_mm;
    out["lowest_surface_world_m"]=lowest_surface;
    if(weld!=state.graft_seams.end())out["seam_gap_mm"]=1000.*weld->max_gap_m;
    require(change<1.5&&seam_mm<.001&&weld!=state.graft_seams.end()&&weld->max_gap_m<.0001,"体积损失或胸壁接缝位移超限");
    for(int s=0;s<2;++s){
      require(area[s]>0,"缺少用于测量的胸部主体");
      const double dz=down[s]/area[s],forward=anterior[s]/area[s],side=lateral[s]/area[s],head=cranial[s]/area[s];
      const auto t=hd_test_tip_vertices_[s];
      out[s?"right":"left"]={{"body_drop_mm",dz},{"anterior_mm",forward},{"leftward_mm",side},
        {"outward_mm",s?-side:side},{"cranial_mm",head},{"tip_drop_mm",1000.*(world.point(before[t]).z-world.point(after[t]).z)}};
      const bool contour_ok=record_hd_contour(s,before,after,world,out[s?"right":"left"]);
      if(!trial.supported)require(contour_ok,"悬空乳头的根部折返或中心凹入");
      require(dz>.8,"乳房主体没有沿世界重力移动");
      if(supine)require(forward<-.6,"仰卧时胸部没有向胸壁回落");
      if(flat)require((s?-side:side)>.15,"水平仰卧时胸部主体没有向两侧展开");
      if(key=="prone")require(forward>.6,"俯卧悬空时胸部没有向前悬垂");
      if(key.ends_with("_side"))require(side*(-left.z)>.5,"侧卧时胸部没有向低侧移动");
      if(key=="reclined")require(forward<-.35&&head<-.35,"半躺时胸部没有同时向胸壁及足端移动");
    }
    if(trial.supported){
      const auto contact=std::count(touched.begin(),touched.end(),true);
      out["ground_contact_vertices"]=contact;out["ground_penetration_mm"]=penetration_mm;
      require(contact>=3&&penetration_mm<.1,"俯卧时胸部外表面没有被支撑平面接住");
      const double free_lowest=hd_test_report_["postures"].at("prone").at("lowest_surface_world_m");
      const double held_mm=1000*(lowest_surface-free_lowest);
      out["supported_above_free_mm"]=held_mm;
      require(held_mm>.5,"支撑面没有托住俯卧时原本会下坠的组织");
    }
    std::ofstream(output_/"hd-posture-profiles.json")<<hd_posture_profiles_.dump();
  }
  void hd_posture_tick(const RenderStatus &state){
    const auto &trial=hd_postures_[hd_posture_];
    if(test_stage_==11){
      const int s=document_->formulas.graphs.at(hd_test_host_).skin;
      const auto &skin=document_->skeletons.skins.at(s);
      hd_chest_axes_=runtime::rotation_frame(state.skin_world.at(s))*runtime::joint_orientation(skin,state.effective_poses.at(s),hd_joint(skin,"chestUpper"));
      if(!hd_posture_oriented_){
        hd_posture_oriented_=true;if(align_hd_posture(trial))return;
      }
      hd_test_surface_=state.hd_graft_surfaces.at(hd_test_graft_);hd_posture_meshes_=state.mesh_hashes;hd_posture_bones_=state.input_poses;
      if(trial.supported){
        float lowest=std::numeric_limits<float>::max();const auto world=state.target_world.at(hd_test_graft_);
        for(auto p:*hd_test_surface_)lowest=std::min(lowest,world.point(p).z);
        project_.physics.ground=true;project_.physics.ground_height=lowest-.0005f;
      }
      hd_action(RagdollAction::batch);test_stage_=12;return;
    }
    const auto &p=hd_previews_.at(hd_test_graft_);if(p.busy())return;
    if(p.frame!=trial.frames)throw std::runtime_error("躺卧测试未完成指定帧数 "+p.error.toStdString());
    measure_hd_posture(state);++hd_posture_;start_hd_posture();
  }
