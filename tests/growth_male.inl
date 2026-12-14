static void growth_male_checks(){
  using namespace runtime;
  Target male;male.auto_fit_base="/Genesis 8/Male";require(growth_male(male),"G8M 未识别");
  male.auto_fit_base="/Genesis 8.1/Male";require(growth_male(male),"G8.1M 未识别");
  Target female;female.auto_fit_base="/Genesis 8/Female";female.label="Genesis 8 Male";
  require(!growth_male(female),"显示名改变了生长配方");
  {
    auto d=growth_document(true);auto &target=d.catalog.targets[0];auto &graph=d.formulas.graphs[0];
    Morph m;m.channel_id="Genesis 8 Baby";m.label="Genesis 8 Baby (G8M)";m.id=std::string(male_baby_prefix)+m.channel_id;m.evaluable=true;
    const auto index=target.morphs.size();target.morphs.push_back(m);
    Channel c;c.binding.index=uint32_t(index);graph.morph_channels.push_back(int(graph.channels.size()));graph.channels.push_back(c);graph.prepare();
    auto s=editor::initial_snapshot(d);auto next=s.values[0].extension;next.kind=ExtensionKind::growth;next.age=3.5;next.baby_enabled=true;next.curve.enabled=true;
    require(editor::edit_growth(d,s,0,next).empty(),"男性 Baby 未参与正常生长编辑");
    near(s.values[0].morphs[index],.3,1e-6,"男性 Baby 默认半程权重不正确");
    const auto pos=std::find_if(target.morphs.begin(),target.morphs.end(),[](const auto &p){return p.label=="Youth Morph";})-target.morphs.begin();
    near(s.values[0].morphs[pos],.8*.7,1e-6,"男性年龄配方未按剩余权重混合");
    next.baby_blend=false;editor::edit_growth(d,s,0,next);near(s.values[0].morphs[pos],.8,1e-6,"关闭混合后未叠加完整男性配方");
    next.baby_blend=true;editor::edit_growth(d,s,0,next);auto disk=editor::snapshot_json(d,s);
    auto reopened=editor::initial_snapshot(d);editor::apply_snapshot_json(d,reopened,disk);require(s.values==reopened.values,"男性 Baby 保存重开丢失设置");
    next.baby_enabled=false;editor::edit_growth(d,s,0,next);
    require(s.values[0].morphs[index]==0&&s.values[0].extension.baby_scale_isolated,"复用编辑草稿关闭 Baby 后仍残留权重或丢失隔离状态");
    auto legacy=disk;auto &old=legacy["objects"][target.id];old["morphs"].erase(m.id);old["extension"].erase("male_baby_version");
    editor::apply_snapshot_json(d,reopened,legacy);require(!reopened.values[0].extension.baby_enabled&&!reopened.values[0].extension.baby_scale_isolated&&reopened.values[0].morphs[index]==0,"旧男性存档的无效标志意外开启 Baby");
    auto absent=growth_document(true);auto restored=editor::initial_snapshot(absent);J warnings;
    editor::apply_snapshot_json(absent,restored,disk,&warnings);
    require(!restored.values[0].extension.baby_enabled&&!warnings.empty()&&!restored.values[0].unlimited_morphs.contains(m.id),"卸载移植依赖后未恢复常规男性生长");
    near(restored.values[0].morphs[pos],.8,1e-6,"缺失资产时残留婴儿期衰减");
    auto &v=restored.values[0];v.extension.baby_enabled=true;
    require(apply_growth(absent.catalog.targets[0],v)==std::vector<std::string>{"Genesis 8 Baby (G8M)"},"缺少男性 Baby 时未报告驱动");
    near(v.morphs[pos],.8,1e-6,"缺少男性 Baby 时仍压低其他形变");
  }
  auto get=[](const auto &values,const char *name){for(const auto &v:values)if(v.label==name)return v.value;throw std::runtime_error("缺少男性生长测试通道");};
  for(double age:{0.,3.,8.,10.5,12.5,18.,50.}){
    const auto mid=growth_values(male,age,.5,.5),frame=growth_values(male,age,1,.5),fat=growth_values(male,age,.5,1);
    for(double strength:{-.25,0.,.25,.499}){
      for(const auto *target:{&male,&female}){
        const auto lean=growth_values(*target,age,strength,.5),neutral=growth_values(*target,age,.5,.5);
        for(const auto *label:{"Hand Propagating Scale","Foot Propagating Scale","Foot Length"})
          near(get(lean,label),get(neutral,label),0,"低体格缩小了同龄角色的手脚");
        if(target==&female)near(get(lean,"All Toes Length"),get(neutral,"All Toes Length"),0,"低体格缩短了脚趾");
      }
    }
    for(size_t i=0;i<mid.size();++i){
      const auto &v=mid[i];require(v.label!="Breasts Size"&&v.label!="Voluptuous"&&v.label!="BGM Big Girl Pear Shape"&&v.label!="GHD Width"&&v.label!="All Toes Length","男性仍依赖女性专属形变");
      require(frame[i].value==v.value||fat[i].value==v.value,"男性体格和肥胖串联同一输入");
    }
    near(get(fat,"Weight")-get(mid,"Weight"),.5,1e-12,"男性幼年或成年肥胖失效");
    const auto original=growth_values(age,.5,.5),kept=growth_values(female,age,.5,.5);
    require(kept.size()==original.size(),"G8F 参数数目改变");for(size_t i=0;i<kept.size();++i)require(kept[i].label==original[i].label&&kept[i].value==original[i].value,"男性适配影响 G8F");
  }
  const auto strong=growth_values(male,18,1,.5),weak=growth_values(male,18,0,.25);
  near(get(strong,"Stocky"),.5,1e-12,"壮实端缺少全身体架");near(get(strong,"Lithe"),0,0,"壮实端残留纤细形变");
  near(get(weak,"Lithe"),1,1e-12,"纤细端没有覆盖负 Stocky 的参照强度");near(get(weak,"Stocky"),0,0,"纤细端依赖负 Stocky");
  near(get(strong,"Bodybuilder"),.5,1e-12,"壮实体格未达到 test7 肌肉参照");
  near(get(weak,"Weight"),-.25,1e-12,"偏瘦体格未达到 test7 胖瘦参照");
  near(get(strong,"Hand Propagating Scale"),.1,1e-12,"壮实体格手部比例错误");
  near(get(weak,"Hand Propagating Scale"),0,0,"成年男性纤细体格缩小了手部");
  near(get(growth_values(male,3,1,.5),"Bodybuilder"),0,0,"幼年应用了成年健美形变");
  for(const char *name:{"Youth Head Proportion","Youth Shape Narrow","Youth Shape Adjust"}){
    const auto child=get(growth_values(male,3,.5,.5),name),teen=get(growth_values(male,10,.5,.5),name);
    require(child>teen&&teen>0&&get(strong,name)==0,"幼态比例未随年龄退出");
    near(get(growth_values(male,10,1,1),name),teen,0,"幼态比例受体格或肥胖影响");
  }
  require(get(growth_values(male,18,1.5,.5),"Bodybuilder")>get(strong,"Bodybuilder"),"男性体格被截断到旧建议范围");
  auto d=growth_document(true);auto state=editor::initial_snapshot(d);auto &value=state.values[0];auto next=value.extension;next.kind=ExtensionKind::growth;next.age=18;next.strength=1;next.curve.enabled=true;
  require(editor::edit_growth(d,state,0,next).empty(),"男性配方缺少未支持的女性通道");const auto saved=value;
  {
    auto adjusted=state;const auto &target=d.catalog.targets[0];
    const auto shoulder=size_t(std::find_if(target.morphs.begin(),target.morphs.end(),[](const auto &m){return m.label=="Shoulders Width";})-target.morphs.begin());
    auto body=saved.extension;body.shoulder_offset=-.25;
    for(double strength:{1.,2.,1.}){
      body.strength=strength;require(editor::edit_growth(d,adjusted,0,body).empty(),"男性肩宽偏移不可用");
      near(adjusted.values[0].morphs.at(shoulder),get(growth_values(target,body.shape_age(),strength,body.fatness),"Shoulders Width")-.25,1e-6,"男性整体体型重算时丢失或重复应用肩宽偏移");
    }
    body.shoulder_offset=0;editor::edit_growth(d,adjusted,0,body);
    require(adjusted.values[0]==saved,"男性肩宽偏移归零后未还原角色");
  }
  for(int n=0;n<10;++n){next.age=3;next.strength=0;editor::edit_growth(d,state,0,next);editor::edit_growth(d,state,0,saved.extension);}
  require(value.morphs==saved.morphs,"男性往返留下上次形变");near(value.transform.general_scale,saved.transform.general_scale,1e-12,"男性曲线往返缩放漂移");
  next=saved.extension;next.age=50;editor::edit_growth(d,state,0,next);require(value.morphs==saved.morphs,"男性规划年龄后形态继续变化");
  next.baby_enabled=true;require(editor::edit_growth(d,state,0,next).empty(),"男性忽略婴儿期开关时误报缺失");require(value.morphs==saved.morphs&&!value.extension.baby_scale_isolated,"男性受到 Baby 混合影响");
  auto &target=d.catalog.targets[0];const auto index=size_t(std::find_if(target.morphs.begin(),target.morphs.end(),[](const auto &m){return m.label=="Bodybuilder";})-target.morphs.begin());
  target.morphs[index].locked=true;next.strength=.5;auto missing=editor::edit_growth(d,state,0,next);require(missing==std::vector<std::string>{"Bodybuilder"}&&value.morphs[index]==saved.morphs[index],"男性锁定参数被覆盖或未报告");
  target.morphs[index].locked=false;editor::edit_growth(d,state,0,next);require(value.morphs[index]==0,"体格降低后未清除肌肉总控");
  // 从已有的负 Stocky、Lithe 和子通道输入开始，结果必须与干净起点一致。
  auto clean=editor::initial_snapshot(d),dirty=clean;
  for(size_t m=0;m<target.morphs.size();++m){const auto &label=target.morphs[m].label;
    if(label=="Stocky")dirty.values[0].morphs[m]=-.5f;
    else if(label=="Lithe"||label=="Youth Head Proportion"||label=="Youth Shape Narrow"||label=="Youth Shape Adjust"||label=="Heavy"||label=="Thin"||label=="Bodybuilder Size"||label=="Bodybuilder Details")dirty.values[0].morphs[m]=.8f;
  }
  editor::edit_growth(d,clean,0,next);editor::edit_growth(d,dirty,0,next);
  require(clean.values[0]==dirty.values[0],"男性配方仍叠加原场景身体偏置");
  const auto stocky=size_t(std::find_if(target.morphs.begin(),target.morphs.end(),[](const auto &m){return m.label=="Stocky";})-target.morphs.begin());
  target.morphs[stocky].clamped=true;target.morphs[stocky].minimum=0;target.morphs[stocky].maximum=1;
  next.strength=0;editor::edit_growth(d,dirty,0,next);require(dirty.values[0].morphs[stocky]==0,"普通限位资产需要负 Stocky");
  target.morphs[stocky].evaluable=false;next.strength=1;missing=editor::edit_growth(d,dirty,0,next);
  require(missing==std::vector<std::string>{"Stocky"}&&dirty.values[0].morphs[stocky]==0,"不可用体架资产未报告或被强行写入");
  // Weight 通过带正负号的 ERC 分别驱动 Heavy / Thin，靠子项资产限位分离两端。
  auto erc=growth_document(true);auto &et=erc.catalog.targets[0];auto &graph=erc.formulas.graphs[0];
  auto channel=[&](const char *label){return size_t(std::find_if(et.morphs.begin(),et.morphs.end(),[&](const auto &m){return m.label==label;})-et.morphs.begin());};
  const auto weight=channel("Weight"),heavy=channel("Heavy"),thin=channel("Thin");
  for(const auto [child,sign]:std::vector<std::pair<size_t,double>>{{heavy,1},{thin,-1}}){
    et.morphs[child].clamped=true;et.morphs[child].minimum=0;et.morphs[child].maximum=1;
    graph.channels[child].clamped=true;runtime::Expression e;e.owner=uint32_t(weight);e.output=uint32_t(child);e.code={{Op::channel,0,uint32_t(weight)},{Op::constant,sign},{Op::mult}};graph.expressions.push_back(e);
  }
  graph.prepare();auto es=editor::initial_snapshot(erc);auto &ev=es.values[0];
  for(double fatness:{.75,.25,.5}){
    ev.morphs[heavy]=ev.morphs[thin]=.8f;ev.unlimited_morphs.insert(et.morphs[heavy].id);ev.unlimited_morphs.insert(et.morphs[thin].id);
    next.fatness=fatness;require(editor::edit_growth(erc,es,0,next).empty(),"男性 ERC 测试缺少通道");
    FormulaRuntime formula(graph);for(size_t m=0;m<et.morphs.size();++m){formula.set(uint32_t(m),ev.morphs[m]);formula.set_unlimited(uint32_t(m),ev.unlimited_morphs.contains(et.morphs[m].id));}formula.evaluate();
    near(formula.values()[heavy],std::max(0.,fatness-.5),1e-6,"清理 Heavy 后总控失效或出现负向形变");
    near(formula.values()[thin],std::max(0.,.5-fatness),1e-6,"清理 Thin 后总控失效或出现负向形变");
  }
  // 17b 保存了 6.1% 的男性：Youth Morph 的 -0.445 根缩放不能再直接相减。
  auto small=growth_document(true);small.skeletons.skins[0].root_general_scale=.061f;small.skeletons.skins[0].weights.resize(8,{{0,1}});
  auto &sg=small.formulas.graphs[0];const auto &st=small.catalog.targets[0];
  const auto youth=uint32_t(std::find_if(st.morphs.begin(),st.morphs.end(),[](const auto &m){return m.label=="Youth Morph";})-st.morphs.begin());
  sg.expressions[0].owner=youth;sg.expressions[0].code={{Op::channel,0,youth},{Op::constant,-.445},{Op::mult}};
  Channel local_scale;local_scale.binding={Property::general_scale,1,0};local_scale.initial=1;sg.channels.push_back(local_scale);
  Expression local;local.owner=youth;local.output=uint32_t(sg.channels.size()-1);local.code={{Op::channel,0,youth},{Op::constant,.2},{Op::mult}};sg.expressions.push_back(local);sg.prepare();
  require(growth_male_scale_formulas(st,sg)==std::vector<uint32_t>{0},"男性隔离误包含了局部骨架比例");
  auto ss=editor::initial_snapshot(small);ss.values[0].extension.kind=ExtensionKind::growth;ss.values[0].morphs[youth]=.1f;
  const auto authored=ss;
  auto sc=small.loaded.scene;DeformationRuntime runtime(sc,small.catalog.targets,small.skeletons.skins,small.formulas.graphs);runtime.evaluate(ss.values,ss.poses);
  near(runtime.effective_poses()[0][0].general_scale*.061,.061-.0445,1e-6,"未应用生长就改变了男性根缩放");
  const auto manual=ss.values[0].morphs;auto sn=ss.values[0].extension;sn.curve.enabled=true;
  editor::edit_growth(small,ss,0,sn,false);require(ss.values[0].morphs==manual&&ss.values[0].extension.male_scale_isolated,"仅启用曲线改写了 Morph 或未隔离根缩放");
  auto check_scale=[&](double expected){runtime.evaluate(ss.values,ss.poses);near(runtime.effective_poses()[0][0].general_scale*small.skeletons.skins[0].root_general_scale*ss.values[0].transform.general_scale*100,expected,1e-5,"微小男性曲线缩放错误");near(runtime.effective_poses()[0][1].general_scale,1+.2*ss.values[0].morphs[youth],1e-6,"隔离根缩放破坏了局部骨架比例");};
  check_scale(growth_curve_scale(sn.curve,sn.age));
  for(double age:{0.,3.,8.,18.,50.,3.}){sn.age=age;editor::edit_growth(small,ss,0,sn);check_scale(growth_curve_scale(sn.curve,age));}
  const auto before_off=ss.values[0];sn.curve.enabled=false;editor::edit_growth(small,ss,0,sn,false);
  require(ss.values[0].extension.male_scale_isolated&&ss.values[0].transform==before_off.transform,"关闭曲线恢复了负缩放或改变了外形");
  check_scale(growth_curve_scale(sn.curve,sn.age));
  sn.age+=1;editor::edit_growth(small,ss,0,sn);check_scale(growth_curve_scale(sn.curve,3)+sn.sensitivity);
  auto restored=editor::initial_snapshot(small);editor::apply_snapshot_json(small,restored,editor::snapshot_json(small,ss));require(restored.values==ss.values,"男性缩放隔离保存重开丢失");
  runtime.evaluate(authored.values,authored.poses);near(runtime.effective_poses()[0][0].general_scale*.061,.061-.0445,1e-6,"撤销男性生长后根缩放公式未恢复");
}

