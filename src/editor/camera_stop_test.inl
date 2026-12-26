  // 重放相机输入，分别测量原场景、添加人群和隐藏人群。只用相机邮箱，不移动系统指针。
  bool camera_stop_test_=false,camera_sweep_=false;
  struct CameraStopProbe {
    int phase=0,pass=0,step=0;
    double start=0,stop=0,idle=0;
    uint64_t epoch=0,preview_frame=0,last_epoch=0;
    double last_frame=0,max_gap=0;
    size_t moving_frames=0,moving_updates=0;
    AdapterStats before;
    nlohmann::json records=nlohmann::json::array();
  } camera_stop_;
  void camera_stop_tick(const RenderStatus &state) {
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>600000){finish_test(false,"视角停顿测试超时");return;}
    if(!state.error.empty()||!state.edit_error.empty()){finish_test(false,state.error+state.edit_error);return;}
    if(loading_||!document_||state.generation!=snapshot_.generation||state.applied_revision!=snapshot_.revision)return;
    auto &probe=camera_stop_;
    const bool full=state.frames&&!state.preview&&!state.crowds_pending&&state.presented_epoch==state.requested_epoch&&
      state.presented_revision==snapshot_.revision&&state.render_width==state.width&&state.render_height==state.height&&
      state.camera.epoch==renderer_->input_camera().epoch;
    constexpr const char *names[]={"original","visible","hidden"};
    constexpr const char *gestures[]={"orbit","pan","return","zoom"};
    const auto t=now();
    // 最后一轮把右键拖动和松开直接发给隔离桌面的原生视口，覆盖无延时松手路径。
    const auto host=FindWindowExW(reinterpret_cast<HWND>(host_->winId()),nullptr,L"DfvCyclesBench",nullptr);
    if(!host){finish_test(false,"找不到原生视口");return;}
    if(!probe.start){
      if(!full){probe.idle=0;return;}
      if(!probe.idle)probe.idle=t;
      if(t-probe.idle<.4)return;
      if(probe.pass==4){
        if(camera_sweep_){finish_test(true);return;}
        if(probe.phase==2){finish_test(true);return;}
        if(!probe.phase){
          create_crowd();
        }else set_visible(size_t(selected_),false);
        ++probe.phase;probe.pass=0;probe.idle=0;return;
      }
      if(probe.phase&&selected_crowd_id().empty()){finish_test(false,"测试人群创建失败");return;}
      if(probe.phase&&state.visible.at(document_->catalog.targets.at(selected_).instance)!=(probe.phase==1)){
        finish_test(false,"测试人群显隐状态不一致");return;
      }
      renderer_->trace(camera_sweep_?gestures[probe.pass]:names[probe.phase]);
      probe.start=t;probe.step=0;probe.stop=0;probe.preview_frame=state.last_preview_frame;
      probe.last_frame=t;probe.max_gap=0;probe.moving_frames=probe.moving_updates=0;
      probe.before=state.adapter;probe.last_epoch=probe.epoch=state.presented_epoch;
    }
    if(!probe.stop){
      // 同一视角的第二个采样不算作新的交互帧。
      if(camera_sweep_&&state.preview&&(state.navigation_visible||state.presented_epoch>probe.last_epoch)&&state.present_time>probe.last_frame){
        probe.last_epoch=state.presented_epoch;
        probe.max_gap=std::max(probe.max_gap,state.present_time-probe.last_frame);
        probe.last_frame=state.present_time;++probe.moving_frames;
      }
      if(t-probe.start<probe.step*.025)return;
      if(camera_sweep_){
        // 仅向测试窗口投递局部坐标，不抓取系统鼠标。
        const int dx=std::min(448,state.width-64);
        const int x=32+(probe.pass==2?dx:0),y=state.height/2;
        if(probe.pass<3){
          const bool pan=probe.pass==1;
          const int to=x+(probe.pass==2?-1:1)*dx*(probe.step+1)/64;
          if(!probe.step)SendMessageW(host,pan?WM_MBUTTONDOWN:WM_RBUTTONDOWN,pan?MK_MBUTTON:MK_RBUTTON,MAKELPARAM(x,y));
          SendMessageW(host,WM_MOUSEMOVE,pan?MK_MBUTTON:MK_RBUTTON,MAKELPARAM(to,y));
          if(probe.step==63)SendMessageW(host,pan?WM_MBUTTONUP:WM_RBUTTONUP,0,MAKELPARAM(to,y));
        }else{
          POINT point{x,y};ClientToScreen(host,&point);
          SendMessageW(host,WM_MOUSEWHEEL,MAKEWPARAM(0,-30),MAKELPARAM(point.x,point.y));
        }
        if(++probe.step<64)return;
        probe.moving_updates=state.adapter.geometry_updates-probe.before.geometry_updates;
        probe.max_gap=std::max(probe.max_gap,t-probe.last_frame);
        probe.stop=now();renderer_->trace("camera_stop");return;
      }
      if(probe.pass==3){
        if(!probe.step)SendMessageW(host,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(56,38));
        SendMessageW(host,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(54-2*probe.step,38));
        if(probe.step==15)SendMessageW(host,WM_RBUTTONUP,0,MAKELPARAM(24,38));
      }else renderer_->orbit(probe.pass==1?-2.f:2.f,0);
      if(++probe.step<16)return;
      probe.stop=now();renderer_->trace("camera_stop");return;
    }
    if(!full||state.presented_epoch<=probe.epoch||state.present_time<probe.stop||state.last_preview_frame<=probe.preview_frame)return;
    renderer_->trace("camera_full");
    probe.records.push_back({{"case",names[probe.phase]},{"pass",probe.pass},{"start",probe.start},{"stop",probe.stop},
      {"full",state.present_time},{"restore_ms",1000*(state.present_time-probe.stop)},{"distance",state.camera.distance},
      {"initial_epoch",probe.epoch},{"end_epoch",state.presented_epoch},{"origins",state.adapter.origin_updates-probe.before.origin_updates},
      {"geometry_updates",state.adapter.geometry_updates-probe.before.geometry_updates},{"scene_updates",state.adapter.scene_updates-probe.before.scene_updates}});
    if(camera_sweep_){
      auto &record=probe.records.back();record["case"]=gestures[probe.pass];
      record["moving_frames"]=probe.moving_frames;record["max_gap_ms"]=probe.max_gap*1000;
      record["moving_updates"]=probe.moving_updates;
    }
    std::ofstream(output_/"camera-stops.json")<<probe.records.dump(2);
    if(camera_sweep_&&!document_->crowds.empty()&&document_->waters.empty()&&
       (probe.moving_updates||probe.moving_frames<2)){
      finish_test(false,"持续导航未出帧或在移动期间提交了光追几何");return;
    }
    if(probe.phase&&document_->crowds.size()==1&&state.adapter.scene_updates!=probe.before.scene_updates){
      finish_test(false,"纯相机导航触发了全场景同步");return;
    }
    if(probe.phase==2&&document_->crowds.size()==1&&state.adapter.geometry_updates!=probe.before.geometry_updates){
      finish_test(false,"隐藏的人群触发了几何更新");return;
    }
    ++probe.pass;probe.start=probe.idle=0;
  }
