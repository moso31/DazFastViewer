  bool extension_test_=false;
  std::string extension_module_target_;
  bool global_age_test_=false;
  bool dufex_test_=false;
  nlohmann::json dufex_expected_;
  std::filesystem::path dufex_native_;
  runtime::TransformValues dufex_original_transform_;
  unsigned dufex_save_triggers_=0;
  void dufex_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>180000){finish_test(false,"DUFEX 界面验证超时");return;}
    if(!state.error.empty()||!state.edit_error.empty()||!state.resource_error.empty()){finish_test(false,state.error+state.edit_error+state.resource_error);return;}
    if(loading_||!document_||state.generation!=document_->generation||state.presented_revision!=snapshot_.revision||state.presented_epoch!=state.requested_epoch||state.samples<4)return;
    try{
      auto files=[this]{std::map<QString,std::pair<QByteArray,qint64>> result;const QDir dir(shutdown_directory_);
        for(const auto &name:dir.entryList({"temp*.dufex","temp*.dufex.png"},QDir::Files)){QFile file(dir.filePath(name));if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("无法检查自动保存队列");result[name]={file.readAll(),QFileInfo(file).lastModified().toMSecsSinceEpoch()};}return result;};
      if(test_stage_==0){
        if(document_->source_file.parent_path()!=output_||snapshot_.values.empty())throw std::runtime_error("验证需要输出目录内的测试场景");
        shutdown_directory_=QString::fromStdWString((output_/"autosave").wstring());const auto before=files();
        if(save_shutdown()||files()!=before)throw std::runtime_error("打开场景但未修改时不应自动保存");
        auto c=renderer_->input_camera();renderer_->camera_view({c.target.x+.1f,c.target.y,c.target.z,c.distance*.9f,c.yaw+.2f,c.pitch+.1f},2.91f);
        choose(-1);if(save_shutdown()||files()!=before)throw std::runtime_error("打开场景后仅导航或选择不应自动保存");
        choose(0);
        dufex_native_=document_->source_file;dufex_original_transform_=snapshot_.values[0].transform;snapshot_.values[0].transform.translation_cm.x+=12;
        send();++test_stage_;return;
      }
      if(test_stage_==1){
        extension_file_=extension_path(dufex_native_);auto *save=findChild<QAction *>("SaveScene");if(!save)throw std::runtime_error("缺少场景保存动作");
        connect(save,&QAction::triggered,this,[this]{++dufex_save_triggers_;});
        const auto viewport=FindWindowExW(HWND(host_->winId()),nullptr,L"DfvCyclesBench",nullptr);SetFocus(viewport);
        PostMessageW(viewport,WM_KEYDOWN,VK_CONTROL,1);PostMessageW(viewport,WM_KEYDOWN,'S',1);PostMessageW(viewport,WM_KEYDOWN,'S',1LL<<30);PostMessageW(viewport,WM_KEYUP,'S',1LL<<31);PostMessageW(viewport,WM_KEYUP,VK_CONTROL,1LL<<31);++test_stage_;return;
      }
      if(test_stage_==2){
        if(!dufex_save_triggers_)return;if(dufex_save_triggers_!=1)throw std::runtime_error("原生 Ctrl+S 重复触发保存");dufex_expected_=snapshot_json(*document_,snapshot_);
        const QImage png(QString::fromStdWString(extension_file_.wstring())+".png");if(png.size()!=QSize(256,256))throw std::runtime_error("保存未生成 256 平方缩略图");
        auto min=255,max=0;for(int y=0;y<png.height();++y)for(int x=0;x<png.width();++x){const auto v=qGray(png.pixel(x,y));min=std::min(min,v);max=std::max(max,v);}if(max-min<10)throw std::runtime_error("缩略图为空白");
        const auto before=files();if(save_shutdown()||files()!=before)throw std::runtime_error("手动保存后无修改不应自动保存");
        auto moved=*snapshot_.view;moved[0]+=.1f;moved[3]*=.9f;moved[4]+=.1f;renderer_->camera_view(moved);choose(-1);
        if(save_shutdown()||files()!=before)throw std::runtime_error("手动保存后仅导航或选择不应自动保存");
        const auto saved_transform=snapshot_.values[0].transform;
        // 拖动最后一次更新后立即关闭，截图期间还有一次同机位的输入发布。
        renderer_->interaction(true);snapshot_.values[0].transform.translation_cm.x+=1;send();
        QTimer::singleShot(0,this,[this,moved]{renderer_->camera_view(moved);});
        if(!save_shutdown())throw std::runtime_error("手动保存后新的场景修改没有自动保存");
        const QImage automatic(QDir(shutdown_directory_).filePath("temp.dufex.png"));if(automatic.size()!=QSize(256,256))throw std::runtime_error("关闭自动保存没有生成缩略图");
        min=255;max=0;for(int y=0;y<automatic.height();++y)for(int x=0;x<automatic.width();++x){const auto v=qGray(automatic.pixel(x,y));min=std::min(min,v);max=std::max(max,v);}if(max-min<10)throw std::runtime_error("自动保存截图为空白");
        if(!save_shutdown()||QImage(QDir(shutdown_directory_).filePath("temp0.dufex.png"))!=automatic)throw std::runtime_error("自动保存轮转没有保留对应截图");
        auto autosaved=load_scene_extension(output_/"autosave/temp.dufex",roots_,document_->generation);
        auto expected=snapshot_json(*document_,snapshot_);expected["view"]=moved;expected.erase("view_roll");
        if(snapshot_json(*autosaved.document,autosaved.snapshot)!=expected)throw std::runtime_error("自动保存未保留最新场景内容和视口");
        snapshot_.values[0].transform=saved_transform;send();const auto rotated=files();
        if(save_shutdown()||files()!=rotated)throw std::runtime_error("还原已保存内容后不应改动已有自动保存队列及截图");
        choose(0);const auto count=document_->loaded.scene.instances.size();duplicate_selection(false);
        if(document_->loaded.scene.instances.size()<=count||!save_shutdown())throw std::runtime_error("结构修改没有自动保存");
        if(QImage(QDir(shutdown_directory_).filePath("temp.dufex.png")).size()!=QSize(256,256))throw std::runtime_error("切换场景版本后立即关闭丢失了缩略图");
        history_move(false);const auto after_structure=files();
        if(document_->loaded.scene.instances.size()!=count||save_shutdown()||files()!=after_structure)throw std::runtime_error("撤销结构修改后不应自动保存");
        ++test_stage_;open_asset(extension_file_);return;
      }
      if(test_stage_==3){
        if(snapshot_json(*document_,snapshot_)!=dufex_expected_)throw std::runtime_error("界面保存重开参数不一致");
        const auto before=files();if(save_shutdown()||files()!=before)throw std::runtime_error("重新打开 DUFEX 后未修改不应自动保存");
        const auto c=renderer_->input_camera();const std::array<float,6> view={c.target.x,c.target.y,c.target.z,c.distance,c.yaw,c.pitch};if(!snapshot_.view||view!=*snapshot_.view||c.roll!=2.91f||snapshot_.view_roll!=c.roll)throw std::runtime_error("观察相机未恢复");
        snapshot_.values[0].transform.translation_cm.y+=7;send();++test_stage_;return;
      }
      if(test_stage_==4){
        QApplication::setActiveWindow(this);hierarchy_->setFocus(Qt::OtherFocusReason);
        QApplication::postEvent(hierarchy_,new QKeyEvent(QEvent::KeyPress,Qt::Key_S,Qt::ControlModifier));QApplication::postEvent(hierarchy_,new QKeyEvent(QEvent::KeyRelease,Qt::Key_S,Qt::ControlModifier));++test_stage_;return;
      }
      if(test_stage_==5){
        if(dufex_save_triggers_<2)return;if(dufex_save_triggers_!=2)throw std::runtime_error("Qt 面板 Ctrl+S 重复触发保存");dufex_expected_=snapshot_json(*document_,snapshot_);
        const auto before=files();if(save_shutdown()||files()!=before)throw std::runtime_error("再次手动保存未更新自动保存基准");++test_stage_;open_asset(extension_file_);return;
      }
      if(test_stage_==6){if(snapshot_json(*document_,snapshot_)!=dufex_expected_)throw std::runtime_error("Qt 面板快捷键保存没有写入最新修改");++test_stage_;load(dufex_native_);return;}
      if(snapshot_.values[0].transform!=dufex_original_transform_||snapshot_.view)throw std::runtime_error("打开原 DUF 错误套用了同名 DUFEX");
      const auto before=files();auto c=renderer_->input_camera();renderer_->camera_view({c.target.x,c.target.y+.1f,c.target.z,c.distance*.9f,c.yaw+.2f,c.pitch+.1f});
      if(save_shutdown()||files()!=before)throw std::runtime_error("切换到另一个场景后仅导航不应自动保存");
      choose(0);const auto source_values=snapshot_.values;const auto source_poses=snapshot_.poses;const auto source_count=document_->catalog.targets.size();
      convert_selected_prop(false);const auto prop=size_t(selected_);
      if(document_->catalog.targets.size()<=source_count||document_->catalog.targets[prop].prop_draft.empty())throw std::runtime_error("界面未创建待固定 Prop 副本");
      snapshot_.values[prop].transform.translation_cm.x+=25;send();convert_selected_prop(true);
      if(!document_->catalog.targets[prop].static_prop||!document_->catalog.targets[prop].prop_draft.empty())throw std::runtime_error("界面未完成 Prop 固定");
      for(size_t t=0;t<source_count;++t)if(snapshot_.values[t]!=source_values[t])throw std::runtime_error("Prop 转换影响原模型参数");
      if(snapshot_.poses!=source_poses)throw std::runtime_error("Prop 转换影响原角色姿势");
      history_move(false);if(document_->catalog.targets[prop].prop_draft.empty())throw std::runtime_error("撤销 Prop 固定未恢复可编辑副本");
      history_move(true);if(!document_->catalog.targets[prop].static_prop)throw std::runtime_error("重做 Prop 固定失败");
      history_move(false);history_move(false);if(document_->catalog.targets.size()!=source_count||save_shutdown()||files()!=before)throw std::runtime_error("撤销 Prop 副本后未恢复原场景保存状态");
      clear_scene();if(save_shutdown()||files()!=before)throw std::runtime_error("打开后新建的空场景被加入自动保存");
      history_move(false);if(save_shutdown()||files()!=before)throw std::runtime_error("撤销新建空场景丢失原场景保存基准");
      history_move(true);if(save_shutdown()||files()!=before)throw std::runtime_error("重做新建空场景被加入自动保存");
      std::ofstream(output_/"save-shortcut-check.json")<<nlohmann::json{{"native_ctrl_s",true},{"qt_panel_ctrl_s",true},{"save_triggers",dufex_save_triggers_},{"thumbnail",true},{"autosave_thumbnail",true},{"autosave_thumbnail_rotation",true},{"reopen_latest_changes",true},{"original_duf_unchanged",true},{"opened_unchanged_skips_autosave",true},{"saved_unchanged_skips_autosave",true},{"navigation_and_selection_skip_autosave",true},{"scene_changes_after_save_autosave",true},{"autosave_keeps_current_view",true},{"reverted_changes_skip_autosave",true},{"structural_changes_autosave",true},{"structural_undo_skips_autosave",true},{"resave_updates_baseline",true},{"scene_switch_resets_baseline",true},{"skipped_autosave_preserves_queue",true}}.dump(2);finish_test(true);
    }catch(const std::exception &e){finish_test(false,e.what());}
  }
  bool empty_test_=false;
  uint64_t empty_epoch_=0;
  void empty_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>60000){finish_test(false,"空场景刷新超时");return;}
    if(!document_||!document_->catalog.targets.empty()||!document_->loaded.scene.instances.empty()){finish_test(false,"默认场景并非空场景");return;}
    if(state.generation!=document_->generation||state.presented_revision!=snapshot_.revision||state.presented_epoch!=state.requested_epoch||state.frames==0||resize_at_)return;
    if(test_stage_==0){screen()->grabWindow(winId()).save(QString::fromStdWString((output_/"empty-initial.png").wstring()));move(pos()+QPoint(40,20));resize(width()-60,height()-40);empty_epoch_=state.requested_epoch;++test_stage_;return;}
    if(state.requested_epoch<=empty_epoch_||state.width!=viewport_size_.width()||state.height!=viewport_size_.height())return;
    screen()->grabWindow(winId()).save(QString::fromStdWString((output_/"empty-resized.png").wstring()));finish_test(true);
  }
  int extension_figure_=-1,extension_other_=-1,extension_prop_=-1;
  runtime::Properties extension_before_;
  nlohmann::json extension_expected_,extension_checks_=nlohmann::json::array();
  double extension_mass_=0;
  double extension_scale_before_=0;
  std::string extension_favorite_morph_;
  bool extension_favorite_added_=false;
  uint64_t extension_geometry_=0;
  uint64_t extension_measured_serial_=0;
  qint64 extension_measured_at_=0;
  size_t extension_instances_=0,extension_meshes_=0;
  void extension_tick(const RenderStatus &state) {
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>600000){finish_test(false,"生长界面验证超时");return;}
    if(!state.error.empty()||!state.edit_error.empty()||!state.resource_error.empty()){finish_test(false,state.error+state.edit_error+state.resource_error);return;}
    if(loading_||!document_||state.generation!=document_->generation||state.applied_revision!=snapshot_.revision||state.presented_revision!=snapshot_.revision||state.samples<4)return;
    auto check=[this](bool ok,const char *message){if(!ok)finish_test(false,message);return ok;};
    auto parameter_row=[this](const std::string &id)->QWidget *{
      auto *tree=parameters_->findChild<QTreeWidget *>("parameterRows");
      auto *scroll=findChild<QScrollArea *>("ObjectPropertiesScroll");
      for(int i=0;i<tree->topLevelItemCount();++i){
        auto *item=tree->topLevelItem(i);
        if(item->isHidden()||item->data(0,Qt::UserRole+1).toString()!=text(id))continue;
        tree->doItemsLayout();
        const auto point=tree->viewport()->mapTo(scroll->widget(),tree->visualItemRect(item).center());
        scroll->ensureVisible(point.x(),point.y(),0,50);
        return tree->itemWidget(item,0);
      }
      return nullptr;
    };
    auto scale_control=[&](){auto *row=parameter_row("transform/general_scale");return row?row->findChild<QDoubleSpinBox *>("valueSpin"):nullptr;};
    auto favorite_button=[&](const std::string &id){auto *row=parameter_row(id);return row?row->findChild<QToolButton *>("favoriteButton"):nullptr;};
    auto measured=[this](){
      if(measurement_displayed_!=measurement_serial_||!measurement_serial_||!measurements_.result().error.empty())return false;
      const auto now=QDateTime::currentMSecsSinceEpoch();if(extension_measured_serial_!=measurement_serial_){extension_measured_serial_=measurement_serial_;extension_measured_at_=now;return false;}
      return now-extension_measured_at_>=100; // 等待新增结果行完成布局与屏幕呈现后再截图。
    };
    auto screen_save=[this](const char *name){QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);repaint();screen()->grabWindow(winId()).save(QString::fromStdWString((output_/name).wstring()));};
    if(!extension_module_target_.empty()){
      if(test_stage_==0){
        for(size_t t=0;t<document_->catalog.targets.size();++t)if(document_->catalog.targets[t].label==extension_module_target_||document_->catalog.targets[t].id==extension_module_target_){extension_prop_=int(t);break;}
        if(!check(extension_prop_>=0,"找不到模块验证对象"))return;
        choose(extension_prop_);chrome->weight_action()->trigger();++test_stage_;return;
      }
      if(global_age_test_){
        const auto t=size_t(extension_prop_);
        const auto &morphs=document_->catalog.targets.at(t).morphs;
        const auto m=std::find_if(morphs.begin(),morphs.end(),[](const auto &m){return m.label=="Body Size"&&m.alias_morph<0&&m.visible;});
        if(!check(m!=morphs.end(),"全局调龄验证需要可见的 Body Size 参数"))return;
        const size_t index=size_t(m-morphs.begin());
        if(test_stage_==1){
          extension_before_=snapshot_.values.at(t);
          parameters_->query(QStringLiteral("Body Size"));parameters_->select_parameter(index);
        }
        auto *row=parameter_row(m->source+"#"+m->id);
        auto *spin=row?row->findChild<QDoubleSpinBox *>("valueSpin"):nullptr;
        if(!check(spin&&std::abs(spin->value()-snapshot_.values.at(t).morphs.at(index))<1e-6,"形体行没有显示最新调龄结果"))return;
        if(test_stage_==7){
          if(!check(snapshot_.values.at(t).extension.age==extension_before_.extension.age,"全局调龄往返未恢复年龄"))return;
          finish_test(true);return;
        }
        const bool up=test_stage_%2==1;
        const double age=snapshot_.values.at(t).extension.age;
        const auto *bound=&snapshot_.values.at(t);
        (up?chrome->age_up_action():chrome->age_down_action())->trigger();
        const auto &after=snapshot_.values.at(t);
        extension_checks_.push_back({{"age",after.extension.age},{"same_binding",bound==&after},{"message",statusBar()->currentMessage().toStdString()}});
        if(!check(bound==&after&&std::abs(after.extension.age-age-(up?1:-1))<1e-9,"全局调龄未生效或使参数面板绑定失效"))return;
        ++test_stage_;return;
      }
      const bool character=growth_character(*document_,size_t(extension_prop_));
      if(!check(snapshot_.values[extension_prop_].extension.kind==(character?runtime::ExtensionKind::growth:runtime::ExtensionKind::density),"重量模块与节点类型不一致"))return;
      if(!check(extension_panel_->findChild<QDoubleSpinBox *>("ObjectDensity")->isVisible()==!character&&extension_panel_->findChild<QDoubleSpinBox *>("GrowthAge")->isVisible()==character,"重量面板显示了错误参数集"))return;
      auto *overall=extension_panel_->findChild<QDoubleSpinBox *>("GrowthStrength");
      auto *fatness=extension_panel_->findChild<QDoubleSpinBox *>("GrowthFatness");
      auto *waist=extension_panel_->findChild<QDoubleSpinBox *>("GrowthWaistWidth");
      auto *full=extension_panel_->findChild<QDoubleSpinBox *>("GrowthFullness");
      auto *shoulder=extension_panel_->findChild<QDoubleSpinBox *>("GrowthShoulderWidth");
      const auto &shape=snapshot_.values[extension_prop_].extension;
      if(!check(overall&&overall->isVisible()==character&&overall->value()==shape.strength&&fatness&&fatness->isVisible()==character&&fatness->value()==shape.fatness&&
                waist&&full&&shoulder&&waist->isVisible()==character&&full->isVisible()==character&&shoulder->isVisible()==character&&
                waist->value()==shape.waist_offset&&full->value()==shape.fullness_offset&&shoulder->value()==shape.shoulder_offset,
                "体型、肥胖或局部偏移控件未正确绑定当前角色"))return;
      if(character){
        const int row=waist->mapTo(extension_panel_,QPoint{}).y();
        for(auto *offset:{waist,full,shoulder}){
          auto *input=offset->findChild<QLineEdit *>();
          if(!check(offset->mapTo(extension_panel_,QPoint{}).y()==row&&input&&
                    input->contentsRect().width()>=input->fontMetrics().horizontalAdvance("-0.125")+4,"生长面板的三个偏移应同排并完整显示负数"))return;
        }
      }
      const bool male=runtime::growth_male(document_->catalog.targets.at(size_t(extension_prop_)));
      auto *baby=extension_panel_->findChild<QCheckBox *>("GrowthBabyEnabled");
      if(male){
        const bool available=runtime::growth_baby_morph(document_->catalog.targets.at(size_t(extension_prop_)))!=nullptr;
        const bool checked=available&&snapshot_.values[extension_prop_].extension.baby_enabled;
        if(!check(baby&&baby->isEnabled()==available&&baby->isChecked()==checked&&extension_panel_->findChild<QWidget *>("GrowthBabyDetails")->isVisible()==checked,"男性面板与当前婴儿形态或衰减开关不一致"))return;
      }
      if(character){
        if(test_stage_!=1)return;
        ++test_stage_;
        if(shape.baby_enabled&&!shape.growth_disabled&&shape.age>=shape.baby_end&&baby&&baby->isEnabled()){
          const auto before=snapshot_.values[extension_prop_];
          for(bool enabled:{false,true}){
            baby->click();
            auto expected=before;expected.extension.baby_enabled=enabled;
            if(!check(baby->isChecked()==enabled&&snapshot_.values[extension_prop_]==expected,"衰减结束后切换婴儿期开关改变了角色"))return;
          }
          extension_checks_.push_back({{"check","baby-decay-end-toggle"},{"age",shape.age},{"shape_age",shape.shape_age()},{"weight",runtime::growth_baby_weight(shape)}});
        }
        const bool available=has_active_growth_genitalia(*document_,snapshot_,size_t(extension_prop_));
        bool inspected=false;QTimer inspect;inspect.setSingleShot(true);
        connect(&inspect,&QTimer::timeout,this,[&]{
          auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());if(!dialog)return;
          auto *toggle=dialog->findChild<QToolButton *>("GrowthCurveGenitalia");
          auto *child=dialog->findChild<QDoubleSpinBox *>("GrowthCurveGenitaliaChild");
          auto *adult=dialog->findChild<QDoubleSpinBox *>("GrowthCurveGenitaliaAdult");
          inspected=toggle&&child&&adult&&toggle->isEnabled()==available&&!child->isVisible()&&!adult->isVisible();
          if(inspected&&available){
            toggle->click();const auto &curve=snapshot_.values[extension_prop_].extension.curve;
            inspected=child->isVisible()&&adult->isVisible()&&std::abs(child->value()-curve.genitalia_child_scale)<1e-8&&std::abs(adult->value()-curve.genitalia_adult_scale)<1e-8;
            QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
            inspected=dialog->grab().save(QString::fromStdWString((output_/"growth-curve-genitalia.png").wstring()))&&inspected;
          }
          dialog->reject();
        });
        inspect.start(0);extension_panel_->findChild<QPushButton *>("GrowthCurveEdit")->click();
        if(!check(inspected,"当前角色的 Genitalia 曲线入口或端点错误"))return;
        extension_checks_.push_back({{"check","growth-curve-genitalia"},{"available",available}});
      }
      for(size_t t=0;t<snapshot_.values.size();++t)if(water::find(document_->waters,document_->catalog.targets[t].id)&&!check(!snapshot_.values[t].selectable,"旧存档水体仍可在视口选中"))return;
      extension_checks_.push_back({{"check","weight-module-assignment"},{"id",document_->catalog.targets[extension_prop_].id},{"character",character},{"male",male},{"baby_enabled_control",baby&&baby->isEnabled()},{"kind",int(shape.kind)},{"overall",shape.strength},{"fatness",fatness->value()},{"waist_offset",waist->value()},{"fullness_offset",full->value()},{"shoulder_offset",shoulder->value()}});
      screen_save("weight-module.png");finish_test(true);return;
    }
    if(test_stage_==0){
      for(size_t t=0;t<document_->catalog.targets.size();++t)if(growth_character(*document_,t)){if(extension_figure_<0)extension_figure_=int(t);else if(extension_other_<0)extension_other_=int(t);}else if(extension_prop_<0||document_->catalog.targets[t].label.starts_with("Rowboat"))extension_prop_=int(t);
      if(!check(extension_figure_>=0&&extension_other_>=0&&extension_prop_>=0,"测试需要两个角色和一个道具"))return;
      choose(extension_figure_);extension_before_=snapshot_.values[extension_figure_];chrome->weight_action()->trigger();
      if(!check(snapshot_.values[extension_figure_].morphs==extension_before_.morphs&&snapshot_.values[extension_figure_].transform.general_scale==extension_before_.transform.general_scale,"注册生长立即改变了外形"))return;
      extension_panel_->findChild<QDoubleSpinBox *>("GrowthAgeStep")->setValue(.25);extension_panel_->findChild<QDoubleSpinBox *>("GrowthStrength")->setValue(.375);extension_panel_->findChild<QDoubleSpinBox *>("GrowthSensitivity")->setValue(8);++test_stage_;return;
    }
    if(test_stage_==1){if(!measured())return;const auto r=measurements_.result().weight;if(!check(r.kg>0&&r.height_cm>0&&r.parts.size()==13,"角色测量未返回身高和部位重量"))return;
      extension_checks_.push_back({{"check","registration-and-background-measurement"},{"height_cm",r.height_cm},{"kg",r.kg},{"missing",r.missing_morphs}});
      screen_save("growth-initial.png");
      if(!check(parameters_->edit_control("transform/general_scale",90)&&scale_control(),"无法设置用于验证每年增长的 90% 初始 Scale"))return;
      extension_before_=snapshot_.values[extension_figure_];extension_scale_before_=scale_control()->value();
      extension_panel_->findChild<QDoubleSpinBox *>("GrowthAge")->stepUp();++test_stage_;return;
    }
    if(test_stage_==2){if(!check(snapshot_.values[extension_figure_].extension.age==extension_before_.extension.age+.25,"年龄步长未生效"))return;
      if(!check(scale_control()&&extension_scale_before_==90&&scale_control()->value()==92&&scale_control()->text()=="92","Scale 未精确显示 90 → 92"))return;
      extension_checks_.push_back({{"check","scale-decimal-increment"},{"before",extension_scale_before_},{"after",scale_control()->value()},{"text",scale_control()->text().toStdString()}});
      auto *age=extension_panel_->findChild<QDoubleSpinBox *>("GrowthAge");
      auto *keep=extension_panel_->findChild<QCheckBox *>("GrowthKeepShape");
      const auto before=snapshot_.values[extension_figure_];
      if(!check(keep&&!keep->isChecked(),"不变更体型未默认关闭"))return;
      keep->click();age->stepUp();
      const auto &held=snapshot_.values[extension_figure_];
      if(!check(held.extension.fixed_shape_age==before.extension.age&&held.morphs==before.morphs&&held.transform.translation_cm==before.transform.translation_cm&&
                std::abs(held.transform.general_scale-before.transform.general_scale*94/92)<1e-6,"固定体型时每年增长未仅调整整体缩放"))return;
      extension_checks_.push_back({{"check","keep-shape-annual-growth"},{"before",92},{"after",94}});
      age->stepDown();keep->click();
      age->stepDown();++test_stage_;return;}
    if(test_stage_==3){if(!measured())return;const auto &v=snapshot_.values[extension_figure_];if(!check(v.morphs==extension_before_.morphs&&std::abs(v.transform.general_scale-extension_before_.transform.general_scale)<1e-6&&std::abs(v.transform.translation_cm.y-extension_before_.transform.translation_cm.y)<1e-4,"真实角色年龄往返未恢复"))return;
      auto *fold=extension_panel_->findChild<QToolButton *>("ExtensionCollapse");fold->click();if(!check(!extension_panel_->findChild<QDoubleSpinBox *>("GrowthAge")->isVisible(),"扩展组未折叠"))return;fold->click();auto *morph=findChild<QToolButton *>("MorphCollapse");morph->click();if(!check(!parameters_->isVisible(),"Morph 未折叠"))return;morph->click();
      const auto revision=snapshot_.revision;auto *star=favorite_button("transform/general_scale");if(!check(star!=nullptr,"缺少缩放收藏按钮"))return;
      if(star->text()!=QStringLiteral("★"))star->click();star->click();
      if(!check(!snapshot_.values[extension_figure_].favorites->nodes.at("").at("transform/general_scale"),"取消收藏未写入场景"))return;
      const auto &morphs=document_->catalog.targets[extension_figure_].morphs;const auto found=std::find_if(morphs.begin(),morphs.end(),[](const auto &m){return m.label=="Body Size"&&m.alias_morph<0;});if(!check(found!=morphs.end(),"缺少测试 Morph"))return;
      extension_favorite_morph_=found->source+"#"+found->id;parameters_->query(QStringLiteral("Body Size"));parameters_->select_parameter(size_t(found-morphs.begin()));star=favorite_button(extension_favorite_morph_);if(!check(star!=nullptr,"缺少 Morph 收藏按钮"))return;
      extension_favorite_added_=star->text()!=QStringLiteral("★");star->click();parameters_->query({});if(!check(snapshot_.revision==revision,"收藏修改触发几何重算"))return;
      extension_checks_.push_back({{"check","fractional-age-roundtrip-and-collapse"},{"passed",true}});choose(extension_other_);chrome->weight_action()->trigger();
      const auto other=snapshot_.values[extension_other_];
      extension_panel_->findChild<QCheckBox *>("GrowthKeepShape")->click();
      extension_panel_->findChild<QCheckBox *>("GrowthCurveEnabled")->click();
      const auto &held=snapshot_.values[extension_other_];const auto &curve=held.extension.curve;
      const double expected=held.transform.general_scale*runtime::growth_curve_scale(curve,5)/runtime::growth_curve_scale(curve,other.extension.age);
      extension_panel_->findChild<QDoubleSpinBox *>("GrowthAge")->setValue(5);
      if(!check(curve.enabled&&held.extension.fixed_shape_age==other.extension.age&&held.morphs==other.morphs&&held.transform.translation_cm==other.transform.translation_cm&&
                std::abs(held.transform.general_scale-expected)<1e-6,"固定体型时生长曲线未仅调整整体缩放"))return;
      extension_checks_.push_back({{"check","keep-shape-growth-curve"},{"age",held.extension.age},{"shape_age",*held.extension.fixed_shape_age}});
      if(!check(snapshot_.values[extension_figure_].extension.age==extension_before_.extension.age&&snapshot_.values[extension_other_].extension.age==5,"不同角色生长参数串值"))return;
      extension_instances_=document_->loaded.scene.instances.size();extension_meshes_=document_->loaded.scene.meshes.size();
      extension_file_=output_/"review.dufex";save_extension();extension_expected_=snapshot_json(*document_,snapshot_);++test_stage_;load(extension_file_);return;
    }
    if(test_stage_==4){if(!check(snapshot_json(*document_,snapshot_)==extension_expected_,"真实场景保存重开参数不一致"))return;
      choose(extension_figure_);parameters_->query(QStringLiteral("Scale（%）"));auto *star=favorite_button("transform/general_scale");if(!check(star&&star->text()==QStringLiteral("☆"),"保存重开丢失取消收藏"))return;
      parameters_->query(QStringLiteral("Body Size"));star=favorite_button(extension_favorite_morph_);if(!check(star&&((star->text()==QStringLiteral("★"))==extension_favorite_added_),"保存重开丢失 Morph 收藏"))return;parameters_->query({});
      extension_checks_.push_back({{"check","favorite-add-remove-dufex-roundtrip"},{"passed",true}});
      if(!check(document_->loaded.scene.instances.size()==extension_instances_&&document_->loaded.scene.meshes.size()==extension_meshes_,"真实场景保存重开丢失几何"))return;
      extension_checks_.push_back({{"check","character-dufex-roundtrip-and-isolation"},{"passed",true},{"instances",extension_instances_},{"meshes",extension_meshes_}});
      choose(extension_prop_);chrome->weight_action()->trigger();const auto &native=document_->catalog.targets[extension_prop_].native_extension;const double density=native.kind==runtime::ExtensionKind::density?native.density:1000;
      if(!check(snapshot_.values[extension_prop_].extension.kind==runtime::ExtensionKind::density&&snapshot_.values[extension_prop_].extension.density==density,"道具密度未继承原生值或默认值"))return;extension_checks_.push_back({{"check","prop-density-module"},{"id",document_->catalog.targets[extension_prop_].id},{"density",density}});extension_panel_->findChild<QDoubleSpinBox *>("ObjectDensity")->setValue(7890);++test_stage_;return;
    }
    if(test_stage_==5){if(!measured())return;extension_mass_=measurements_.result().weight.kg;extension_geometry_=state.adapter.geometry_updates;if(!check(extension_mass_>0,"道具体积测量为零"))return;screen_save("object-weight.png");extension_panel_->findChild<QDoubleSpinBox *>("ObjectDensity")->setValue(3945);++test_stage_;return;}
    if(test_stage_==6){if(!measured())return;if(!check(std::abs(measurements_.result().weight.kg-extension_mass_*.5)<1e-8&&state.adapter.geometry_updates==extension_geometry_,"密度更改触发几何更新或重量未线性变化"))return;extension_checks_.push_back({{"check","density-multiplier-without-geometry-update"},{"kg",measurements_.result().weight.kg}});save_extension();extension_expected_=snapshot_json(*document_,snapshot_);++test_stage_;load(extension_file_);return;}
    if(test_stage_==7){if(!check(snapshot_json(*document_,snapshot_)==extension_expected_&&document_->loaded.scene.instances.size()==extension_instances_&&document_->loaded.scene.meshes.size()==extension_meshes_,"道具密度与场景参数或几何未恢复"))return;choose(extension_figure_);++test_stage_;return;}
    if(test_stage_==8){if(!measured())return;screen_save("growth-restored.png");extension_checks_.push_back({{"check","final-dufex-roundtrip"},{"passed",true}});extension_panel_->findChild<QToolButton *>("WeightDetails")->click();++test_stage_;return;}
    if(test_stage_==9){screen_save("growth-parts.png");extension_geometry_=state.adapter.geometry_updates;
      QTimer::singleShot(100,this,[this]{auto *dialog=QApplication::activeModalWidget();if(!dialog)return;auto *input=dialog->findChild<QLineEdit *>("MeasurementScale");if(!input)return;input->setText("2");screen()->grabWindow(winId()).save(QString::fromStdWString((output_/"measurement-units.png").wstring()));dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();});
      findChild<QAction *>("MeasurementUnits")->trigger();++test_stage_;return;
    }
    if(test_stage_==10){const auto &r=measurements_.result().weight;const auto label=extension_panel_->findChild<QLabel *>("WeightSummary")->text();
      if(!check(label.contains(text(runtime::measurement_height(r.height_cm,"2")))&&label.contains(text(runtime::measurement_mass(r.kg,"2")))&&state.adapter.geometry_updates==extension_geometry_,"全局倍率显示或几何缓存错误"))return;
      screen_save("growth-units-2x.png");extension_checks_.push_back({{"check","measurement-units-dialog-linear-cubic-no-geometry"},{"passed",true}});finish_test(true);
    }
  }