static void real_male_baby(const fs::path &file,const fs::path &output){
  std::cout.setf(std::ios::unitbuf);std::cout<<"Loading male Baby reference scene\n";
  auto d=load(fs::absolute(file));const auto original=editor::initial_snapshot(d);auto saved=original;
  auto scene=d.loaded.scene;runtime::DeformationRuntime runtime(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  J report=J::array();
  for(size_t t=0;t<d.catalog.targets.size();++t){
    const auto &target=d.catalog.targets[t];if(!runtime::growth_male(target)||!editor::growth_character(d,t))continue;
    const auto *baby=runtime::growth_baby_morph(target);
    if(!baby){
      for(const auto &diag:d.catalog.report["diagnostics"])if(diag.value("feature","")=="g8m_baby")std::cerr<<diag.dump()<<'\n';
      for(const auto &m:target.morphs)if(m.id.starts_with(runtime::male_baby_prefix)&&(!m.unsupported.empty()||!m.limitation.empty()))std::cerr<<m.label<<" "<<m.unsupported<<" "<<m.limitation<<'\n';
      throw std::runtime_error("真实男性角色缺少完整婴儿形态："+target.label);
    }
    std::cout<<"Checking "<<target.label<<'\n';
    auto channel=[&](std::string_view id){
      const auto i=std::find_if(target.morphs.begin(),target.morphs.end(),[&](const auto &m){return m.channel_id==id&&m.alias_morph<0&&m.evaluable;});
      require(i!=target.morphs.end(),"未找到预期的男性 Baby 通道");return size_t(i-target.morphs.begin());
    };
    const auto &graph=d.formulas.graphs[t];const size_t skin=size_t(graph.skin);
    const auto &rig=d.skeletons.skins[skin];const auto mesh=scene.instances[target.instance].mesh;
    auto joint=[&](const std::string &id){auto it=std::find_if(rig.joints.begin(),rig.joints.end(),[&](const auto &j){return j.id==id;});require(it!=rig.joints.end(),"缺少测试骨骼");return size_t(it-rig.joints.begin());};
    const auto shape=channel("G8Baby_Shape"),elbow=channel("G8BABY_FrArmBend_135_JCM_L"),knee=channel("G8BABY_ShinBend_130_JCM_L");
    const auto blink=channel("ECTRLEyesClosedL"),eye=channel("G8BABY_EyesClosed_ADJ_L");
    const auto forearm=joint("lForeArm"),shin=joint("lShin");
    const auto &shape_morph=target.morphs[shape];
    require(shape_morph.offset_count()==scene.meshes[mesh].positions.size()&&shape_morph.formula_count>=1134,"主形态顶点或骨架公式不完整");
    require(std::count_if(target.morphs.begin(),target.morphs.end(),[](const auto &m){return m.id.starts_with(runtime::male_baby_prefix)&&m.evaluable;})==27,"Baby 移植通道不完整");
    require(runtime::growth_baby_scale_formulas(target,graph).size()==1,"未唯一识别男性 Baby 根缩放");
    auto s=original;auto next=s.values[t].extension;next.kind=runtime::ExtensionKind::growth;next.age=0;next.curve.enabled=true;
    next.baby_enabled=false;next.baby_blend=false;next.baby_strength=1;next.baby_begin=0;next.baby_end=7;
    s.poses[skin][forearm].rotation_degrees.y=-135;s.poses[skin][shin].rotation_degrees.x=130;
    const auto blink_control=target.auto_fit_base.find("8.1")!=std::string::npos?channel("facs_jnt_EyeBlinkLeft"):blink;
    runtime::set_parameter(target,s.values[t],blink_control,1);
    auto evaluate=[&]{
      const auto missing=editor::edit_growth(d,s,t,next);require(std::find(missing.begin(),missing.end(),"Genesis 8 Baby (G8M)")==missing.end(),"求值未使用男性 Baby");
      runtime.evaluate(s.values,s.poses);
      for(const auto &v:scene.meshes)for(const auto &p:v.positions)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"身体或穿戴顶点非有限");
      for(const auto &v:runtime.effective_poses())for(const auto &p:v)require(p.general_scale>0&&std::isfinite(p.general_scale),"骨架缩放无效");
      for(const auto &v:runtime.graft_seams())require(v.max_gap_m<1e-5,"男性婴儿形态接缝分离");
      for(size_t k=0;k<s.values.size();++k)if(k!=t)require(s.values[k]==original.values[k],"男性婴儿形态改写其他对象输入");
    };
    evaluate();const auto baseline=scene.meshes[mesh].positions;const auto rest_pose=runtime.effective_poses()[skin];
    const auto neutral=runtime.effective()[t];near(neutral[eye]+neutral[elbow]+neutral[knee],0,1e-6,"未启用时触发 Baby 修正");
    std::vector<uint32_t> followers;std::vector<std::vector<ir::Vec3>> follower_meshes;
    const auto host_node=target.id.substr(0,target.id.rfind('/'));
    for(const auto &f:d.catalog.targets)if((f.conform_target=="#"+host_node||f.conform_target==host_node)&&scene.instances[f.instance].visible){
      const auto index=scene.instances[f.instance].mesh;followers.push_back(index);follower_meshes.push_back(scene.meshes[index].positions);
    }
    J cases=J::array();next.baby_enabled=true;
    for(bool blend:{false,true})for(double age:{0.,3.5,7.,12.,0.}){
      next.age=age;next.baby_blend=blend;evaluate();
      const auto w=runtime::growth_baby_weight(next);const auto &weights=runtime.effective()[t];
      near(weights[shape],w,1e-6,"男性形态未按年龄衰减");
      const auto &pose=runtime.effective_poses()[skin];
      near(weights[elbow],std::clamp(-double(pose[forearm].rotation_degrees.y)/135*w,0.,1.),2e-5,"男性屈肘修正错误");
      near(weights[knee],std::clamp(double(pose[shin].rotation_degrees.x)/130*w,0.,1.),2e-5,"男性屈膝修正错误");
      near(weights[eye],std::clamp(double(weights[blink])*w,0.,1.),2e-5,"男性闭眼修正错误");
      near(pose[0].general_scale*rig.root_general_scale*s.values[t].transform.general_scale*100,runtime::growth_curve_scale(next.curve,age),2e-4,"Baby 重复改变根缩放");
      if(!blend&&age==0){
        require(scene.meshes[mesh].positions!=baseline&&pose[shin].center_offset_cm!=rest_pose[shin].center_offset_cm,"男性身体或膝关节未随婴儿形态改变");
        require(weights[elbow]>.5&&weights[knee]>.5&&weights[eye]>.5,"实际姿势未触发动作修正");
        for(size_t k=0;k<followers.size();++k)if(!follower_meshes[k].empty())require(scene.meshes[followers[k]].positions!=follower_meshes[k],"穿戴未跟随婴儿形态");
      }
      const auto weight=editor::measure_object(d,s,t);require(weight.height_cm>0&&std::isfinite(weight.height_cm)&&weight.kg>0&&std::isfinite(weight.kg),"男性婴儿期测量无效");
      cases.push_back({{"age",age},{"blend",blend},{"baby",weights[shape]},{"eye",weights[eye]},{"elbow",weights[elbow]},{"knee",weights[knee]},{"height_cm",weight.height_cm},{"kg",weight.kg}});
    }
    auto preview=next;preview.baby_strength=.6;editor::edit_growth(d,saved,t,preview);
    next.baby_enabled=false;next.baby_blend=false;evaluate();require(scene.meshes[mesh].positions==baseline,"关闭男性 Baby 未恢复原网格");
    report.push_back({{"target",target.id},{"followers",followers.size()},{"cases",std::move(cases)}});
  }
  require(!report.empty(),"场景没有男性角色");fs::create_directories(output);
  const auto path=output/(file.stem().string()+"-male-baby.dufex");editor::save_scene_extension(path,d,saved);
  auto reopened=editor::load_scene_extension(path,{"H:/g1","H:/g3","C:/Users/Public/Documents/My DAZ 3D Library","C:/Users/xatia/Documents/DAZ 3D/Studio/My Library"},2);
  require(editor::snapshot_json(*reopened.document,reopened.snapshot)==editor::snapshot_json(d,saved),"男性 Baby 保存重开不一致");
  auto restored_scene=reopened.document->loaded.scene;runtime::DeformationRuntime restored(restored_scene,reopened.document->catalog.targets,reopened.document->skeletons.skins,reopened.document->formulas.graphs);
  restored.evaluate(reopened.snapshot.values,reopened.snapshot.poses);runtime.evaluate(saved.values,saved.poses);
  for(const auto &t:d.catalog.targets)if(runtime::growth_male(t))require(scene.meshes[scene.instances[t.instance].mesh].positions==restored_scene.meshes[restored_scene.instances[t.instance].mesh].positions,"男性 Baby 重开后实际网格不同");
  std::ofstream(output/"report.json")<<report.dump(2);std::cout<<"PASS male Baby: "<<report.size()<<" figures, pose correctives, aging, isolated scale, follow, seams and save/reopen\n";
}

