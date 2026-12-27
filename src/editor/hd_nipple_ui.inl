  HdNipplePanel *hd_panel_=nullptr;
  int hd_selected_=-1;
  uint64_t hd_generation_=0,hd_checked_revision_=0;
  bool hd_project_paused_=false;
  std::weak_ptr<const Document> hd_document_;
  struct HdProgress {std::atomic_bool stop=false;std::atomic_int frames=0;};
  struct HdResult {
    std::shared_ptr<const runtime::HdGraftTopology> topology;
    std::unique_ptr<runtime::HdGraftSimulation> simulation;
    runtime::HdGraftShape shape;
    double body_mass=0;
    int frames=0;
  };
  struct HdNipplePreview {
    std::shared_ptr<const runtime::HdGraftTopology> topology;
    std::unique_ptr<runtime::HdGraftSimulation> simulation;
    std::shared_ptr<const std::vector<ir::Vec3>> input;
    ir::Transform world;
    runtime::HdGraftShape shown,base;
    std::vector<runtime::JointPose> pose;
    runtime::HdNippleSettings material;
    double gravity=0,body_mass=0;
    std::optional<double> ground,job_manual_mass;
    std::shared_ptr<HdProgress> progress;
    std::future<HdResult> job;
    int remaining=0;
    uint64_t frame=0,awaiting=0,published=0,job_revision=0;
    bool playing=false,play_in_render=false;
    QString error;
    bool busy()const{return remaining>0||awaiting!=0||job.valid();}
    ~HdNipplePreview(){if(progress)progress->stop=true;}
  };
  std::map<int,HdNipplePreview> hd_previews_;
  std::optional<double> hd_ground()const{
    return project_.physics.ground?std::optional<double>(project_.physics.ground_height):std::nullopt;
  }
  bool hd_batch_solving()const{
    return std::any_of(hd_previews_.begin(),hd_previews_.end(),[this](const auto &item){
      const auto &p=item.second;
      return p.job.valid()&&p.remaining>1&&!p.playing&&p.job_revision==snapshot_.revision;
    });
  }
  void sync_hd_document(){
    if(hd_document_.lock()==document_&&hd_generation_==snapshot_.generation)return;
    hd_previews_.clear();hd_selected_=-1;hd_generation_=snapshot_.generation;hd_document_=document_;
  }
  bool hd_graft(int target)const{return hd_nipple_graft(*document_,target);}
  bool hd_available(int target)const{
    return snapshot_.values.at(target).visible&&geograft_visibility_editable(*document_,snapshot_,target);
  }
  void hd_status(){
    if(!hd_panel_||!document_||hd_selected_<0)return;
    const auto it=hd_previews_.find(hd_selected_);const auto *p=it==hd_previews_.end()?nullptr:&it->second;
    hd_panel_->status(p?p->frame+(p->progress?p->progress->frames.load():0):0,p&&p->busy(),
      hd_available(hd_selected_),project_.physics.paused,p?p->error:QString{});
  }
  void bind_hd_nipples(){
    if(!hd_panel_)return;
    sync_hd_document();std::vector<std::pair<int,QString>> choices;
    if(!loading_&&document_&&selected_>=0&&selected_joint_==-1&&selected_light_<0&&hierarchy_->selectedItems().size()==1){
      auto add=[&](int t){if(hd_graft(t))choices.emplace_back(t,text(document_->catalog.targets[t].label));};
      add(selected_);if(choices.empty())for(auto t:geograft_targets(*document_,selected_))add(int(t));
    }
    if(std::none_of(choices.begin(),choices.end(),[this](const auto &item){return item.first==hd_selected_;}))
      hd_selected_=choices.empty()?-1:choices.front().first;
    bind_widget_settings(hd_panel_,hd_selected_<0?std::string{}:document_->catalog.targets[hd_selected_].id);
    hd_panel_->bind(choices,hd_selected_,hd_selected_<0?runtime::HdNippleSettings{}:snapshot_.values[hd_selected_].hd_nipples);
    ragdoll_panel_->show_attachment(hd_selected_>=0);hd_status();
  }
  void change_hd_nipples(const runtime::HdNippleSettings &value){
    if(loading_||hd_selected_<0)return;
    auto &stored=snapshot_.values[hd_selected_].hd_nipples;if(stored==value)return;
    runtime::validate_hd_nipples(value);auto edit=history_edit(QStringLiteral("修改 HD nipples 物理参数"));stored=value;
  }
  void overlay_hd_nipples(Snapshot &submitted)const{
    if(hd_previews_.empty()||hd_document_.lock()!=document_||hd_generation_!=submitted.generation)return;
    for(const auto &[target,p]:hd_previews_)if(p.frame&&hd_available(target))submitted.values[target].hd_graft_shape=p.shown;
  }
  void publish_hd_preview(){snapshot_.revision=next_revision();renderer_->edit(submitted_snapshot());}
  void hd_action(RagdollAction command){
    if(loading_||!document_||hd_selected_<0)return;
    const int target=hd_selected_;auto it=hd_previews_.find(target);
    if(command==RagdollAction::adopt){
      if(it==hd_previews_.end()||!it->second.frame||it->second.busy()||!hd_available(target))return;
      auto edit=history_edit(QStringLiteral("采用 HD nipples 胸部形变"));snapshot_.values[target].hd_graft_shape=it->second.shown;
      hd_previews_.erase(it);send();bind_hd_nipples();return;
    }
    if(command==RagdollAction::reset){
      if(it==hd_previews_.end())return;
      hd_previews_.erase(it);publish_hd_preview();sync_ragdoll_clay();hd_status();return;
    }
    if(command==RagdollAction::pause){
      if(it==hd_previews_.end())return;
      auto &p=it->second;if(p.progress)p.progress->stop=true;p.remaining=0;p.awaiting=0;p.playing=false;
      sync_ragdoll_clay();hd_status();return;
    }
    if(!hd_available(target)||project_.physics.paused||(it!=hd_previews_.end()&&it->second.busy()))return;
    const auto &settings=snapshot_.values[target].hd_nipples;auto &p=hd_previews_[target];
    p.remaining=command==RagdollAction::one?1:settings.frames;
    p.playing=command==RagdollAction::batch&&settings.play_frames;p.play_in_render=false;
    p.error.clear();sync_ragdoll_clay();hd_status();
  }
  void launch_hd_surface(int target,size_t host,HdNipplePreview &p,const RenderStatus &state,bool rebuild){
    const auto &item=document_->catalog.targets.at(target);const auto &scene=document_->loaded.scene;
    auto mesh=std::shared_ptr<const ir::Mesh>(document_,&scene.meshes.at(scene.instances.at(item.instance).mesh));
    const int s=document_->formulas.graphs[target].skin;std::shared_ptr<const runtime::Skin> skin;
    if(s>=0)skin={document_,&document_->skeletons.skins.at(s)};
    p.input=state.hd_graft_surfaces.at(target);p.world=state.target_world.at(target);
    p.pose=s>=0?state.effective_poses.at(s):std::vector<runtime::JointPose>{};
    p.base=snapshot_.values[target].hd_graft_shape;p.material=snapshot_.values[target].hd_nipples;p.gravity=project_.physics.gravity;
    auto mass=ragdoll_mass(int(host));
    p.job_manual_mass=snapshot_.values.at(host).ragdoll.follow_weight?std::nullopt:mass;
    // 逐帧播放只发布附件形变，沿用同次输入已测得的宿主体重。
    if(!mass&&p.simulation&&p.job_revision==snapshot_.revision)mass=p.body_mass;
    std::optional<Snapshot> measurement;
    if(!mass)measurement=weight_measurement_input(host,true);
    p.ground=hd_ground();p.progress=std::make_shared<HdProgress>();p.job_revision=snapshot_.revision;
    if(rebuild)p.simulation.reset();
    p.job=std::async(std::launch::async,[progress=p.progress,topology=p.topology,sim=std::move(p.simulation),
        mesh,skin,points=p.input,pose=p.pose,world=p.world,base=p.base,displayed=p.frame?p.shown:p.base,
        settings=p.material,gravity=p.gravity,ground=p.ground,steps=p.playing?1:p.remaining,
        mass,previous_mass=p.body_mass,measurement=std::move(measurement),doc=document_,host,host_world=state.target_world.at(host)]()mutable{
      // 直接选中附件或其他角色时，属性页可能正在测量别的对象。用同一份宿主输入在后台测量。
      const double kg=mass?*mass:measure_object(*doc,*measurement,host,host_world).kg;
      if(!topology)topology=std::make_shared<runtime::HdGraftTopology>(*mesh);
      if(!sim||kg!=previous_mass)sim=std::make_unique<runtime::HdGraftSimulation>(topology,*points,skin.get(),pose,world,base,displayed,gravity,settings,ground,kg);
      int completed=0;
      while(completed<steps&&!progress->stop){
        const bool settled=sim->advance();completed=settled?steps:completed+1;progress->frames=completed;
      }
      auto shape=completed?sim->shape():displayed;
      return HdResult{std::move(topology),std::move(sim),std::move(shape),kg,completed};
    });
  }
  void hd_tick(const RenderStatus &state){
    sync_hd_document();if(loading_||!document_)return;
    const bool changed=hd_checked_revision_!=snapshot_.revision||hd_project_paused_!=project_.physics.paused;
    hd_checked_revision_=snapshot_.revision;hd_project_paused_=project_.physics.paused;
    if(!changed&&std::none_of(hd_previews_.begin(),hd_previews_.end(),[](const auto &item){return item.second.busy();}))return;
    bool publish=false;std::vector<int> advanced;
    for(auto it=hd_previews_.begin();it!=hd_previews_.end();){
      const int target=it->first;auto &p=it->second;
      if(!hd_available(target)){publish|=p.frame!=0;it=hd_previews_.erase(it);continue;}
      ++it;if(!p.busy())continue;
      if(project_.physics.paused){if(p.progress)p.progress->stop=true;p.remaining=0;p.awaiting=0;p.playing=false;}
      if(state.generation!=snapshot_.generation)continue;
      if(!state.error.empty()||(!state.edit_error.empty()&&state.applied_revision!=snapshot_.revision)){
        p.error=text(state.error.empty()?state.edit_error:state.error);if(p.progress)p.progress->stop=true;
        p.job={};p.progress.reset();p.simulation.reset();p.remaining=0;p.awaiting=0;p.playing=false;continue;
      }
      const auto presented=state.ragdoll_clay?(p.remaining?state.ragdoll_clay_revision:state.ragdoll_refined_revision):state.presented_revision;
      if(p.awaiting&&presented>=p.awaiting)p.awaiting=0;
      if(!p.busy()){p.playing=false;continue;}
      if(p.awaiting||state.applied_revision!=snapshot_.revision||state.pose_dragging||
         (p.playing&&!p.play_in_render&&!state.ragdoll_clay))continue;
      const auto surface=state.hd_graft_surfaces.find(target);
      if(surface==state.hd_graft_surfaces.end()||!surface->second)continue;
      if(p.published==state.applied_revision){p.input=surface->second;p.job_revision=p.published;p.published=0;}
      const auto &value=snapshot_.values[target];const int s=document_->formulas.graphs[target].skin;
      const bool rebuild=p.input!=surface->second||p.world!=state.target_world.at(target)||p.base!=value.hd_graft_shape||
        p.gravity!=project_.physics.gravity||p.ground!=hd_ground()||p.material.frequency_hz!=value.hd_nipples.frequency_hz||p.material.damping_ratio!=value.hd_nipples.damping_ratio||
        (s>=0&&p.pose!=state.effective_poses.at(s));
      try{
        const size_t host=attachment_host(*document_,target);
        if(p.job.valid()){
          const auto &body=snapshot_.values.at(host).ragdoll;
          const bool mass_edited=p.job_revision!=snapshot_.revision&&(body.follow_weight||p.job_manual_mass!=body.mass);
          if(rebuild||mass_edited)p.progress->stop=true;
          if(p.job.wait_for(std::chrono::seconds(0))!=std::future_status::ready)continue;
          auto result=p.job.get();p.progress.reset();p.topology=std::move(result.topology);
          if(rebuild||mass_edited)continue;
          p.simulation=std::move(result.simulation);p.body_mass=result.body_mass;if(!result.frames)continue;
          p.shown=std::move(result.shape);p.frame+=result.frames;p.remaining=std::max(0,p.remaining-result.frames);
          publish=true;advanced.push_back(target);
        }else if(p.remaining>0)launch_hd_surface(target,host,p,state,rebuild);
      }catch(const std::exception &e){p.error=text(e.what());p.progress.reset();p.remaining=0;p.playing=false;}
    }
    if(publish){
      publish_hd_preview();
      for(int target:advanced){auto &p=hd_previews_.at(target);p.published=snapshot_.revision;if(p.playing)p.awaiting=snapshot_.revision;}
    }
    sync_ragdoll_clay();hd_status();
  }
