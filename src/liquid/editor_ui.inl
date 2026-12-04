  liquid::Panel *liquid_panel_=nullptr;
  struct LiveLiquid {
    liquid::Session session;
    std::optional<liquid::System> recipe;
    std::shared_ptr<const ir::Mesh> submitted;
    uint64_t generation=0;
    bool dirty=false;
  };
  std::map<std::string,std::unique_ptr<LiveLiquid>> liquid_sessions_;
  std::function<void(const liquid::System &)> refresh_liquid_material_;
  const liquid::System *selected_liquid()const{
    if(!document_||selected_<0||size_t(selected_)>=document_->catalog.targets.size()||selected_joint_>=0)return nullptr;
    return liquid::find(*document_,snapshot_,document_->catalog.targets[selected_].id);
  }
  void bind_liquid(){
    if(!liquid_panel_)return;
    auto *system=selected_liquid();
    if(system)liquid_panel_->bind(system,liquid::collision_candidates(*document_,snapshot_));
    else liquid_panel_->bind(nullptr,{});
  }
  void create_liquid(){
    if(loading_)return;
    auto edit=history_edit(QStringLiteral("创建液体球"));
    const bool empty=!document_||document_->loaded.scene.instances.empty();
    auto next=document_?std::make_shared<Document>(*document_):std::make_shared<Document>();
    auto saved=document_?snapshot_:initial_snapshot(*next);
    liquid::System s;s.id="liquid-"+QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    if(project_.physics.ground)s.origin.z+=project_.physics.ground_height;
    liquid::install(*next,s);saved.values.resize(next->catalog.targets.size());
    next->generation=++generation_;saved.generation=next->generation;saved.revision=next_revision();next->loaded.scene.lights=saved.lights;
    parameters_->bind(nullptr,nullptr);document_=std::move(next);snapshot_=std::move(saved);
    rebuild_hierarchy();renderer_->set_document(document_,submitted_snapshot(),empty);choose(int(document_->catalog.targets.size()-1));
    if(empty&&project_.physics.ground){ir::Bounds fall;fall.add({-.14f,-.14f,project_.physics.ground_height});fall.add({.14f,.14f,s.origin.z+.05f});renderer_->frame(fall);}
    if(chrome&&chrome->settings().tool==GizmoTool::select)if(auto *move=chrome->findChild<QAction *>("GizmoTool1"))move->trigger();
    if(auto *dock=findChild<QDockWidget *>(QStringLiteral("对象属性与 Morph"))){dock->show();dock->raise();}
  }
  void run_liquid(const liquid::System &s,bool reset,int count){
    auto &entry=liquid_sessions_[s.id];if(!entry)entry=std::make_unique<LiveLiquid>();
    auto &live=*entry;if(!reset&&live.session.display().busy)return;
    if(reset)live.dirty=false;
    live.recipe=s;
    live.session.start(s,project_.physics,renderer_->liquid_inputs(snapshot_.generation,snapshot_.revision,s),count,reset);
  }
  void edit_liquid(liquid::System s){
    if(loading_||!document_)return;
    const auto *old=liquid::find(*document_,snapshot_,s.id);if(!old||*old==s)return;
    try{liquid::validate(s);}catch(const std::exception &e){statusBar()->showMessage(text(e.what()),8000);bind_liquid();return;}
    const bool physical=!liquid::same_history(*old,s);
    const bool restyle=old->smooth_surface!=s.smooth_surface;
    auto edit=history_edit(QStringLiteral("修改液体参数"));snapshot_.liquid_overrides[s.id]=s;send();
    if(!physical){
      if(auto it=liquid_sessions_.find(s.id);it!=liquid_sessions_.end())it->second->session.outlets(s);
      else if(restyle)run_liquid(s,true,0);
    }
    if(physical){
      auto it=liquid_sessions_.find(s.id);
      if(it!=liquid_sessions_.end())it->second->session.stop();
      if(it!=liquid_sessions_.end()&&it->second->session.display().frame)it->second->dirty=true;
      else run_liquid(s,true,0);
    }
    bind_liquid();if(refresh_liquid_material_)refresh_liquid_material_(s);
  }
  QWidget *liquid_material_widget(const std::string &id){
    const auto *s=document_?liquid::find(*document_,snapshot_,id):nullptr;if(!s)return nullptr;
    auto *group=new QGroupBox(QStringLiteral("液体物性"));group->setObjectName("LiquidMaterialProperties");
    auto fields=std::make_shared<liquid::PhysicalFields>(group,new QFormLayout(group),[this,id](const liquid::PhysicalFields::Update &update){
      if(document_)if(const auto *current=liquid::find(*document_,snapshot_,id)){auto updated=*current;update(updated);edit_liquid(std::move(updated));}
    });
    parameter_widgets::context(group)->wheel_selection();bind_widget_settings(group,id);fields->bind(*s);
    refresh_liquid_material_=[guard=QPointer<QWidget>(group),fields,id=s->id](const liquid::System &s){
      if(guard&&id==s.id){auto *settings=parameter_widgets::context(guard);settings->bind(settings->owner);fields->bind(s);}
    };
    return group;
  }
  void refresh_liquid_settings(const std::string &owner){
    const auto *s=liquid::find(*document_,snapshot_,owner);
    if(!s)return;
    if(selected_liquid()==s){parameter_widgets::context(liquid_panel_)->bind(owner);bind_liquid();}
    if(refresh_liquid_material_)refresh_liquid_material_(*s);
  }
  void liquid_tick(){
    if(!liquid_panel_||!document_)return;
    const auto *selected=selected_liquid();
    if(selected&&!liquid_sessions_.contains(selected->id))liquid_panel_->status(0,false,false,{});
    for(auto it=liquid_sessions_.begin();it!=liquid_sessions_.end();){
      const auto *s=liquid::find(*document_,snapshot_,it->first);
      if(!s){it=liquid_sessions_.erase(it);continue;}
      auto &live=*it->second;
      if(live.recipe&&live.recipe->smooth_surface!=s->smooth_surface){
        live.recipe->smooth_surface=s->smooth_surface;live.session.surface_style(s->smooth_surface);
      }
      auto d=live.session.display();
      if(!loading_&&live.recipe&&!liquid::same_history(*live.recipe,*s)&&!live.dirty){
        if(d.frame||d.busy){live.session.stop();live.dirty=true;}else run_liquid(*s,true,0);
      }else if(live.dirty&&live.recipe&&liquid::same_history(*live.recipe,*s))live.dirty=false;
      if(d.mesh&&(live.submitted!=d.mesh||live.generation!=snapshot_.generation)){
        renderer_->liquid_frame(snapshot_.generation,it->first,d.mesh);live.submitted=d.mesh;live.generation=snapshot_.generation;
      }
      if(selected&&selected->id==it->first)liquid_panel_->status(d.frame,d.busy,live.dirty||d.needs_reset,d.error);
      ++it;
    }
  }
