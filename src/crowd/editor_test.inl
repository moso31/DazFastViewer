  bool crowd_test_=false;
  std::string crowd_test_id_;
  nlohmann::json crowd_checks_;
  std::future<ViewportCapture> crowd_capture_;
  std::pair<double,double> crowd_light_reference_;
  double crowd_color_reference_=0;
  AdapterStats crowd_before_move_;
  double crowd_move_start_=0;
  // 独立测试桌面上抓取窗口不一定包含 OpenGL 子窗口，直接读取已呈现的渲染帧。
  QImage crowd_test_image(CaptureLayer layer=CaptureLayer::scene_thumbnail){
    if(!crowd_capture_.valid()){crowd_capture_=renderer_->capture(snapshot_.generation,snapshot_.revision,layer);return {};}
    if(crowd_capture_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return {};
    const auto result=crowd_capture_.get();
    const QImage image(result.rgba.data(),result.width,result.height,QImage::Format_RGBA8888);
    return image.mirrored();
  }
  double crowd_last_tick_=0,crowd_max_gap_=0;
  int crowd_ui_ticks_=0,crowd_pending_ticks_=0;
  void crowd_test_tick(const RenderStatus &state){
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>180000){finish_test(false,"人群视口验收超时");return;}
    if(loading_||!document_)return;
    if(test_stage_==17){
      const auto t=now();
      if(crowd_last_tick_)crowd_max_gap_=std::max(crowd_max_gap_,t-crowd_last_tick_);
      crowd_last_tick_=t;++crowd_ui_ticks_;
      if(state.crowds_pending)++crowd_pending_ticks_;
    }
    try{
      auto check=[](bool value,const char *message){if(!value)throw std::runtime_error(message);};
      if(!state.error.empty()||!state.edit_error.empty())throw std::runtime_error(state.error+state.edit_error);
      if(!test_stage_){
        findChild<QAction *>("CreateCrowd")->trigger();test_stage_=-1;return;
      }
      if(test_stage_==-1){
        crowd_test_id_=selected_crowd_id();
        check(!crowd_test_id_.empty()&&crowd_panel_->isVisible(),"人群创建、选中或属性面板异常");test_stage_=1;return;
      }
      if(state.generation!=snapshot_.generation||state.applied_revision!=snapshot_.revision||!state.crowds.contains(crowd_test_id_))return;
      const auto stats=state.crowds.at(crowd_test_id_);
      const auto navigation=[&](bool begin){
        const auto host=FindWindowExW(reinterpret_cast<HWND>(host_->winId()),nullptr,L"DfvCyclesBench",nullptr);
        check(host!=nullptr,"找不到人群预览视口");
        SendMessageW(host,begin?WM_RBUTTONDOWN:WM_RBUTTONUP,begin?MK_RBUTTON:0,MAKELPARAM(56,38));
      };
      const auto overhead=[&](float distance){
        crowd_move_start_=now();
        renderer_->camera_view({0,0,project_.physics.ground_height,distance,0,1.53f});
      };
      if(test_stage_==32){
        if(!state.preview||!stats.preview||state.presented_epoch<state.requested_epoch||
           state.camera.epoch!=renderer_->input_camera().epoch)return;
        check(stats.detailed+stats.medium>0&&stats.triangles<=40960,"近景导航只剩远景轮廓或超出预览预算");
        const auto image=crowd_test_image(CaptureLayer::crowd_preview);if(image.isNull())return;
        check(image.save(QString::fromStdWString((output_/"close-preview.png").wstring())),"近景预览保存失败");
        crowd_checks_["preview_3d"]=stats.medium+stats.detailed;
        navigation(false);++test_stage_;return;
      }
      if(test_stage_>=24&&test_stage_<=26){
        const bool refreshed=test_stage_==26;
        if(!state.preview||state.camera.epoch!=renderer_->input_camera().epoch||
           state.presented_epoch<state.requested_epoch||state.present_time<crowd_move_start_||
           (refreshed&&(!stats.preview||state.crowd_preview_epoch!=state.camera.epoch)))return;
        check(state.camera.navigating&&state.crowds_pending,"人群预览提前退出");
        check(state.adapter.scene_updates==crowd_before_move_.scene_updates,"人群导航重建了整个场景");
        if(refreshed)check(stats.drawn<=8192&&stats.triangles<=40960&&!stats.detailed&&!stats.medium,"导航低模超出预算");
        check(state.adapter.geometry_updates==crowd_before_move_.geometry_updates,"移动时更新了光追人群几何");
        if(test_stage_==24)check(!stats.preview,"小幅拉远重建了人群");
        auto &record=crowd_checks_["navigation"][refreshed?"continuous":test_stage_==24?"first":"jump"];
        if(!record.contains("ms"))record["ms"]=(state.present_time-crowd_move_start_)*1000;
        const auto image=crowd_test_image(CaptureLayer::crowd_preview);if(image.isNull())return;
        const auto file=refreshed?"preview-continuous.png":test_stage_==24?"preview-first.png":"preview-jump.png";
        check(image.save(QString::fromStdWString((output_/file).wstring())),"人群预览保存失败");
        // 只测前一帧没有显示过的四条窄边。跨一个预览像素比较颜色，排除纯色背景。
        const int w=image.width(),h=image.height();
        int total[4]{},changed[4]{},warm[4]{};
        for(int y=4;y<h-4;++y)for(int x=4;x<w-4;++x){
          int edge=x<w*.05?0:x>w*.95?1:y<h*.05?2:y>h*.95?3:-1;
          if(edge<0)continue;
          const auto a=image.pixel(x,y),b=image.pixel(x+4,y);
          ++total[edge];
          if(qRed(a)>qBlue(a)+8)++warm[edge];
          if(std::abs(qRed(a)-qRed(b))+std::abs(qGreen(a)-qGreen(b))+std::abs(qBlue(a)-qBlue(b))>16)++changed[edge];
        }
        record["triangles"]=stats.triangles;
        record["geometry_updates"]=state.adapter.geometry_updates-crowd_before_move_.geometry_updates;
        for(int k=0;k<4;++k){
          const double ratio=double(changed[k])/std::max(1,total[k]);
          record["edge_detail"].push_back(ratio);
          const double color=double(warm[k])/std::max(1,total[k]);
          record["edge_warm"].push_back(color);
          check(ratio>.04,"拉远时新露出的视口边缘缺少人群");
          check(color>.02,"预留人群背光发黑，边缘缺少暖色衣服或肤色");
        }
        if(test_stage_==24){
          overhead(120);
          crowd_capture_=renderer_->capture(snapshot_.generation,snapshot_.revision,CaptureLayer::crowd_preview);
        }else if(refreshed)navigation(false);
        else overhead(240); // 超过原视角四倍的预留范围，四侧都必须显示临时补点。
        ++test_stage_;return;
      }
      if(state.preview||state.crowds_pending)return;
      auto c=snapshot_.crowds.at(crowd_test_id_);
      auto click=[&](const char *name){crowd_panel_->findChild<QPushButton *>(name)->click();};
      const std::array<double,4> scales{1,.1,10,10000};
      const std::array<float,6> close_view{0,0,project_.physics.ground_height+.009f,.032f,.42f,.18f};
      auto capture=[&](const char *file){
        if(state.presented_epoch<state.requested_epoch||state.samples<32||state.camera.epoch!=renderer_->input_camera().epoch)return false;
        const auto image=crowd_test_image();if(image.isNull())return false;
        check(image.save(QString::fromStdWString((output_/file).wstring())),"人群画面保存失败");
        if(test_stage_==19||test_stage_==22){
          const auto bg=image.pixel(1,1);
          size_t colored=0;
          for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
            const auto pixel=image.pixel(x,y);
            const int r=qRed(pixel),g=qGreen(pixel),b=qBlue(pixel);
            if(std::abs(r-qRed(bg))+std::abs(g-qGreen(bg))+std::abs(b-qBlue(bg))<22)continue;
            if(std::max({r,g,b})-std::min({r,g,b})>12)++colored;
          }
          const double ratio=double(colored)/(image.width()*image.height());
          crowd_checks_["palette"].push_back({{"file",file},{"color_fraction",ratio},{"triangles",stats.triangles}});
          if(test_stage_==19)crowd_color_reference_=ratio;
          check(ratio>.1&&std::abs(ratio-crowd_color_reference_)<.04,"密集人群特写的材质颜色异常");
        }
        if(test_stage_>=7&&test_stage_<=11){
          // 用相同取景和方向光对比人像覆盖率及显示亮度，过滤背景和抗锯齿边缘。
          const auto bg=image.pixel(1,1);
          double pixels=0,gray=0;
          for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
            const auto rgb=image.pixel(x,y);
            if(std::abs(qRed(rgb)-qRed(bg))+std::abs(qGreen(rgb)-qGreen(bg))+std::abs(qBlue(rgb)-qBlue(bg))<22)continue;
            ++pixels;gray+=qGray(rgb);
          }
          const double area=pixels/(image.width()*image.height());
          const double level=gray/std::max(1.,pixels);
          crowd_checks_["lighting"].push_back({{"file",file},{"coverage",area},{"mean_gray",level},{"triangles",stats.triangles}});
          check(area>.015&&area<.65&&level>5&&level<245,"人物缺失、裁切或曝光异常");
          if(test_stage_==7)crowd_light_reference_={area,level};
          if(test_stage_<11){
            check(std::abs(area/crowd_light_reference_.first-1)<.06,"不同倍率的投影轮廓不一致");
            check(std::abs(level/crowd_light_reference_.second-1)<.10,"不同倍率的受光亮度不一致");
          }else check(level<crowd_light_reference_.second*.8,"关闭方向光后人像亮度未降低");
        }
        return true;
      };
      switch(test_stage_){
        case 1:
          check(stats.drawn==crowd::count(c)&&stats.triangles,"人群未进入视口");
          if(!capture("crowd.png"))return;
          crowd_checks_["default_count"]=stats.total;
          c.mask=crowd::make_mask("black",1,1,{0});edit_crowd(c);break;
        case 2:
          check(!stats.drawn&&!stats.triangles,"全黑遮罩未清空");
          c.mask=crowd::make_mask("stripes",3,1,{255,0,128});c.height=6;c.steps=30;edit_crowd(c);break;
        case 3:
          check(stats.total==crowd::count(c)&&stats.drawn,"遮罩重建失败");click("CrowdStart");
          check(crowd_runs_.contains(crowd_test_id_),"未启动模拟");break;
        case 4:{
          if(crowd_runs_.contains(crowd_test_id_))return;
          check(c.settled&&c.settled->number==30,"人群未定格");
          if(!capture("pile.png"))return;
          const auto file=output_/"crowd.dufex";
          save_scene_extension(file,*document_,snapshot_);
          auto restored=load_scene_extension(file,roots_,generation_+1);
          check(restored.snapshot.crowds.at(crowd_test_id_).settled->people==c.settled->people,"定格重开不一致");
          history_->undo();check(!snapshot_.crowds.at(crowd_test_id_).settled,"模拟撤销失败");
          history_->redo();check(bool(snapshot_.crowds.at(crowd_test_id_).settled),"模拟重做失败");
          click("CrowdReset");check(!snapshot_.crowds.at(crowd_test_id_).settled,"重置失败");
          c.mask.reset();c.width=c.depth=500;c.height=4;c.density=2;c.limit=crowd::max_simulated;c.steps=1;
          edit_crowd(c);
          save_scene_extension(output_/"million.dufex",*document_,snapshot_);
          renderer_->frame(crowd::bounds(c,{}));break;}
        case 5:
          if(state.presented_epoch<state.requested_epoch||!stats.drawn)return;
          check(stats.total==crowd::max_simulated&&stats.drawn<=size_t(c.draw_limit),"百万级人数或绘制预算错误");
          click("CrowdStart");break;
        case 6:
          if(crowd_runs_.contains(crowd_test_id_)||state.presented_epoch<state.requested_epoch)return;
          check(c.settled&&c.settled->people.size()==crowd::max_simulated,"百万级模拟失败");
          if(!capture("million.png"))return;
          crowd_checks_["people"]=stats.total;crowd_checks_["drawn"]=stats.drawn;crowd_checks_["triangles"]=stats.triangles;
          c=crowd::Config{};c.limit=1;c.children=false;edit_crowd(c);
          click("CrowdFocusMember");break;
        case 7:case 8:case 9:case 10:{
          if(crowd_focus_||state.camera.epoch!=renderer_->input_camera().epoch)return;
          const auto index=size_t(test_stage_-7);
          const auto h=crowd::appearance(c,0).height;
          check(stats.total==1&&std::abs(c.scale(0)-scales[index])<1.e-6,"人物倍率未生效");
          check(state.camera.distance>h&&state.camera.distance<3*h,"人物定位距离错误");
          if(document_->crowds.at(crowd_test_id_)->available())check(stats.detailed==1,"人物缩放导致近景模板丢失");
          crowd_checks_["library"]=document_->crowds.at(crowd_test_id_)->available();
          const auto file="scale-"+QString::number(scales[index]).toStdString()+".png";
          if(!capture(file.c_str()))return;
          auto saved=snapshot_;const auto &camera=state.camera;
          saved.view={camera.target.x,camera.target.y,camera.target.z,camera.distance,camera.yaw,camera.pitch};
          save_scene_extension(output_/(file.substr(0,file.size()-4)+".dufex"),*document_,saved);
          if(index+1<scales.size()){
            auto *spin=crowd_panel_->findChild<QDoubleSpinBox *>(index==0?"CrowdPersonScale":"CrowdMemberScale");
            spin->setValue(scales[index+1]);click("CrowdFocusMember");
          }else{
            auto light=std::find_if(snapshot_.lights.begin(),snapshot_.lights.end(),[this](const auto &l){return l.id==crowd_test_id_+"/sun";});
            if(light==snapshot_.lights.end()){finish_test(true);return;}
            light->power={};send();
          }
          break;}
        case 11:
          if(!capture("scale-10000-ambient.png"))return;
          for(auto &light:snapshot_.lights)if(light.id==crowd_test_id_+"/sun")light.power={2.5f,2.3f,2.1f};
          c=crowd::Config{};c.width=24;c.depth=18;c.density=2.3;edit_crowd(c);
          renderer_->camera_view({0,0,1,34,0,1.19f});
          click("CrowdMaskClusters");break;
        case 12:case 13:case 14:case 15:{
          const char *patterns[]={"clusters","noise","circle","rounded"};
          const char *buttons[]={"CrowdMaskClusters","CrowdMaskNoise","CrowdMaskCircle","CrowdMaskRounded"};
          const int index=test_stage_-12;
          const auto name=std::string("mask-")+patterns[index];
          check(c.mask&&stats.total==crowd::count(c)&&stats.drawn>0,"预设遮罩未生成有效人群");
          if(!capture((name+"-render.png").c_str()))return;
          const auto &m=*c.mask;
          const QImage image(m.pixels.data(),m.width,m.height,m.width,QImage::Format_Grayscale8);
          check(image.save(QString::fromStdWString((output_/(name+".png")).wstring())),"遮罩图保存失败");
          auto saved=snapshot_;const auto &camera=state.camera;
          saved.view={camera.target.x,camera.target.y,camera.target.z,camera.distance,camera.yaw,camera.pitch};
          save_scene_extension(output_/(name+".dufex"),*document_,saved);
          crowd_checks_["masks"][name]=stats.total;
          if(index!=3){click(buttons[index+1]);break;}
          c.mask.reset();c.width=600;c.depth=500;c.height=1000;c.limit=crowd::max_people;
          c.project_ground=true;c.density=.5;edit_crowd(c);
          renderer_->camera_view({0,0,project_.physics.ground_height,820,0,1.52f});break;}
        case 16:{
          if(state.camera.epoch!=renderer_->input_camera().epoch)return;
          check(stats.total==150000&&stats.marks>0&&stats.drawn<=size_t(c.draw_limit),"远景分散覆盖异常");
          if(!capture("planar-150k.png"))return;
          crowd_checks_["planar_marks"]=stats.marks;
          c.width=50000;c.depth=25000;c.procedural=true;c.density=6;c.frequency=8.5;
          edit_crowd(c);renderer_->camera_view({0,0,project_.physics.ground_height,66500,0,1.42f});
          crowd_last_tick_=now();break;}
        case 17:{
          if(state.camera.epoch!=renderer_->input_camera().epoch)return;
          check(stats.total==crowd::max_people&&stats.layout&&!stats.frame&&stats.drawn&&
                stats.sampled<=200000&&stats.triangles<=600000,"十亿级视口未使用空间分块");
          if(!capture("billion-noise.png"))return;
          check(crowd_pending_ticks_>0,"十亿人群准备期间界面没有处理定时事件");
          crowd_checks_["billion"]={{"total",stats.total},{"sampled",stats.sampled},{"drawn",stats.drawn},{"pending_ticks",crowd_pending_ticks_},
            {"marks",stats.marks},{"triangles",stats.triangles},{"ui_ticks",crowd_ui_ticks_},{"max_tick_ms",crowd_max_gap_*1000}};
          auto saved=snapshot_;const auto &camera=state.camera;
          saved.view={camera.target.x,camera.target.y,camera.target.z,camera.distance,camera.yaw,camera.pitch};
          const auto file=output_/"billion-noise.dufex";save_scene_extension(file,*document_,saved);
          const auto reopened=load_scene_extension(file,roots_,generation_+1);
          check(reopened.snapshot.crowds.at(crowd_test_id_)==c&&std::filesystem::file_size(file)<100000,
                "十亿人群重开不一致或意外保存逐人数据");
          crowd_panel_->select_person(crowd::max_people-1);click("CrowdFocusMember");break;}
        case 18:
          if(crowd_focus_||state.camera.epoch!=renderer_->input_camera().epoch)return;
          check(stats.total==crowd::max_people&&stats.drawn>0&&stats.sampled<10000&&state.camera.distance<10,
                "无法定位第十亿个人");
          if(!capture("billion-close.png"))return;
          crowd_checks_["billion"]["close_sampled"]=stats.sampled;
          c.width=c.depth=300;c.frequency=6;c.threshold=.1;c.edge_fade=0;c.density=15000;c.person_scale=.01;
          edit_crowd(c);renderer_->camera_view(close_view);break;
        case 19:
          if(!capture("tiny-before.png"))return;
          check(stats.total==crowd::max_people&&stats.drawn>1,"密集人群特写缺失");
          renderer_->camera_view({0,0,project_.physics.ground_height+.25f,.04f,.42f,-1.2f});break;
        case 20:
          if(state.camera.epoch!=renderer_->input_camera().epoch||state.presented_epoch<state.requested_epoch||state.samples<32)return;
          check(stats.triangles==0,"人群未完全离开视野");
          // 模拟人群离开视野时环境着色器发生变化，迫使 Cycles 重新编译当前使用的材质。
          snapshot_.options.backdrop[0]+=.001f;send();break;
        case 21:
          if(state.presented_revision!=snapshot_.revision||state.presented_epoch<state.requested_epoch||state.samples<32)return;
          renderer_->camera_view(close_view);break;
        case 22:
          if(!capture("tiny-after.png"))return;
          overhead(40);break;
        case 23:
          if(state.camera.epoch!=renderer_->input_camera().epoch||state.presented_epoch<state.requested_epoch||state.samples<4)return;
          check(stats.partial_view&&!stats.preview,"未进入局部人群视野");
          crowd_before_move_=state.adapter;
          navigation(true);overhead(50);
          crowd_capture_=renderer_->capture(snapshot_.generation,snapshot_.revision,CaptureLayer::crowd_preview);
          break;
        case 27:
          if(state.presented_epoch<state.requested_epoch||state.samples<4)return;
          check(!stats.preview&&stats.drawn>8192&&state.adapter.scene_updates==crowd_before_move_.scene_updates,
                "松开相机后未恢复人群细节或重建了整个场景");
          crowd_checks_["navigation"]["restored_triangles"]=stats.triangles;
          c=crowd::Config{};c.project_ground=true;c.width=c.depth=200;c.density=1;c.limit=40000;
          edit_crowd(c);renderer_->camera_view({0,0,project_.physics.ground_height+1,3,0,.2f});break;
        case 28:case 29:case 30:case 31:{
          const char *names[]={"close-saved.png","close-reopened.png","close-edited.png","close-restored.png"};
          if(state.camera.epoch!=renderer_->input_camera().epoch||state.presented_revision!=snapshot_.revision)return;
          check(state.camera.distance==3&&stats.total==40000&&!stats.preview,"重开人群未使用保存的近景相机");
          check(stats.detailed+stats.medium>10&&stats.triangles<=600000,"近景未分配立体人物");
          if(!capture(names[test_stage_-28]))return;
          const nlohmann::json counts={stats.detailed,stats.medium,stats.triangles};
          auto &stages=crowd_checks_["close"];
          if(test_stage_>28)check(stages[0]==counts,"重开或微调参数改变了近景模型分配");
          stages.push_back(counts);
          if(test_stage_==28){
            auto saved=snapshot_;saved.view={0,0,project_.physics.ground_height+1,3,0,.2f};
            const auto file=output_/"close.dufex";save_scene_extension(file,*document_,saved);
            overhead(410);load(file);
          }else if(test_stage_<31){
            c.radius=test_stage_==29?.2:.19;edit_crowd(c);
          }else{
            navigation(true);renderer_->camera_view({0,0,project_.physics.ground_height+1,1.8f,0,.2f});
          }
          break;}
        case 33:
          if(state.presented_epoch<state.requested_epoch||state.samples<4)return;
          check(!stats.preview&&stats.medium+stats.detailed>10,"近景导航结束后未恢复完整细节");
          finish_test(true);return;
      }
      ++test_stage_;
    }catch(const std::exception &e){finish_test(false,e.what());}
  }
