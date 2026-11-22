static void growth_male_checks(){
  using namespace runtime;
  Target male;male.auto_fit_base="/Genesis 8/Male";require(growth_male(male),"G8M 未识别");
  male.auto_fit_base="/Genesis 8.1/Male";require(growth_male(male),"G8.1M 未识别");
  Target female;female.auto_fit_base="/Genesis 8/Female";female.label="Genesis 8 Male";
  require(!growth_male(female),"显示名改变了生长配方");
  auto get=[](const auto &values,const char *name){for(const auto &v:values)if(v.label==name)return v.value;throw std::runtime_error("缺少男性生长测试通道");};
  for(double age:{0.,3.,8.,10.5,12.5,18.,50.}){
    const auto mid=growth_values(male,age,.5,.5),frame=growth_values(male,age,1,.5),fat=growth_values(male,age,.5,1);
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
  near(get(weak,"Hand Propagating Scale"),-.1,1e-12,"纤细体格手部比例错误");
  near(get(growth_values(male,3,1,.5),"Bodybuilder"),0,0,"幼年应用了成年健美形变");
  for(const char *name:{"Youth Head Proportion","Youth Shape Narrow","Youth Shape Adjust"}){
    const auto child=get(growth_values(male,3,.5,.5),name),teen=get(growth_values(male,10,.5,.5),name);
    require(child>teen&&teen>0&&get(strong,name)==0,"幼态比例未随年龄退出");
    near(get(growth_values(male,10,1,1),name),teen,0,"幼态比例受体格或肥胖影响");
  }
  require(get(growth_values(male,18,1.5,.5),"Bodybuilder")>get(strong,"Bodybuilder"),"男性体格被截断到旧建议范围");
  auto d=growth_document(true);auto state=editor::initial_snapshot(d);auto &value=state.values[0];auto next=value.extension;next.kind=ExtensionKind::growth;next.age=18;next.strength=1;next.fatness=1;next.curve.enabled=true;
  require(editor::edit_growth(d,state,0,next).empty(),"男性配方缺少未支持的女性通道");const auto saved=value;
  for(int n=0;n<10;++n){next.age=3;next.strength=0;next.fatness=0;editor::edit_growth(d,state,0,next);editor::edit_growth(d,state,0,saved.extension);}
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
    struct Case{const char *name;double strength,fatness;};
    for(const auto &test:std::vector<Case>{{"neutral",.5,.5},{"frame-low",0,.5},{"frame-high",1,.5},{"fat-low",.5,0},{"fat-high",.5,1},{"weak",0,.25},{"strong",1,.5}}){
      auto s=original;auto next=s.values[t].extension;next.kind=runtime::ExtensionKind::growth;next.age=18;next.strength=test.strength;next.fatness=test.fatness;next.curve.enabled=true;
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
          const double expected=morph.label=="Heavy"?std::max(0.,test.fatness-.5):morph.label=="Thin"?std::max(0.,.5-test.fatness):std::max(0.,test.strength-.5);
          near(effective,expected,1e-6,"男性子形变 ERC 重复叠加或未生效");
        }
      }
      const auto weight=editor::measure_object(d,s,t,{},true);require(std::isfinite(weight.kg)&&weight.kg>0&&weight.height_cm>0,"男性形体测量无效");
      for(const auto &p:weight.inspection->positions)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"男性形变顶点无效");
      results[test.name]=weight;J values=J::object();
      for(const auto &v:runtime::growth_values(target,18,test.strength,test.fatness))values[v.label]=v.value;
      figure["cases"].push_back({{"name",test.name},{"strength",test.strength},{"fatness",test.fatness},{"height_cm",weight.height_cm},{"kg",weight.kg},{"liters",weight.liters},{"morphs",values},{"effective_children",driven},{"graft_max_gap_m",seam_gap},{"missing",missing}});
      const auto prefix=std::to_string(t)+"-"+test.name;
      std::ofstream(output/(prefix+".html"))<<editor::weight_inspection_html(weight);
      std::ofstream(output/(prefix+".json"))<<editor::weight_inspection_json(weight).dump();
      if(std::string(test.name)=="strong")saved.values[t]=s.values[t];
    }
    require(results.at("fat-low").liters<results.at("neutral").liters&&results.at("neutral").liters<results.at("fat-high").liters,"男性肥胖未产生单调体积变化");
    require(results.at("frame-low").liters<results.at("neutral").liters&&results.at("neutral").liters<results.at("frame-high").liters,"男性体格未产生单调体积变化");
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
  std::cout<<"PASS G8M: "<<count<<" figures, independent physique/fat, real geometry, curves, save/reopen\n";
}
