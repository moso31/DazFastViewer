// 场景内嵌形态必须按实例绑定，并替代该实例的原资源；同名形态不能被误合并。
static void scene_morph_tests() {
  using namespace dfv;
  const auto root=fs::current_path()/"morph-catalog-data"/("scene-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  const auto geometry=root/"data/figure.dsf",scene_file=root/"saved.duf";
  write(geometry,{{"node_library",{{{"id","figure"},{"type","figure"}}}}});
  auto shape=control("Eyelash Long","Eyelash Long","/data/figure.dsf#geometry");
  shape["morph"]={{"vertex_count",2},{"deltas",{{"count",1},{"values",{{0,10,0,0}}}}}};
  const std::string source="/data/Morphs/vendor/lashes.dsf#Eyelash%20Long";
  auto sibling=shape;sibling["id"]="independent";sibling["morph"]["deltas"]["values"][0][1]=5;
  write(root/"data/Morphs/vendor/lashes.dsf",{{"modifier_library",{shape,sibling}}});
  auto first=shape;first["source"]=source;first["channel"]["current_value"]=1;
  auto second=first;second["id"]="Eyelash Long-1";second["morph"]["deltas"]["values"][0][1]=20;
  auto unused=first;unused["id"]="unused";
  auto shared=shape;shared["id"]="shared";shared["channel"]["current_value"]=.2;
  shared["morph"]["deltas"]["values"][0][1]=5;
  write(scene_file,{{"modifier_library",{first,second,unused,shared}},
    {"scene",{{"nodes",{{{"id","child"},{"parent","#person3"}}}},
      {"modifiers",{{{"url","#Eyelash%20Long"},{"parent","#mesh0"}},
                    {{"url","#Eyelash%20Long-1"},{"parent","#person1"},{"channel",{{"current_value",.5}}}},
                    {{"url","#Eyelash%20Long"},{"parent","#child"},{"channel",{{"current_value",.25}}}},
                    {{"url","#shared"},{"parent",""}}}}}}});
  auto controller=control("driver","Driver","/data/figure.dsf#figure");
  controller["formulas"]={{{"output","figure:"+source+"?value"},{"operations",{{{"op","push"},{"url","figure:#driver?value"}}}}}};
  write(root/"data/Morphs/vendor/driver.dsf",{{"modifier_library",{controller}}});
  auto alias=control("alias","Alias","/data/figure.dsf#figure");alias["channel"]["type"]="alias";alias["channel"]["target_channel"]="figure:"+source+"?value";
  write(root/"data/Morphs/vendor/alias.dsf",{{"modifier_library",{alias}}});
  daz::LoadedScene loaded;loaded.report["input"]=scene_file.generic_string();
  ir::Mesh mesh;mesh.positions={{0,0,0},{1,0,0}};loaded.scene.meshes.push_back(mesh);
  for(uint32_t i=0;i<5;++i) {
    const auto id="person"+std::to_string(i);ir::Instance instance;instance.id=id;loaded.scene.instances.push_back(instance);
    loaded.objects.push_back({i,id,id,"","geometry",geometry,true});loaded.objects.back().geometry_instance_id="mesh"+std::to_string(i);
  }
  J eager_report;
  for(bool lazy:{false,true}) {
    auto input=loaded;auto catalog=daz::discover_morphs(input,{root},{},lazy);
    require(catalog.report["diagnostics"].empty(),"场景形态发现产生错误");
    auto formulas=daz::enable_formulas(catalog,{});
    if(!lazy)eager_report=catalog.report;else require(eager_report==catalog.report,"内嵌实例过滤在按需和完整加载间不一致");
    const auto index=[&](size_t t,const char *id) {const auto &ms=catalog.targets[t].morphs;for(size_t i=0;i<ms.size();++i)if(ms[i].channel_id==id)return i;throw std::runtime_error("场景实例缺少参数");};
    std::vector<runtime::Properties> values(5);
    for(size_t t=0;t<5;++t) {
      const auto &target=catalog.targets[t];require(target.morphs.size()==5,"内嵌定义串入其他实例或原版没有被替代");
      const auto selected=index(t,t==1?"Eyelash Long-1":"Eyelash Long");
      const auto &m=target.morphs[selected];
      require((fs::u8path(m.source)==scene_file)==(t==0||t==1||t==3),"场景替代污染了未绑定的实例");
      require(target.morphs[index(t,"alias")].alias_morph==int(selected),"原资源别名没有映射至实例的内嵌形态");
      require(target.morphs[index(t,"driver")].unsupported.empty(),"原资源公式没有映射至实例的内嵌形态");
      require(target.morphs[index(t,"independent")].label==m.label,"同名独立参数被错误合并");
      for(const auto &parameter:target.morphs)values[t].morphs.push_back(parameter.initial);
    }
    require(catalog.report["targets"][3].value("reused_asset_catalog",false),"相同绑定集合没有复用目录");
    require(catalog.report["targets"][4].value("reused_asset_catalog",false),"未覆盖实例没有复用目录");
    const std::vector<runtime::Skin> skins;
    runtime::DeformationRuntime runtime(input.scene,catalog.targets,skins,formulas.graphs);
    runtime.evaluate(values,{});
    const float expected[]={.11f,.11f,.01f,.035f,.01f};
    for(size_t t=0;t<5;++t)require(std::abs(input.scene.meshes[input.scene.instances[t].mesh].positions[0].x-expected[t])<1e-6,"内嵌 Morph 重复叠加、默认值串用或使用了原版差值");
    values[1].morphs[index(1,"driver")]=.25f;runtime.evaluate(values,{});
    require(std::abs(input.scene.meshes[input.scene.instances[1].mesh].positions[0].x-.16f)<1e-6,"公式没有驱动当前实例的替代形态");
    for(auto &v:values)std::fill(v.morphs.begin(),v.morphs.end(),0.f);runtime.evaluate(values,{});
    for(const auto &instance:input.scene.instances)require(input.scene.meshes[instance.mesh].positions[0].x==0,"内嵌形态归零后残留形变");
  }
}
