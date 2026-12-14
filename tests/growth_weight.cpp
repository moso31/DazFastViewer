#include "editor/object_extension.h"
#include "editor/scene_extension.h"
#include "editor/weight_inspection.h"
#include "runtime/growth.h"
#include "runtime/measurement_units.h"
#include "runtime/decimal_float.h"
#include "daz/documents.h"
#include <fstream>
#include <iostream>
#include <chrono>
#include <cmath>

using namespace dfv;using J=nlohmann::json;namespace fs=std::filesystem;
static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
template<class F> static void rejects(F work,const char *message){bool rejected=false;try{work();}catch(const std::exception &){rejected=true;}require(rejected,message);}
static void near(double a,double b,double tolerance,const char *message){if(std::abs(a-b)>tolerance)throw std::runtime_error(std::string(message)+": "+std::to_string(a)+" / "+std::to_string(b));}
static ir::Mesh cube(){
  ir::Mesh m;m.id="cube";m.positions={{0,0,0},{1,0,0},{1,1,0},{0,1,0},{0,0,1},{1,0,1},{1,1,1},{0,1,1}};m.polygon_groups={"lHand","other"};
  const std::vector<std::vector<uint32_t>> faces={{0,3,2,1},{0,1,5,4},{1,2,6,5},{2,3,7,6},{3,0,4,7},{4,5,6,7}};
  for(size_t i=0;i<faces.size();++i){ir::Polygon p;p.vertices=faces[i];p.polygon_group=i==5?1:0;m.polygons.push_back(p);}
  return m;
}
static void rules(){
  using namespace runtime;
  near(decimal_derived_float(.90000004),.9,0,"float 派生缩放尾数未清理");near(decimal_derived_float(.1234567),.1234567,1e-8,"派生缩放丢失有效精度");
  require(measurement_height(999.99)=="999.99 cm"&&measurement_height(1000)=="10 m"&&measurement_height(999999)=="9999.99 m"&&measurement_height(1000000)=="10 km","身高单位边界");
  require(measurement_mass(.99999)=="999.99 g"&&measurement_mass(1)=="1 kg"&&measurement_mass(999.99)=="999.99 kg"&&measurement_mass(1000)=="1 t","重量单位边界");
  require(measurement_height(175,"2")=="350 cm"&&measurement_mass(70,"2")=="560 kg"&&measurement_mass(.0005)=="0.5 g","线性与立方倍率");
  require(measurement_mass(1.005)=="1.01 kg"&&measurement_mass(0)=="0 g","十进制舍入");
  require(measurement_height(175,"1e2000")=="1.75e1997 km"&&measurement_mass(70,"1e2000")=="7e5998 t","大倍率溢出");
  require(measurement_height(175,"1e-2000")=="1.75e-1998 cm"&&measurement_mass(70,"1e-2000")=="7e-5996 g","小倍率下溢");
  require(measurement_mass(1,"1.000000000000000000000000000000000000001")=="1 kg","高精度倍率");
  for(const auto *bad:{"0","-1","NaN","1e10001","1e","..1"}){bool rejected=false;try{measurement_scale(bad);}catch(...){rejected=true;}require(rejected,"非法倍率未拒绝");}
  const auto values=runtime::growth_values(10.5,.375);require(values.size()==19,"生长表数量错误");
  auto get=[&](const char *name){for(const auto &v:values)if(v.label==name)return v.value;throw std::runtime_error("missing table");};
  near(get("Head Propagating Scale"),-.09,1e-12,"小数年龄插值");near(get("Foot Propagating Scale"),.135,1e-12,"体格强度和年龄双线性插值");near(get("Body Size"),.015,1e-12,"体格强度过渡");
  for(const auto [strength,body]:std::vector<std::pair<double,double>>{{-.25,-.125},{1.25,.625}}){const auto outside=growth_values(20,strength);for(const auto &v:outside){require(std::isfinite(v.value),"范围外体格产生无效值");if(v.label=="Body Size")near(v.value,body,1e-12,"范围外体格没有沿边缘区间延伸");}}
  ObjectExtension unlimited;unlimited.age_step=25;unlimited.strength=-2;unlimited.sensitivity=200000;validate_extension(unlimited);
  const auto lo=runtime::calibrate_weight(17.28792285,141.26960385),hi=runtime::calibrate_weight(54.59738645,159.74123669);
  near(lo.kg,25,1e-8,"低段标定锚点");near(hi.kg,54.59738645*25/22.54333905,1e-8,"高段标定锚点");
  near(runtime::calibrate_weight(17.28792285*8,141.26960385*2).kg,200,1e-8,"等比放大遵循立方关系");
  require(runtime::calibrate_weight(30,150).branch=="过渡段","过渡标定未覆盖");
  bool rejected=false;try{runtime::growth_values(NAN,.5);}catch(...){rejected=true;}require(rejected,"非有限年龄未拒绝");
}
static void volume(){
  const auto m=cube();runtime::WeightTopology topology(m);ir::Transform transform;auto r=topology.measure(m.positions,transform,false,7850);
  near(r.liters,1000,1e-10,"立方体体积");near(r.kg,7850,1e-10,"密度质量换算");require(r.boundary_edges==0,"闭合拓扑识别");
  r=topology.measure(m.positions,transform,true);near(r.height_cm,100,1e-8,"标准身高");near(r.parts[0].liters,1000,1e-8,"部位边界封口");require(r.parts[0].boundary_edges==4,"部位开口边计数");near(r.parts[0].kg,r.kg,1e-8,"局部共用全身系数");require(r.parts.size()==13&&r.parts[1].triangles==0,"单侧部位数量或缺失面组错误");
  for(const auto &part:r.parts)require(part.label.find("左")==std::string::npos&&part.label.find("右")==std::string::npos,"单侧名称残留左右字样");
  auto paired=m;paired.polygon_groups.push_back("rHand");for(auto p:m.positions)paired.positions.push_back({p.x*2+3,p.y*2,p.z*2});
  for(auto face:m.polygons){for(auto &i:face.vertices)i+=uint32_t(m.positions.size());face.polygon_group=2;paired.polygons.push_back(face);}
  const auto both=runtime::WeightTopology(paired).measure(paired.positions,{},true);near(both.liters,9000,1e-8,"全身体积漏掉另一侧");near(both.parts[0].liters,1000,1e-8,"单侧统计混入另一侧或取了平均值");near(both.parts[0].kg,both.kg/9,1e-8,"单侧重量误乘二");
  transform.value={-2,0,0,10000000,0,3,0,-10000000,0,0,4,9999999};r=topology.measure(m.positions,transform,true);
  near(r.liters,24000,1e-7,"镜像非等比缩放及远原点平移");near(r.parts[0].liters,24000,1e-7,"镜像封口");near(r.height_cm,400,1e-7,"非等比身高");
  auto open=m;open.polygons.pop_back();runtime::WeightTopology opened(open);require(opened.measure(open.positions,{},false).boundary_edges==4,"开放网格未诊断");
  const auto inspected=topology.measure(m.positions,{},true,1000,true);const auto &mesh=*inspected.inspection;
  require(mesh.faces.size()==12&&mesh.parts[0].faces.size()==10&&mesh.parts[0].caps.size()==4&&mesh.parts[0].boundary.size()==4,"预览没有使用真实三角剖分或封口");
  require(inspected.parts[0].polygons==5&&inspected.parts[0].cap_triangles==4&&inspected.parts[0].cap_winding_conflicts==0,"原面数或封口统计错误");
  for(auto f:mesh.parts[0].faces)require(mesh.faces.at(f).group==0&&mesh.faces[f].polygon<5,"预览将未统计面染色");
  auto exported=editor::weight_inspection_json(inspected);require(exported["parts"][0]["groups"][0]["polygons"]==5&&exported["parts"][0]["groups"][0]["triangles"]==10,"面组图例与真实求和不一致");
  auto named=inspected;named.object_label="</script><script>alert(1)</script>";require(editor::weight_inspection_html(named).find(named.object_label)==std::string::npos,"资产名称可结束页面数据块");
  auto fingers=m;fingers.positions.clear();fingers.polygons.clear();fingers.polygon_groups={"lPinky1","lPinky2","lPinky3","rPinky1"};
  for(uint32_t group=0;group<4;++group){const auto offset=uint32_t(fingers.positions.size());for(auto p:m.positions)fingers.positions.push_back({p.x+group*2,p.y,p.z});for(auto p:m.polygons){for(auto &v:p.vertices)v+=offset;p.polygon_group=group;fingers.polygons.push_back(p);}}
  const auto finger=runtime::WeightTopology(fingers).measure(fingers.positions,{},true,1000,true);const auto &part=finger.inspection->parts[12];
  require(part.faces.size()==36&&finger.parts[12].polygons==18,"小指没有完整计入三节面组");near(finger.parts[12].liters,3000,1e-9,"小指统计混入另一侧");
  std::set<uint32_t> groups;for(auto f:part.faces)groups.insert(finger.inspection->faces.at(f).group);require(groups==std::set<uint32_t>{0,1,2},"分色范围与三节小指统计不一致");
}
static editor::Document growth_document(bool male=false){
  editor::Document d;d.generation=1;d.loaded.scene.meshes={cube()};ir::Instance instance;instance.id="figure/mesh";d.loaded.scene.instances={instance};
  runtime::Target t;t.id=instance.id;t.instance=0;if(male)t.auto_fit_base="/Genesis 8/Male";for(const auto &v:runtime::growth_values(t,3,.5,.5)){runtime::Morph m;m.id=m.label=v.label;m.evaluable=true;m.minimum=-2;m.maximum=2;t.morphs.push_back(m);}d.catalog.targets={t};
  runtime::Skin skin;skin.id="figure";for(const char *name:{"hip","head","lHand","rHand","lFoot","rFoot"}){runtime::Joint j;j.id=name;skin.joints.push_back(j);}skin.initial.resize(skin.joints.size());d.skeletons.skins={skin};daz::AssetObject actor;actor.figure=true;actor.content_type="Actor/Character";d.loaded.objects={actor};
  runtime::FormulaGraph graph;graph.skin=0;for(size_t i=0;i<t.morphs.size();++i){runtime::Channel c;c.binding.index=uint32_t(i);graph.morph_channels.push_back(int(graph.channels.size()));graph.channels.push_back(c);}
  runtime::Channel root;root.binding={runtime::Property::general_scale,0,0};root.initial=1;graph.channels.push_back(root);
  // 模拟旧 DAZ 通道中的 -1% ERC，用实际缩放校准验证不再需要脚本补偿。
  runtime::Expression e;e.owner=0;e.output=uint32_t(graph.channels.size()-1);e.code={{runtime::Op::constant,-.01}};graph.expressions.push_back(e);graph.prepare();d.formulas.graphs={graph};return d;
}
#include "growth_baby.inl"
#include "growth_curve.inl"
static void growth(){
  for(double base:{.99,.92,.96,1.}){auto d=growth_document();d.formulas.graphs[0].expressions[0].code={{runtime::Op::constant,base-1}};d.formulas.graphs[0].prepare();auto state=editor::initial_snapshot(d);auto &value=state.values[0];value.extension.kind=runtime::ExtensionKind::growth;value.extension.sensitivity=5;value.transform.general_scale=125/(base*100);
    for(int i=0;i<100;++i){editor::edit_growth(d,state,0,value.extension,false,1);require(runtime::decimal_derived_double(base*value.transform.general_scale*100)==130,"男性每年增长出现 double 尾差");editor::edit_growth(d,state,0,value.extension,false,-1);require(runtime::decimal_derived_double(base*value.transform.general_scale*100)==125,"反复增长缩小累积误差");}
    value.transform.general_scale=124/(base*100);auto next=value.extension;++next.age;editor::edit_growth(d,state,0,next);require(runtime::decimal_derived_double(base*value.transform.general_scale*100)==129,"124 加 5 未得到 129");
  }
  {auto d=growth_document();auto &skin=d.skeletons.skins[0];skin.weights.resize(8,{{0,1}});
    auto &m=d.catalog.targets[0].morphs[0];for(uint32_t i=4;i<8;++i)m.offsets.push_back({i,{0,0,1}});
    auto state=editor::initial_snapshot(d);state.values[0].extension.kind=runtime::ExtensionKind::growth;state.values[0].morphs[0]=.2f;
    const auto before=state;const auto height=editor::measure_object(d,state,0).height_cm;near(height,118.8,1e-4,"测量未使用当前 Morph 的基础顶点");require(state.values==before.values,"测量修改了场景参数");
    state.values[0].extension.age=18;state.values[0].extension.strength=.875;state.poses[0][0].rotation_degrees={90,0,0};state.poses[0][1].rotation_degrees={0,70,0};
    d.loaded.scene.meshes[0].subdivision.level=2;
    near(editor::measure_object(d,state,0).height_cm,height,1e-4,"身高随姿势、细分或未应用的生长设置变化");
    auto &graph=d.formulas.graphs[0];runtime::Channel rotated;rotated.binding={runtime::Property::rotation,0,0};graph.channels.push_back(rotated);runtime::Expression pose_control;pose_control.owner=0;pose_control.output=uint32_t(graph.channels.size()-1);pose_control.code={{runtime::Op::constant,90}};graph.expressions.push_back(pose_control);graph.prepare();
    near(editor::measure_object(d,state,0).height_cm,height,1e-4,"ERC 姿势控制器破坏了初始站姿测量");
    state.values[0].transform.general_scale=2;near(editor::measure_object(d,state,0).height_cm,height*2,1e-4,"身高遗漏对象 Scale");
  }
  {auto d=growth_document();auto state=editor::initial_snapshot(d);auto &v=state.values[0];v.extension.kind=runtime::ExtensionKind::growth;v.extension.scale_multiplier=1.05;v.transform.general_scale=1.75/.99;const auto original=v;
    editor::multiply_growth_scale(d,state,0,false);near(v.transform.general_scale*.99*100,183.75,1e-10,"倍率乘法错误");editor::multiply_growth_scale(d,state,0,true);near(v.transform.general_scale,original.transform.general_scale,1e-12,"倍率除法未恢复");require(v.morphs==original.morphs&&v.extension==original.extension&&v.transform.translation_cm==original.transform.translation_cm,"倍率联动修改其他参数");
    v.extension.scale_multiplier=1;v.extension.scale_round=true;editor::multiply_growth_scale(d,state,0,false);near(v.transform.general_scale*.99*100,180,1e-10,"175 未对齐到 180");
    v.extension.scale_round_exponent=-4;v.transform.general_scale=1.23456789/.99;editor::multiply_growth_scale(d,state,0,false);near(v.transform.general_scale*.99*100,123.4568,1e-9,"小数点后四位取整错误");
    v.extension.scale_round_exponent=100000;const auto saved=v;bool rejected=false;try{editor::multiply_growth_scale(d,state,0,false);}catch(...){rejected=true;}require(rejected&&v==saved,"超大取整未原子拒绝");
  }
  {auto d=growth_document();for(auto &j:d.skeletons.skins[0].joints){if(j.id=="lHand")j.id="l_hand";if(j.id=="rHand")j.id="r_hand";if(j.id=="lFoot")j.id="l_foot";if(j.id=="rFoot")j.id="r_foot";}require(editor::growth_character(d,0),"Genesis 9 的骨骼命名未被识别");}
  {auto d=growth_document();require(editor::growth_character(d,0),"角色元数据未被识别");d.loaded.objects[0].content_type="Prop";require(!editor::growth_character(d,0),"带骨架道具被误判角色");d.loaded.objects[0].content_type="Actor";d.skeletons.skins[0].joints.resize(2);d.skeletons.skins[0].joints[0].id="Hull";d.skeletons.skins[0].joints[1].id="Oars";require(!editor::growth_character(d,0),"Rowboat 的 Actor 标签覆盖了道具骨架");auto s=editor::initial_snapshot(d);s.values[0].extension.kind=runtime::ExtensionKind::growth;editor::normalize_object_extensions(d,s);require(s.values[0].extension.kind==runtime::ExtensionKind::density,"旧道具生长模块未迁移为密度");d.loaded.objects[0].content_type.clear();require(!editor::growth_character(d,0),"单链骨架被误判角色");d.loaded.objects[0].content_type="Follower/Hair";require(!editor::growth_character(d,0),"头发被误判角色");}
  auto d=growth_document();auto s=editor::initial_snapshot(d);s.values[0].extension.kind=runtime::ExtensionKind::growth;s.values[0].transform.translation_cm.y=23;
  {auto target=d.catalog.targets[0];auto &head=*std::find_if(target.morphs.begin(),target.morphs.end(),[](const auto &m){return m.label=="Head Propagating Scale";});head.scene_channel=true;head.id="native-head";head.initial=-.25f;
    auto duplicate=head;duplicate.id="vendor-head";duplicate.scene_channel=false;duplicate.initial=0;target.morphs.insert(target.morphs.begin(),duplicate);
    runtime::Properties values;values.extension.kind=runtime::ExtensionKind::growth;values.extension.age=4;for(const auto &m:target.morphs)values.morphs.push_back(m.initial);
    runtime::apply_growth(target,values);require(values.morphs.front()==0,"生长误写同名商业控制器，导致头部缩放重复叠加");
    const auto found=std::find_if(target.morphs.begin(),target.morphs.end(),[](const auto &m){return m.id=="native-head";});near(values.morphs[size_t(found-target.morphs.begin())],-.25,0,"未使用 DUF 实际引用的头部控制器");}
  editor::edit_growth(d,s,0,s.values[0].extension);const auto initial=s.values[0];
  {auto test=s;test.values[0].transform.general_scale=.9/.99;auto next=test.values[0].extension;next.sensitivity=2;next.age+=1;editor::edit_growth(d,test,0,next);near(runtime::decimal_float(.99)*test.values[0].transform.general_scale*100,92,1e-12,"90 + 2 未精确得到 92");}
  for(int i=0;i<100;++i){auto v=s.values[0].extension;v.age+=.125;editor::edit_growth(d,s,0,v);v.age-=.125;editor::edit_growth(d,s,0,v);}
  near(s.values[0].transform.general_scale,initial.transform.general_scale,1e-6,"年龄加减累计缩放漂移");near(s.values[0].transform.translation_cm.y,23,1e-5,"年龄加减 Y 位置漂移");require(s.values[0].morphs==initial.morphs,"年龄往返 Morph 未恢复");
  auto v=s.values[0].extension;v.age=20;editor::edit_growth(d,s,0,v);const auto before=s.values[0].transform.general_scale;editor::edit_growth(d,s,0,v);near(s.values[0].transform.general_scale,before,1e-7,"年龄上边界重复缩放");
  auto bad=v;bad.sensitivity=-100000;bad.age=19;bool rejected=false;try{editor::edit_growth(d,s,0,bad,false,10);}catch(...){rejected=true;}require(rejected&&s.values[0].extension==v,"非法缩放非原子");
}
static void global_age_and_disable(){
  auto build=[]{
    auto d=growth_document();
    auto add_character=[&](const char *id,const char *label,const char *parent_group=""){
      const auto index=uint32_t(d.loaded.scene.instances.size());
      ir::Instance instance;instance.id=std::string(id)+"/mesh";instance.mesh=0;d.loaded.scene.instances.push_back(instance);
      auto t=d.catalog.targets[0];t.id=instance.id;t.label=label;t.instance=index;
      if(*parent_group)t.parent=std::string("#")+parent_group;
      d.catalog.targets.push_back(t);
      auto skin=d.skeletons.skins[0];skin.id=id;skin.instance=index;d.skeletons.skins.push_back(skin);
      daz::AssetObject actor=d.loaded.objects[0];actor.id=id;actor.label=label;actor.instance=index;actor.geometry_instance_id=instance.id;
      if(*parent_group)actor.parent=std::string("#")+parent_group;
      d.loaded.objects.push_back(actor);
      auto graph=d.formulas.graphs[0];graph.skin=int(d.skeletons.skins.size()-1);d.formulas.graphs.push_back(graph);
    };
    d.loaded.objects[0].id="char0";d.loaded.objects[0].label="Char0";d.catalog.targets[0].label="Char0";
    daz::AssetNode group;group.id="hidden_group";group.label="HiddenGroup";group.group=true;group.visible=true;d.loaded.nodes.push_back(group);
    add_character("char1","Char1");
    add_character("char2","Char2");
    add_character("char3","Char3");
    add_character("char4","Char4");
    add_character("char5","Char5","hidden_group");
    // 额外增加一个非角色道具，确保全局年龄不会触碰密度对象。
    {const auto index=uint32_t(d.loaded.scene.instances.size());
      ir::Instance instance;instance.id="prop/mesh";instance.mesh=0;d.loaded.scene.instances.push_back(instance);
      runtime::Target t;t.id=instance.id;t.label="Prop";t.instance=index;d.catalog.targets.push_back(t);
      daz::AssetObject prop;prop.id="prop";prop.label="Prop";prop.instance=index;prop.geometry_instance_id=instance.id;prop.figure=false;prop.content_type="Prop";d.loaded.objects.push_back(prop);
      runtime::FormulaGraph graph;graph.skin=-1;graph.prepare();d.formulas.graphs.push_back(graph);}
    return d;
  };
  auto d=build();auto s=editor::initial_snapshot(d);
  // 0: 可见 + 启用生长（常规模式，小数年龄 0.3）；1: 可见 + 启用生长（曲线模式，年龄 5）；
  // 2: 可见 + 禁用生长；3: 可见 + 未添加生长；4: 直接隐藏 + 启用生长；5: 父组隐藏 + 启用生长；6: 道具密度。
  s.values[0].extension.kind=runtime::ExtensionKind::growth;s.values[0].extension.age=.3;s.values[0].extension.sensitivity=5;s.values[0].transform.general_scale=1/.99;
  s.values[1].extension.kind=runtime::ExtensionKind::growth;s.values[1].extension.age=5;s.values[1].extension.curve.enabled=true;
  s.values[2].extension.kind=runtime::ExtensionKind::growth;s.values[2].extension.age=8;s.values[2].extension.growth_disabled=true;
  s.values[4].extension.kind=runtime::ExtensionKind::growth;s.values[4].extension.age=6;s.values[4].visible=false;
  s.values[5].extension.kind=runtime::ExtensionKind::growth;s.values[5].extension.age=7;s.node_properties["hidden_group"]={false,true};
  s.values[6].extension.kind=runtime::ExtensionKind::density;
  require(!s.values[0].extension.growth_disabled,"生长参数默认未启用");
  // 禁用生长后拒绝形体和倍率编辑，保持原状态原子不变。
  {const auto frozen=s.values[2];auto edited=frozen.extension;edited.age=9;
    rejects([&]{editor::edit_growth(d,s,2,edited);},"禁用生长仍允许修改年龄");
    rejects([&]{editor::edit_growth(d,s,2,frozen.extension,false,1);},"禁用生长仍允许按步长缩放");
    rejects([&]{editor::multiply_growth_scale(d,s,2,false);},"禁用生长仍允许倍率缩放");
    require(s.values[2]==frozen,"禁用生长拒绝编辑后留下了部分修改");
    auto disable_only=s.values[0].extension;disable_only.growth_disabled=true;const auto before0=s.values[0];
    editor::edit_growth(d,s,0,disable_only,false,0);
    require(s.values[0].extension.growth_disabled&&s.values[0].morphs==before0.morphs&&s.values[0].transform==before0.transform,"仅切换禁用生长改写了外形或缩放");
    disable_only.growth_disabled=false;editor::edit_growth(d,s,0,disable_only,false,0);
    require(!s.values[0].extension.growth_disabled&&s.values[0].morphs==before0.morphs&&s.values[0].transform==before0.transform,"重新启用生长意外改写了外形或缩放");
  }
  require(editor::global_growth_targets(d,s)==std::vector<size_t>{0,1},"全局生长目标筛选错误");
  const auto frozen2=s.values[2],frozen3=s.values[3],frozen4=s.values[4],frozen5=s.values[5],frozen6=s.values[6];
  // 参数面板可能绑定到参与调龄的角色，也可能绑定到本次跳过的角色或道具。
  s.values[0].favorites.emplace().nodes[""]["morph:body_size"]=true;
  const auto *bound=s.values.data();
  const auto *favorites=&*s.values[0].favorites;
  const auto *poses=s.poses.data();
  auto up=editor::edit_global_age(d,s,1);
  require(s.values.data()==bound&&s.poses.data()==poses&&s.values[0].favorites&&&*s.values[0].favorites==favorites&&s.values[0].favorites->nodes.at("").at("morph:body_size"),"全局 +1 替换了参数面板绑定的角色、收藏或骨骼存储");
  require(up.edited==std::vector<size_t>{0,1},"全局 +1 未仅更新可见且启用生长的角色");
  near(s.values[0].extension.age,1.3,1e-12,"全局 +1 小数年龄错误");
  near(s.values[0].transform.general_scale*.99*100,105,1e-9,"全局 +1 常规缩放错误");
  near(s.values[1].extension.age,6,1e-12,"全局 +1 曲线角色年龄错误");
  near(s.values[1].transform.general_scale*.99*100,runtime::growth_curve_scale(s.values[1].extension.curve,6),1e-9,"全局 +1 曲线缩放错误");
  require(s.values[2]==frozen2&&s.values[3]==frozen3&&s.values[4]==frozen4&&s.values[5]==frozen5&&s.values[6]==frozen6,"全局 +1 误改了禁用、未启用、隐藏或道具对象");
  auto down=editor::edit_global_age(d,s,-1);
  require(s.values.data()==bound&&s.poses.data()==poses,"全局 -1 替换了参数面板绑定的角色或骨骼存储");
  require(down.edited==std::vector<size_t>{0,1},"全局 -1 目标错误");
  near(s.values[0].extension.age,.3,1e-12,"全局 +1/-1 小数年龄存在浮点尾差");
  near(s.values[0].transform.general_scale*.99*100,100,1e-9,"全局 -1 常规缩放未恢复");
  near(s.values[1].extension.age,5,1e-12,"全局 -1 曲线年龄未恢复");
  // 年龄小于 1 时向下截断到 0，已为 0 的角色跳过而不阻止其他角色继续 -1。
  auto clamp_down=editor::edit_global_age(d,s,-1);
  require(clamp_down.edited==std::vector<size_t>{0,1}&&s.values[0].extension.age==0&&s.values[1].extension.age==4,"年龄低于 1 时未截断到 0");
  const auto zero_state=s.values[0];
  auto second_down=editor::edit_global_age(d,s,-1);
  require(second_down.edited==std::vector<size_t>{1}&&s.values[0]==zero_state&&s.values[1].extension.age==3,"年龄为 0 的角色未被跳过或阻断了其他角色");
  // 恢复父组可见后立即纳入全局目标。
  s.node_properties["hidden_group"]={true,true};
  require(editor::global_growth_targets(d,s)==std::vector<size_t>{0,1,5},"恢复父组可见后未纳入全局目标");
  // 任一角色缩放失败时，全部角色必须原子回滚。
  s.values[0].extension.age=2;s.values[0].extension.sensitivity=500;s.values[0].transform.general_scale=1/.99;
  const auto atomic_before=s.values;
  rejects([&]{editor::edit_global_age(d,s,-1);},"全局年龄遇到无效缩放未拒绝");
  require(s.values==atomic_before&&s.values.data()==bound&&s.poses.data()==poses,"全局年龄失败后留下了部分修改或使绑定失效");
}
static fs::path write_source(const fs::path &folder){
  const auto mesh=cube();J vertices=J::array(),polygons=J::array();for(auto v:mesh.positions)vertices.push_back({v.x*100,v.z*100,-v.y*100});for(auto &f:mesh.polygons)polygons.push_back({0,0,f.vertices[0],f.vertices[1],f.vertices[2],f.vertices[3]});
  J data={{"geometry_library",J::array({{{"id","mesh"},{"vertices",{{"count",8},{"values",vertices}}},{"polygon_material_groups",{{"count",1},{"values",{"Surface"}}}},{"polylist",{{"count",6},{"values",polygons}}}}})},{"node_library",J::array({{{"id","object"},{"type","node"}}})},{"scene",{{"nodes",J::array()}}}};
  for(const auto &id:{"a","b"})data["scene"]["nodes"].push_back({{"id",id},{"url","#object"},{"label","同名对象"},{"geometries",J::array({{{"id",std::string(id)+"Shape"},{"url","#mesh"}}})},{"extra",J::array({{{"type","studio_node_channels"},{"channels",J::array({{{"channel",{{"id","Age"},{"value",18}}}},{{"channel",{{"id","Density"},{"value",99000}}}}})}}})}});
  data["material_library"]=J::array({{{"id","mat"},{"diffuse",{{"channel",{{"id","diffuse"},{"value",{.5,.5,.5}}}}}}}});
  data["geometry_library"][0]["default_uv_set"]="#uv";data["uv_set_library"]=J::array({{{"id","uv"},{"vertex_count",8},{"uvs",{{"count",8},{"values",{{0,0},{1,0},{1,1},{0,1},{0,0},{1,0},{1,1},{0,1}}}}}}});
  data["scene"]["nodes"][0]["general_scale"]={{"id","general_scale"},{"current_value",.5}};
  data["scene"]["materials"]=J::array();for(const auto &id:{"a","b"})data["scene"]["materials"].push_back({{"id",std::string(id)+"Material"},{"url","#mat"},{"geometry",std::string("#")+id+"Shape"},{"groups",{"Surface"}}});
  auto file=folder/"source.duf";std::ofstream(file)<<data.dump();return file;
}
static editor::Document load(const fs::path &file){editor::Document d;d.source_file=file;d.generation=1;std::vector<fs::path> roots={file.parent_path(),"H:/g1","H:/g3","C:/Users/Public/Documents/My DAZ 3D Library","C:/Users/xatia/Documents/DAZ 3D/Studio/My Library"};d.loaded=daz::load(file,{roots,false});d.catalog=daz::discover_morphs(d.loaded,roots,{},true);d.skeletons=daz::load_skeletons(d.loaded);d.formulas=daz::enable_formulas(d.catalog,d.skeletons);return d;}
static void serialization(const fs::path &folder){
  const auto file=write_source(folder);const auto original=daz::read_document_file(file);auto d=load(file);
  ir::add_studio(d.loaded.scene);d.operations.push_back({{"op","studio"}});require(d.loaded.scene.instances.back().id=="preview-floor","未生成预览地面");
  auto s=editor::initial_snapshot(d);require(s.values[0].extension.kind==runtime::ExtensionKind::density&&s.values[0].extension.density==99000&&s.values[0].extension.age==3,"原生密度未继承，或道具误继承角色年龄");
  s.values[0].extension.kind=runtime::ExtensionKind::density;s.values[0].extension.density=7800;s.values[1].extension.kind=runtime::ExtensionKind::density;s.values[1].extension.density=2300;s.values[0].transform.translation_cm={12,23,34};s.values[1].visible=false;s.values[0].ground_alignment_ratio=.03;
  const auto isolated=editor::measure_object(d,s,0);const auto &target=d.catalog.targets[0];const auto loaded_world=d.loaded.scene.instances.at(target.instance).transform;
  const auto actual=runtime::parameter_transform(s.values[0].transform,target,loaded_world)*loaded_world;
  const auto supplied=editor::measure_object(d,s,0,actual);near(supplied.kg,isolated.kg,1e-6,"当前世界变换重复计算了保存缩放");
  runtime::TransformValues parent;parent.general_scale=2;parent.rotation_degrees={13,29,53};parent.translation_cm={10000,20000,30000};const auto inherited=editor::measure_object(d,s,0,runtime::make_transform(parent)*actual);near(inherited.kg,isolated.kg*8,.01,"父级世界缩放未正确计入重量");
  {
    editor::MeasurementService worker;auto document=std::make_shared<const editor::Document>(d);auto posed=std::make_shared<std::vector<ir::Vec3>>(d.loaded.scene.meshes.at(d.loaded.scene.instances[target.instance].mesh).positions);for(auto &v:*posed){v.x*=2;v.y*=2;v.z*=2;}
    worker.request(1,document,s,0,actual,posed);auto density=s;density.values[0].extension.density*=.5;worker.request(2,document,density,0,actual,posed);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);editor::MeasurementService::Result result;
    do{result=worker.result();if(result.serial==2)break;std::this_thread::sleep_for(std::chrono::milliseconds(1));}while(std::chrono::steady_clock::now()<deadline);
    require(result.serial==2&&result.error.empty(),"后台测量未返回最新输入");near(result.weight.kg,isolated.kg*4,.01,"普通物体没有使用当前形变网格或新密度");
    worker.request(3,{}, {},0);
  }
  s.values[0].extension.fatness=1.25;s.values[1].extension.fatness=.25;
  s.values[0].extension.fullness_offset=1.25;s.values[1].extension.fullness_offset=-.125;
  s.values[0].extension.shoulder_offset=-.375;s.values[1].extension.shoulder_offset=.25;
  s.values[0].extension.growth_disabled=true;s.values[1].extension.growth_disabled=false;
  s.values[0].extension.scale_multiplier=1.25;s.values[0].extension.scale_round=true;s.values[0].extension.scale_round_exponent=-4;
  s.values[0].extension.age=0;s.values[0].extension.baby_enabled=true;s.values[0].extension.baby_begin=.25;s.values[0].extension.baby_end=7;s.values[0].extension.baby_strength=.65;s.values[0].extension.baby_blend=false;s.values[0].extension.baby_scale_isolated=true;
  s.values[1].extension.male_scale_isolated=true;
  s.parameter_settings[d.catalog.targets[0].id]["extension/GrowthBabyEnd"]={true,0,10,.25};
  s.values[0].extension.curve.enabled=true;s.values[0].extension.curve.minimum_growth=1.25;s.values[0].extension.curve.minimum_mode=runtime::GrowthMinimumMode::additive;runtime::apply_growth_template(s.values[0].extension.curve,2);runtime::fit_growth_curve(s.values[0].extension.curve);runtime::move_growth_peak(s.values[0].extension.curve,13.375);
  s.parameter_settings[d.catalog.targets[0].id]["extension/curve/GrowthCurveMinimum"]={false,0,8,.125};
  s.values[0].extension.curve.genitalia_child_scale=72.5;s.values[0].extension.curve.genitalia_adult_scale=157.5;
  s.parameter_settings[d.catalog.targets[0].id]["extension/curve/GrowthCurveGenitaliaChild"]={false,0,100,2.5};
  {auto &c=s.values[0].extension.curve;runtime::resize_growth_curve(c,25);c.puberty_weight=2.5;c.height_in_cm=true;c.growth_in_cm=true;}
  s.values[0].favorites.emplace();s.values[1].favorites.emplace();s.control_favorites.emplace();
  s.values[0].favorites->nodes[""]["transform/general_scale"]=false;s.values[1].favorites->nodes[""]["transform/general_scale"]=true;
  s.values[0].favorites->nodes["head"]["joint/3"]=true;s.values[0].favorites->nodes["head"]["joint/4"]=false;
  s.control_favorites->nodes["light/"+s.lights[0].id]["light/0"]=true;
  s.values[0].follow_smoothing_iterations=32;s.values[0].torso_correction_iterations=64;
  s.parameter_settings[d.catalog.targets[0].id]["parameters//special/follow_smoothing_iterations"]={true,0,400,1};
  auto saved=editor::snapshot_json(d,s);auto bad=saved;bad["objects"][d.catalog.targets[1].id]["extension"]["density"]=-1;bool rejected=false;try{editor::apply_snapshot_json(d,s,bad);}catch(...){rejected=true;}require(rejected&&editor::snapshot_json(d,s)==saved,"失败覆盖留下部分修改");
  for(const char *field:{"fatness","fullness_offset","shoulder_offset"}){
    bad=saved;bad["objects"][d.catalog.targets[1].id]["extension"][field]="invalid";
    rejects([&]{editor::apply_snapshot_json(d,s,bad);},"非法体型参数存档未拒绝");require(editor::snapshot_json(d,s)==saved,"非法体型参数存档留下部分修改");
  }
  bad=saved;bad["objects"][d.catalog.targets[1].id]["extension"]["growth_disabled"]="invalid";rejects([&]{editor::apply_snapshot_json(d,s,bad);},"非法禁用生长存档未拒绝");require(editor::snapshot_json(d,s)==saved,"非法禁用生长存档留下部分修改");
  auto legacy=saved;legacy.erase("control_favorites");for(auto &object:legacy["objects"]){object.erase("favorites");for(const char *key:{"growth_disabled","fullness_offset","shoulder_offset","baby_enabled","baby_begin","baby_end","baby_strength","baby_blend","baby_scale_isolated","male_scale_isolated"})object["extension"].erase(key);for(const char *key:{"genitalia_child_scale","genitalia_adult_scale"})object["extension"]["growth_curve"].erase(key);}auto old=editor::initial_snapshot(d);editor::apply_snapshot_json(d,old,legacy);
  require(!old.values[0].extension.growth_disabled&&!old.values[1].extension.growth_disabled,"旧存档默认未启用生长");
  require(old.values[0].extension.curve.genitalia_child_scale==80&&old.values[0].extension.curve.genitalia_adult_scale==140,"旧存档未使用 test7 局部模板");
  require(old.values[0].extension.fatness==1.25&&old.values[1].extension.fatness==.25&&old.values[0].extension.fullness_offset==0&&old.values[1].extension.fullness_offset==0,"旧存档的肥胖或缺省胸部偏移错误");
  require(old.values[0].extension.shoulder_offset==0&&old.values[1].extension.shoulder_offset==0,"旧存档的肩宽偏移未从零开始");
  require(!old.values[1].extension.male_scale_isolated,"旧存档自动改变了男性根缩放公式");
  require(!old.values[0].extension.baby_enabled&&old.values[0].extension.baby_end==7&&old.values[0].extension.baby_strength==.6&&old.values[0].extension.baby_blend&&!old.values[0].extension.baby_scale_isolated,"旧场景的婴儿期默认设置或外形隔离状态错误");
  require(!old.control_favorites&&!old.values[0].favorites,"旧版扩展未保留收藏迁移入口");
  {auto without=saved;for(auto &object:without["objects"]){object.erase("follow_smoothing_iterations");object.erase("torso_correction_iterations");}auto restored=editor::initial_snapshot(d);editor::apply_snapshot_json(d,restored,without);require(restored.values[0].follow_smoothing_iterations==96&&restored.values[0].torso_correction_iterations==192,"旧存档的服装跟随默认次数错误");}
  for(const auto *key:{"follow_smoothing_iterations","torso_correction_iterations"})for(double invalid:{-1.,1.5,1e20}){auto malformed=saved;malformed["objects"][d.catalog.targets[0].id][key]=invalid;rejects([&]{editor::apply_snapshot_json(d,s,malformed);},"服装跟随次数接受了非整数或越界存档");require(editor::snapshot_json(d,s)==saved,"无效服装跟随次数产生部分覆盖");}
  auto no_curve=saved;for(auto &object:no_curve["objects"])object["extension"].erase("growth_curve");auto migrated=editor::initial_snapshot(d);editor::apply_snapshot_json(d,migrated,no_curve);require(!migrated.values[0].extension.curve.enabled,"旧场景默认启用了生长曲线");
  auto old_curve=saved;auto &old_saved=old_curve["objects"][d.catalog.targets[0].id]["extension"]["growth_curve"];
  old_saved.erase("shape");old_saved.erase("planned_age");old_saved.erase("growth_factor");old_saved["reference_template"]=0;
  runtime::GrowthCurve old_default;old_saved["points"]=nlohmann::json::array();double old_end=old_default.birth_scale+18*old_saved.at("minimum_growth").get<double>();
  for(size_t i=0;i<old_default.shape.points.size();++i){const auto &p=old_default.shape.points[i];old_saved["points"].push_back({p.age,p.rate});if(i)old_end+=(p.age-old_default.shape.points[i-1].age)*(p.rate+old_default.shape.points[i-1].rate)/2;}
  for(const auto *key:{"interpolation","adult_age","chart_age_max","puberty_weight","height_in_cm","growth_in_cm"})old_saved.erase(key);
  editor::apply_snapshot_json(d,migrated,old_curve);near(runtime::growth_curve_scale(migrated.values[0].extension.curve,18),old_end,1e-9,"旧曲线迁移改变成年 Scale");
  auto previous_curve=saved;auto &previous=previous_curve["objects"][d.catalog.targets[0].id]["extension"]["growth_curve"];
  previous["points"]=previous["shape"]["points"];for(auto &point:previous["points"])point[1]=point[1].get<double>()*previous["growth_factor"].get<double>();
  previous["reference_template"]=0;previous["adult_age"]=previous["planned_age"];previous["chart_age_max"]=40;previous.erase("shape");previous.erase("planned_age");previous.erase("growth_factor");
  editor::apply_snapshot_json(d,migrated,previous_curve);require(migrated.values[0].extension.curve.shape.reference_template==runtime::GrowthCurveShape::custom_template,"旧曲线未作为自定义形状保留");
  for(double age:{0.,3.,8.,18.,25.,50.})near(runtime::growth_curve_scale(migrated.values[0].extension.curve,age),runtime::growth_curve_scale(s.values[0].extension.curve,age),1e-9,"旧 PCHIP 曲线迁移改变实际 Scale");
  for(const auto *key:{"planned_age","growth_factor","puberty_weight","genitalia_child_scale","genitalia_adult_scale"}){bad=saved;bad["objects"][d.catalog.targets[0].id]["extension"]["growth_curve"][key]=-1;rejected=false;try{editor::apply_snapshot_json(d,s,bad);}catch(...){rejected=true;}require(rejected&&editor::snapshot_json(d,s)==saved,"新增曲线参数无效存档未原子拒绝");}
  bad=saved;bad["objects"][d.catalog.targets[0].id]["extension"]["growth_curve"]["shape"]["points"][2][0]=0;rejected=false;try{editor::apply_snapshot_json(d,s,bad);}catch(...){rejected=true;}require(rejected&&editor::snapshot_json(d,s)==saved,"无效曲线存档产生部分覆盖");
  bad=saved;bad["objects"][d.catalog.targets[1].id]["favorites"]["nodes"][""]["transform/general_scale"]="invalid";rejected=false;try{editor::apply_snapshot_json(d,s,bad);}catch(...){rejected=true;}require(rejected&&editor::snapshot_json(d,s)==saved,"错误收藏格式产生部分覆盖");
  const auto sidecar=editor::extension_path(file);editor::save_scene_extension(sidecar,d,s);auto restored=editor::load_scene_extension(sidecar,{folder},77);require(editor::snapshot_json(*restored.document,restored.snapshot)==saved,"保存重开数据不一致");require(daz::read_document_file(file)==original,"修改了源 DUF");
  require(restored.document->loaded.scene.instances.size()==d.loaded.scene.instances.size()&&restored.document->loaded.scene.meshes.size()==d.loaded.scene.meshes.size(),"保存重开遗失预览地面");
  const auto &floor=d.loaded.scene.meshes.back();const auto &restored_floor=restored.document->loaded.scene.meshes.back();require(floor.id==restored_floor.id&&floor.positions.size()==restored_floor.positions.size(),"预览地面身份未恢复");
  for(size_t i=0;i<floor.positions.size();++i){near(floor.positions[i].x,restored_floor.positions[i].x,0,"地面 X 未恢复");near(floor.positions[i].y,restored_floor.positions[i].y,0,"地面 Y 未恢复");near(floor.positions[i].z,restored_floor.positions[i].z,0,"地面 Z 未恢复");}
  auto second=load(file);d.generation=2;const auto first=d.catalog.targets.size();editor::append_document(d,std::move(second));auto merged=editor::initial_snapshot(d);merged.values[first].favorites=s.values[0].favorites;merged.values[first+1].favorites=s.values[1].favorites;merged.values[first].extension.kind=runtime::ExtensionKind::density;merged.values[first].extension.density=4567;editor::remove_target(d,merged,0);
  editor::save_scene_extension(sidecar,d,merged);restored=editor::load_scene_extension(sidecar,{folder},88);require(editor::snapshot_json(*restored.document,restored.snapshot)==editor::snapshot_json(d,merged),"追加删除的身份或编辑值未恢复");
  const auto prior=daz::read_document_file(sidecar);auto invalid=merged;invalid.values[0].extension.density=-1;rejected=false;try{editor::save_scene_extension(sidecar,d,invalid);}catch(...){rejected=true;}require(rejected&&daz::read_document_file(sidecar)==prior,"失败保存损坏已有文件");
  merged.values[0].extension.curve=s.values[0].extension.curve;merged.values[0].extension.fatness=.25;merged.values[0].extension.fullness_offset=1.25;merged.values[0].extension.shoulder_offset=-.375;
  const auto copies=editor::copy_selection(d,merged,{0},{},{},false);require(copies.size()==1&&merged.values[copies[0]]==merged.values[0],"复制未保留对象参数");merged.values[copies[0]].transform.general_scale=2;
  editor::save_scene_extension(sidecar,d,merged);restored=editor::load_scene_extension(sidecar,{folder},89);require(editor::snapshot_json(*restored.document,restored.snapshot)==editor::snapshot_json(d,merged),"复制对象保存重载不一致");
}
#include "growth_curve_real.inl"
#include "growth_composition.inl"
#include "growth_male.inl"
int main(int argc,char **argv){
  try{rules();volume();growth();global_age_and_disable();baby_growth();growth_curve_checks();growth_composition();growth_male_checks();const auto folder=fs::temp_directory_path()/("dfv-growth-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directories(folder);serialization(folder);fs::remove_all(folder);
    if(argc>3&&std::string(argv[2])=="--baby-end"){real_baby_end(fs::u8path(argv[1]),argv[3]);return 0;}
    if(argc>3&&std::string(argv[2])=="--male-baby"){real_male_baby(fs::u8path(argv[1]),fs::u8path(argv[3]));return 0;}
    if(argc>2&&std::string(argv[2])=="--genitalia"){real_growth_genitalia(fs::u8path(argv[1]));return 0;}
    if(argc>3&&std::string(argv[2])=="--male"){real_growth_male(fs::u8path(argv[1]),fs::u8path(argv[3]));return 0;}
    if(argc>4&&std::string(argv[2])=="--inspect"){
      const auto file=fs::u8path(argv[1]),output=fs::u8path(argv[4]);const std::string identity=argv[3];fs::create_directories(output);
      std::cout<<"正在加载面片检查示例场景"<<std::endl;
      auto restored=file.extension()==".dufex"?editor::load_scene_extension(file,{"H:/G1","H:/G3","C:/Users/Public/Documents/My DAZ 3D Library"},1):editor::RestoredScene{};
      if(!restored.document){restored.document=std::make_shared<editor::Document>(load(file));restored.snapshot=editor::initial_snapshot(*restored.document);}
      auto &d=*restored.document;auto &s=restored.snapshot;const auto before=editor::snapshot_json(d,s);
      const auto found=std::find_if(d.catalog.targets.begin(),d.catalog.targets.end(),[&](const auto &t){return t.id==identity||t.label==identity;});require(found!=d.catalog.targets.end(),"没有找到示例角色");const auto t=size_t(found-d.catalog.targets.begin());require(editor::growth_character(d,t),"示例对象不是角色本体");
      auto measured_state=s;measured_state.values[t].extension.kind=runtime::ExtensionKind::growth;std::cout<<"正在测量角色："<<found->label<<std::endl;
      const auto weight=editor::measure_object(d,measured_state,t,{},true);auto data=editor::weight_inspection_json(weight);
      std::ofstream(output/"weight-demo.html",std::ios::binary)<<editor::weight_inspection_html(weight);std::ofstream(output/"measurement.json",std::ios::binary)<<data.dump();
      data.erase("positions");data.erase("faces");for(auto &p:data["parts"]){p.erase("faces");p.erase("caps");p.erase("boundary");}data["source"]=file.generic_string();data["target"]=found->id;
      std::ofstream(output/"audit.json",std::ios::binary)<<data.dump(2);require(editor::snapshot_json(d,s)==before,"面片检查修改了角色状态");
      std::cout<<"PASS inspection: "<<weight.inspection->positions.size()<<" vertices, "<<weight.inspection->faces.size()<<" triangles, "<<weight.parts.size()<<" parts; scene unchanged\n";return 0;
    }
    if(argc>3&&std::string(argv[2])=="--body-preview"){real_body_preview(fs::u8path(argv[1]),fs::u8path(argv[3]),argc>4?fs::u8path(argv[4]):fs::path{});return 0;}
    if(argc>4&&std::string(argv[2])=="--composition"){real_growth_composition(fs::u8path(argv[1]),fs::u8path(argv[3]),fs::u8path(argv[4]));return 0;}
    if(argc>3&&std::string(argv[2])=="--curve"){real_growth_curve(fs::u8path(argv[1]),fs::u8path(argv[3]));return 0;}
    if(argc>2&&std::string(argv[2])=="--classify"){
      const auto scene=editor::load_scene_extension(fs::u8path(argv[1]),{"H:/g1","H:/g3"},1);J report=J::array();
      for(size_t t=0;t<scene.document->catalog.targets.size();++t){const auto &target=scene.document->catalog.targets[t];if(target.label.find("Rowboat")!=std::string::npos){require(!editor::growth_character(*scene.document,t),"真实 Rowboat 被误判为角色");report.push_back({{"id",target.id},{"label",target.label},{"character",false},{"extension_kind",int(scene.snapshot.values[t].extension.kind)}});}}
      require(!report.empty(),"场景中未找到 Rowboat");std::cout<<report.dump(2)<<'\n';return 0;
    }
    if(argc>3&&std::string(argv[2])=="--baby"){
      auto d=load(fs::u8path(argv[1]));auto s=editor::initial_snapshot(d);const auto output=fs::u8path(argv[3]);fs::create_directories(output);J report=J::array();
      auto scene=d.loaded.scene;runtime::DeformationRuntime deformation(scene,d.catalog.targets,d.skeletons.skins,d.formulas.graphs);size_t checked=0;
      for(size_t t=0;t<d.catalog.targets.size();++t){const auto &target=d.catalog.targets[t];if(!editor::growth_character(d,t))continue;
        const auto baby=std::find_if(target.morphs.begin(),target.morphs.end(),[](const auto &m){return m.label=="Genesis 8 Baby"&&m.alias_morph<0&&m.evaluable&&m.unsupported.empty();});if(baby==target.morphs.end())continue;++checked;
        require(runtime::growth_baby_scale_formulas(target,d.formulas.graphs[t]).size()==1,"真实 Baby 根缩放公式未唯一识别");s.values[t].extension.kind=runtime::ExtensionKind::growth;s.values[t].extension.baby_enabled=true;
        for(bool blend:{true,false})for(double end:{3.,5.,7.})for(double age:{0.,.5,1.,2.,3.,5.,7.,20.,3.}){
          auto next=s.values[t].extension;next.baby_blend=blend;next.baby_end=end;next.age=age;const auto missing=editor::edit_growth(d,s,t,next);
          require(std::find(missing.begin(),missing.end(),"Genesis 8 Baby")==missing.end(),"真实 Baby 未启用");deformation.evaluate(s.values,s.poses);
          const auto m=size_t(baby-target.morphs.begin());near(deformation.effective()[t][m],runtime::growth_baby_weight(next),2e-6,"真实 Baby 求值权重错误");
          for(const auto &skin:deformation.effective_poses())for(const auto &p:skin)require(std::isfinite(p.general_scale)&&p.general_scale>0&&p.scale.x>0&&p.scale.y>0&&p.scale.z>0,"真实 Baby 骨骼缩放无效");
          for(const auto &mesh:scene.meshes)for(auto p:mesh.positions)require(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z),"真实 Baby 顶点无效");
          const auto weight=editor::measure_object(d,s,t);require(weight.height_cm>0&&std::isfinite(weight.height_cm)&&weight.kg>0&&std::isfinite(weight.kg),"真实 Baby 身高体重无效");
          report.push_back({{"target",target.id},{"age",age},{"end",end},{"blend",blend},{"baby",deformation.effective()[t][m]},{"height_cm",weight.height_cm},{"kg",weight.kg},{"missing",missing}});
        }
        auto next=s.values[t].extension;next.baby_end=3;next.baby_blend=true;next.age=0;editor::edit_growth(d,s,t,next);
      }
      require(checked>0,"未找到可验证的真实 Baby 角色");const auto saved=output/"baby-zero.dufex";editor::save_scene_extension(saved,d,s);auto restored=editor::load_scene_extension(saved,{"H:/g1","H:/g3","C:/Users/Public/Documents/My DAZ 3D Library"},2);
      require(editor::snapshot_json(*restored.document,restored.snapshot)==editor::snapshot_json(d,s),"真实婴儿期保存重开不一致");
      auto reopened_scene=restored.document->loaded.scene;runtime::DeformationRuntime reopened(reopened_scene,restored.document->catalog.targets,restored.document->skeletons.skins,restored.document->formulas.graphs);reopened.evaluate(restored.snapshot.values,restored.snapshot.poses);
      std::ofstream(output/"probe.json")<<report.dump(2);std::cout<<"PASS real Baby: "<<checked<<" figures, "<<report.size()<<" edits, save/reopen\n";return 0;
    }
    if(argc>1){const auto file=fs::u8path(argv[1]);auto d=load(file);auto s=editor::initial_snapshot(d);J report=J::array();
      for(size_t t=0;t<d.catalog.targets.size();++t){const bool character=editor::growth_character(d,t);if(!character)continue;s.values[t].extension.kind=runtime::ExtensionKind::growth;const auto start=std::chrono::steady_clock::now();const auto measured=editor::measure_object(d,s,t);auto previous=s;auto missing=editor::edit_growth(d,previous,t,previous.values[t].extension);const auto legacy=editor::measure_object(d,previous,t);report.push_back({{"id",d.catalog.targets[t].id},{"height_cm",measured.height_cm},{"previous_height_cm",legacy.height_cm},{"difference_cm",measured.height_cm-legacy.height_cm},{"kg",measured.kg},{"liters",measured.liters},{"missing",missing},{"notes",measured.notes},{"ms",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()}});}
      std::cout<<report.dump(2)<<'\n';
    }
    std::cout<<"PASS growth, volume, calibration, isolation, atomic overlay, replay\n";return 0;
  }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
}
