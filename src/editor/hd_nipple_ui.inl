  HdNipplePanel *hd_panel_=nullptr;
  int hd_selected_=-1;
  uint64_t hd_generation_=0;
  uint64_t hd_checked_revision_=0;
  bool hd_project_paused_=false;
  std::weak_ptr<const Document> hd_document_;
  struct HdNipplePreview {
    int skin=-1,remaining=0;
    runtime::HdNippleRig rig{};
    runtime::HdNippleMotion motion,shown;
    std::optional<runtime::HdNippleSprings> springs;
    uint64_t frame=0,shown_frame=0,awaiting=0,model_revision=0;
    double gravity=0;
    bool playing=false,play_in_render=false;
    QString error;
    bool busy()const{return remaining>0||awaiting!=0;}
  };
  std::map<int,HdNipplePreview> hd_previews_;
  void sync_hd_document(){
    if(hd_document_.lock()==document_&&hd_generation_==snapshot_.generation)return;
    hd_previews_.clear();hd_selected_=-1;hd_generation_=snapshot_.generation;hd_document_=document_;
  }
  bool hd_graft(int target)const{
    const auto &d=*document_;const int skin=d.formulas.graphs.at(target).skin;
    const auto &instance=d.loaded.scene.instances.at(d.catalog.targets.at(target).instance);
    return skin>=0&&instance.shell_source<0&&instance.graft_source>=0&&
      !d.loaded.scene.meshes.at(instance.mesh).graft_vertex_pairs.empty()&&
      geograft_material_strategy(d,target)==GeograftMaterialStrategy::hd_nipples&&runtime::hd_nipple_rig(d.skeletons.skins.at(skin)).has_value();
  }
  bool hd_available(int target)const{
    return snapshot_.values.at(target).visible&&geograft_visibility_editable(*document_,snapshot_,target);
  }
  void hd_status(){
    if(!hd_panel_||!document_||hd_selected_<0)return;
    const auto it=hd_previews_.find(hd_selected_);
    hd_panel_->status(it==hd_previews_.end()?0:it->second.frame,it!=hd_previews_.end()&&it->second.busy(),
      hd_available(hd_selected_),project_.physics.paused,it==hd_previews_.end()?QString{}:it->second.error);
  }
  void bind_hd_nipples(){
    if(!hd_panel_)return;
    sync_hd_document();std::vector<std::pair<int,QString>> choices;
    if(!loading_&&document_&&selected_>=0&&selected_joint_<0&&selected_light_<0&&hierarchy_->selectedItems().size()==1){
      auto add=[&](int t){if(hd_graft(t))choices.emplace_back(t,text(document_->catalog.targets[t].label));};
      add(selected_);
      if(choices.empty())for(auto t:geograft_targets(*document_,selected_))add(int(t));
    }
    if(std::none_of(choices.begin(),choices.end(),[this](const auto &item){return item.first==hd_selected_;}))
      hd_selected_=choices.empty()?-1:choices.front().first;
    bind_widget_settings(hd_panel_,hd_selected_<0?std::string{}:document_->catalog.targets[hd_selected_].id);
    hd_panel_->bind(choices,hd_selected_,hd_selected_<0?runtime::HdNippleSettings{}:snapshot_.values[hd_selected_].hd_nipples);
    hd_status();
  }
  void change_hd_nipples(const runtime::HdNippleSettings &value){
    if(loading_||hd_selected_<0)return;
    auto &stored=snapshot_.values[hd_selected_].hd_nipples;if(stored==value)return;
    runtime::validate_hd_nipples(value);auto edit=history_edit(QStringLiteral("修改 HD nipples 物理参数"));stored=value;
  }
  void overlay_hd_nipples(Snapshot &submitted)const{
    if(hd_previews_.empty()||hd_document_.lock()!=document_||hd_generation_!=submitted.generation)return;
    for(const auto &[target,p]:hd_previews_)if(p.shown_frame&&hd_available(target))
      p.shown.apply(document_->skeletons.skins[p.skin],p.rig,submitted.poses[p.skin]);
  }
  void publish_hd_preview(){snapshot_.revision=next_revision();renderer_->edit(submitted_snapshot());}
  void hd_action(RagdollAction command){
    if(loading_||!document_||hd_selected_<0)return;
    const int target=hd_selected_;auto it=hd_previews_.find(target);
    if(command==RagdollAction::adopt){
      if(it==hd_previews_.end()||!it->second.shown_frame||it->second.busy()||!hd_available(target))return;
      const auto &p=it->second;auto edit=history_edit(QStringLiteral("采用 HD nipples 物理姿势"));
      p.shown.apply(document_->skeletons.skins[p.skin],p.rig,snapshot_.poses[p.skin]);
      hd_previews_.erase(it);send();bind_hd_nipples();return;
    }
    if(command==RagdollAction::reset){
      if(it==hd_previews_.end())return;
      hd_previews_.erase(it);publish_hd_preview();sync_ragdoll_clay();hd_status();return;
    }
    if(command==RagdollAction::pause){
      if(it==hd_previews_.end())return;
      auto &p=it->second;p.remaining=0;p.awaiting=0;p.playing=false;
      if(p.frame!=p.shown_frame){p.shown=p.motion;p.shown_frame=p.frame;publish_hd_preview();}
      sync_ragdoll_clay();hd_status();return;
    }
    if(!hd_available(target)||project_.physics.paused||(it!=hd_previews_.end()&&it->second.busy()))return;
    const auto &settings=snapshot_.values[target].hd_nipples;
    auto &p=hd_previews_[target];p.skin=document_->formulas.graphs[target].skin;
    p.rig=runtime::hd_nipple_rig(document_->skeletons.skins[p.skin]).value();
    p.remaining=command==RagdollAction::one?1:settings.frames;
    p.playing=command==RagdollAction::batch&&settings.play_frames;p.play_in_render=false;
    p.springs.reset();p.error.clear();sync_ragdoll_clay();hd_status();
  }
  void rebuild_hd_springs(int target,HdNipplePreview &p,const RenderStatus &state){
    const auto &skin=document_->skeletons.skins.at(p.skin);const auto &base=snapshot_.poses.at(p.skin);
    const auto &input=state.input_poses.at(p.skin);auto rest=state.effective_poses.at(p.skin);
    // 当前有效姿势包含 ERC 与宿主跟随。只扣掉上一次预览写入这六节的角度。
    for(int j:p.rig)for(int c=3;c<6;++c)if(runtime::editable_channel(skin,j,c)){
      const float delta=runtime::joint_value(input.at(j),c)-runtime::joint_value(base.at(j),c);
      if(delta!=0)runtime::set_joint_value(skin,rest,j,c,runtime::joint_value(rest.at(j),c)-delta,false);
    }
    p.gravity=project_.physics.gravity;p.model_revision=state.applied_revision;
    p.springs.emplace(skin,p.rig,base,rest,state.skin_world.at(p.skin),p.gravity,snapshot_.values[target].hd_nipples);
  }
  void hd_tick(const RenderStatus &state){
    sync_hd_document();
    if(loading_||!document_)return;
    const bool changed=hd_checked_revision_!=snapshot_.revision||hd_project_paused_!=project_.physics.paused;
    hd_checked_revision_=snapshot_.revision;hd_project_paused_=project_.physics.paused;
    if(!changed&&std::none_of(hd_previews_.begin(),hd_previews_.end(),[](const auto &item){return item.second.busy();}))return;
    if(hd_previews_.empty()){hd_status();return;}
    bool publish=false;std::vector<int> advanced;
    for(auto it=hd_previews_.begin();it!=hd_previews_.end();){
      const int target=it->first;auto &p=it->second;
      if(!hd_available(target)){publish|=p.shown_frame!=0;it=hd_previews_.erase(it);continue;}
      ++it;if(!p.busy())continue;
      if(project_.physics.paused){p.remaining=0;p.awaiting=0;}
      if(state.generation!=snapshot_.generation)continue;
      if(!state.error.empty()||(!state.edit_error.empty()&&state.applied_revision!=snapshot_.revision)){
        p.error=text(state.error.empty()?state.edit_error:state.error);p.remaining=0;p.awaiting=0;
      }
      const auto presented=state.ragdoll_clay?(p.remaining?state.ragdoll_clay_revision:state.ragdoll_refined_revision):state.presented_revision;
      if(p.awaiting&&presented>=p.awaiting)p.awaiting=0;
      if(!p.remaining){
        if(!p.awaiting)p.playing=false;
        if(p.frame!=p.shown_frame){p.shown=p.motion;p.shown_frame=p.frame;publish=true;}
        continue;
      }
      if(p.awaiting||state.applied_revision!=snapshot_.revision||state.pose_dragging||
         (p.playing&&!p.play_in_render&&!state.ragdoll_clay)||state.skin_world.size()<=size_t(p.skin))continue;
      try{
        if(!p.springs||p.model_revision!=state.applied_revision||p.gravity!=project_.physics.gravity)rebuild_hd_springs(target,p,state);
        int steps=p.playing?1:std::min(p.remaining,256);
        if(p.springs->advance(p.motion,steps)&&!p.playing)steps=p.remaining;
        p.frame+=steps;p.remaining-=steps;
        if(p.playing||p.remaining==0){p.shown=p.motion;p.shown_frame=p.frame;publish=true;advanced.push_back(target);}
      }catch(const std::exception &e){p.error=text(e.what());p.remaining=0;p.playing=false;}
    }
    if(publish){
      publish_hd_preview();
      for(int target:advanced){auto &p=hd_previews_.at(target);p.model_revision=snapshot_.revision;if(p.playing)p.awaiting=snapshot_.revision;}
    }
    sync_ragdoll_clay();hd_status();
  }
