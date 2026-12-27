  RagdollPanel *ragdoll_panel_=nullptr;
  RagdollViewport *ragdoll_nodes_=nullptr;
  struct RagdollPinEdit {uint64_t scene;std::string target;};
  std::optional<RagdollPinEdit> ragdoll_pin_edit_;
  struct RagdollProgress {std::atomic_bool cancel=false,pause=false;std::atomic_int steps=0;};
  struct RagdollWork {
    std::unique_ptr<runtime::RagdollSimulation> simulation;
    runtime::RagdollFrame pose;
    int completed=0;
    double physics_ms=0,pose_ms=0;
  };
  struct LiveRagdoll {
    std::shared_ptr<const Document> document;
    Snapshot base;
    size_t skin=0;
    std::vector<size_t> obstacles;
    std::unique_ptr<runtime::RagdollSimulation> simulation;
    std::future<RagdollWork> job;
    std::shared_ptr<RagdollProgress> progress;
    runtime::RagdollFrame preview;
    runtime::PhysicsOptions environment;
    uint64_t frame=0,checked_revision=0;
    uint64_t awaiting_present=0;
    int remaining=0;
    bool batch=false,playing=false,play_in_render=false;
    double mass=70,physics_ms=0,pose_ms=0;
    std::string error;
    bool busy()const{return remaining>0||job.valid()||awaiting_present;}
  };
  std::map<size_t,LiveRagdoll> ragdolls_;
  bool ragdoll_publish_pending_=false;
  std::vector<std::future<RagdollWork>> retired_ragdolls_;
  bool ragdoll_ready(const auto &job)const{return job.wait_for(std::chrono::seconds(0))==std::future_status::ready;}
  void stop_ragdoll(LiveRagdoll &live){
    if(live.progress)live.progress->cancel=true;
    if(live.job.valid())retired_ragdolls_.push_back(std::move(live.job));
    live.simulation.reset();live.progress.reset();live.remaining=0;live.awaiting_present=0;live.playing=false;live.error.clear();
  }
  bool ragdoll_batch_active() const{
    return std::any_of(ragdolls_.begin(),ragdolls_.end(),[](const auto &item){
      const auto &live=item.second;return live.batch&&!live.playing&&live.busy();
    });
  }
  void sync_ragdoll_clay(){
    const bool editing=ragdoll_pin_edit_.has_value();
    if(ragdoll_nodes_)ragdoll_nodes_->editing(editing);
    if(!renderer_)return;
    RagdollView view;
    const auto needs_clay=[](const auto &e){return e.second.playing&&!e.second.play_in_render;};
    view.clay=editing||std::any_of(ragdolls_.begin(),ragdolls_.end(),needs_clay)||std::any_of(hd_previews_.begin(),hd_previews_.end(),needs_clay);
    if(editing&&ragdoll_panel_->editing_nodes()){view.pin_generation=snapshot_.generation;view.pin_target=selected_;}
    renderer_->ragdoll_view(view);
    const bool hold=!loading_&&!closing_&&(ragdoll_batch_active()||hd_batch_solving());
    renderer_->ragdoll_hold(hold?snapshot_.generation:0);
  }
  void set_ragdoll_pin_edit(bool on){
    if(on){
      if(!loading_&&document_&&selected_>=0&&selected_joint_==-1&&snapshot_.values.at(selected_).ragdoll.enabled)
        ragdoll_pin_edit_=RagdollPinEdit{scene_identity_,document_->catalog.targets.at(selected_).id};
    }else if(ragdoll_pin_edit_){
      ragdoll_pin_edit_.reset();
      for(auto &[_,live]:ragdolls_)if(live.playing)live.play_in_render=true;
      for(auto &[_,live]:hd_previews_)if(live.playing)live.play_in_render=true;
    }
    bind_ragdoll();
  }
  std::shared_ptr<const RagdollMarkerFrame> editable_ragdoll_markers() const {
    if(closing_||loading_||!document_||selected_<0||!renderer_||!ragdoll_panel_->editing_nodes())return {};
    const auto actor=ragdolls_.find(size_t(selected_));
    if(actor!=ragdolls_.end()&&actor->second.busy())return {};
    auto frame=renderer_->displayed_markers();
    return frame&&frame->generation==snapshot_.generation&&frame->target==selected_?frame:nullptr;
  }
  void clear_ragdolls(){for(auto &[_,live]:ragdolls_)stop_ragdoll(live);ragdolls_.clear();ragdoll_publish_pending_=false;sync_ragdoll_clay();}
  bool ragdoll_input_matches(size_t target,const LiveRagdoll &live,const Snapshot &base)const{
    if(live.document!=document_||live.base.generation!=base.generation||target>=base.values.size()||!base.values[target].ragdoll.enabled||
       live.base.group_transforms!=base.group_transforms||live.base.instance_ground!=base.instance_ground||live.base.node_properties!=base.node_properties)return false;
    auto same=[&](size_t t){
      const auto &a=live.base.values[t],&b=base.values[t];
      const int skin=document_->formulas.graphs[t].skin;
      return a.transform==b.transform&&a.visible==b.visible&&a.morphs==b.morphs&&a.unlimited_morphs==b.unlimited_morphs&&
        a.extension==b.extension&&a.disabled_deformation_regions==b.disabled_deformation_regions&&(skin<0||live.base.poses[skin]==base.poses[skin]);
    };
    return same(target)&&std::all_of(live.obstacles.begin(),live.obstacles.end(),same);
  }
  void overlay_ragdolls(Snapshot &submitted) const{
    for(const auto &[target,live]:ragdolls_)if(live.frame&&ragdoll_input_matches(target,live,submitted))submitted.poses[live.skin]=live.preview.pose;
  }
  void bind_ragdoll(){
    if(!ragdoll_panel_)return;
    if(ragdoll_pin_edit_&&ragdoll_pin_edit_->scene!=scene_identity_)ragdoll_pin_edit_.reset();
    const bool actor=!loading_&&document_&&selected_>=0&&selected_joint_==-1&&selected_light_<0&&hierarchy_->selectedItems().size()==1&&growth_character(*document_,size_t(selected_));
    const int s=actor?selected_skin():-1;
    if(s<0)ragdoll_panel_->bind(nullptr,{},false);
    else{
      const bool editing=ragdoll_pin_edit_&&ragdoll_pin_edit_->target==document_->catalog.targets.at(selected_).id;
      ragdoll_panel_->bind(std::shared_ptr<const runtime::Skin>(document_,&document_->skeletons.skins.at(s)),snapshot_.values[selected_].ragdoll,editing);
      ragdoll_status();
    }
    sync_ragdoll_clay();
  }
  void ragdoll_status(){
    if(loading_||selected_<0||!ragdoll_panel_||!ragdoll_panel_->has_actor())return;
    auto it=ragdolls_.find(size_t(selected_));const bool paused=project_.physics.paused;
    const auto measured=ragdoll_mass(selected_);
    ragdoll_panel_->mass_result(measured);
    const auto mass_status=!measured&&measurement_revision_==snapshot_.revision?measured_mass_error_:QString{};
    if(it==ragdolls_.end()){ragdoll_panel_->status(0,false,paused,mass_status);return;}
    const auto &live=it->second;
    QString detail=live.error.empty()?mass_status:text(live.error);
    if(detail.isEmpty()&&(live.preview.pin_error_m>.001||live.preview.pin_error_degrees>.5))
      detail=QStringLiteral("固定点偏差 %1 mm / %2°").arg(live.preview.pin_error_m*1000,0,'f',1).arg(live.preview.pin_error_degrees,0,'f',1);
    if(live.frame&&!live.busy()&&detail.isEmpty()){
      detail=QStringLiteral("物理 %1 ms · 姿势 %2 ms").arg(live.physics_ms,0,'f',1).arg(live.pose_ms,0,'f',1);
      if(live.preview.ground_checked)detail+=live.preview.gpu_ground?QStringLiteral(" · GPU 接地"):QStringLiteral(" · CPU 接地");
    }
    ragdoll_panel_->status(live.frame+(live.progress?live.progress->steps.load():0),live.busy(),paused,detail);
  }
  std::optional<double> ragdoll_mass(int target) const {
    const auto &settings=snapshot_.values.at(target).ragdoll;
    if(!settings.follow_weight)return settings.mass;
    if(measurement_target_==target&&measurement_document_==document_.get()&&measurement_generation_==snapshot_.generation&&
       measurement_revision_==snapshot_.revision&&measurement_serial_==measurement_displayed_)return measured_character_kg_;
    return {};
  }
  void change_ragdoll(const runtime::RagdollSettings &settings){
    if(loading_||!document_||selected_<0||selected_joint_!=-1)return;
    auto &old=snapshot_.values.at(selected_).ragdoll;if(old==settings)return;
    runtime::validate_ragdoll(settings);auto edit=history_edit(QStringLiteral("修改布娃娃参数"));
    if(auto it=ragdolls_.find(selected_);it!=ragdolls_.end()){
      auto physical=old;physical.frames=settings.frames;physical.play_frames=settings.play_frames;
      if(physical!=settings)stop_ragdoll(it->second);
      if(!settings.enabled)ragdolls_.erase(it);
    }
    const bool filter_change=old.enabled!=settings.enabled;
    old=settings;send();bind_ragdoll();
    if(filter_change&&physics_only_->isChecked())QTimer::singleShot(0,this,[this]{refresh_physics_filter();});
  }
  void ragdoll_action(RagdollAction action){
    if(loading_||!document_||selected_<0||selected_joint_!=-1||!growth_character(*document_,selected_))return;
    const size_t target=selected_;auto it=ragdolls_.find(target);
    if(action==RagdollAction::reset||action==RagdollAction::adopt){
      if(it==ragdolls_.end())return;
      if(action==RagdollAction::adopt){
        auto &live=it->second;if(live.busy()||!live.frame||!ragdoll_input_matches(target,live,submitted_snapshot(false)))return;
        auto edit=history_edit(QStringLiteral("采用布娃娃姿势"));snapshot_.poses[live.skin]=live.preview.pose;
        stop_ragdoll(live);ragdolls_.erase(it);send();select(selected_);return;
      }
      stop_ragdoll(it->second);ragdolls_.erase(it);send();ragdoll_status();return;
    }
    if(action==RagdollAction::pause){
      if(it!=ragdolls_.end()){it->second.remaining=0;if(it->second.progress)it->second.progress->pause=true;}
      ragdoll_status();return;
    }
    const auto &settings=snapshot_.values[target].ragdoll;
    const auto mass=ragdoll_mass(int(target));
    if(!settings.enabled||!mass||project_.physics.paused||(it!=ragdolls_.end()&&it->second.busy()))return;
    if(it==ragdolls_.end()){
      const int skin=selected_skin();if(skin<0)return;
      it=ragdolls_.try_emplace(target).first;auto &live=it->second;live.document=document_;live.skin=size_t(skin);
      live.base=submitted_snapshot(false);live.environment=project_.physics;
      for(size_t t=0;t<document_->catalog.targets.size();++t)
        if(t!=target&&physics_eligible(*document_,t)&&physics_kind(*document_,t)==runtime::PhysicsKind::rigid&&physics_host(*document_,t)<0)live.obstacles.push_back(t);
    }
    auto &live=it->second;live.error.clear();live.batch=action==RagdollAction::batch;live.remaining=live.batch?settings.frames:1;
    live.playing=live.batch&&settings.play_frames;live.play_in_render=false;
    if(!live.simulation)live.mass=*mass;
    sync_ragdoll_clay();
    ragdoll_status();
  }
  void launch_ragdoll(size_t target,LiveRagdoll &live){
    auto settings=snapshot_.values[target].ragdoll;settings.mass=live.mass;const auto env=project_.physics;
    std::future<runtime::RagdollInputs> inputs;
    if(!live.simulation){
      std::vector<uint32_t> obstacles;for(auto t:live.obstacles)obstacles.push_back(document_->catalog.targets[t].instance);
      inputs=renderer_->ragdoll_inputs(snapshot_.generation,snapshot_.revision,target,std::move(obstacles));
    }
    live.progress=std::make_shared<RagdollProgress>();
    const int count=live.playing?1:live.remaining;live.remaining-=count;
    live.job=std::async(std::launch::async,[sim=std::move(live.simulation),inputs=std::move(inputs),progress=live.progress,count,settings,env]()mutable->RagdollWork{
      auto cancelled=[&]{return progress->cancel.load();};
      if(!sim){
        while(inputs.wait_for(std::chrono::milliseconds(10))!=std::future_status::ready)if(cancelled()||progress->pause)return {};
        if(cancelled()||progress->pause)return {};
        sim=std::make_unique<runtime::RagdollSimulation>(inputs.get(),settings,env,cancelled);
      }
      using Clock=std::chrono::steady_clock;
      const auto start=Clock::now();int steps=0;
      while(steps<count&&!progress->pause){if(cancelled())return {};sim->advance();progress->steps=++steps;}
      const auto sampled=Clock::now();if(cancelled())return {};
      runtime::RagdollFrame frame;if(steps)frame=sim->pose();
      return {std::move(sim),std::move(frame),steps,std::chrono::duration<double,std::milli>(sampled-start).count(),
        std::chrono::duration<double,std::milli>(Clock::now()-sampled).count()};
    });
  }
  void ragdoll_tick(const RenderStatus &state){
    std::erase_if(retired_ragdolls_,[&](auto &job){return ragdoll_ready(job);});
    bool publish=false;
    std::vector<size_t> animated;
    std::optional<Snapshot> base;
    for(auto it=ragdolls_.begin();it!=ragdolls_.end();){
      const auto target=it->first;auto &live=it->second;
      if(loading_||live.document!=document_){stop_ragdoll(live);it=ragdolls_.erase(it);continue;}
      if(live.checked_revision!=snapshot_.revision){
        if(!base)base=submitted_snapshot(false);
        if(!ragdoll_input_matches(target,live,*base)){stop_ragdoll(live);it=ragdolls_.erase(it);publish=true;continue;}
        live.checked_revision=snapshot_.revision;
      }
      if(!runtime::same_physics_environment(live.environment,project_.physics)){stop_ragdoll(live);live.environment=project_.physics;}
      if(live.busy()&&state.generation==snapshot_.generation&&(!state.error.empty()||(!state.edit_error.empty()&&state.applied_revision!=snapshot_.revision))){
        stop_ragdoll(live);live.error=state.error.empty()?state.edit_error:state.error;
      }
      if(project_.physics.paused){live.remaining=0;if(live.progress)live.progress->pause=true;}
      const auto displayed=live.play_in_render&&!state.ragdoll_clay?state.presented_revision:
        live.remaining?state.ragdoll_clay_revision:state.ragdoll_refined_revision;
      if(live.awaiting_present&&state.generation==snapshot_.generation&&displayed>=live.awaiting_present)live.awaiting_present=0;
      bool show_frame=false;
      if(live.job.valid()&&ragdoll_ready(live.job)){
        try{auto work=live.job.get();live.simulation=std::move(work.simulation);
          if(work.completed){live.frame+=work.completed;live.preview=std::move(work.pose);live.physics_ms=work.physics_ms;live.pose_ms=work.pose_ms;publish=true;
            show_frame=live.playing;if(show_frame)animated.push_back(target);}
        }catch(const std::exception &e){live.error=e.what();live.remaining=0;}
        live.progress.reset();
      }
      if(!live.busy()&&!show_frame)live.playing=false;
      ++it;
    }
    const bool hold=ragdoll_batch_active();
    ragdoll_publish_pending_|=publish;
    if(ragdoll_publish_pending_&&(!hold||!animated.empty())&&document_){
      ragdoll_publish_pending_=false;snapshot_.revision=next_revision();renderer_->edit(submitted_snapshot());
      for(auto target:animated)ragdolls_.at(target).awaiting_present=snapshot_.revision;
    }
    else if(!project_.physics.paused&&!loading_&&document_&&state.generation==snapshot_.generation&&state.applied_revision==snapshot_.revision&&!state.pose_dragging){
      for(auto &[target,live]:ragdolls_){
        if(live.remaining>0&&!live.job.valid()&&!live.awaiting_present&&
           (live.playing?state.ragdoll_clay||live.play_in_render:!live.batch||state.ragdoll_render_paused))launch_ragdoll(target,live);
      }
    }
    sync_ragdoll_clay();
    ragdoll_status();
    if(ragdoll_nodes_)ragdoll_nodes_->refresh();
  }
