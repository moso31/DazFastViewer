  bool hd_physics_test_=false;
  int hd_test_host_=-1,hd_test_graft_=-1,hd_test_other_=-1;
  std::vector<uint64_t> hd_test_meshes_;
  std::vector<std::vector<runtime::JointPose>> hd_test_raw_,hd_test_input_,hd_test_adopted_;
  std::array<ir::Vec3,2> hd_test_tips_;
  uint64_t hd_test_revision_=0,hd_test_frame_=0;
  nlohmann::json hd_test_report_;
  void hd_test_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>360000){finish_test(false,"HD nipples 场景验证超时");return;}
    if(loading_||!document_||state.generation!=snapshot_.generation||!state.frames)return;
    try{
      auto require=[](bool ok,const char *message){if(!ok)throw std::runtime_error(message);};
      require(state.edit_error.empty()&&state.error.empty(),(state.edit_error+state.error).c_str());
      auto click=[&](const char *id){auto *b=hd_panel_->findChild<QPushButton *>(id);require(b&&b->isEnabled(),"附件操作按钮未启用");b->click();};
      auto *header=hd_panel_->findChild<QToolButton *>("HdNippleCollapse");
      auto tips=[&]{
        const int s=document_->formulas.graphs.at(hd_test_graft_).skin;const auto &skin=document_->skeletons.skins.at(s);
        const auto rig=runtime::hd_nipple_rig(skin).value();
        auto tip=[&](int j){return state.skin_world.at(s).point(runtime::joint_point(skin,state.effective_poses.at(s),j,true));};
        return std::array{tip(rig[2]),tip(rig[5])};
      };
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
        header->click();choose(hd_test_graft_);require(selected_==hd_test_graft_&&hd_selected_==selected_&&header->isChecked(),"直接选择附件未绑定同一组");
        for(auto g:geograft_targets(*document_,hd_test_host_))if(int(g)!=hd_test_graft_){
          choose(int(g));require(hd_panel_->isHidden(),"其他 Geograft 被识别为 HD nipples");
        }
        choose(hd_test_host_);require(!snapshot_.values[hd_test_host_].ragdoll.enabled&&ragdolls_.empty(),"局部物理意外开启人体布娃娃");
        hd_test_meshes_=state.mesh_hashes;hd_test_raw_=snapshot_.poses;hd_test_input_=state.input_poses;hd_test_tips_=tips();
        hd_test_revision_=snapshot_.revision;click("HdNippleRun");choose(hd_test_other_);++test_stage_;return;
      }
      const int skin=document_->formulas.graphs[hd_test_graft_].skin;const auto t=document_->catalog.targets[hd_test_graft_].instance;
      const auto mesh=document_->loaded.scene.instances[t].mesh;const auto it=hd_previews_.find(hd_test_graft_);
      if(test_stage_==1){
        if(!displayed||it==hd_previews_.end()||it->second.busy())return;
        require(it->second.frame==20&&snapshot_.revision==hd_test_revision_+1,"默认 20 帧没有一次性完成");
        require(snapshot_.poses==hd_test_raw_&&ragdolls_.empty()&&!snapshot_.values[hd_test_host_].ragdoll.enabled,"局部预览改写了原始姿势或启动了人体物理");
        auto expected=hd_test_input_;const auto &p=it->second;
        for(int j:p.rig){
          const auto &result=state.input_poses.at(skin).at(j);
          require(result.rotation_degrees!=expected[skin][j].rotation_degrees,"附件的一节骨骼未受到重力影响");
          expected[skin][j].rotation_degrees=result.rotation_degrees;
        }
        require(state.input_poses==expected,"局部预览修改了六节旋转以外的骨骼通道");
        auto hashes=hd_test_meshes_;require(state.mesh_hashes.at(mesh)!=hashes.at(mesh),"HD nipples 的实际蒙皮网格没有改变");
        hashes.at(mesh)=state.mesh_hashes.at(mesh);require(state.mesh_hashes==hashes,"局部物理影响到其他网格");
        const auto seam=std::find_if(state.graft_seams.begin(),state.graft_seams.end(),[&](const auto &s){return s.follower==t;});
        require(seam!=state.graft_seams.end()&&seam->pairs>0&&seam->max_gap_m<.0001,"附件与身体的焊接点有可测间隙");
        hd_test_report_={{"host",document_->catalog.targets[hd_test_host_].label},{"graft",document_->catalog.targets[hd_test_graft_].label},
          {"changed_joints",p.rig.size()},{"other_meshes_unchanged",hashes.size()-1},{"seam_pairs",seam->pairs},{"max_seam_gap_m",seam->max_gap_m},{"batch_scene_updates",snapshot_.revision-hd_test_revision_}};
        const auto ends=tips();for(size_t i=0;i<ends.size();++i){
          const double drop=(hd_test_tips_[i].z-ends[i].z)*1000;
          hd_test_report_["tip_drop_mm"].push_back(drop);require(drop>0,"实际附件末端没有随重力下垂");
        }
        choose(hd_test_graft_);click("HdNippleReset");++test_stage_;return;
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
        hd_panel_->findChild<QDoubleSpinBox *>("HdNippleFrames")->setValue(4);
        hd_panel_->findChild<QCheckBox *>("HdNipplePlay")->click();hd_test_revision_=snapshot_.revision;
        click("HdNippleRun");++test_stage_;return;
      }
      if(test_stage_==3){
        require(it!=hd_previews_.end(),"播放期间局部预览消失");if(it->second.busy()||!displayed)return;
        require(it->second.frame==4&&snapshot_.revision==hd_test_revision_+4,"动画未逐帧发布四个姿势");
        hd_test_report_["playback_scene_updates"]=snapshot_.revision-hd_test_revision_;
        click("HdNippleStep");++test_stage_;return;
      }
      if(test_stage_==4){
        if(!displayed||it==hd_previews_.end()||it->second.busy())return;
        require(it->second.frame==5,"单帧没有从播放结束处继续");hd_test_adopted_=state.input_poses;
        click("HdNippleAdopt");require(snapshot_.poses==hd_test_adopted_&&hd_previews_.empty(),"采用的姿势与预览不同");
        history_->finish_gesture();history_->undo();require(snapshot_.poses==hd_test_raw_,"撤销采用附件姿势失败");
        history_->redo();require(snapshot_.poses==hd_test_adopted_,"重做采用附件姿势失败");
        const auto path=output_/"hd-nipples.dufex";save_scene_extension(path,*document_,snapshot_);
        auto restored=load_scene_extension(path,roots_,document_->generation+1);
        require(restored.snapshot.poses==snapshot_.poses&&restored.snapshot.values.at(hd_test_graft_).hd_nipples==snapshot_.values[hd_test_graft_].hd_nipples,"DUFEX 未保存附件设置或采用后的姿势");
        hd_test_report_["adopt_undo_redo_save"]=true;choose(hd_test_host_);click("HdNippleRun");++test_stage_;return;
      }
      if(test_stage_==5){
        if(it==hd_previews_.end()||!it->second.frame)return;
        require(it->second.remaining>0,"没有在逐帧运行期间暂停");hd_test_frame_=it->second.frame;click("HdNipplePause");++test_stage_;return;
      }
      if(!displayed)return;
      require(it!=hd_previews_.end()&&it->second.frame==hd_test_frame_&&!it->second.busy()&&ragdolls_.empty(),"暂停后附件继续推进");
      hd_test_report_["paused_frame"]=hd_test_frame_;finish_test(true);
    }catch(const std::exception &e){finish_test(false,e.what());}
  }
