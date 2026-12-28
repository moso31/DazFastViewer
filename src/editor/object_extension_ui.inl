  ExtensionPanel *extension_panel_=nullptr;
  MeasurementService measurements_;
  uint64_t measurement_serial_=0,measurement_generation_=0,measurement_revision_=0,measurement_displayed_=0;
  int measurement_target_=-1,extension_bound_=-1;
  std::optional<double> measured_character_kg_;
  QString measured_mass_error_;
  const Document *measurement_document_=nullptr;
  std::filesystem::path extension_file_;
  std::map<uint64_t,nlohmann::json> saved_scene_contents_;
  nlohmann::json scene_content(const Snapshot &snapshot) const {
    auto state=snapshot_json(*document_,snapshot);state.erase("view");state.erase("view_roll");
    // 资源操作记录覆盖穿戴、材质预设等结构修改；运行时文档副本和视口导航不算修改。
    return {{"scene",scene_identity_},{"operations",document_->operations},{"state",std::move(state)}};
  }
  bool saving_extension_=false;
  std::string measurement_scale_="1";
  void initialize_favorites() {
    if(!document_)return;
    for(size_t t=0;t<snapshot_.values.size();++t)parameters_->import_favorites(&document_->catalog.targets.at(t),snapshot_.values[t].favorites);
    parameters_->import_favorites(nullptr,snapshot_.control_favorites);
  }
  void measurement_units(){
    if(!edit_measurement_scale(this,measurement_scale_))return;
    extension_panel_->measurement_scale(measurement_scale_);
    if(!self_test_)QSettings().setValue("measurement/scale",text(measurement_scale_));
  }
  int extension_target() const {
    if(loading_||!document_||selected_<0||selected_light_>=0||hierarchy_->selectedItems().size()!=1)return -1;
    if(selected_water()||selected_cloud())return -1;
    const auto &t=document_->catalog.targets.at(size_t(selected_));const auto &mesh=document_->loaded.scene.meshes.at(document_->loaded.scene.instances.at(t.instance).mesh);
    return mesh.triangles.empty()&&mesh.polygons.empty()?-1:selected_;
  }
  // 历史按钮每 50 ms 刷新一次。只有编辑和加载会改变可生长角色，
  // 不要在处理鼠标消息的线程上反复展开场景层次和显隐关系。
  std::optional<std::pair<uint64_t,uint64_t>> age_binding_;
  void bind_global_age() {
    if(!chrome)return;
    if(loading_||!document_){age_binding_.reset();chrome->bind_global_age(false,false);return;}
    const auto key=std::pair{document_->generation,snapshot_.revision};
    if(age_binding_==key)return;
    const auto targets=global_growth_targets(*document_,snapshot_);
    const bool up=!targets.empty();
    const bool down=std::any_of(targets.begin(),targets.end(),[this](size_t t){return snapshot_.values[t].extension.age>0;});
    chrome->bind_global_age(up,down);
    age_binding_=key;
  }
  void bind_extension() {
    const int t=extension_target();if(chrome)chrome->weight_action()->setEnabled(t>=0);
    bind_global_age();
    if(!extension_panel_)return;extension_panel_->bind(t>=0?snapshot_.values.at(t).extension:runtime::ObjectExtension{},extension_bound_!=t,t>=0?&document_->catalog.targets.at(t):nullptr);extension_bound_=t;
  }
  void enable_extension() {
    auto edit=history_edit(QStringLiteral("添加生长或密度参数"));
    const int t=extension_target();if(t<0)return;auto &v=snapshot_.values.at(t);
    if(v.extension.kind==runtime::ExtensionKind::none||(v.extension.kind==runtime::ExtensionKind::growth&&!growth_character(*document_,size_t(t)))){v.extension={};v.extension.kind=growth_character(*document_,size_t(t))?runtime::ExtensionKind::growth:runtime::ExtensionKind::density;send();}
    bind_extension();extension_panel_->expand();auto *d=findChild<QDockWidget *>(QStringLiteral("对象属性与 Morph"));if(d){d->show();d->raise();}
  }
  struct HeightReference {
    std::weak_ptr<const Document> document;
    int target=-1;
    runtime::Properties body;
    std::vector<runtime::JointPose> pose;
    ir::Transform parent_frame;
    std::shared_ptr<GrowthCurveCalibration> calibration;
  } height_reference_;
  GrowthCurveSource prepare_growth_preview() {
    const int t=extension_target();if(t<0)return {};
    auto document=document_;auto source=submitted_snapshot();const auto state=renderer_->status();std::optional<ir::Transform> world;
    if(state.generation==document->generation&&state.applied_revision==source.revision&&size_t(t)<state.target_world.size())world=state.target_world[size_t(t)];
    const auto &target=document->catalog.targets[t];const auto &loaded=document->loaded.scene.instances[target.instance].transform;
    const auto local=runtime::parameter_transform(source.values[t].transform,target,loaded)*loaded;
    const auto parent=world&&*world!=local?*world*ir::inverse(local):ir::Transform{};
    auto body=source.values[t];body.extension.curve={};body.extension.age=0;body.transform.general_scale=1;
    const int skin=document->formulas.graphs[t].skin;const auto pose=skin>=0?source.poses.at(skin):std::vector<runtime::JointPose>{};
    auto &ref=height_reference_;
    if(ref.document.lock()!=document||ref.target!=t||ref.body!=body||ref.pose!=pose||ref.parent_frame!=parent)
      ref={document,t,std::move(body),pose,parent,std::make_shared<GrowthCurveCalibration>()};
    auto measure=make_object_measurement(document,size_t(t));
    return {[document=std::move(document),source=std::move(source),world,t,measure=std::move(measure)](const runtime::ObjectExtension &value,bool force_shape){
      const auto &before_shape=source.values[size_t(t)].extension;
      auto preview=source;preview.values[size_t(t)].extension.curve.enabled=false;edit_growth(*document,preview,size_t(t),value,force_shape||value.age!=before_shape.age||!value.same_body_controls(before_shape));auto preview_world=world;
      if(world){const auto &target=document->catalog.targets[size_t(t)];const auto &loaded=document->loaded.scene.instances[target.instance].transform;
        const auto before=runtime::parameter_transform(source.values[size_t(t)].transform,target,loaded)*loaded;
        const auto after=runtime::parameter_transform(preview.values[size_t(t)].transform,target,loaded)*loaded;
        preview_world=*world*ir::inverse(before)*after;
      }
      return measure(preview,preview_world);
    },ref.calibration};
  }
  void discard_pending_growth_morphs(size_t t,runtime::GrowthEditScope scope={}){
    if(pending_parameters_.empty())return;
    const auto &target=document_->catalog.targets[t];
    const auto &ext=snapshot_.values[t].extension;
    const bool whole=scope.whole_body();
    const auto *baby=whole?runtime::growth_baby_morph(target):nullptr;
    auto recipe=whole?runtime::growth_values(target,ext.shape_age(),ext.strength,ext.fatness):std::vector<runtime::GrowthValue>{};
    const auto body=runtime::growth_body_offsets(target,snapshot_.values[t],scope);
    recipe.insert(recipe.end(),body.begin(),body.end());
    std::erase_if(pending_parameters_,[&](const auto &pending){
      const auto &[target_id,morph_id]=pending.first;
      if(target_id!=target.id)return false;
      if(baby&&morph_id==baby->id)return true;
      const auto morph=std::find_if(target.morphs.begin(),target.morphs.end(),[&](const auto &m){return m.id==morph_id;});
      return morph!=target.morphs.end()&&std::any_of(recipe.begin(),recipe.end(),[&](const auto &v){return v.label==morph->label;});
    });
  }
  void change_extension(runtime::ObjectExtension next,bool shape,double step,const GrowthCurveSettings &curve_settings={}) {
    auto edit=history_edit(QStringLiteral("修改生长与密度参数"));
    const int t=extension_target();if(t<0)return;
    try {
      runtime::validate_extension(next);std::vector<std::string> missing;
      if(next.kind==runtime::ExtensionKind::growth&&(shape||step!=0||(next.curve.enabled&&!runtime::same_growth_scale(next.curve,snapshot_.values[size_t(t)].extension.curve)))){
        const bool update_morphs=updates_growth_morphs(snapshot_.values[t].extension,next,shape);
        const auto scope=step==0?runtime::growth_edit_scope(snapshot_.values[t].extension,next):runtime::GrowthEditScope{};
        missing=edit_growth(*document_,snapshot_,size_t(t),next,shape,step);
        if(update_morphs)discard_pending_growth_morphs(t,scope);
        apply_parameters_->setEnabled(!pending_parameters_.empty());
      }else snapshot_.values[t].extension=next;
      for(const auto &[key,value]:curve_settings)snapshot_.parameter_settings[document_->catalog.targets[size_t(t)].id][key]=value;
      send();bind_extension();
      // 只刷新已挂载行，年龄步进不重建数千项 Morph 目录。
      if(selected_joint_==-1){QSignalBlocker block(transform_[1]);transform_[1]->setValue(snapshot_.values[t].transform.translation_cm.y);}
      parameters_->refresh(0);
      if(!missing.empty()){QStringList names;for(const auto &m:missing)names<<text(m);statusBar()->showMessage(QStringLiteral("部分生长参数不可用：")+names.join(QStringLiteral("、")),10000);}
    }catch(const std::exception &e){bind_extension();statusBar()->showMessage(text(e.what()),8000);}
  }
  void multiply_extension(bool divide){
    auto edit=history_edit(divide?QStringLiteral("除以角色倍率"):QStringLiteral("乘以角色倍率"));const int t=extension_target();if(t<0)return;
    try{multiply_growth_scale(*document_,snapshot_,size_t(t),divide);send();parameters_->refresh(0);bind_extension();}
    catch(const std::exception &e){statusBar()->showMessage(text(e.what()),8000);}
  }
  void step_global_age(double delta){
    if(loading_||!document_)return;
    auto edit=history_edit(delta>0?QStringLiteral("全局年龄 +1"):QStringLiteral("全局年龄 -1"));
    try{
      const auto result=edit_global_age(*document_,snapshot_,delta);
      if(result.edited.empty()){bind_global_age();return;}
      for(const size_t t:result.edited)if(!snapshot_.values[t].extension.fixed_shape_age)discard_pending_growth_morphs(t);
      apply_parameters_->setEnabled(!pending_parameters_.empty());
      send();bind_extension();
      if(selected_>=0&&selected_light_<0&&std::find(result.edited.begin(),result.edited.end(),size_t(selected_))!=result.edited.end()){
        if(selected_joint_==-1){QSignalBlocker block(transform_[1]);transform_[1]->setValue(snapshot_.values[size_t(selected_)].transform.translation_cm.y);}
        parameters_->refresh(0);
      }
      if(!result.missing.empty()){
        QStringList details;
        for(const auto &[t,names]:result.missing){
          QStringList list;for(const auto &m:names)list<<text(m);
          const auto &target=document_->catalog.targets[t];
          details<<text(target.label.empty()?target.id:target.label)+QStringLiteral("：")+list.join(QStringLiteral("、"));
        }
        statusBar()->showMessage(QStringLiteral("部分生长参数不可用（%1）").arg(details.join(QStringLiteral("；"))),10000);
      }else statusBar()->showMessage(QStringLiteral("已调整 %1 个可见角色的年龄（%21）").arg(qulonglong(result.edited.size())).arg(delta>0?QStringLiteral("+"):QStringLiteral("-")),5000);
    }catch(const std::exception &e){bind_extension();statusBar()->showMessage(text(e.what()),8000);}
  }
  Snapshot weight_measurement_input(size_t target,bool follow) const {
    auto input=submitted_snapshot(false);auto &extension=input.values.at(target).extension;
    if(follow&&extension.kind==runtime::ExtensionKind::none)extension.kind=runtime::ExtensionKind::growth;
    return input;
  }
  void update_measurement() {
    const int t=extension_target();
    const bool follow=t>=0&&snapshot_.values[t].ragdoll.follow_weight&&growth_character(*document_,t);
    if(t<0||(snapshot_.values[t].extension.kind==runtime::ExtensionKind::none&&!follow)){
      if(measurement_target_>=0)measurements_.request(++measurement_serial_,{}, {},0);
      measurement_target_=-1;measured_character_kg_.reset();measured_mass_error_.clear();return;
    }
    if(measurement_document_!=document_.get()||measurement_generation_!=document_->generation||measurement_revision_!=snapshot_.revision||measurement_target_!=t){
      extension_panel_->pending();const auto state=renderer_->status();if(state.generation!=document_->generation||state.applied_revision!=snapshot_.revision||size_t(t)>=state.target_world.size())return;
      const bool object=snapshot_.values[t].extension.kind==runtime::ExtensionKind::density;if(object&&(state.weight_target!=t||!state.weight_positions))return;
      const bool different=measurement_document_!=document_.get()||measurement_target_!=t;
      measurement_document_=document_.get();measurement_generation_=document_->generation;measurement_revision_=snapshot_.revision;measurement_target_=t;
      extension_panel_->bind(snapshot_.values[t].extension,different,&document_->catalog.targets.at(t));extension_panel_->pending();
      measured_character_kg_.reset();measured_mass_error_.clear();
      measurements_.request(++measurement_serial_,document_,weight_measurement_input(t,follow),size_t(t),state.target_world[t],object?state.weight_positions:nullptr);
    }
    const auto result=measurements_.result();if(result.serial==measurement_serial_&&result.serial!=measurement_displayed_){
      measurement_displayed_=result.serial;extension_panel_->result(result.weight,result.error);
      measured_mass_error_=text(result.error);
      if(measured_mass_error_.isEmpty()){
        if(runtime::valid_body_mass(result.weight.kg))measured_character_kg_=result.weight.kg;
        else measured_mass_error_=QStringLiteral("测得体重超出布娃娃可用范围");
      }
    }
  }
  QImage scene_thumbnail(Snapshot &saved,bool automatic=false) {
    auto capture=renderer_->capture(saved.generation,saved.revision,automatic?CaptureLayer::shutdown_thumbnail:CaptureLayer::scene_thumbnail);
    QProgressDialog progress(QStringLiteral("正在等待当前视口，生成缩略图…"),automatic?QStringLiteral("跳过截图"):QStringLiteral("取消"),0,0,this);progress.setWindowModality(Qt::ApplicationModal);progress.setMinimumDuration(automatic?350:0);progress.setAutoClose(false);
    QEventLoop loop;QTimer poll;poll.setInterval(30);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(automatic?10:60);QString error;
    connect(&progress,&QProgressDialog::canceled,&loop,&QEventLoop::quit);
    connect(&poll,&QTimer::timeout,&loop,[&]{
      if(capture.wait_for(std::chrono::seconds(0))==std::future_status::ready){loop.quit();return;}
      const auto state=renderer_->status();
      const bool timeout=std::chrono::steady_clock::now()>=deadline;
      // 旧版本的资源或编辑错误可能在下一帧消失，不应提前放弃刚提交的新版本。
      if((!automatic||timeout)&&(!state.error.empty()||!state.edit_error.empty()||!state.resource_error.empty())){
        error=text(state.error+state.edit_error+state.resource_error);loop.quit();
      }else if(timeout){error=QStringLiteral("等待视口缩略图超时，请在场景显示完成后重试。");loop.quit();}
    });poll.start();loop.exec();poll.stop();progress.hide();
    if(progress.wasCanceled()){renderer_->cancel_capture();return {};}if(!error.isEmpty()){renderer_->cancel_capture();throw std::runtime_error(error.toUtf8().toStdString());}
    auto frame=capture.get();saved.view=frame.view;saved.view_roll=frame.roll;
    QImage pixels(frame.rgba.data(),frame.width,frame.height,QImage::Format_RGBA8888);return pixels.mirrored().scaled(256,256,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB888);
  }
  void save_extension(bool save_as=false) {
    if(loading_||saving_extension_||!document_)return;
    accept_pose_commit(renderer_->status());
    if(history_)history_->finish_gesture();
    initialize_favorites();
    auto path=extension_file_;if(path.empty()&&!document_->source_file.empty())path=extension_path(document_->source_file);
    if(save_as||path.empty()){const auto file=QFileDialog::getSaveFileName(this,QStringLiteral("保存场景修改"),QString::fromStdWString(path.wstring()),QStringLiteral("场景扩展 (*.dufex)"));if(file.isEmpty())return;path=file_path(file);if(path.extension().empty())path+=L".dufex";}
    saving_extension_=true;struct SavingGuard{bool &saving;~SavingGuard(){saving=false;}} guard{saving_extension_};
    try{
      apply_parameters();auto saved=snapshot_;saved.pose_pins=pose_pins_;
      const auto thumbnail=scene_thumbnail(saved);if(thumbnail.isNull())return;
      QSaveFile png(QString::fromStdWString(path.wstring())+".png");if(!png.open(QIODevice::WriteOnly)||!thumbnail.save(&png,"PNG"))throw std::runtime_error("场景缩略图写入失败，场景未保存");
      save_scene_extension(path,*document_,saved);if(!png.commit())throw std::runtime_error("场景已保存，但缩略图提交失败，请重新保存");
      snapshot_.view=saved.view;snapshot_.view_roll=saved.view_roll;extension_file_=path;
      saved_scene_contents_[scene_identity_]=scene_content(saved);
      if(history_)history_->mark_saved();checkpoint();if(!self_test_)browser_->saved_scene(QString::fromStdWString(path.wstring()));
      statusBar()->showMessage((legacy_scene_extension(*document_)?QStringLiteral("场景含城市 PCG，沿用旧版格式保存："):QStringLiteral("DUFEX v2 场景和缩略图已保存："))+QString::fromStdWString(path.wstring()),8000);
    }
    catch(const std::exception &e){renderer_->cancel_capture();if(self_test_)finish_test(false,e.what());else QMessageBox::warning(this,QStringLiteral("保存失败"),text(e.what()));}
  }
