  bool liquid_test_=false;
  int liquid_test_stage_=0;
  std::string liquid_test_id_;
  std::shared_ptr<const ir::Mesh> liquid_test_mesh_;
  std::optional<liquid::State> liquid_test_frozen_;
  void liquid_test_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>150000){finish_test(false,"液体视口操作超时，阶段 "+std::to_string(liquid_test_stage_));return;}
    if(loading_||!document_)return;
    auto check=[](bool value,const char *why){if(!value)throw std::runtime_error(why);};
    try{
      if(!state.error.empty()||!state.edit_error.empty())throw std::runtime_error(state.error+state.edit_error);
      if(liquid_test_stage_==0){findChild<QAction *>("CreateLiquid")->trigger();++liquid_test_stage_;return;}
      if(state.generation!=snapshot_.generation||state.applied_revision!=snapshot_.revision||state.preview)return;
      auto *s=selected_liquid();auto current=[&]{auto it=liquid_sessions_.find(liquid_test_id_);return it==liquid_sessions_.end()?liquid::Display{}:it->second->session.display();};
      auto d=current();if(!d.error.empty())throw std::runtime_error(d.error);
      auto click=[&](const char *id){liquid_panel_->findChild<QPushButton *>(id)->click();};
      switch(liquid_test_stage_){
        case 1:{
          check(s&&liquid_panel_->isVisible()&&chrome->settings().tool!=GizmoTool::select,"创建后选中或变换工具错误");
          const auto boxes=liquid_panel_->findChildren<QCheckBox *>();
          nlohmann::json names=nlohmann::json::object();
          for(QTreeWidgetItemIterator it(hierarchy_);*it;++it) {
            const int t=(*it)->data(0,Qt::UserRole).toInt();
            if(t<0||(*it)->data(0,Qt::UserRole+1).toInt()>=0)continue;
            const auto &target=document_->catalog.targets.at(size_t(t));
            const auto &instance=document_->loaded.scene.instances.at(target.instance);
            if(liquid::find(*document_,snapshot_,instance.id)||document_->loaded.scene.meshes.at(instance.mesh).triangles.empty())continue;
            auto box=std::find_if(boxes.begin(),boxes.end(),[&](auto *cb){return cb->property("collider").toString()==text(instance.id);});
            check(box!=boxes.end()&&(*box)->text()==(*it)->text(0).replace('&',"&&"),"液体碰撞名称与场景树不一致");
            names[instance.id]=(*it)->text(0).toStdString();
          }
          std::ofstream(output_/"liquid-collision-names.json")<<names.dump(2);
          liquid_test_id_=s->id;click("LiquidSimulate");break;}
        case 2:{
          if(d.busy||d.frame<20||state.adapter.topology_updates<1)return;
          check(s&&d.mesh&&d.mesh->material_slots==std::vector<std::string>{"液面"},"拓扑更新丢失液面槽");
          liquid_test_mesh_=d.mesh;auto chosen=materials_->selected_surfaces();check(chosen.size()==1,"动态更新后不能选中液面槽");
          auto *optical=materials_->findChild<QDoubleSpinBox *>("material/roughness");check(optical,"材质面板没有粗糙度");optical->setValue(.23);break;}
        case 3:{
          check(d.frame==20&&d.mesh==liquid_test_mesh_&&snapshot_.material_overrides.contains(liquid_test_id_+"/surface"),"着色改变求解帧");
          auto *group=materials_->findChild<QGroupBox *>("LiquidMaterialProperties");check(group,"液面缺少液体物性");
          auto *preset=group->findChild<QComboBox *>("LiquidMaterialPreset");check(preset,"材质面板缺少液体预设");
          preset->setCurrentText(QStringLiteral("蜂蜜"));break;}
        case 4:{
          auto *preset=liquid_panel_->findChild<QComboBox *>("LiquidMaterialPreset");
          check(s&&s->viscosity==8&&s->adhesion==5&&preset->currentText()==QStringLiteral("蜂蜜")&&liquid_sessions_.at(s->id)->dirty,"材质预设未同步到对象或提示重算");
          history_->undo();check(selected_liquid()&&selected_liquid()->viscosity==.001&&selected_liquid()->adhesion==0&&preset->currentText()==QStringLiteral("清水"),"液体预设未在一步内撤销");
          history_->redo();check(selected_liquid()&&selected_liquid()->viscosity==8&&preset->currentText()==QStringLiteral("蜂蜜"),"液体预设重做失败");
          click("LiquidReset");break;}
        case 5:{
          if(d.busy||d.frame!=0)return;
          auto *shape=liquid_panel_->findChild<QComboBox *>("LiquidShape");shape->setCurrentIndex(int(liquid::Shape::disk));break;}
        case 6:{
          if(d.busy||!d.mesh||!d.mesh->triangles.empty())return;
          auto preset=*s;preset.sources[0].use_flow=true;preset.sources[0].flow_ml_s=50;preset.sources[0].size={.012f,.012f,.01f};preset.frames=5;edit_liquid(preset);break;}
        case 7:{
          if(d.busy)return;click("LiquidSimulate");break;}
        case 8:{
          if(d.busy||d.frame!=5||d.mesh->triangles.empty())return;
          click("LiquidSimulate");break;}
        case 9:{
          if(d.busy||d.frame!=10)return;
          liquid_panel_->findChild<QComboBox *>("LiquidQuality")->setCurrentIndex(1);
          check(selected_liquid()->fast_preview&&liquid_sessions_.at(liquid_test_id_)->dirty,"切换预演未提示重算");click("LiquidReset");break;}
        case 10:{
          if(d.busy||d.frame!=0)return;click("LiquidSimulate");break;}
        case 11:{
          if(d.busy||d.frame!=5)return;
          check(s->fast_preview&&d.mesh&&!d.mesh->triangles.empty(),"预演未更新液面");
          liquid_test_mesh_=d.mesh;liquid_test_frozen_=liquid_sessions_.at(s->id)->session.checkpoint();
          liquid_panel_->findChild<QCheckBox *>("LiquidSmoothSurface")->click();break;}
        case 12:{
          if(d.busy||d.smooth_surface)return;
          check(s&&!s->smooth_surface&&d.frame==5&&!liquid_sessions_.at(s->id)->dirty&&d.mesh->positions!=liquid_test_mesh_->positions,"切换液面外观改变了定格或未更新渲染网格");
          const auto checkpoint=liquid_sessions_.at(s->id)->session.checkpoint();
          check(checkpoint&&liquid_test_frozen_&&checkpoint->particles==liquid_test_frozen_->particles&&checkpoint->emitters==liquid_test_frozen_->emitters,"切换定格液面改变了喷口余量或粒子状态");
          history_->undo();break;}
        case 13:{
          if(d.busy||!d.smooth_surface)return;
          check(s&&s->smooth_surface&&d.frame==5&&d.mesh->positions==liquid_test_mesh_->positions,"撤销液面外观没有恢复同一帧的网格");
          liquid_panel_->findChild<QComboBox *>("LiquidQuality")->setCurrentIndex(0);click("LiquidReset");break;}
        case 14:{
          if(d.busy||d.frame!=0)return;
          check(!s->fast_preview&&s->spacing==.005,"切回标准后原粒距丢失");
          click("LiquidSimulate");delete_selection();clear_scene();break;}
        case 15:{
          check(liquid_sessions_.empty()&&document_->liquids.empty(),"已删除液体仍有后台状态");
          finish_test(true);return;}
      }
      ++liquid_test_stage_;std::ofstream(output_/"liquid-ui-stage.json")<<nlohmann::json{{"stage",liquid_test_stage_},{"physics_frame",d.frame},{"topology_updates",state.adapter.topology_updates}}.dump();
    }catch(const std::exception &e){finish_test(false,e.what());}
  }
