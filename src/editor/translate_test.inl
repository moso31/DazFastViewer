  bool translate_test_=false;
  size_t translate_step_=0,translate_target_=0,translate_micro_=0;
  uint64_t translate_clay_=0,translate_session_=0;
  ir::Vec3 translate_original_{},translate_base_{};
  nlohmann::json translate_checks_=nlohmann::json::array();
  bool translate_gizmo_=false;
  std::vector<int> tg_targets_;
  int tg_phase_=0,tg_moves_=0;
  QPoint tg_start_,tg_offset_;
  double tg_time_=0;
  RenderStatus tg_before_;
  runtime::TransformValues tg_initial_;
  void translate_gizmo_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>300000){finish_test(false,"场景树拖动验证超时 "+std::to_string(tg_phase_));return;}
    if(!state.error.empty()||!state.edit_error.empty()){finish_test(false,state.error+state.edit_error);return;}
    if(loading_||!document_||state.generation!=document_->generation)return;
    const bool ready=state.applied_revision==snapshot_.revision&&state.presented_revision==snapshot_.revision&&
      state.presented_epoch==state.requested_epoch&&state.samples>=4&&!state.preview&&!state.skin_pending&&
      !state.crowds_pending&&!state.pose_restoring&&state.navigation_anchored;
    if(tg_targets_.empty()){
      if(!ready)return;
      int nearest=-1,micro=-1;double best=1e30;
      const auto v=state.camera.target;
      for(size_t i=0;i<snapshot_.values.size();++i){
        if(!growth_character(*document_,i)||state.bounds.at(i).empty||!snapshot_.values[i].visible)continue;
        if(snapshot_.values[i].micro_skin.enabled){micro=int(i);continue;}
        const auto p=state.bounds[i].center();
        const double d=std::hypot(p.x-v.x,p.y-v.y,p.z-v.z);
        if(d<best){best=d;nearest=int(i);}
      }
      if(micro<0||!state.adapter.micro_current_triangles){finish_test(false,"测试需要启用并已生成微观结构的角色");return;}
      if(nearest>=0)tg_targets_.push_back(nearest);
      tg_targets_.push_back(micro);
      translate_session_=state.sessions;
    }
    if(state.sessions!=translate_session_){finish_test(false,"拖动中重建了渲染会话");return;}
    if(translate_step_==tg_targets_.size()){finish_test(true);return;}
    const int target=tg_targets_[translate_step_];
    const auto hwnd=FindWindowExW(HWND(host_->winId()),nullptr,L"DfvCyclesBench",nullptr);
    auto mouse=[&](UINT msg,QPoint p){SendMessageW(hwnd,msg,msg==WM_LBUTTONUP?0:MK_LBUTTON,MAKELPARAM(p.x(),p.y()));};
    if(tg_phase_==0&&ready){
      choose(target);
      if(chrome->settings().tool!=GizmoTool::translate)
        chrome->findChild<QAction *>("GizmoTool"+QString::number(int(GizmoTool::translate)))->trigger();
      renderer_->gizmo(chrome->settings());tg_phase_=1;tg_time_=now();return;
    }
    if((tg_phase_==1||tg_phase_==2)&&now()-tg_time_>.2&&ready){
      if(!state.gizmo_available||state.selected_target!=target||state.selected_joint!=-1){
        finish_test(false,"未选中场景树顶层角色");return;
      }
      // 保留保存的机位。只有轴心在视口外时，才将相机移向该角色。
      const auto &shape=state.gizmo_shape;
      for(const auto &l:shape.lines)if(l.handle>=0&&l.handle<3){
        const QPoint p(qRound((l.a.x+l.b.x)*.5),qRound((l.a.y+l.b.y)*.5));
        if(p.x()<40||p.y()<40||p.x()>=state.width-40||p.y()>=state.height-40||shape.hit(float(p.x()),float(p.y()))!=l.handle)continue;
        const auto dx=p.x()-shape.center.x,dy=p.y()-shape.center.y;
        tg_offset_=std::abs(dx)>std::abs(dy)?QPoint(dx>0?2:-2,0):QPoint(0,dy>0?2:-2);
        tg_before_=state;tg_initial_=snapshot_.values[target].transform;
        tg_start_=p;tg_moves_=0;tg_time_=now();tg_phase_=3;mouse(WM_LBUTTONDOWN,p);return;
      }
      if(tg_phase_==2){finish_test(false,"平移手柄不可见");return;}
      const auto p=shape.pivot;
      renderer_->camera_view({p.x,p.y,p.z,std::max(.3f,state.bounds[target].extent()*.2f),state.camera.yaw,state.camera.pitch},state.camera.roll);
      tg_phase_=2;tg_time_=now();return;
    }
    if(tg_phase_==3&&now()-tg_time_>.08){
      if(tg_moves_<12){
        mouse(WM_MOUSEMOVE,tg_start_+tg_offset_*++tg_moves_);tg_time_=now();return;
      }
      if(!state.pose_dragging||!state.pose_gizmo){finish_test(false,"平移手柄未接管拖动");return;}
      mouse(WM_LBUTTONUP,tg_start_+tg_offset_*tg_moves_);tg_time_=now();tg_phase_=4;return;
    }
    if(tg_phase_==4&&snapshot_.revision!=tg_before_.applied_revision&&now()-tg_time_>.2){
      if(!state.pose_figure||state.pose_target!=target||snapshot_.values[target].transform==tg_initial_){
        finish_test(false,"手柄没有提交顶层角色位移");return;
      }
      history_move(false);tg_phase_=5;return;
    }
    if(tg_phase_==5&&ready){
      const auto material=state.gizmo_material_presentations-tg_before_.gizmo_material_presentations;
      const auto proxy=state.gizmo_clay_presentations-tg_before_.gizmo_clay_presentations;
      const auto clay=state.clay_presentations-tg_before_.clay_presentations;
      const auto geometry_updates=state.adapter.geometry_updates-tg_before_.adapter.geometry_updates;
      const bool restored=snapshot_.values[target].transform==tg_initial_&&!state.instance_transforms.empty()&&
        state.instance_transforms==tg_before_.instance_transforms&&state.mesh_hashes==tg_before_.mesh_hashes;
      translate_checks_.push_back({{"target",document_->catalog.targets[target].id},{"joint",state.pose_joint},
        {"material_frames",material},{"proxy_frames",proxy},{"clay_frames",clay},{"restored",restored},{"geometry_updates",geometry_updates},
        {"start_micro",tg_before_.adapter.micro_current_triangles},{"drag_micro",state.gizmo_micro},
        {"restored_micro",state.adapter.micro_current_triangles}});
      if(!restored||!material||proxy||clay||geometry_updates||state.gizmo_micro!=tg_before_.adapter.micro_current_triangles||
         state.adapter.micro_current_triangles!=tg_before_.adapter.micro_current_triangles){
        finish_test(false,"角色拖动或撤销期间发生白模回退、细分丢失或还原失败");return;
      }
      ++translate_step_;tg_phase_=0;
    }
  }
  void translate_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>300000){finish_test(false,"角色平移预览超时");return;}
    if(!state.error.empty()||!state.edit_error.empty()){finish_test(false,state.error+state.edit_error);return;}
    if(!document_||state.generation!=document_->generation)return;
    const bool full=state.presented_revision==snapshot_.revision&&state.presented_epoch==state.requested_epoch&&
      state.samples>=4&&!state.preview&&!state.skin_pending&&!state.crowds_pending;
    struct Step {int axis;double offset;};
    // 前六次模拟一次连续编辑。随后逐次写入，覆盖上一次提交尚未完成时的再编辑。
    constexpr Step steps[]={{0,.5},{0,1},{0,0},{1,.5},{1,1},{1,0},{2,.5},{2,1},{2,0}};
    if(!translate_step_){
      if(!full||!state.navigation_anchored)return;
      const auto &values=snapshot_.values;
      while(translate_target_<values.size()&&!values[translate_target_].micro_skin.enabled)++translate_target_;
      if(translate_target_==values.size()||!state.adapter.micro_current_triangles){
        finish_test(false,"需要当前机位带有微观细分的角色");return;
      }
      choose(int(translate_target_));
      const auto instance=document_->catalog.targets[translate_target_].instance;
      for(const auto &o:document_->loaded.objects)if(o.instance==instance){translate_base_=o.translation_cm;break;}
      translate_original_=values[translate_target_].transform.translation_cm;
      translate_micro_=state.adapter.micro_current_triangles;
      translate_session_=state.sessions;translate_clay_=state.clay_presentations;
      renderer_->interaction(true);
    }else{
      if(state.sessions!=translate_session_||state.clay_presentations!=translate_clay_){
        finish_test(false,"角色平移期间切换会话或显示白模");return;
      }
      if(translate_step_>std::size(steps)){
        if(!full)return;
        if(snapshot_.values[translate_target_].transform.translation_cm!=translate_original_||
           state.adapter.micro_current_triangles!=translate_micro_){finish_test(false,"平移复位后位置或细分未恢复");return;}
        std::ofstream(output_/"translate-check.json")<<nlohmann::json{
          {"target",document_->catalog.targets[translate_target_].id},{"checks",translate_checks_},
          {"micro_triangles",translate_micro_},{"clay_frames",state.clay_presentations-translate_clay_},
          {"restored",true}}.dump(2);
        finish_test(true);return;
      }
      if(state.transform_revision!=snapshot_.revision)return;
      if(state.transform_micro!=translate_micro_){finish_test(false,"平移期间丢失已有微观细分");return;}
      // 在第一次 Z 平移处等正式渲染接手，覆盖有实际位移的提交及停顿后的再次输入。
      if(translate_step_==7&&!full)return;
      translate_checks_.push_back({{"axis",steps[translate_step_-1].axis},{"revision",snapshot_.revision},
        {"triangles",state.transform_triangles},{"micro_triangles",state.transform_micro},
        {"settled_micro_triangles",translate_step_==7?state.adapter.micro_current_triangles:0}});
      if(translate_step_==6)renderer_->interaction(false);
      if(translate_step_==std::size(steps)){++translate_step_;return;}
    }
    const auto [axis,offset]=steps[translate_step_++];
    auto component=[axis](ir::Vec3 v){return double(axis==0?v.x:axis==1?v.y:v.z);};
    const auto before=snapshot_.revision;
    if(!parameters_->edit_control("transform/"+std::to_string(axis),component(translate_original_)+component(translate_base_)+offset)||
       snapshot_.revision==before)finish_test(false,"Translate 参数没有产生实际编辑");
  }
