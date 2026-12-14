static double composition_value(double age,double strength,double fatness,const char *label){
  for(const auto &v:runtime::growth_values(age,strength,fatness))if(v.label==label)return v.value;
  throw std::runtime_error("缺少体型测试通道");
}
static void regional_body_controls(){
  using namespace runtime;
  auto d=growth_document();auto &target=d.catalog.targets[0];auto &graph=d.formulas.graphs[0];
  std::map<std::string,size_t> index;
  for(size_t i=0;i<target.morphs.size();++i)index[target.morphs[i].label]=i;
  for(const char *label:{"Shoulders Width","Shoulders Size","Upper Arms Size","Forearms Size","Thighs Size","Shins Size",
                         "GHD Hip Round","Waist Width","Ribcage Size","Love Handles","Waist Slim","GHD Waist Thin",
                         "Breasts Gone","Glutes Upper Depth","Glutes Lower Depth"}){
    const size_t i=target.morphs.size();index[label]=i;
    Morph m;m.id=m.label=label;m.evaluable=true;m.clamped=true;m.minimum=-1;m.maximum=1;
    target.morphs.push_back(m);
    Channel c;c.binding.index=uint32_t(i);graph.morph_channels.push_back(int(graph.channels.size()));graph.channels.push_back(c);
  }
  graph.prepare();
  auto s=editor::initial_snapshot(d);auto &p=s.values[0];
  const auto shoulder=index.at("Shoulders Width"),waist=index.at("Waist Slim");
  p.morphs[shoulder]=.2f;p.morphs[waist]=.15f;p.extension.kind=ExtensionKind::growth;
  {
    auto imported=s;auto &figure=imported.values[0];figure.extension.age=18;
    const auto chest=index.at("Breasts Size");
    figure.morphs[chest]=.4f;figure.morphs[index.at("Weight")]=-.17f;figure.morphs[index.at("Glutes Upper Depth")]=.61f;
    figure.growth_morph_inputs["Glutes Upper Depth"]={.11f,.61f};figure.transform.general_scale=.85;
    const auto original=figure;auto local=figure.extension;local.fullness_offset=.25;
    require(editor::edit_growth(d,imported,0,local).empty(),"导入角色的胸部偏移失败");
    near(figure.morphs[chest],.7,1e-6,"胸部偏移未叠加在导入胸形上");
    for(size_t i=0;i<figure.morphs.size();++i)if(i!=chest)require(figure.morphs[i]==original.morphs[i],"首次胸部偏移触发了全身体型重算");
    local.waist_offset=.25;editor::edit_growth(d,imported,0,local);
    near(figure.morphs[waist],-.25,1e-6,"局部调胸以后腰宽偏移底值错误");
    const auto before_shoulders=figure.morphs;
    for(double shift:{-.25,.25,-2.,2.}){
      local.shoulder_offset=shift;
      require(editor::edit_growth(d,imported,0,local).empty(),"原生肩宽通道未生效");
      near(figure.morphs[shoulder],std::clamp(double(original.morphs[shoulder])+shift,-1.,1.),1e-6,"肩宽偏移的方向、底值或限位错误");
      for(size_t i=0;i<figure.morphs.size();++i)if(i!=shoulder)require(figure.morphs[i]==before_shoulders[i],"肩宽偏移改写了其他通道");
      require(figure.transform==original.transform,"肩宽偏移改变了角色整体变换");
    }
    editor::edit_growth(d,imported,0,original.extension);
    require(figure==original,"三个偏移归零后丢失旧场景底形、缩放或手工输入");
  }
  auto body=p.extension;body.age=18;
  auto edit=[&](){require(editor::edit_growth(d,s,0,body).empty(),"完整资产未能应用体型");};
  for(double overall:{0.,.5,.75,1.,1.5,2.})for(double fatness:{0.,.25,.5,1.,1.25}){
    body.strength=overall;body.fatness=fatness;edit();
    for(const auto &v:growth_values(target,18,overall,fatness))
      near(p.morphs[index.at(v.label)],v.value,1e-6,"零偏移未还原旧体格和肥胖的独立组合");
    require(p.growth_morph_inputs.empty()&&p.morphs[waist]==.15f&&p.morphs[shoulder]==.2f,"零偏移覆盖了角色自身的腰肩形状");
  }
  body.strength=.25;body.fatness=.25;body.waist_offset=.5;edit();
  near(p.morphs[waist],-.65,1e-6,"低体型不能独立配宽腰");
  const auto wide_waist=p.morphs[waist];body.strength=1;edit();
  near(p.morphs[index.at("Weight")],-.25,1e-6,"只改变整体体型时串改了肥胖");
  require(p.morphs[waist]==wide_waist&&p.morphs[shoulder]==.2f,"整体体型改写了局部偏移");
  const auto width=p.morphs[index.at("GHD Width")];body.fatness=.75;edit();
  near(p.morphs[index.at("Weight")],.25,1e-6,"独立肥胖未改变全身胖瘦");
  require(p.morphs[index.at("GHD Width")]==width&&p.morphs[waist]==wide_waist,"只调肥胖时身架或腰宽偏移被改写");
  body.waist_offset=-.5;edit();near(p.morphs[waist],.95,1e-6,"高体型不能独立收腰");
  const auto before_chest=p.morphs;const auto breasts=index.at("Breasts Size");
  body.fullness_offset=.5;edit();
  require(p.morphs[breasts]==1&&p.morphs[breasts]>before_chest[breasts],"正向丰满偏移未扩大胸部");
  for(size_t i=0;i<p.morphs.size();++i)if(i!=breasts)require(p.morphs[i]==before_chest[i],"丰满偏移改写了胸部之外的通道");
  const auto disk=editor::snapshot_json(d,s);auto reloaded=editor::initial_snapshot(d);editor::apply_snapshot_json(d,reloaded,disk);
  require(reloaded.values==s.values,"整体体型、局部偏移及角色底形未能保存重开");
  const auto expected=p;
  for(int n=0;n<8;++n){
    body.strength=0;body.waist_offset=1;body.fullness_offset=-.5;edit();
    body=expected.extension;edit();
  }
  require(p==expected,"宽度和丰满往返累积漂移");
  body.fixed_shape_age=18;editor::edit_growth(d,s,0,body,false);body.waist_offset=0;body.fullness_offset=-.5;edit();
  near(p.morphs[waist],.15,1e-6,"固定形体年龄后，腰宽不能恢复角色底形");
  require(p.morphs[index.at("Breasts Gone")]==1,"固定形体年龄后，丰满不能手动编辑");
  body.waist_offset=.25;edit();set_parameter(target,p,waist,p.morphs[waist]-.1f);
  body.waist_offset=0;edit();near(p.morphs[waist],.05,1e-6,"腰宽归零覆盖了手动修正");
  auto legacy=disk;auto &object=legacy["objects"][target.id];auto &ext=object["extension"];
  ext.erase("waist_offset");ext.erase("fullness_offset");ext.erase("shoulder_offset");ext["fatness"]=.25;ext["waist_width"]=.75;ext["fullness"]=1.;
  object["morphs"]["Shoulders Width"]=.8f;object["growth_morph_inputs"]["Shoulders Width"]={.2f,.8f};
  object["morphs"]["Glutes Upper Depth"]=.9f;object["growth_morph_inputs"]["Glutes Upper Depth"]={.05f,.9f};
  auto migrated=editor::initial_snapshot(d);editor::apply_snapshot_json(d,migrated,legacy);
  auto &old=migrated.values[0];
  require(old.extension.strength==expected.extension.strength&&old.extension.fatness==.25&&old.extension.waist_offset==.25&&old.extension.fullness_offset==.5&&old.morphs[shoulder]==.8f&&old.morphs[index.at("Glutes Upper Depth")]==.9f,"四参数存档换算或原形恢复错误");
  require(old.extension.shoulder_offset==0,"旧存档载入时肩宽偏移不为零");
  auto shoulder_edit=old.extension;shoulder_edit.shoulder_offset=-.25;editor::edit_growth(d,migrated,0,shoulder_edit);
  near(old.morphs[shoulder],.55,1e-6,"肩宽偏移首次编辑跳过了旧存档中显示的肩形");
  auto with_shoulder=editor::initial_snapshot(d);editor::apply_snapshot_json(d,with_shoulder,editor::snapshot_json(d,migrated));
  require(with_shoulder.values==migrated.values,"旧肩形与新偏移叠加后保存重开丢失底形");
  shoulder_edit.shoulder_offset=0;editor::edit_growth(d,with_shoulder,0,shoulder_edit);
  require(with_shoulder.values[0].morphs[shoulder]==.8f,"重开后清除肩宽偏移未恢复旧肩形");
  shoulder_edit.strength+=.125;shoulder_edit.shoulder_offset=-.25;editor::edit_growth(d,migrated,0,shoulder_edit);
  near(old.morphs[shoulder],-.05,1e-6,"全身重算后肩宽偏移没有叠加到新底形上");
  shoulder_edit.shoulder_offset=0;editor::edit_growth(d,migrated,0,shoulder_edit);
  require(old.morphs[shoulder]==.2f&&old.morphs[index.at("Glutes Upper Depth")]==.05f&&!old.growth_morph_inputs.contains("Glutes Upper Depth"),"首次编辑未撤回旧版肩宽和臀深");
  object["morphs"]["Shoulders Width"]=expected.morphs[shoulder];object["morphs"].erase("Glutes Upper Depth");object.erase("growth_morph_inputs");ext.erase("waist_width");ext.erase("fullness");
  auto two_controls=editor::initial_snapshot(d);editor::apply_snapshot_json(d,two_controls,legacy);
  require(two_controls.values[0].extension.fatness==.25&&two_controls.values[0].extension.waist_offset==0&&two_controls.values[0].extension.fullness_offset==0&&
          two_controls.values[0].morphs==expected.morphs&&two_controls.values[0].growth_morph_inputs.empty(),"旧存档载入时改写角色形体");
  ext.erase("fatness");editor::apply_snapshot_json(d,two_controls,legacy);
  require(two_controls.values[0].extension.fatness==.5,"缺少肥胖和偏移的早期文件未取中档");
  auto linked=disk;linked["objects"][target.id]["extension"].erase("fatness");
  auto trial=editor::initial_snapshot(d);editor::apply_snapshot_json(d,trial,linked);
  auto linked_expected=expected;linked_expected.extension.fatness=linked_expected.extension.strength;
  require(trial.values[0]==linked_expected,"三项试用版未还原当时的肥胖值和已保存的形体");
  const auto before=s;body.fullness_offset=NAN;
  rejects([&]{editor::edit_growth(d,s,0,body);},"无效丰满参数未拒绝");require(s.values==before.values,"无效体型留下部分修改");
}
static void growth_composition(){
  using namespace runtime;
  regional_body_controls();
  for(double age:{0.,3.,8.,10.5,12.5,18.,20.,50.}){
    const auto old=growth_values(age,.5),neutral=growth_values(age,.5,.5);
    require(old.size()==neutral.size(),"中性形体参数数量变化");
    const auto frame=growth_values(age,1,.5),fat=growth_values(age,.5,1);
    for(size_t i=0;i<old.size();++i){
      require(old[i].label==neutral[i].label&&old[i].value==neutral[i].value,"中性形体未精确保留旧表中档");
      require(frame[i].value==neutral[i].value||fat[i].value==neutral[i].value,"体格和肥胖共同驱动了同一通道");
      if(old[i].label=="Breasts Size"||old[i].label=="Youth Morph")require(frame[i].value==neutral[i].value&&fat[i].value==neutral[i].value,"体型轴改动了年龄成熟度");
    }
  }
  near(composition_value(18,1,.5,"Body Size"),.25,1e-12,"增加体格错误地增加了体脂");
  near(composition_value(18,1,.5,"GHD Width"),.5,1e-12,"成年骨架宽度错误");
  near(composition_value(18,.5,1,"Body Size"),.5,1e-12,"成年肥胖身体丰满度错误");
  near(composition_value(18,.5,1,"BGM Big Girl Pear Shape"),.5,1e-12,"成年臀腿丰满度错误");
  near(composition_value(18,.5,1,"Weight"),.5,1e-12,"成年肥胖未补足正向 Weight");
  near(composition_value(3,.5,0,"Weight"),-.65,1e-12,"幼年偏瘦没有保留年龄基线");
  near(composition_value(3,.5,1,"Weight"),.35,1e-12,"幼年偏胖没有保留年龄基线");
  near(composition_value(18,.5,1.5,"Weight"),1,1e-12,"肥胖被截断到旧建议范围");
  near(composition_value(18,.5,-.25,"Weight"),-.75,1e-12,"负肥胖被截断");
  rejects([]{growth_values(18,.5,NAN);},"无效肥胖未拒绝");
  rejects([]{growth_values(18,INFINITY,.5);},"无效体格未拒绝");
  auto d=growth_document();auto state=editor::initial_snapshot(d);auto &v=state.values[0];v.extension.kind=ExtensionKind::growth;
  auto next=v.extension;next.age=18;next.strength=.75;next.fatness=1.25;editor::edit_growth(d,state,0,next);const auto expected=v;
  for(int i=0;i<30;++i){next.fatness=-.25;editor::edit_growth(d,state,0,next);next.strength=1;editor::edit_growth(d,state,0,next);editor::edit_growth(d,state,0,expected.extension);next=expected.extension;}
  require(v.morphs==expected.morphs&&v.extension==expected.extension,"反复体型编辑未恢复形体");
  near(v.transform.general_scale,expected.transform.general_scale,1e-12,"肥胖往返造成缩放漂移");
  const auto before=state;next.strength=NAN;rejects([&]{editor::edit_growth(d,state,0,next);},"非法整体体型未拒绝");require(state.values==before.values,"非法整体体型留下部分修改");
  next=expected.extension;next.fatness=NAN;rejects([&]{editor::edit_growth(d,state,0,next);},"非法肥胖未拒绝");require(state.values==before.values,"非法肥胖留下部分修改");
  auto index=[&](const char *label){const auto &m=d.catalog.targets[0].morphs;return size_t(std::find_if(m.begin(),m.end(),[&](const auto &x){return x.label==label;})-m.begin());};
  const auto weight=index("Weight"),body=index("Body Size");auto &target=d.catalog.targets[0];
  target.morphs[weight].clamped=true;target.morphs[weight].maximum=.4f;target.morphs[body].locked=true;
  v.extension.fatness=1;const auto original_body=v.morphs[body];const auto missing=apply_growth(target,v);
  near(v.morphs[weight],.4,1e-7,"肥胖写入未遵守资产限位");require(v.morphs[body]==original_body&&missing==std::vector<std::string>{"Body Size"},"锁定通道被改写或未提示");
  target.morphs[weight].clamped=false;target.morphs[body].locked=false;
  Morph baby;baby.id=baby.label="Genesis 8 Baby";baby.evaluable=true;target.morphs.push_back(baby);v.morphs.push_back(0);
  v.extension.age=3;v.extension.baby_enabled=true;v.extension.baby_end=6;v.extension.baby_strength=.6;apply_growth(target,v);
  near(v.morphs.back(),.3,1e-7,"肥胖改变 Baby 权重");near(v.morphs[weight],.35*.7,1e-7,"肥胖未参与 Baby 混合");
  v.extension.baby_blend=false;apply_growth(target,v);near(v.morphs[weight],.35,1e-7,"关闭 Baby 混合后肥胖仍被衰减");
  v.extension.curve.enabled=true;v.extension.curve.planned_age=8;v.extension.age=8;apply_growth(target,v);const auto capped=v.morphs;
  v.extension.age=50;apply_growth(target,v);require(v.morphs==capped,"规划年龄以后肥胖或年龄形体仍变化");
}

