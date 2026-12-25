#include "runtime/deformation.h"
#include <cmath>
#include <iostream>
#include <numbers>

using namespace dfv;
using namespace dfv::runtime;
namespace {
using V=ir::Vec3;
using Points=std::vector<V>;
void check(bool condition,const char *message){if(!condition)throw std::runtime_error(message);}
V sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
double dot(V a,V b){return double(a.x)*b.x+double(a.y)*b.y+double(a.z)*b.z;}
V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
constexpr uint32_t sides=32,rows=16;
uint32_t index(uint32_t row,uint32_t side){return row*sides+side%sides;}

// 两端多留几圈控制点。上腹权重在中间四排快速变化，前屈会使厚腹部翻面。
struct Fixture {
  ir::Scene scene;
  std::vector<Target> targets{2};
  std::vector<Skin> skins{2};
  std::vector<FormulaGraph> graphs{2};
  std::vector<Properties> inputs{2};
  std::vector<std::vector<JointPose>> poses{2,std::vector<JointPose>(3)};
  Fixture(){
    ir::Mesh mesh;
    mesh.polygon_groups={"Hip","Abdomen","AbdomenUpper","Chest"};
    Skin body;body.joints.resize(3);body.initial.resize(3);
    body.joints[0].id="hip";body.joints[1].id="abdomenLower";body.joints[2].id="abdomen2";
    body.joints[1].parent=0;body.joints[2].parent=1;body.joints[1].center_cm.y=-12;
    Morph size,jcm;size.id="size";jcm.id="corrective";size.evaluable=jcm.evaluable=true;
    for(uint32_t r=0;r<=rows;++r)for(uint32_t s=0;s<sides;++s){
      const float a=2*std::numbers::pi_v<float>*s/sides,x=std::sin(a),y=-std::cos(a);
      const auto v=index(r,s);
      mesh.positions.push_back({.105f*x,.09f*y,(float(r)-8)*.02f});
      size.offsets.push_back({v,{.085f*x,.075f*y-.03f,0}});
      if(r==8&&s<3)jcm.offsets.push_back({v,{0,-.002f,0}});
      const double w=std::clamp((double(r)-6)/4,0.,1.);
      auto &weights=body.weights.emplace_back();
      if(w<1)weights.push_back({1,1-w});
      if(w>0)weights.push_back({2,w});
      if(r==rows)continue;
      ir::Triangle f;f.polygon_group=r<2?0:r<8?1:r<14?2:3;
      f.vertices={v,index(r,s+1),index(r+1,s+1)};mesh.triangles.push_back(f);
      f.vertices={v,index(r+1,s+1),index(r+1,s)};mesh.triangles.push_back(f);
    }
    scene.meshes={mesh,mesh};scene.instances.resize(2);scene.instances[1].mesh=1;
    targets[0].id="actor/mesh";targets[0].character=true;targets[0].morphs={size,jcm};
    targets[1].id="shirt/mesh";targets[1].instance=1;targets[1].conform_target="#actor";
    skins[0]=skins[1]=body;skins[1].instance=1;
    auto &graph=graphs[0];graph.skin=0;graph.channels.resize(3);graph.morph_channels={0,1};
    graph.channels[0].binding={Property::morph,0};graph.channels[1].binding={Property::morph,1};
    graph.channels[2].binding={Property::rotation,2,0};
    Expression driver;driver.output=1;driver.linear_input=2;driver.coefficient=1./36;
    graph.expressions.push_back(driver);graph.prepare();
    graphs[1].skin=1;graphs[1].prepare();inputs[0].morphs={1,0};
  }
};
double volume(const Points &p){
  double sum=0;
  for(uint32_t s=0;s<sides;++s){
    for(uint32_t r=2;r<14;++r){
      const auto a=p[index(r,s)],b=p[index(r,s+1)],c=p[index(r+1,s+1)],d=p[index(r+1,s)];
      sum+=dot(a,cross(b,c))+dot(a,cross(c,d));
    }
    sum+=dot(p[index(2,0)],cross(p[index(2,s+1)],p[index(2,s)]));
    sum+=dot(p[index(14,0)],cross(p[index(14,s)],p[index(14,s+1)]));
  }
  return sum/6;
}
void solve(){
  Fixture f;DeformationRuntime rt(f.scene,f.targets,f.skins,f.graphs);
  auto evaluate=[&](float angle){
    f.poses[0][2].rotation_degrees.x=angle;
    return rt.evaluate(f.inputs,f.poses);
  };
  auto raw=[&](size_t t){return deform(f.skins[t],rt.effective_poses()[t],rt.skin_source(t));};
  const auto &body=f.scene.meshes[0].positions,&cloth=f.scene.meshes[1].positions;
  evaluate(0);const auto neutral=body;
  check(body==raw(0)&&cloth==raw(1),"直立姿势不应改变");
  evaluate(-15);check(body==raw(0)&&cloth==raw(1),"后仰不应残留腹部修正");
  const auto delta=evaluate(36);const auto bent=body,shirt=cloth,original=raw(0);
  check(rt.effective()[0][1]==1&&f.inputs[0].morphs[1]==0,"参考姿势污染了 JCM 或用户输入");
  check(volume(original)<volume(neutral)*.99,"测试形体未发生明显挤压");
  check(std::abs(volume(bent)/volume(neutral)-1)<.002,"前屈时未恢复腹段体积");
  const auto front=index(8,0),side=index(8,sides/4),back=index(8,sides/2);
  check(bent[front].y<original[front].y-.001f&&bent[side].x>original[side].x+.001f,"腹前或腰侧缺少堆积");
  check(bent[back]==original[back]&&bent[index(rows,0)]==original[index(rows,0)],"背部或远端受到挤压修正");
  check(original[front+sides].z<original[front].z&&bent[front+sides].z>bent[front].z,"前腹仍有局部翻折");
  check(delta.meshes.size()==2&&delta.meshes[0].positions==bent&&delta.meshes[1].positions==shirt,"几何增量与场景不一致");
  const auto difference=sub(sub(shirt[front],raw(1)[front]),sub(bent[front],original[front]));
  check(dot(difference,difference)<1e-12,"贴身衣物未跟随修正");
  check(evaluate(36).meshes.empty()&&body==bent&&cloth==shirt,"相同输入重复叠加修正");
  const auto raw_shirt=raw(1);
  const auto off=rt.evaluate(f.inputs,f.poses,false);
  check(off.meshes.size()==2&&body==original&&cloth==raw_shirt,"同一姿势关闭补偿未恢复身体与服装原蒙皮");
  check(rt.evaluate(f.inputs,f.poses,false).meshes.empty(),"重复应用关闭状态不应触发重算");
  auto disabled_scene=f.scene;DeformationRuntime disabled_preview(rt,disabled_scene);
  check(disabled_preview.evaluate(f.inputs,f.poses,false).meshes.empty(),"后台副本丢失关闭状态");
  check(rt.evaluate(f.inputs,f.poses,true).meshes.size()==2&&body==bent&&cloth==shirt,"同一姿势重新开启补偿后形状漂移");
  f.inputs[1].visible=false;rt.evaluate(f.inputs,f.poses,false);
  f.inputs[1].visible=true;rt.evaluate(f.inputs,f.poses,false);
  check(body==original&&cloth==raw_shirt,"隐藏期间关闭补偿后衣物残留旧位移");
  f.poses[0][2].rotation_degrees.x=42;rt.evaluate(f.inputs,f.poses,false);
  check(body==raw(0)&&cloth==raw(1),"关闭补偿后改变姿势仍触发修正");
  evaluate(36);check(body==bent&&cloth==shirt,"恢复开关和姿势后形状漂移");
  auto copy=f.scene;DeformationRuntime preview(rt,copy);preview.defer_collision();
  f.inputs[1].visible=false;f.inputs[0].morphs[0]=0;
  preview.evaluate(f.inputs,f.poses);check(body==bent&&cloth==shirt,"预览副本写入了原始场景");
  evaluate(36);check(body==raw(0),"基型受到厚腹部处理");
  f.inputs[1].visible=true;evaluate(36);check(cloth==raw(1),"恢复可见时残留旧的跟随位移");
  f.inputs[0].morphs[0]=1;evaluate(36);check(body==bent&&cloth==shirt,"单独更改体型后衣物结果漂移");
  evaluate(50);
  check(std::abs(volume(body)/volume(neutral)-1)<.01,"深屈时腹段体积损失过大");
  for(const auto &face:f.scene.meshes[0].triangles)if(face.polygon_group==1||face.polygon_group==2){
    const auto [a,b,c]=face.vertices;
    auto normal=[&](const Points &p){return cross(sub(p[b],p[a]),sub(p[c],p[a]));};
    const auto n=normal(neutral);
    check(dot(n,normal(body))>.05*dot(n,n),"深屈时腹段三角面翻转或塌缩");
  }
  evaluate(0);evaluate(36);check(body==bent&&cloth==shirt,"弯曲往返产生累积误差");
  f.poses[0][0].rotation_degrees={-28,17,8};f.poses[0][0].general_scale=.45f;
  evaluate(36);const auto world=joint_transforms(f.skins[0],rt.effective_poses()[0])[0];
  for(size_t v=0;v<bent.size();++v){
    const auto d=sub(world.point(bent[v]),body[v]);check(dot(d,d)<1e-10,"根骨旋转或等比缩放改变了堆积形态");
  }
}
}
int main()try{
  solve();
  {
    Fixture f;DeformationRuntime rt(f.scene,f.targets,f.skins,f.graphs);
    f.poses[0][2].rotation_degrees.x=36;rt.evaluate(f.inputs,f.poses,false);
    for(size_t t=0;t<2;++t)check(f.scene.meshes[t].positions==deform(f.skins[t],rt.effective_poses()[t],rt.skin_source(t)),"首次加载未尊重关闭状态");
    check(rt.evaluate(f.inputs,f.poses,true).meshes.size()==2,"首次从关闭切换到启用时未更新身体和服装");
  }
  Fixture f;f.scene.meshes[0].triangles.erase(f.scene.meshes[0].triangles.begin()+sides*12);
  DeformationRuntime rt(f.scene,f.targets,f.skins,f.graphs);
  f.poses[0][2].rotation_degrees.x=36;rt.evaluate(f.inputs,f.poses);
  check(f.scene.meshes[0].positions==deform(f.skins[0],rt.effective_poses()[0],rt.skin_source(0)),"非双环腹段应保留原蒙皮");
  return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
