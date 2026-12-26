  bool ragdoll_ui_test_=false,ragdoll_test_dialog_=false;
  int ragdoll_test_actor_=-1,ragdoll_test_other_=-1,ragdoll_test_skin_=-1,ragdoll_test_hand_=-1,ragdoll_test_hip_=-1;
  std::vector<runtime::JointPose> ragdoll_test_base_,ragdoll_test_effective_,ragdoll_test_pose_;
  std::vector<uint64_t> ragdoll_test_meshes_;
  nlohmann::json ragdoll_test_report_;
  uint64_t ragdoll_test_revision_=0,ragdoll_test_holds_=0,ragdoll_test_epoch_=0;
  uint64_t ragdoll_test_clay_epoch_=0,ragdoll_test_clay_samples_=0,ragdoll_test_displayed_=0;
  std::future<ViewportCapture> ragdoll_test_capture_;
  double ragdoll_test_manual_mass_=0;
  double ragdoll_test_started_batch_=0;
  runtime::TransformValues ragdoll_test_transform_;
  static void check_ragdoll_test(bool value,const char *message){if(!value)throw std::runtime_error(message);}
  void test_ragdoll_return_button(bool visible,bool click=false){
    auto *exit=host_->parentWidget()->findChild<QToolButton *>("RagdollViewportExit",Qt::FindDirectChildrenOnly);
    check_ragdoll_test(exit&&exit->isVisible()==visible,"返回渲染模式按钮的可见状态错误");
    if(!visible)return;
    const auto offset=exit->pos()-host_->pos();
    check_ragdoll_test(exit->text()==QStringLiteral("返回渲染模式")&&exit->width()>=exit->sizeHint().width()&&
      offset.x()>=0&&offset.x()<=12&&offset.y()>=0&&offset.y()<=12,"视口左上角没有完整显示返回渲染模式按钮");
    const auto hwnd=reinterpret_cast<HWND>(exit->winId()),parent=GetParent(hwnd);
    RECT client{};GetClientRect(hwnd,&client);POINT center{client.right/2,client.bottom/2},p=center;
    MapWindowPoints(hwnd,parent,&p,1);
    const auto hit=ChildWindowFromPointEx(parent,p,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED|CWP_SKIPTRANSPARENT);
    check_ragdoll_test(parent==GetParent(reinterpret_cast<HWND>(host_->winId()))&&hit==hwnd,"原生 3D 视口挡住了返回按钮");
    if(click){
      const auto xy=MAKELPARAM(center.x,center.y);
      // Qt 的 Windows 平台插件将原生按键消息排队投递到控件。
      ragdoll_test_dialog_=true;
      SendMessageW(hit,WM_LBUTTONDOWN,MK_LBUTTON,xy);QCoreApplication::processEvents();
      const bool pressed=exit->isDown();
      SendMessageW(hit,WM_LBUTTONUP,0,xy);QCoreApplication::processEvents();
      ragdoll_test_dialog_=false;
      check_ragdoll_test(pressed,"鼠标按下未到达返回渲染模式按钮");
      check_ragdoll_test(!exit->isVisible()&&!ragdoll_pin_edit_&&!ragdoll_panel_->viewport_active(),"点击返回后固定点编辑仍然开启");
    }
  }
  void test_ragdoll_navigation(HWND hwnd,const runtime::Skin &skin,const std::vector<runtime::JointPose> &pose,const ir::Transform &world){
    std::vector<ir::Vec3> ends;
    for(size_t j=0;j<skin.joints.size();++j)ends.push_back(world.point(runtime::joint_point(skin,pose,int(j),true)));
    RECT client{};GetClientRect(hwnd,&client);const int w=client.right,h=client.bottom;
    double max_error=0,max_motion=0;int samples=0,visible_checks=0,stale_hits=0;
    std::map<int,ir::Vec2> previous;
    // 故意在一次 GUI 回调内发完鼠标消息。其间界面定时器无法帮助圆点追赶相机。
    auto check_frame=[&](bool save=false){
      const auto camera=renderer_->input_camera();const auto until=now()+3;
      std::shared_ptr<const RagdollMarkerFrame> f;
      do{
        f=renderer_->displayed_markers();if(f&&f->camera_epoch==camera.epoch&&f->width==w&&f->height==h)break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }while(now()<until);
      check_ragdoll_test(f&&f->camera_epoch==camera.epoch&&f->width==w&&f->height==h&&!f->markers.empty(),"快速导航时圆点未随白模呈现");
      auto readback=renderer_->capture(f->generation,f->revision,CaptureLayer::ragdoll_pins);
      if(readback.wait_for(std::chrono::seconds(5))!=std::future_status::ready){renderer_->cancel_capture();throw std::runtime_error("固定点画面读取超时");}
      const auto image=readback.get();
      check_ragdoll_test(image.width==w&&image.height==h,"固定点画面与 3D 视口尺寸不一致");
      const auto pixels=QImage(image.rgba.data(),w,h,QImage::Format_RGBA8888).mirrored();
      if(save)check_ragdoll_test(pixels.save(QString::fromStdWString((output_/"ragdoll-viewport.png").wstring())),"固定点画面保存失败");
      std::map<int,ir::Vec2> current;int checked=0,matched=0;
      for(const auto &m:f->markers){
        const int joint=m.nodes.front().joint;ir::Vec2 p;
        check_ragdoll_test(viewport_project(camera,w,h,ends.at(joint),p),"圆点投影到了相机后方");
        max_error=std::max(max_error,double(std::hypot(p.x-m.center.x,p.y-m.center.y)));
        check_ragdoll_test(f->hit(int(m.center.x),int(m.center.y))==&m,"可见圆点中心命中错误");
        if(previous.contains(joint)){const auto old=previous.at(joint);max_motion=std::max(max_motion,double(std::hypot(old.x-m.center.x,old.y-m.center.y)));}
        current[joint]=m.center;
        if(m.center.x<f->radius||m.center.y<f->radius+30||m.center.x>=w-f->radius||m.center.y>=h-f->radius)continue;
        const bool held=std::any_of(m.nodes.begin(),m.nodes.end(),[](auto n){return n.mode!=runtime::RagdollLock::free;});
        const QColor fill=held?QColor(215,237,227):QColor(48,56,66);
        bool found=false;for(int dx:{-1,1})for(int dy:{-1,1}){
          const int x=qRound(m.center.x+dx*.47f*f->radius);
          const int y=qRound(m.center.y+dy*.49f*f->radius);
          const auto color=pixels.pixelColor(x,y);
          found|=std::abs(color.red()-fill.red())+std::abs(color.green()-fill.green())+std::abs(color.blue()-fill.blue())<=12;
        }
        ++checked;matched+=found;
      }
      check_ragdoll_test(checked>=3&&matched*10>=checked*9,"白模画面中的固定点与骨骼的当前投影错位");
      for(const auto &[_,p]:previous)if(!f->hit(int(p.x),int(p.y)))++stale_hits;
      previous=std::move(current);visible_checks+=matched;++samples;
    };
    auto move=[&](UINT key,QPoint a,QPoint b){
      for(int step=1;step<=6;++step){auto p=a+(b-a)*step/6;SendMessageW(hwnd,WM_MOUSEMOVE,key,MAKELPARAM(p.x(),p.y()));}
      check_frame();
    };
    check_frame();
    const QPoint start(w/2,h/2),right(4*w/5,3*h/5),left(w/5,2*h/5);
    SendMessageW(hwnd,WM_MBUTTONDOWN,MK_MBUTTON,MAKELPARAM(start.x(),start.y()));
    move(MK_MBUTTON,start,right);move(MK_MBUTTON,right,left);move(MK_MBUTTON,left,start);
    SendMessageW(hwnd,WM_MBUTTONUP,0,MAKELPARAM(start.x(),start.y()));
    auto shown=renderer_->displayed_markers();const auto m=shown->markers[shown->markers.size()/2].center;
    const QPoint on(int(m.x),int(m.y)),rotated(on.x()<w/2?on.x()+w/6:on.x()-w/6,on.y());
    SendMessageW(hwnd,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(on.x(),on.y()));
    move(MK_RBUTTON,on,rotated);move(MK_RBUTTON,rotated,on);
    SendMessageW(hwnd,WM_RBUTTONUP,0,MAKELPARAM(on.x(),on.y()));
    POINT screen{start.x(),start.y()};ClientToScreen(hwnd,&screen);
    SendMessageW(hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),MAKELPARAM(screen.x,screen.y));check_frame(true);
    check_ragdoll_test(max_error<=.72&&max_motion>50&&stale_hits>0,"快速拖动未覆盖明显位移、旧命中区域或投影误差过大");
    ragdoll_test_report_["navigation"]={{"camera_frames",samples},{"on_screen_checks",visible_checks},{"max_motion_px",max_motion},{"max_center_error_px",max_error},{"old_centers_now_empty",stale_hits}};
  }
  void test_ragdoll_parts(const runtime::Skin &skin,bool confirm){
    auto *button=ragdoll_panel_->findChild<QPushButton *>("RagdollParts");
    std::string error;ragdoll_test_dialog_=true;
    QTimer::singleShot(0,this,[&]{
      auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
      try{
        check_ragdoll_test(dialog&&dialog->objectName()=="RagdollPartsDialog","部位对话框未打开");
        auto *tree=dialog->findChild<QTreeWidget *>("RagdollPartTree");
        auto *filter=dialog->findChild<QLineEdit *>("RagdollPartFilter");
        check_ragdoll_test(tree&&filter&&filter->isClearButtonEnabled(),"部位筛选缺少原生清空按钮");
        QTreeWidgetItem *hand=nullptr,*forearm=nullptr,*finger=nullptr;size_t count=0,parts=0;
        for(QTreeWidgetItemIterator it(tree);*it;++it){
          auto *row=*it;const auto name=row->toolTip(0).section(" / ",-1);++count;
          parts+=row->text(1)==QStringLiteral("独立刚体");
          check_ragdoll_test(!row->text(1).isEmpty()&&!row->text(2).isEmpty(),"骨骼缺少解算或固定状态");
          if(name=="lHand")hand=row;if(name=="rForearmTwist")forearm=row;if(name=="lThumb3")finger=row;
        }
        check_ragdoll_test(count==skin.joints.size()&&parts==16&&hand&&forearm&&finger,"部位列表与导入骨架不一致");
        tree->setCurrentItem(finger);auto *lock=dialog->findChild<QPushButton *>("RagdollLock3");
        check_ragdoll_test(lock->isEnabled()&&finger->text(1).contains(QStringLiteral("随")),"手指节点无法独立设置固定点");
        filter->setText("rForearmTwist");check_ragdoll_test(hand->isHidden()&&!forearm->isHidden(),"部位筛选错误");
        filter->clear();check_ragdoll_test(!hand->isHidden(),"清空后部位列表未恢复");
        tree->setCurrentItem(hand);lock->click();tree->setCurrentItem(forearm);dialog->findChild<QPushButton *>("RagdollLock4")->click();
        ragdoll_test_report_["joints"]=count;ragdoll_test_report_["rigid_bodies"]=parts;
        if(confirm)dialog->grab().save(QString::fromStdWString((output_/"ragdoll-parts.png").wstring()));
      }catch(const std::exception &e){error=e.what();}
      if(dialog){if(confirm&&error.empty())dialog->accept();else dialog->reject();}
    });
    button->click();ragdoll_test_dialog_=false;if(!error.empty())throw std::runtime_error(error);
  }
  void ragdoll_ui_tick(const RenderStatus &state){
    if(ragdoll_test_dialog_)return;
    if(QDateTime::currentMSecsSinceEpoch()-test_started_>360000){finish_test(false,"角色布娃娃验证超时，阶段 "+std::to_string(test_stage_));return;}
    if(loading_||!document_||state.generation!=document_->generation||!state.frames||state.applied_revision!=snapshot_.revision)return;
    try{
      auto *header=ragdoll_panel_->findChild<QToolButton *>("RagdollCollapse");
      auto button=[&](const char *name){auto *b=ragdoll_panel_->findChild<QPushButton *>(name);check_ragdoll_test(b&&b->isEnabled(),"布娃娃操作按钮不可用");b->click();};
      if(test_stage_==0){
        test_ragdoll_return_button(false);
        for(size_t t=0;t<snapshot_.values.size();++t)if(growth_character(*document_,t)){ragdoll_test_actor_=int(t);break;}
        check_ragdoll_test(ragdoll_test_actor_>=0,"验证场景缺少角色");choose(ragdoll_test_actor_);ragdoll_test_skin_=selected_skin();
        ragdoll_test_transform_=snapshot_.values[ragdoll_test_actor_].transform;
        const auto &skin=document_->skeletons.skins.at(ragdoll_test_skin_);
        for(size_t j=0;j<skin.joints.size();++j){if(skin.joints[j].name=="lHand")ragdoll_test_hand_=int(j);if(skin.joints[j].name=="hip")ragdoll_test_hip_=int(j);}
        check_ragdoll_test(ragdoll_test_hand_>=0&&ragdoll_test_hip_>=0,"验证角色缺少左手或骨盆");
        for(auto *p=ragdoll_panel_->parentWidget();p;p=p->parentWidget())if(auto *dock=qobject_cast<QDockWidget *>(p)){dock->show();dock->raise();}
        choose(ragdoll_test_actor_,ragdoll_test_hand_);check_ragdoll_test(ragdoll_panel_->isHidden(),"选中骨骼后仍显示角色物理组");choose(ragdoll_test_actor_);
        check_ragdoll_test(ragdoll_panel_->isVisible()&&!header->isChecked(),"角色物理组未默认收起");
        header->click();
        for(size_t t=size_t(ragdoll_test_actor_+1);t<snapshot_.values.size();++t)if(growth_character(*document_,t)){
          ragdoll_test_other_=int(t);
          auto *groups=parameters_->findChild<QTreeWidget *>("parameterGroups");QString path;
          auto find_group=[&]()->QTreeWidgetItem *{for(QTreeWidgetItemIterator i(groups);*i;++i)if((*i)->data(0,Qt::UserRole).toString()==path)return *i;return nullptr;};
          for(QTreeWidgetItemIterator i(groups);*i;++i)if((*i)->childCount()&&(*i)->isExpanded()){path=(*i)->data(0,Qt::UserRole).toString();(*i)->setExpanded(false);break;}
          choose(int(t));check_ragdoll_test(header->isChecked()&&!ragdoll_panel_->findChild<QCheckBox *>("RagdollEnabled")->isChecked(),"切换角色时物理组的展开状态或角色启用状态错误");
          if(auto *group=find_group())check_ragdoll_test(!group->isExpanded(),"切换角色后重新展开了 Morph 分组");
          header->click();choose(ragdoll_test_actor_);check_ragdoll_test(!header->isChecked(),"切回角色时物理组没有保持收起");
          if(!path.isEmpty()){auto *group=find_group();check_ragdoll_test(group&&!group->isExpanded(),"切回角色后丢失 Morph 分组状态");group->setExpanded(true);}
          header->click();ragdoll_test_report_["group_state_across_actors"]=true;break;
        }
        ragdoll_panel_->findChild<QCheckBox *>("RagdollEnabled")->click();
        ++test_stage_;return;
      }
      const auto &skin=document_->skeletons.skins.at(ragdoll_test_skin_);
      const auto &settings=snapshot_.values.at(ragdoll_test_actor_).ragdoll;
      auto it=ragdolls_.find(ragdoll_test_actor_);if(it!=ragdolls_.end()&&!it->second.error.empty())throw std::runtime_error(it->second.error);
      if(test_stage_==1){
        check_ragdoll_test(settings.enabled&&it==ragdolls_.end(),"启用物理后未经点击开始演算");
        auto *mass=ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollMass");
        auto *scroll=findChild<QScrollArea *>("ObjectPropertiesScroll");auto *bar=scroll->verticalScrollBar();
        auto check_row=[&](std::initializer_list<const char *> ids){
          int y=-1,right=-1;for(auto id:ids){
            auto *w=ragdoll_panel_->findChild<QWidget *>(id);check_ragdoll_test(w&&w->isVisible(),"同排控件缺失");
            const auto p=w->mapTo(ragdoll_panel_,QPoint{});const auto center=p.y()+w->height()/2;
            check_ragdoll_test((y<0||std::abs(y-center)<=2)&&p.x()>right&&p.x()+w->width()<=ragdoll_panel_->width(),"布娃娃同排控件重叠、换行或超出面板");
            if(auto *b=qobject_cast<QAbstractButton *>(w))check_ragdoll_test(b->fontMetrics().horizontalAdvance(b->text())+8<=b->width(),"布娃娃同排按钮文字被截断");
            y=center;right=p.x()+w->width()-1;
          }
        };
        check_row({"RagdollParts","RagdollViewportEdit"});check_row({"RagdollFrames","RagdollPlayFrames"});
        check_row({"RagdollMass","RagdollFollowWeight"});check_row({"RagdollFriction","RagdollDamping"});
        check_row({"RagdollStep","RagdollRun","RagdollPause","RagdollReset","RagdollAdopt"});
        ragdoll_test_report_["panel_width"]=ragdoll_panel_->width();
        check_ragdoll_test(!settings.play_frames,"新角色默认开启了逐帧播放");
        check_ragdoll_test(scroll->findChildren<QScrollArea *>().empty()&&mass->isVisible()&&bar->maximum()>0,"布娃娃未使用外层属性滚动页");
        scroll->ensureWidgetVisible(mass);const int before=bar->value(),delta=before<bar->maximum()?-120:120;
        const auto pos=mass->rect().center();auto wheel=[&](int amount){QWheelEvent e(pos,mass->mapToGlobal(pos),{},QPoint(0,amount),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(mass,&e);};
        const double initial=mass->value();wheel(delta);check_ragdoll_test(mass->value()==initial&&bar->value()!=before,"未选中质量行时滚轮未翻页");
        scroll->ensureWidgetVisible(mass);auto *line=mass->findChild<QLineEdit *>();const auto loc=line->rect().center();
        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){QMouseEvent ev(type,loc,line->mapToGlobal(loc),Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(line,&ev);}
        wheel(120);check_ragdoll_test(mass->value()>initial,"点击质量行后无法滚轮调参");
        auto *mass_buttons=dynamic_cast<parameter_widgets::SettingsButtons *>(mass->parentWidget()->findChild<QWidget *>("parameterSettings"));
        check_ragdoll_test(mass_buttons!=nullptr,"质量行缺少范围设置");
        auto custom=mass_buttons->settings();custom.limited=true;custom.maximum=150000;
        mass_buttons->commit(custom);check_ragdoll_test(mass->maximum()==150000,"质量行未使用自定义上限");
        mass_buttons->findChild<QToolButton *>("rangeButton")->click();
        line->selectAll();QKeyEvent digits(QEvent::KeyPress,0,Qt::NoModifier,"1000000.25");
        QApplication::sendEvent(line,&digits);QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(mass,&enter);
        check_ragdoll_test(mass->value()==1000000.25&&settings.mass==mass->value(),"全身质量输入超过十万后被截断");
        test_ragdoll_parts(skin,false);check_ragdoll_test(settings.locks.empty(),"取消部位选择仍修改了角色");
        test_ragdoll_parts(skin,true);check_ragdoll_test(settings.locks.at("lHand")==runtime::RagdollLock::world&&settings.locks.size()==2&&std::any_of(settings.locks.begin(),settings.locks.end(),[](const auto &e){return e.first.starts_with("joint/")&&e.second==runtime::RagdollLock::local;}),"部位固定方式没有送回角色");
        ragdoll_test_manual_mass_=mass->value();
        ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollFrames")->setValue(20);
        ragdoll_panel_->findChild<QCheckBox *>("RagdollFollowWeight")->click();
        button("RagdollViewportEdit");renderer_->frame(state.bounds.at(ragdoll_test_actor_));
        test_stage_=10;return;
      }
      const auto &raw=snapshot_.poses.at(ragdoll_test_skin_);const auto &pose=state.effective_poses.at(ragdoll_test_skin_);
      auto marker=[&](const auto &p,int j){return state.skin_world.at(ragdoll_test_skin_).point(runtime::joint_point(skin,p,j,true));};
      if(test_stage_==10){
        if(!state.ragdoll_clay||state.ragdoll_clay_revision!=snapshot_.revision)return;
        ragdoll_test_clay_epoch_=state.requested_epoch;ragdoll_test_clay_samples_=state.samples;
        auto kg=ragdoll_mass(ragdoll_test_actor_);if(!kg)return;
        auto *mass=ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollMass");
        auto *label=ragdoll_panel_->findChild<QLabel *>("RagdollMeasuredMass");
        check_ragdoll_test(!mass->isEnabled()&&settings.follow_weight&&label->isVisible()&&label->text()==QLocale().toString(*kg,'f',3),"全身质量没有采用体重测量");
        ragdoll_test_report_["measured_kg"]=*kg;
        auto *follow=ragdoll_panel_->findChild<QCheckBox *>("RagdollFollowWeight");
        follow->click();check_ragdoll_test(mass->isEnabled()&&mass->value()==ragdoll_test_manual_mass_,"取消联动后手动质量未恢复");follow->click();
        test_stage_=11;return;
      }
      if(test_stage_==11){
        if(state.ragdoll_clay_revision!=snapshot_.revision)return;
        const auto parent=reinterpret_cast<HWND>(host_->winId());
        const auto hwnd=FindWindowExW(parent,nullptr,L"DfvCyclesBench",nullptr);check_ragdoll_test(hwnd,"找不到原生 3D 视口");
        test_ragdoll_navigation(hwnd,skin,pose,state.skin_world.at(ragdoll_test_skin_));
        auto frame=editable_ragdoll_markers();check_ragdoll_test(bool(frame),"固定点编辑没有可命中的画面");
        const auto layout=runtime::ragdoll_layout(skin);int thumb=-1;
        for(size_t j=0;j<skin.joints.size();++j)if(skin.joints[j].name=="lThumb3")thumb=int(j);
        check_ragdoll_test(thumb>=0,"验证角色缺少指尖");const auto tip=runtime::ragdoll_node_key(skin,layout,thumb);
        const RagdollMarker *single=nullptr,*finger=nullptr;
        for(const auto &m:frame->markers){
          if(m.nodes.size()==1&&m.nodes.front().mode==runtime::RagdollLock::free&&m.nodes.front().joint!=thumb)single=&m;
          for(auto n:m.nodes)if(n.joint==thumb)finger=&m;
        }
        check_ragdoll_test(single&&finger,"视口缺少可点选的骨骼节点");
        const auto key=runtime::ragdoll_node_key(skin,layout,single->nodes.front().joint);
        auto position=[](const RagdollMarker *m){return MAKELPARAM(int(m->center.x),int(m->center.y));};
        auto click_node=[&](const RagdollMarker *m,bool right=false){
          POINT pt{LONG(m->center.x),LONG(m->center.y)};MapWindowPoints(hwnd,parent,&pt,1);
          check_ragdoll_test(ChildWindowFromPointEx(parent,pt,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED)==hwnd,"固定点没有命中实际绘制它的视口");
          SendMessageW(hwnd,right?WM_RBUTTONDOWN:WM_LBUTTONDOWN,right?MK_RBUTTON:MK_LBUTTON,position(m));
          SendMessageW(hwnd,right?WM_RBUTTONUP:WM_LBUTTONUP,0,position(m));
        };
        auto locks=settings.locks;
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,position(single));SendMessageW(hwnd,WM_LBUTTONUP,0,position(finger));
        check_ragdoll_test(settings.locks==locks&&selected_==ragdoll_test_actor_,"在另一节点松开鼠标修改了角色");
        for(int mode=1;mode<=5;++mode){
          click_node(single);
          const auto i=settings.locks.find(key);
          check_ragdoll_test(mode==5?i==settings.locks.end():i!=settings.locks.end()&&int(i->second)==mode,"连续点击骨骼没有切换固定方式");
        }
        click_node(single,true);
        ragdoll_test_dialog_=true;QCoreApplication::processEvents();ragdoll_test_dialog_=false;
        auto *context=qobject_cast<QMenu *>(QApplication::activePopupWidget());
        check_ragdoll_test(context&&context->actions().size()==5,"视口单节点右键菜单没有显示五种固定方式");context->close();
        if(finger->nodes.size()>1){
          click_node(finger);auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
          check_ragdoll_test(menu,"重叠骨骼没有展开选择菜单");QMenu *choices=nullptr;
          for(auto *a:menu->actions())if(a->text().contains("lThumb3"))choices=a->menu();
          check_ragdoll_test(choices,"重叠节点菜单缺少拇指");choices->actions().at(1)->trigger();menu->close();
        }else click_node(finger);
        check_ragdoll_test(settings.locks.at(tip)==runtime::RagdollLock::position&&settings.locks.at("lHand")==runtime::RagdollLock::world,"视口指尖固定与手部冲突");
        ragdoll_test_report_["viewport_nodes"]=frame->markers.size();ragdoll_test_report_["finger_key"]=tip;
        auto changed=settings;changed.locks.erase(tip);change_ragdoll(changed);
        header->click();check_ragdoll_test(ragdoll_panel_->viewport_active(),"收起物理组意外退出固定点编辑");
        choose(ragdoll_test_actor_,ragdoll_test_hand_);choose(ragdoll_test_actor_);
        check_ragdoll_test(!header->isChecked()&&ragdoll_panel_->editing_nodes(),"重新选中角色未保留固定点编辑");header->click();
        ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollFrames")->setValue(4);
        ragdoll_panel_->findChild<QCheckBox *>("RagdollPlayFrames")->click();test_stage_=18;return;
      }
      if(test_stage_>=18&&test_stage_<=26){
        check_ragdoll_test(state.ragdoll_clay&&state.requested_epoch==ragdoll_test_clay_epoch_&&state.samples==ragdoll_test_clay_samples_,"固定点编辑期间重启或呈现了光追采样");
        if(state.ragdoll_clay_revision!=snapshot_.revision)return;
        if(test_stage_==18){
          if(!ragdoll_mass(ragdoll_test_actor_))return;
          ragdoll_test_revision_=snapshot_.revision;ragdoll_test_started_batch_=now();button("RagdollRun");test_stage_=19;return;
        }
        if(test_stage_==19){
          if(it->second.frame>ragdoll_test_displayed_){
            check_ragdoll_test(it->second.frame==ragdoll_test_displayed_+1&&state.input_poses.at(ragdoll_test_skin_)==it->second.preview.pose,"白模播放跳帧或画面姿势错误");
            ragdoll_test_displayed_=it->second.frame;ragdoll_test_report_["played_in_edit"].push_back(ragdoll_test_displayed_);
          }
          if(it->second.busy())return;
          check_ragdoll_test(ragdoll_test_displayed_==4&&snapshot_.revision==ragdoll_test_revision_+4,"白模没有依次显示四个解算帧");
          ragdoll_test_report_["four_frames_ms"]=(now()-ragdoll_test_started_batch_)*1000;
          ragdoll_panel_->findChild<QCheckBox *>("RagdollPlayFrames")->click();
          ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollFrames")->setValue(100000);
          test_stage_=20;return;
        }
        if(test_stage_==20){
          if(!ragdoll_mass(ragdoll_test_actor_))return;
          ragdoll_test_revision_=snapshot_.revision;button("RagdollRun");test_stage_=21;return;
        }
        if(test_stage_==21){
          if(!state.ragdoll_render_paused||!it->second.progress||it->second.progress->steps<1)return;
          check_ragdoll_test(snapshot_.revision==ragdoll_test_revision_,"白模批量运行发布了中间姿势");
          button("RagdollPause");test_stage_=22;return;
        }
        if(test_stage_==22){
          if(it->second.busy()||state.ragdoll_render_paused)return;
          check_ragdoll_test(it->second.frame>4&&it->second.frame<100004&&snapshot_.revision==ragdoll_test_revision_+1,"白模批量暂停没有一次呈现当前结果");
          ragdoll_test_report_["paused_in_edit"]=it->second.frame;button("RagdollReset");test_stage_=23;return;
        }
        if(test_stage_==23){
          if(!ragdoll_mass(ragdoll_test_actor_))return;
          check_ragdoll_test(it==ragdolls_.end(),"白模重置后仍有预览");button("RagdollStep");test_stage_=24;return;
        }
        if(test_stage_==24){
          if(it==ragdolls_.end()||it->second.busy())return;
          check_ragdoll_test(it->second.frame==1,"白模单帧推进错误");
          ragdoll_test_base_=raw;ragdoll_test_pose_=it->second.preview.pose;button("RagdollAdopt");test_stage_=25;return;
        }
        if(test_stage_==25){
          check_ragdoll_test(raw==ragdoll_test_pose_,"白模未能采用当前姿势");history_move(false);test_stage_=26;return;
        }
        check_ragdoll_test(raw==ragdoll_test_base_&&ragdoll_panel_->viewport_active(),"撤销采用姿势时丢失白模或基础姿势");
        if(!ragdoll_test_capture_.valid()){ragdoll_test_capture_=renderer_->capture(snapshot_.generation,snapshot_.revision);return;}
        if(!ragdoll_ready(ragdoll_test_capture_))return;auto capture=ragdoll_test_capture_.get();
        check_ragdoll_test(capture.width>0&&capture.width==capture.height&&capture.rgba.size()==size_t(capture.width)*capture.height*4,"白模视口无法保存缩略图");
        ragdoll_test_report_["edit_capture_px"]=capture.width;ragdoll_test_report_["edit_raytrace_restarts"]=state.requested_epoch-ragdoll_test_clay_epoch_;
        choose(ragdoll_test_actor_,ragdoll_test_hand_);test_ragdoll_return_button(true);
        choose(ragdoll_test_other_);test_stage_=30;return;
      }
      if(test_stage_==30||test_stage_==31){
        if(state.selected_target!=ragdoll_test_other_||!state.ragdoll_clay||state.ragdoll_clay_revision!=snapshot_.revision)return;
        check_ragdoll_test(!ragdoll_panel_->viewport_active()&&!renderer_->displayed_markers(),"切换角色后将固定点编辑带给了新角色");
        test_ragdoll_return_button(true);
        if(test_stage_==30&&ragdoll_test_other_>=0){
          ragdoll_panel_->findChild<QCheckBox *>("RagdollEnabled")->click();test_stage_=31;return;
        }
        test_ragdoll_return_button(true,true);test_stage_=32;return;
      }
      if(test_stage_==32){
        if(state.ragdoll_clay||state.pose_restoring||state.presented_revision!=snapshot_.revision||!state.samples)return;
        check_ragdoll_test(!renderer_->displayed_markers()&&selected_==ragdoll_test_other_&&settings.enabled&&settings.locks.size()==2,"退出编辑改变了选区或原角色的布娃娃设置");
        if(ragdoll_test_other_>=0){
          auto *enabled=ragdoll_panel_->findChild<QCheckBox *>("RagdollEnabled");
          check_ragdoll_test(enabled->isChecked(),"退出编辑关闭了另一角色的布娃娃");enabled->click();
          ragdoll_test_report_["return_after_actor_switch"]=true;
        }
        choose(ragdoll_test_actor_);test_ragdoll_return_button(false);
        check_ragdoll_test(!ragdoll_panel_->viewport_active(),"切回角色时重新进入了已关闭的固定点编辑");
        ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollFrames")->setValue(20);
        snapshot_.values[ragdoll_test_actor_].transform.translation_cm.y+=80;send();test_stage_=2;return;
      }
      if(test_stage_==2){
        if(state.presented_revision!=snapshot_.revision||!ragdoll_mass(ragdoll_test_actor_))return;
        ragdoll_test_base_=raw;ragdoll_test_effective_=pose;ragdoll_test_meshes_=state.mesh_hashes;
        button("RagdollStep");++test_stage_;return;
      }
      if(test_stage_==3||test_stage_==4||test_stage_==6){
        if(it==ragdolls_.end()||it->second.busy())return;
        if(state.presented_revision!=snapshot_.revision||state.ragdoll_render_paused||!ragdoll_mass(ragdoll_test_actor_))return;
        const int expected=test_stage_==4?21:1;
        check_ragdoll_test(it->second.frame==expected&&raw==ragdoll_test_base_&&state.input_poses.at(ragdoll_test_skin_)==it->second.preview.pose,"逐帧预览未按帧数回写渲染或污染了基础姿势");
        if(test_stage_==3){
          ragdoll_test_revision_=snapshot_.revision;ragdoll_test_holds_=state.ragdoll_holds;ragdoll_test_started_batch_=now();
          check_ragdoll_test(std::abs(it->second.mass-*ragdoll_mass(ragdoll_test_actor_))<.0001,"解算器未使用角色体重");
          button("RagdollRun");++test_stage_;return;
        }
        if(test_stage_==6){ragdoll_test_pose_=it->second.preview.pose;button("RagdollAdopt");++test_stage_;return;}
        const auto a=marker(ragdoll_test_effective_,ragdoll_test_hand_),b=marker(pose,ragdoll_test_hand_);
        const double mm=1000*std::hypot(a.x-b.x,a.y-b.y,a.z-b.z),drop=marker(ragdoll_test_effective_,ragdoll_test_hip_).z-marker(pose,ragdoll_test_hip_).z;
        const double degrees=runtime::orientation_error_degrees(runtime::joint_orientation(skin,pose,ragdoll_test_hand_),runtime::joint_orientation(skin,ragdoll_test_effective_,ragdoll_test_hand_));
        ragdoll_test_report_["hand_mm"]=mm;ragdoll_test_report_["hand_degrees"]=degrees;ragdoll_test_report_["hip_drop_m"]=drop;
        ragdoll_test_report_["batch_physics_ms"]=it->second.physics_ms;ragdoll_test_report_["batch_pose_ms"]=it->second.pose_ms;
        ragdoll_test_report_["batch_to_visible_ms"]=(now()-ragdoll_test_started_batch_)*1000;
        ragdoll_test_report_["batch_scene_updates"]=snapshot_.revision-ragdoll_test_revision_;
        check_ragdoll_test(snapshot_.revision==ragdoll_test_revision_+1&&state.ragdoll_holds==ragdoll_test_holds_+1,"批量运行期间发生了中间姿势发布或未暂停渲染");
        check_ragdoll_test(mm<1&&degrees<.5&&drop>.003,"固定手部漂移或其他部位没有下落");
        check_ragdoll_test(ragdoll_test_meshes_!=state.mesh_hashes,"角色网格未随布娃娃更新");
        auto &followers=ragdoll_test_report_["updated_followers"]=nlohmann::json::array();
        for(size_t t=0;t<document_->catalog.targets.size();++t)if(physics_host(*document_,t)==int(skin.instance)&&t!=size_t(ragdoll_test_actor_)){
          const auto &f=document_->catalog.targets[t];const auto mesh=document_->loaded.scene.instances.at(f.instance).mesh;
          if(!f.conform_target.empty()&&state.visible.at(f.instance)){check_ragdoll_test(state.mesh_hashes.at(mesh)!=ragdoll_test_meshes_.at(mesh),"可见穿戴物网格没有跟随更新");followers.push_back(f.label);}
        }
        ragdoll_panel_->grab().save(QString::fromStdWString((output_/"ragdoll-panel.png").wstring()));
        // 留出切入白模、返回光追并按下暂停的时间，静止后的解算可能很快。
        ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollFrames")->setValue(10'000'000);
        test_stage_=12;return;
      }
      if(test_stage_==12){
        if(!ragdoll_mass(ragdoll_test_actor_))return;
        ragdoll_test_revision_=snapshot_.revision;button("RagdollRun");test_stage_=13;return;
      }
      if(test_stage_==13||test_stage_==14){
        if(!state.ragdoll_render_paused||!it->second.progress||it->second.progress->steps<1)return;
        if(test_stage_==13){ragdoll_test_epoch_=state.requested_epoch;test_stage_=14;return;}
        check_ragdoll_test(snapshot_.revision==ragdoll_test_revision_&&state.requested_epoch==ragdoll_test_epoch_,"连续运行时视口重启了离线渲染");
        button("RagdollViewportEdit");test_stage_=33;return;
      }
      if(test_stage_==33){
        if(!state.ragdoll_clay||state.ragdoll_clay_revision!=snapshot_.revision)return;
        test_ragdoll_return_button(true,true);test_stage_=34;return;
      }
      if(test_stage_==34){
        if(state.ragdoll_clay||!state.ragdoll_render_paused||state.presented_revision!=snapshot_.revision)return;
        check_ragdoll_test(it->second.progress&&it->second.progress->steps<settings.frames&&snapshot_.revision==ragdoll_test_revision_,"返回渲染模式后未能在批量解算期间暂停");
        ragdoll_test_report_["return_during_batch"]=true;button("RagdollPause");test_stage_=15;return;
      }
      if(test_stage_==15){
        if(it->second.busy()||state.ragdoll_render_paused||state.presented_revision!=snapshot_.revision)return;
        const auto frames=it->second.frame;ragdoll_test_report_["paused_frame"]=frames;
        check_ragdoll_test(frames>21&&frames<21+settings.frames,"运行中暂停没有停在已完成帧");
        button("RagdollReset");test_stage_=5;return;
      }
      if(test_stage_==5){
        if(state.presented_revision!=snapshot_.revision||!ragdoll_mass(ragdoll_test_actor_))return;
        for(size_t t=0;t<document_->catalog.targets.size();++t){const auto &target=document_->catalog.targets[t];const auto m=document_->loaded.scene.instances[target.instance].mesh;
          if(state.mesh_hashes.at(m)!=ragdoll_test_meshes_.at(m))ragdoll_test_report_["reset_mesh_differences"].push_back(target.label);}
        check_ragdoll_test(pose==ragdoll_test_effective_,"重置未恢复有效姿势");
        check_ragdoll_test(state.mesh_hashes==ragdoll_test_meshes_,"重置未恢复角色或服装几何");
        button("RagdollStep");++test_stage_;return;
      }
      if(test_stage_==7){
        check_ragdoll_test(raw==ragdoll_test_pose_&&it==ragdolls_.end(),"采用姿势没有提交到角色");history_move(false);++test_stage_;return;
      }
      if(test_stage_==8){check_ragdoll_test(raw==ragdoll_test_base_,"一次撤销未恢复采用前的姿势");history_move(true);++test_stage_;return;}
      if(test_stage_==16){
        if(!ragdoll_mass(ragdoll_test_actor_)||state.presented_revision!=snapshot_.revision)return;
        ragdoll_test_report_["free"]["initial_hip_m"]=marker(pose,ragdoll_test_hip_).z;
        ragdoll_test_revision_=snapshot_.revision;button("RagdollRun");test_stage_=17;return;
      }
      if(test_stage_==17){
        if(it==ragdolls_.end()||it->second.busy()||state.ragdoll_render_paused||state.presented_revision!=snapshot_.revision)return;
        check_ragdoll_test(it->second.frame==360&&snapshot_.revision==ragdoll_test_revision_+1,"自由下落未一次输出第 360 帧");
        auto &free=ragdoll_test_report_["free"];free["hip_m"]=marker(pose,ragdoll_test_hip_).z;
        free["mesh_min_m"]=state.instance_bounds->visible.at(skin.instance).minimum.z;free["physics_ms"]=it->second.physics_ms;
        free["pose_ms"]=it->second.pose_ms;free["gpu_ground"]=it->second.preview.gpu_ground;
        for(size_t j=0;j<skin.joints.size();++j)if(skin.joints[j].name=="head")free["head_m"]=state.skin_world.at(ragdoll_test_skin_).point(runtime::joint_point(skin,pose,int(j))).z;
        check_ragdoll_test(free["hip_m"].get<double>()<free["initial_hip_m"].get<double>()-.05,"自由状态下角色仍被固定在原处");
        ragdoll_panel_->findChild<QDoubleSpinBox *>("RagdollFrames")->setValue(3);
        ragdoll_panel_->findChild<QCheckBox *>("RagdollPlayFrames")->click();test_stage_=27;return;
      }
      if(test_stage_==27){
        if(!ragdoll_mass(ragdoll_test_actor_)||state.presented_revision!=snapshot_.revision)return;
        check_ragdoll_test(!ragdoll_panel_->viewport_active()&&!state.ragdoll_clay&&settings.play_frames,"编辑外播放的起始状态错误");
        ragdoll_test_displayed_=it->second.frame;button("RagdollRun");test_stage_=28;return;
      }
      if(test_stage_==28){
        if(!state.ragdoll_clay||state.ragdoll_clay_revision!=snapshot_.revision)return;
        test_ragdoll_return_button(false);
        if(it->second.frame>ragdoll_test_displayed_){
          check_ragdoll_test(it->second.frame==ragdoll_test_displayed_+1&&state.input_poses.at(ragdoll_test_skin_)==it->second.preview.pose,"编辑外的动画播放跳帧");
          ragdoll_test_displayed_=it->second.frame;ragdoll_test_report_["played_outside_edit"].push_back(ragdoll_test_displayed_);
        }
        if(ragdoll_test_displayed_==363)test_stage_=35;return;
      }
      if(test_stage_==35){
        if(state.ragdoll_clay||state.presented_revision!=snapshot_.revision||it->second.busy())return;
        check_ragdoll_test(state.input_poses.at(ragdoll_test_skin_)==it->second.preview.pose,"结束播放后光追没有呈现最后一帧");
        button("RagdollViewportEdit");test_stage_=36;return;
      }
      if(test_stage_==36){
        if(!state.ragdoll_clay||state.ragdoll_clay_revision!=snapshot_.revision||!ragdoll_mass(ragdoll_test_actor_))return;
        button("RagdollRun");test_stage_=37;return;
      }
      if(test_stage_==37){
        if(it->second.frame==363||state.ragdoll_clay_revision!=snapshot_.revision)return;
        check_ragdoll_test(it->second.frame==364&&it->second.playing,"未在播放期间点击返回渲染模式");
        choose(ragdoll_test_actor_,ragdoll_test_hand_);
        check_ragdoll_test(ragdoll_panel_->isHidden(),"选中骨骼后布娃娃属性面板仍然可见");
        test_ragdoll_return_button(true,true);test_stage_=29;return;
      }
      if(test_stage_==29){
        if(state.ragdoll_clay||state.pose_restoring||state.presented_revision!=snapshot_.revision||it->second.busy())return;
        check_ragdoll_test(it->second.frame==366&&state.input_poses.at(ragdoll_test_skin_)==it->second.preview.pose,"返回渲染模式后动画未在光追视口完成");
        ragdoll_test_report_["return_during_playback_final_frame"]=it->second.frame;
        finish_test(true);return;
      }
      check_ragdoll_test(raw==ragdoll_test_pose_&&settings.locks.size()==2,"重做未恢复姿势与固定部位");
      ragdoll_panel_->findChild<QCheckBox *>("RagdollPlayFrames")->setChecked(true);
      const auto file=output_/"ragdoll.dufex";save_scene_extension(file,*document_,snapshot_);
      auto restored=load_scene_extension(file,roots_,document_->generation+1);
      check_ragdoll_test(restored.snapshot.poses.at(ragdoll_test_skin_)==raw&&restored.snapshot.values.at(ragdoll_test_actor_).ragdoll==settings,"重开 DUFEX 后姿势或固定方式不一致");
      snapshot_.poses[ragdoll_test_skin_]=ragdoll_test_base_;snapshot_.values[ragdoll_test_actor_].transform=ragdoll_test_transform_;
      auto unlocked=settings;unlocked.frames=360;unlocked.play_frames=false;unlocked.locks.clear();change_ragdoll(unlocked);
      test_stage_=16;
    }catch(const std::exception &e){finish_test(false,e.what());}
  }