// 预览目录保存了固定机位下的基础控制网格，直接逐顶点比较正式编辑入口的输出。
static void real_body_preview(const fs::path &file,const fs::path &samples,const fs::path &output){
  J meta;std::ifstream(samples/"figure.json")>>meta;
  auto d=load(fs::absolute(file));auto state=editor::initial_snapshot(d);
  const auto label=meta.at("figure").get<std::string>();
  auto found=std::find_if(d.catalog.targets.begin(),d.catalog.targets.end(),[&](const auto &target){return target.label==label;});
  require(found!=d.catalog.targets.end(),"未找到预览对应的角色");const size_t t=size_t(found-d.catalog.targets.begin());
  auto scene=d.loaded.scene;runtime::DeformationRuntime viewport(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  const auto count=meta.at("vertex_count").get<size_t>();std::vector<std::array<float,3>> expected(count);
  auto body=state.values[t].extension;body.kind=runtime::ExtensionKind::growth;body.growth_disabled=false;
  body.age=meta.at("age").get<double>();body.fixed_shape_age.reset();body.curve.enabled=false;body.baby_enabled=false;
  // 对照场景从预览年龄开始，只比较体型，保留源角色的整体缩放。
  state.values[t].extension.age=body.age;
  double max_error=0;size_t checked=0;
  for(const auto &sample:meta.at("cases")){
    body.strength=sample.at("overall");body.fatness=sample.value("fatness",body.strength);body.waist_offset=sample.value("waist_offset",0.);body.fullness_offset=sample.value("fullness_offset",0.);
    body.shoulder_offset=sample.value("shoulder_offset",0.);
    const auto missing=editor::edit_growth(d,state,t,body);
    if(!missing.empty())throw std::runtime_error("缺少预览通道："+missing.front());
    body=state.values[t].extension;
    const auto mesh=editor::measure_object(d,state,t,ir::Transform{},true).inspection;
    require(mesh&&mesh->positions.size()==count,"正式测量与预览拓扑不符");
    const auto name=sample.at("mesh").get<std::string>();
    std::ifstream input(samples/name,std::ios::binary);input.read(reinterpret_cast<char *>(expected.data()),std::streamsize(count*sizeof(expected[0])));
    require(input&&input.peek()==std::char_traits<char>::eof(),"预览网格采样文件不完整");
    double error=0;for(size_t i=0;i<count;++i){
      const auto p=mesh->positions[i];const auto &q=expected[i];require(std::isfinite(q[0])&&std::isfinite(q[1])&&std::isfinite(q[2]),"预览顶点不是有限值");
      error=std::max({error,std::abs(double(p.x)-q[0]),std::abs(double(p.y)-q[1]),std::abs(double(p.z)-q[2])});
    }
    if(error>1e-5)throw std::runtime_error(found->label+" "+name+" 顶点偏差（米） "+std::to_string(error));
    max_error=std::max(max_error,error);++checked;
    if(sample.contains("scene")){
      viewport.evaluate(state.values,state.poses);
      const auto &points=scene.meshes[scene.instances[found->instance].mesh].positions;
      require(points.size()==count,"视口角色拓扑错误");
      for(const auto &p:points)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"视口出现无效形体");
      const auto saved=editor::snapshot_json(d,state);auto reopened=editor::initial_snapshot(d);editor::apply_snapshot_json(d,reopened,saved);
      require(reopened.values==state.values&&reopened.poses==state.poses,"真实角色的体型参数或底形重开不一致");
      if(!output.empty()){
        fs::create_directories(output);const auto path=output/fs::u8path(sample.at("scene").get<std::string>());
        editor::save_scene_extension(path,d,state);
        const auto loaded=editor::load_scene_extension(path,{"H:/g1","H:/g3","C:/Users/Public/Documents/My DAZ 3D Library","C:/Users/xatia/Documents/DAZ 3D/Studio/My Library"},2);
        require(editor::snapshot_json(*loaded.document,loaded.snapshot)==saved,"正式 DUFEX 场景重开与保存前不同");
      }
    }
  }
  require(checked>0,"缺少需要比对的真实角色网格");
  std::cout<<"PASS "<<found->label<<": "<<checked<<" shapes, "<<count<<" vertices, max error "<<max_error<<" m\n";
}

