static double composition_value(double age,double strength,double fatness,const char *label){
  for(const auto &v:runtime::growth_values(age,strength,fatness))if(v.label==label)return v.value;
  throw std::runtime_error("缺少体型测试通道");
}
static void regional_body_controls(){
  using namespace runtime;
  auto d=growth_document();auto &target=d.catalog.targets[0];auto &graph=d.formulas.graphs[0];
  std::map<std::string,size_t> index;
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
  const auto shoulder=index.at("Shoulders Width"),hip=index.at("GHD Hip Round"),waist=index.at("Waist Slim");
  p.morphs[shoulder]=.2f;p.morphs[waist]=.15f;p.extension.kind=ExtensionKind::growth;
  auto body=p.extension;body.age=18;body.fatness=.25;body.strength=0;body.waist_width=1;
  auto edit=[&](){require(editor::edit_growth(d,s,0,body).empty(),"完整分区资产未能应用体型");};
  edit();
  near(p.morphs[shoulder],-.75,1e-6,"窄身架没有叠加在角色原始肩宽上");near(p.morphs[waist],-.65,1e-6,"窄身架不能独立配宽腰");
  const auto wide_waist=p.morphs[waist];body.strength=1;edit();
  require(p.morphs[shoulder]==1&&p.morphs[hip]==.75f&&p.morphs[waist]==wide_waist,"拉宽身架改动腰宽或超出资产限位");
  body.waist_width=0;edit();near(p.morphs[waist],.95,1e-6,"宽身架没有独立收腰");
  const auto slim_waist=p.morphs[waist];body.fullness=1;edit();
  require(p.morphs[index.at("Glutes Upper Depth")]==.85f&&p.morphs[waist]==slim_waist,"丰满未独立作用于臀部");
  const auto disk=editor::snapshot_json(d,s);auto reloaded=editor::initial_snapshot(d);editor::apply_snapshot_json(d,reloaded,disk);
  require(reloaded.values==s.values,"四参数及角色底形未能保存重开");
  const auto expected=p;
  for(int n=0;n<8;++n){
    body.strength=0;body.waist_width=1;body.fullness=0;edit();
    body=expected.extension;edit();
  }
  require(p==expected,"宽度和丰满往返累积漂移");
  body.fixed_shape_age=18;editor::edit_growth(d,s,0,body,false);body.waist_width=.5;body.fullness=0;edit();
  near(p.morphs[waist],.15,1e-6,"固定形体年龄后，腰宽不能恢复角色底形");
  require(p.morphs[index.at("Breasts Gone")]==1,"固定形体年龄后，丰满不能手动编辑");
  body.strength=.5;body.fullness=.5;edit();near(p.morphs[shoulder],.2,1e-6,"饱和后回中档丢失角色原始肩宽");
  body.strength=.75;edit();set_parameter(target,p,shoulder,p.morphs[shoulder]-.1f);
  body.strength=.5;edit();near(p.morphs[shoulder],.1,1e-6,"宏调节覆盖了手动肩宽修正");
  auto legacy=disk;auto &object=legacy["objects"][target.id];object.erase("growth_morph_inputs");
  object["extension"].erase("waist_width");object["extension"].erase("fullness");
  auto migrated=editor::initial_snapshot(d);editor::apply_snapshot_json(d,migrated,legacy);
  require(migrated.values[0].extension.waist_width==.5&&migrated.values[0].extension.fullness==.5&&
          migrated.values[0].morphs==expected.morphs&&migrated.values[0].growth_morph_inputs.empty(),"旧存档载入时改写角色形体");
  const auto before=s;body.fullness=NAN;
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
  auto next=v.extension;next.age=18;next.strength=.25;next.fatness=1.25;editor::edit_growth(d,state,0,next);const auto expected=v;
  for(int i=0;i<30;++i){next.fatness=-.25;editor::edit_growth(d,state,0,next);next.strength=1;editor::edit_growth(d,state,0,next);editor::edit_growth(d,state,0,expected.extension);next=expected.extension;}
  require(v.morphs==expected.morphs&&v.extension==expected.extension,"反复体型编辑未恢复形体");
  near(v.transform.general_scale,expected.transform.general_scale,1e-12,"肥胖往返造成缩放漂移");
  const auto before=state;next.fatness=NAN;rejects([&]{editor::edit_growth(d,state,0,next);},"非法肥胖编辑未拒绝");require(state.values==before.values,"非法肥胖留下部分修改");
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
  double max_error=0;size_t checked=0;std::vector<ir::Vec3> narrow_view;
  for(int fat=0;fat<=4;++fat)for(int frame=0;frame<=4;++frame)for(int waist=0;waist<=4;++waist)for(int full=0;full<=4;++full){
    body.fatness=fat*.25;body.strength=frame*.25;body.waist_width=waist*.25;body.fullness=full*.25;
    const auto missing=editor::edit_growth(d,state,t,body);
    if(!missing.empty())throw std::runtime_error("缺少预览通道："+missing.front());
    const auto mesh=editor::measure_object(d,state,t,ir::Transform{},true).inspection;
    require(mesh&&mesh->positions.size()==count,"正式测量与预览拓扑不符");
    const auto name=std::to_string(fat)+"-"+std::to_string(frame)+"-"+std::to_string(waist)+"-"+std::to_string(full)+".bin";
    std::ifstream input(samples/name,std::ios::binary);input.read(reinterpret_cast<char *>(expected.data()),std::streamsize(count*sizeof(expected[0])));
    require(input&&input.peek()==std::char_traits<char>::eof(),"预览网格采样文件不完整");
    double error=0;for(size_t i=0;i<count;++i){
      const auto p=mesh->positions[i];const auto &q=expected[i];require(std::isfinite(q[0])&&std::isfinite(q[1])&&std::isfinite(q[2]),"预览顶点不是有限值");
      error=std::max({error,std::abs(double(p.x)-q[0]),std::abs(double(p.y)-q[1]),std::abs(double(p.z)-q[2])});
    }
    if(error>1e-5)throw std::runtime_error(found->label+" "+name+" 顶点偏差（米） "+std::to_string(error));
    max_error=std::max(max_error,error);++checked;
    if(fat==1&&full==2&&((frame==0&&waist==4)||(frame==4&&waist==0))){
      viewport.evaluate(state.values,state.poses);
      const auto &points=scene.meshes[scene.instances[found->instance].mesh].positions;
      require(points.size()==count,"视口角色拓扑错误");
      for(const auto &p:points)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"视口出现无效形体");
      if(frame==0)narrow_view=points;
      else{
        require(narrow_view.size()==count,"缺少窄身架的视口对照");
        double displacement=0;
        for(size_t i=0;i<count;++i)displacement=std::max(displacement,std::abs(double(points[i].x)-narrow_view[i].x));
        require(displacement>.01,"在当前角色姿势下切换交叉组合没有改变视口横宽");
      }
      const auto saved=editor::snapshot_json(d,state);auto reopened=editor::initial_snapshot(d);editor::apply_snapshot_json(d,reopened,saved);
      require(reopened.values==state.values&&reopened.poses==state.poses,"真实角色的体型参数或底形重开不一致");
      if(!output.empty()){
        fs::create_directories(output);const auto path=output/(frame==0?"narrow-frame-wide-waist.dufex":"wide-frame-narrow-waist.dufex");
        editor::save_scene_extension(path,d,state);
        const auto loaded=editor::load_scene_extension(path,{"H:/g1","H:/g3","C:/Users/Public/Documents/My DAZ 3D Library","C:/Users/xatia/Documents/DAZ 3D/Studio/My Library"},2);
        require(editor::snapshot_json(*loaded.document,loaded.snapshot)==saved,"正式 DUFEX 场景重开与保存前不同");
      }
    }
  }
  std::cout<<"PASS "<<found->label<<": "<<checked<<" shapes, "<<count<<" vertices, max error "<<max_error<<" m\n";
}

