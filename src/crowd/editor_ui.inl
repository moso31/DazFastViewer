  crowd::Panel *crowd_panel_=nullptr;
  struct CrowdRun {
    uint64_t generation;
    int target;
    crowd::Config source;
    ir::Transform world;
    std::shared_ptr<const crowd::Frame> preview;
    std::unique_ptr<crowd::Session> session;
  };
  std::map<std::string,CrowdRun> crowd_runs_;
  std::vector<std::future<void>> retired_crowds_;
  void retire_crowd(CrowdRun &run){
    // 取消可能发生在大批次初始化或碰撞中，析构时的线程等待交给后台。
    retired_crowds_.push_back(std::async(std::launch::async,[session=std::move(run.session)]()mutable{session.reset();}));
  }
  std::optional<std::pair<std::string,uint32_t>> crowd_focus_;
  std::string selected_crowd_id()const{
    if(!document_||selected_<0||size_t(selected_)>=document_->catalog.targets.size()||selected_joint_>=0||selected_light_>=0)return {};
    const auto &id=document_->catalog.targets[selected_].id;
    return document_->crowds.contains(id)?id:std::string{};
  }
  void bind_crowd(){
    if(!crowd_panel_)return;
    const auto id=selected_crowd_id();
    if(id.empty()){crowd_panel_->bind(nullptr,false);return;}
    crowd_panel_->bind(&snapshot_.crowds.at(id),document_->crowds.at(id)->available());
  }
  void create_crowd(){
    if(loading_||closing_)return;
    const auto previous=document_;
    const auto id="crowd-"+QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    const float z=project_.physics.ground?project_.physics.ground_height:0.f;
    // 现有文档可能包含大网格和穿戴物，在加载线程复制并安装对象。
    loading_=true;open_->setEnabled(false);project_action_->setEnabled(false);
    statusBar()->showMessage(QStringLiteral("正在后台创建人群…"));
    loader_=std::jthread([this,previous,id,z,roots=roots_](std::stop_token stop){
      std::shared_ptr<Document> next;std::string error;
      try{
        next=previous?std::make_shared<Document>(*previous):std::make_shared<Document>();
        if(stop.stop_requested())return;
        crowd::install(*next,id,z,roots);
      }catch(const std::exception &e){error=e.what();}
      QMetaObject::invokeMethod(this,[this,previous,next,id,error]{
        if(closing_)return;
        loading_=false;open_->setEnabled(true);project_action_->setEnabled(true);statusBar()->clearMessage();
        if(document_!=previous)return;
        if(!error.empty()){
          if(self_test_)finish_test(false,error);else statusBar()->showMessage(text(error),8000);
          return;
        }
        install_crowd(next,id);
      },Qt::QueuedConnection);
    });
  }
  void install_crowd(std::shared_ptr<Document> next,const std::string &id){
    try{
      auto change=history_edit(QStringLiteral("创建人群"));
      const bool empty=!document_||document_->loaded.scene.instances.empty();
      auto saved=document_?snapshot_:initial_snapshot(*next);
      saved.crowds.try_emplace(id);
      saved.values.resize(next->catalog.targets.size());
      if(empty&&saved.lights.empty()){
        ir::AreaLight sun;sun.id=id+"/sun";sun.kind=ir::LightKind::distant;
        sun.power={2.5f,2.3f,2.1f};sun.angle=.02f;
        sun.transform.value={1,0,0,0,0,.8f,-.6f,0,0,.6f,.8f,0};
        saved.lights.push_back(sun);
      }
      next->loaded.scene.lights=saved.lights;
      next->generation=++generation_;saved.generation=next->generation;saved.revision=next_revision();
      parameters_->bind(nullptr,nullptr);document_=std::move(next);snapshot_=std::move(saved);
      rebuild_hierarchy();renderer_->set_document(document_,submitted_snapshot(),empty);
      choose(int(document_->catalog.targets.size()-1));
      if(chrome&&chrome->settings().tool==GizmoTool::select)if(auto *move=chrome->findChild<QAction *>("GizmoTool1"))move->trigger();
      if(auto *dock=findChild<QDockWidget *>(QStringLiteral("对象属性与 Morph"))){dock->show();dock->raise();}
    }catch(const std::exception &e){statusBar()->showMessage(text(e.what()),8000);}
  }
  void edit_crowd(crowd::Config c,bool reset=false){
    const auto id=selected_crowd_id();if(loading_||id.empty())return;
    auto &current=snapshot_.crowds.at(id);
    if(reset)c.settled.reset();else crowd::update_pose(current,c);
    if(!reset&&c==current)return;
    try{
      crowd::validate(c);
      if(auto run=crowd_runs_.find(id);run!=crowd_runs_.end()){
        retire_crowd(run->second);crowd_runs_.erase(run);
      }
      auto edit=history_edit(reset?QStringLiteral("重置人群"):QStringLiteral("修改人群参数"));
      current=std::move(c);send();
    }catch(const std::exception &e){statusBar()->showMessage(text(e.what()),8000);}
    bind_crowd();
  }
  void start_crowd(int retries=0){
    const auto id=selected_crowd_id();if(id.empty()||loading_||crowd_runs_.contains(id))return;
    const auto state=renderer_->status();
    if(state.generation!=snapshot_.generation||state.applied_revision!=snapshot_.revision||size_t(selected_)>=state.target_world.size()){
      if(retries<40){
        const auto generation=snapshot_.generation;
        QTimer::singleShot(50,this,[this,generation,id,retries]{
          if(snapshot_.generation==generation&&id==selected_crowd_id())start_crowd(retries+1);
        });
      }else statusBar()->showMessage(QStringLiteral("正在更新场景，请在视口刷新后开始模拟。"),4000);
      return;
    }
    const auto &c=snapshot_.crowds.at(id);
    if(crowd::count(c)>crowd::max_simulated){
      statusBar()->showMessage(QStringLiteral("超过 100 万人时支持布置和渲染。逐人碰撞需要先降低人数。"),6000);return;
    }
    const auto world=state.target_world[selected_];
    crowd_runs_.emplace(id,CrowdRun{snapshot_.generation,selected_,c,world,{},
      std::make_unique<crowd::Session>(c,world,project_.physics)});
    crowd_tick();
  }
  void overlay_crowds(Snapshot &submitted)const{
    for(const auto &[id,run]:crowd_runs_)if(run.preview&&run.generation==submitted.generation){
      auto it=submitted.crowds.find(id);
      if(it!=submitted.crowds.end()&&it->second==run.source)it->second.settled=run.preview;
    }
  }
  void crowd_tick(){
    std::erase_if(retired_crowds_,[](auto &job){return job.wait_for(std::chrono::seconds(0))==std::future_status::ready;});
    if(!renderer_||!document_||(crowd_runs_.empty()&&document_->crowds.empty()))return;
    const auto selected=selected_crowd_id();
    if(selected.empty()&&crowd_runs_.empty())return;
    const auto state=renderer_->status();
    bool refresh=false;
    for(auto it=crowd_runs_.begin();it!=crowd_runs_.end();){
      const auto &id=it->first;auto &run=it->second;
      const auto config=snapshot_.crowds.find(id);
      if(run.generation!=snapshot_.generation||config==snapshot_.crowds.end()||config->second!=run.source||
         (state.generation==run.generation&&size_t(run.target)<state.target_world.size()&&state.target_world[run.target]!=run.world)){
        refresh=refresh||bool(run.preview);retire_crowd(run);it=crowd_runs_.erase(it);continue;
      }
      const auto value=run.session->display();
      if(value.done){
        if(!value.error.empty())statusBar()->showMessage(text(value.error),8000);
        if(value.frame){
          auto edit=history_edit(QStringLiteral("人群重力模拟"));config->second.settled=value.frame;
        }
        const bool rebind=id==selected;
        it=crowd_runs_.erase(it);refresh=true;
        if(rebind)bind_crowd();
        continue;
      }
      if(value.frame&&value.frame!=run.preview){run.preview=value.frame;refresh=true;}
      ++it;
    }
    if(refresh){snapshot_.revision=next_revision();renderer_->edit(submitted_snapshot());}
    if(selected.empty())return;
    const auto it=crowd_runs_.find(selected);
    const bool busy=it!=crowd_runs_.end();
    const auto &frame=busy&&it->second.preview?it->second.preview:snapshot_.crowds.at(selected).settled;
    const auto stats=state.crowds.find(selected);
    if(crowd_focus_&&!state.crowds_pending&&state.generation==snapshot_.generation&&state.applied_revision==snapshot_.revision){
      const auto [id,index]=*crowd_focus_;crowd_focus_.reset();
      if(id==selected&&stats!=state.crowds.end()&&index<stats->second.total&&
         size_t(selected_)<state.target_world.size()){
        const auto &world=state.target_world[selected_];
        const auto &c=snapshot_.crowds.at(id);
        const auto person=stats->second.person(c,crowd::Placement(c,world,project_.physics.ground_height),index);
        const float h=crowd::appearance(c,index).height;
        ir::Bounds box;
        for(int i=0;i<8;++i)box.add(world.point({person.center.x+h*(i&1?.4f:-.4f),
            person.center.y+h*(i&2?.4f:-.4f),person.center.z+h*(i&4?.4f:-.4f)}));
        renderer_->focus(box);
      }
    }
    crowd_panel_->status(state.crowds_pending||stats==state.crowds.end()?nullptr:&stats->second,busy,frame?frame->number:0);
  }
  void install_crowd_panel(QVBoxLayout *layout){
    crowd_panel_=new crowd::Panel;layout->addWidget(crowd_panel_);
    crowd_panel_->changed=[this](auto c){edit_crowd(std::move(c));};
    crowd_panel_->focus_person=[this](uint32_t index){crowd_focus_=std::pair{selected_crowd_id(),index};};
    crowd_panel_->start=[this]{start_crowd();};
    crowd_panel_->stop=[this]{if(auto it=crowd_runs_.find(selected_crowd_id());it!=crowd_runs_.end())it->second.session->stop();};
    crowd_panel_->reset=[this]{const auto id=selected_crowd_id();if(!id.empty())edit_crowd(snapshot_.crowds.at(id),true);};
  }