// 对照已验收预览的独立报告，而不是再调用被测算法计算期望值。
static void real_growth_composition(const fs::path &file,const fs::path &output,const fs::path &preview_report){
  J golden;std::ifstream(preview_report)>>golden;auto d=load(fs::absolute(file));auto original=editor::initial_snapshot(d);
  const auto id=golden.at("target").get<std::string>();const auto found=std::find_if(d.catalog.targets.begin(),d.catalog.targets.end(),[&](const auto &t){return t.id==id;});
  require(found!=d.catalog.targets.end(),"实际场景缺少预览角色");const auto t=size_t(found-d.catalog.targets.begin());
  auto scene=d.loaded.scene;runtime::DeformationRuntime deformation(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  J results=J::array();fs::create_directories(output);auto saved=original;
  const auto &cases=golden.at("cases");
  auto reference=[&](double age,double frame,double fat)->const J &{
    const auto it=std::find_if(cases.begin(),cases.end(),[&](const J &v){return !v.at("legacy").get<bool>()&&v.at("age")==age&&v.at("frame")==frame&&v.at("fat")==fat;});
    require(it!=cases.end(),"缺少独立预览的对照档");return it->at("morphs");
  };
  for(const auto &test:cases){
    if(test.at("legacy").get<bool>())continue;
    auto s=original;auto next=s.values[t].extension;next.kind=runtime::ExtensionKind::growth;
    next.age=test.at("age");next.strength=test.at("frame");next.fatness=test.at("fat");
    const auto missing=editor::edit_growth(d,s,t,next);require(missing.empty(),"实际场景缺少可用的体型 Morph");
    for(size_t other=0;other<s.values.size();++other)if(other!=t)require(s.values[other]==original.values[other],"体型编辑串改其他对象");
    const auto &neutral=reference(next.age,.5,.5);
    for(const auto &[label,value]:test.at("morphs").items()){
      // 此报告早于手脚比例修正。低体格的手脚使用同龄中档的实测值。
      const bool neutral_extremity=next.strength<.5&&(label=="Foot Propagating Scale"||label=="Hand Propagating Scale"||label=="Foot Length"||label=="All Toes Length");
      const double expected=neutral_extremity?neutral.at(label):value;
      int best=-1;size_t control=found->morphs.size();
      for(size_t m=0;m<found->morphs.size();++m){const auto &c=found->morphs[m];if(c.alias_morph>=0||c.label!=label)continue;const int rank=(c.scene_channel?4:0)+(c.owner.empty()||c.owner.find('/')==std::string::npos?2:0);if(rank>best){best=rank;control=m;}}
      require(control<found->morphs.size(),"预览对照通道不存在");near(s.values[t].morphs.at(control),expected,1e-7,("正式版与旧预览的 "+label+" 不同").c_str());
    }
    deformation.evaluate(s.values,s.poses);
    for(const auto &mesh:scene.meshes)for(auto p:mesh.positions)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"体型编辑生成无效顶点");
    for(const auto &poses:deformation.effective_poses())for(const auto &p:poses)require(std::isfinite(p.general_scale)&&p.general_scale>0,"体型编辑生成无效骨骼缩放");
    results.push_back({{"age",next.age},{"overall",next.strength},{"fatness",next.fatness},{"preview_morphs_equal",true},{"missing",missing}});
    if(next.age==18&&next.strength==.5&&next.fatness==1)saved=s;
  }
  require(!results.empty()&&saved.values[t].extension.strength==.5&&saved.values[t].extension.fatness==1,"未覆盖成年独立肥胖预览");
  const auto path=output/"test8-fatness.dufex";editor::save_scene_extension(path,d,saved);
  auto reopened=editor::load_scene_extension(path,{"H:/g1","H:/g3","C:/Users/Public/Documents/My DAZ 3D Library"},2);
  require(editor::snapshot_json(*reopened.document,reopened.snapshot)==editor::snapshot_json(d,saved),"正式肥胖场景保存重开不一致");
  auto legacy=editor::snapshot_json(d,saved);for(auto &object:legacy["objects"]){object["extension"].erase("waist_offset");object["extension"].erase("fullness_offset");}auto migrated=original;editor::apply_snapshot_json(d,migrated,legacy);
  require(migrated.values[t].extension.fatness==1&&migrated.values[t].extension.fullness_offset==0&&migrated.values[t].morphs==saved.values[t].morphs,"旧存档肥胖或偏移错误，或加载时改写形体");
  std::ofstream(output/"probe.json")<<J{{"source",file.generic_string()},{"cases",results},{"save_reopen",true},{"legacy_preserves_morphs",true}}.dump(2);
  std::cout<<"PASS real composition: "<<results.size()<<" preview comparisons, finite geometry, save/reopen, legacy\n";
}