static void real_growth_genitalia(const fs::path &file){
  std::cout<<"Loading test7 graft references"<<std::endl;
  auto d=load(fs::absolute(file));auto state=editor::initial_snapshot(d);const auto original=state;
  auto scene=d.loaded.scene;
  runtime::DeformationRuntime deformation(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  auto evaluate=[&]{deformation.evaluate(state.values,state.poses);for(const auto &seam:deformation.graft_seams())require(seam.max_gap_m<1e-5,"局部比例修改后接缝分离");};
  evaluate();
  const auto initial=deformation.effective_poses();
  size_t verified=0;
  for(size_t host=0;host<d.catalog.targets.size();++host){
    const auto &target=d.catalog.targets[host];
    const bool young=target.label=="Lee 8 (2)";
    if(!young&&target.label!="Lee 8"){
      require(!editor::has_active_growth_genitalia(d,state,host),"其他对象开放了局部比例编辑");
      continue;
    }
    require(editor::has_active_growth_genitalia(d,state,host),"未识别当前男性角色启用的 Geograft");
    const auto grafts=editor::geograft_targets(d,host);require(grafts.size()==1,"test7 男性附件数量错误");
    const size_t graft=grafts.front(),skin=size_t(d.formulas.graphs[graft].skin);
    const auto &rig=d.skeletons.skins.at(skin);const auto &mesh=scene.meshes.at(scene.instances[rig.instance].mesh);
    auto check=[&](double common,double gen3){
      size_t count=0;
      for(size_t j=0;j<rig.joints.size();++j){
        const auto &id=rig.joints[j].id;
        if(id!="Testes"&&id!="rTeste"&&id!="lTeste"&&(id.size()!=4||!id.starts_with("Gen")||id.back()<'1'||id.back()>'6'))continue;
        near(deformation.effective_poses()[skin][j].general_scale,id=="Gen3"?gen3:common,1e-6,"实际骨骼未命中模板");
        ++count;
      }
      require(count==9,"实际模板骨骼不全");
      for(size_t other=0;other<initial.size();++other)if(d.skeletons.skins[other].joints.front().id=="G8MGenitalia"&&other!=skin)
        require(deformation.effective_poses()[other]==initial[other],"一名角色驱动了另一名角色的附件");
    };
    check(young?.8:1.4,young?.8:1.5);
    auto next=state.values[host].extension;next.kind=runtime::ExtensionKind::growth;next.curve.enabled=true;
    auto at=[&](double age){next.age=age;editor::edit_growth(d,state,host,next);evaluate();};
    at(3);check(.8,.8);at(18);check(1.4,1.5);at(45);check(1.4,1.5);
    const auto body=scene.meshes.at(scene.instances[target.instance].mesh).positions,adult_mesh=mesh.positions;
    next.curve.genitalia_adult_scale=175;
    editor::edit_growth(d,state,host,next,false);evaluate();check(1.75,1.875);
    require(mesh.positions!=adult_mesh&&body==scene.meshes.at(scene.instances[target.instance].mesh).positions,"独立比例编辑没有只更新附件网格");
    state.values[graft].graft_enabled=false;evaluate();check(young?.8:1.4,young?.8:1.5);
    require(!editor::has_active_growth_genitalia(d,state,host),"关闭对应附件后仍可编辑");
    at(12);check(young?.8:1.4,young?.8:1.5);
    state.values[graft].graft_enabled=true;evaluate();
    const auto p=runtime::growth_puberty_progress(next.curve,12);check(std::lerp(.8,1.75,p),std::lerp(.8,1.875,p));
    auto restored=editor::initial_snapshot(d);editor::apply_snapshot_json(d,restored,editor::snapshot_json(d,state));
    require(restored.values==state.values&&restored.poses==original.poses,"保存往返改写了输入骨骼或丢失附件端点");
    next.curve.enabled=false;editor::edit_growth(d,state,host,next,false);evaluate();check(young?.8:1.4,young?.8:1.5);
    state=original;evaluate();++verified;
  }
  require(verified==2,"未覆盖 test7 两个男性模板");
  std::cout<<"PASS test7: both rigs, local scale endpoints, mesh changes, independent activation, seams and restore"<<std::endl;
}

static void real_growth_male(const fs::path &file,const fs::path &output){
  std::cout.setf(std::ios::unitbuf);std::cout<<"Loading G8M reference scene\n";
  auto d=load(fs::absolute(file));const auto original=editor::initial_snapshot(d);fs::create_directories(output);
  auto saved=original;J report={{"source",file.generic_string()},{"figures",J::array()}};size_t count=0;
  for(size_t t=0;t<d.catalog.targets.size();++t){const auto &target=d.catalog.targets[t];if(!runtime::growth_male(target)||!editor::growth_character(d,t))continue;++count;
    std::cout<<"Checking "<<target.label<<" ("<<target.auto_fit_base<<")\n";
    J figure={{"target",target.id},{"label",target.label},{"cases",J::array()}};
    // 独立标准站姿测量也导出实际求值后的网格，供体态对照。
    auto baseline=original;baseline.values[t].extension.kind=runtime::ExtensionKind::growth;
    const auto reference=editor::measure_object(d,baseline,t,{},true);
    std::ofstream(output/("reference-"+std::to_string(t)+".html"))<<editor::weight_inspection_html(reference);
    std::ofstream(output/("reference-"+std::to_string(t)+".json"))<<editor::weight_inspection_json(reference).dump();
    figure["reference"]={{"height_cm",reference.height_cm},{"kg",reference.kg}};
    auto scene=d.loaded.scene;runtime::DeformationRuntime deformation(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
    std::map<std::string,runtime::WeightResult> results;
    struct Case{const char *name;double overall,fatness,waist=0,chest=0;};
    for(const Case test:std::vector<Case>{{"neutral",.5,.5},{"weak",0,.5},{"strong",1,.5},{"lean",.5,.25},{"heavy",.5,1},
                                          {"waist-low",.5,.5,-.25},{"waist-high",.5,.5,.25},{"chest-low",.5,.5,0,-.25},{"chest-high",.5,.5,0,.25}}){
      auto s=original;auto next=s.values[t].extension;next.kind=runtime::ExtensionKind::growth;next.age=18;next.strength=test.overall;next.fatness=test.fatness;next.waist_offset=test.waist;next.fullness_offset=test.chest;next.curve.enabled=true;
      const auto missing=editor::edit_growth(d,s,t,next);require(missing.empty(),"真实 G8M 配方有不可用 Morph");
      for(size_t other=0;other<s.values.size();++other)if(other!=t)require(s.values[other]==original.values[other],"男性形变串改其他角色或穿戴");
      require(s.poses==original.poses,"男性配方改写了角色姿势");
      if(std::string(test.name)=="neutral"){
        auto dirty=original;
        for(size_t m=0;m<target.morphs.size();++m){const auto &morph=target.morphs[m];if(morph.alias_morph>=0)continue;
          if(morph.label=="Stocky")dirty.values[t].morphs[m]=-.5f;
          else if(morph.label=="Lithe"||morph.label=="Youth Head Proportion"||morph.label=="Youth Shape Narrow"||morph.label=="Youth Shape Adjust"||morph.label=="Heavy"||morph.label=="Thin"||morph.label=="Bodybuilder Size"||morph.label=="Bodybuilder Details")dirty.values[t].morphs[m]=.8f;
        }
        require(editor::edit_growth(d,dirty,t,next).empty()&&dirty.values[t]==s.values[t],"真实场景受旧体型输入残留影响");
        figure["independent_of_prior_body_inputs"]=true;
      }
      deformation.evaluate(s.values,s.poses);
      for(const auto &mesh:scene.meshes)for(const auto &p:mesh.positions)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"男性形变或附件跟随产生无效网格");
      for(const auto &poses:deformation.effective_poses())for(const auto &p:poses)require(std::isfinite(p.general_scale)&&p.general_scale>0&&p.scale.x>0&&p.scale.y>0&&p.scale.z>0,"男性体态或附件骨骼缩放无效");
      double seam_gap=0;for(const auto &seam:deformation.graft_seams()){seam_gap=std::max(seam_gap,seam.max_gap_m);require(seam.max_gap_m<1e-5,"男性体态变化导致 GeoGraft 接缝分离");}
      J driven=J::object();
      for(size_t m=0;m<target.morphs.size();++m){const auto &morph=target.morphs[m];if(morph.alias_morph>=0)continue;
        if(morph.label=="Heavy"||morph.label=="Thin"||morph.label=="Bodybuilder Size"||morph.label=="Bodybuilder Details"){
          require(s.values[t].morphs[m]==0,"总控子通道仍有直接输入");
          const double effective=deformation.effective()[t][m];driven[morph.label]=effective;
          const double drive=morph.label=="Thin"?.5-test.fatness:morph.label=="Heavy"?test.fatness-.5:test.overall-.5;
          const double expected=std::max(0.,drive);
          near(effective,expected,1e-6,"男性子形变 ERC 重复叠加或未生效");
        }
      }
      const auto weight=editor::measure_object(d,s,t,{},true);require(std::isfinite(weight.kg)&&weight.kg>0&&weight.height_cm>0,"男性形体测量无效");
      for(const auto &p:weight.inspection->positions)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"男性形变顶点无效");
      results[test.name]=weight;J values=J::object();
      for(const auto &v:runtime::growth_values(target,18,test.overall,test.fatness))values[v.label]=v.value;
      for(const auto &[label,input]:s.values[t].growth_morph_inputs)values[label]=input.applied;
      figure["cases"].push_back({{"name",test.name},{"overall",test.overall},{"fatness",test.fatness},{"waist_offset",test.waist},{"fullness_offset",test.chest},{"height_cm",weight.height_cm},{"kg",weight.kg},{"liters",weight.liters},{"morphs",values},{"effective_children",driven},{"graft_max_gap_m",seam_gap},{"missing",missing}});
      const auto prefix=std::to_string(t)+"-"+test.name;
      std::ofstream(output/(prefix+".html"))<<editor::weight_inspection_html(weight);
      std::ofstream(output/(prefix+".json"))<<editor::weight_inspection_json(weight).dump();
      if(std::string(test.name)=="strong")saved.values[t]=s.values[t];
    }
    require(results.at("weak").liters<results.at("neutral").liters&&results.at("neutral").liters<results.at("strong").liters,"男性整体体型未产生单调体积变化");
    require(results.at("lean").liters<results.at("neutral").liters&&results.at("neutral").liters<results.at("heavy").liters,"相同男性身架下独立肥胖未按预期改变体积");
    auto s=original;
    J ages=J::array();
    for(double adult:{8.,18.,25.}){double adult_height=0,adult_kg=0;for(double age:{0.,.5,3.,8.,adult,50.,adult}){
      auto next=s.values[t].extension;next.kind=runtime::ExtensionKind::growth;next.curve.enabled=true;runtime::resize_growth_curve(next.curve,adult);next.age=age;
      require(editor::edit_growth(d,s,t,next).empty(),"男性曲线缺失形变");deformation.evaluate(s.values,s.poses);
      for(const auto &seam:deformation.graft_seams())require(seam.max_gap_m<1e-5,"男性年龄变化导致 GeoGraft 接缝分离");
      const auto skin=size_t(d.formulas.graphs[t].skin);const double scale=deformation.effective_poses()[skin][0].general_scale*d.skeletons.skins[skin].root_general_scale*s.values[t].transform.general_scale*100;
      near(scale,runtime::growth_curve_scale(next.curve,age),2e-4,"男性 ERC 未补偿到曲线 Scale");
      for(const auto &p:deformation.effective_poses()[skin])require(std::isfinite(p.general_scale)&&p.general_scale>0&&p.scale.x>0&&p.scale.y>0&&p.scale.z>0,"男性生长骨骼缩放无效");
      const bool capture=adult==18&&(age==3||age==8||age==18);const auto weight=editor::measure_object(d,s,t,{},capture);if(age==adult){adult_height=weight.height_cm;adult_kg=weight.kg;}if(age>adult){near(weight.height_cm,adult_height,1e-5,"男性成年后身高变化");near(weight.kg,adult_kg,1e-5,"男性成年后体重变化");}
      if(capture)std::ofstream(output/(std::to_string(t)+"-age-"+std::to_string(int(age))+".json"))<<editor::weight_inspection_json(weight).dump();
      ages.push_back({{"age",age},{"planned_age",adult},{"scale",scale},{"height_cm",weight.height_cm},{"kg",weight.kg}});
    }}
    figure["curve"]=ages;report["figures"].push_back(figure);
  }
  require(count>=2,"场景未识别两名 G8M 参照角色");
  const auto path=output/(file.stem().string()+"-male-growth.dufex");editor::save_scene_extension(path,d,saved);
  auto restored=editor::load_scene_extension(path,{"H:/G1","H:/G3","C:/Users/Public/Documents/My DAZ 3D Library","C:/Users/xatia/Documents/DAZ 3D/Studio/My Library"},2);
  require(editor::snapshot_json(*restored.document,restored.snapshot)==editor::snapshot_json(d,saved),"男性生长保存重开不一致");
  report["save_reopen"]=true;std::ofstream(output/"report.json")<<report.dump(2);
  std::cout<<"PASS G8M: "<<count<<" figures, overall body and local offsets, real geometry, curves, save/reopen\n";
}