// 对照已验收预览的独立报告，而不是再调用被测算法计算期望值。
static void real_growth_composition(const fs::path &file,const fs::path &output,const fs::path &preview_report){
  J golden;std::ifstream(preview_report)>>golden;auto d=load(fs::absolute(file));auto original=editor::initial_snapshot(d);
  const auto id=golden.at("target").get<std::string>();const auto found=std::find_if(d.catalog.targets.begin(),d.catalog.targets.end(),[&](const auto &t){return t.id==id;});
  require(found!=d.catalog.targets.end(),"实际场景缺少预览角色");const auto t=size_t(found-d.catalog.targets.begin());
  auto scene=d.loaded.scene;runtime::DeformationRuntime deformation(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);
  J results=J::array();fs::create_directories(output);auto saved=original;
  for(const auto &test:golden.at("cases")){
    if(test.at("legacy").get<bool>())continue;auto s=original;auto next=s.values[t].extension;next.kind=runtime::ExtensionKind::growth;
    next.age=test.at("age");next.strength=test.at("frame");next.fatness=test.at("fat");
    const auto missing=editor::edit_growth(d,s,t,next);require(missing.empty(),"实际场景缺少可用的体型 Morph");
    for(size_t other=0;other<s.values.size();++other)if(other!=t)require(s.values[other]==original.values[other],"体型编辑串改其他对象");
    // 新身架把原有年龄表固定在同龄中档。沿用原始报告中同年龄、同肥胖的独立基准。
    const auto &cases=golden.at("cases");
    const auto baseline=std::find_if(cases.begin(),cases.end(),[&](const J &c){
      return !c.at("legacy").get<bool>()&&c.at("age")==test.at("age")&&c.at("fat")==test.at("fat")&&c.at("frame").get<double>()==.5;
    });
    require(baseline!=cases.end(),"旧预览缺少同龄同肥胖的中档基准");
    for(const auto &[label,expected]:baseline->at("morphs").items()){
      int best=-1;size_t control=found->morphs.size();
      for(size_t m=0;m<found->morphs.size();++m){const auto &c=found->morphs[m];if(c.alias_morph>=0||c.label!=label)continue;const int rank=(c.scene_channel?4:0)+(c.owner.empty()||c.owner.find('/')==std::string::npos?2:0);if(rank>best){best=rank;control=m;}}
      require(control<found->morphs.size(),"预览对照通道不存在");near(s.values[t].morphs.at(control),expected.get<double>(),1e-7,"正式版 Morph 与验收预览不同");
    }
    deformation.evaluate(s.values,s.poses);
    for(const auto &mesh:scene.meshes)for(auto p:mesh.positions)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"体型编辑生成无效顶点");
    for(const auto &poses:deformation.effective_poses())for(const auto &p:poses)require(std::isfinite(p.general_scale)&&p.general_scale>0,"体型编辑生成无效骨骼缩放");
    results.push_back({{"age",next.age},{"strength",next.strength},{"fatness",next.fatness},{"preview_morphs_equal",true},{"missing",missing}});
    if(next.age==18&&next.strength==.5&&next.fatness==1)saved=s;
  }
  require(!results.empty()&&saved.values[t].extension.fatness==1,"未覆盖已验收的成年肥胖预览");
  const auto path=output/"test8-fatness.dufex";editor::save_scene_extension(path,d,saved);
  auto reopened=editor::load_scene_extension(path,{"H:/g1","H:/g3","C:/Users/Public/Documents/My DAZ 3D Library"},2);
  require(editor::snapshot_json(*reopened.document,reopened.snapshot)==editor::snapshot_json(d,saved),"正式肥胖场景保存重开不一致");
  auto legacy=editor::snapshot_json(d,saved);for(auto &object:legacy["objects"])object["extension"].erase("fatness");auto migrated=original;editor::apply_snapshot_json(d,migrated,legacy);
  require(migrated.values[t].extension.fatness==.5&&migrated.values[t].morphs==saved.values[t].morphs,"旧存档默认肥胖错误或加载时改写形体");
  std::ofstream(output/"probe.json")<<J{{"source",file.generic_string()},{"cases",results},{"save_reopen",true},{"legacy_preserves_morphs",true}}.dump(2);
  std::cout<<"PASS real composition: "<<results.size()<<" preview comparisons, finite geometry, save/reopen, legacy\n";
}
