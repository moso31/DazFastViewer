#pragma once
#include "editor/document.h"
#include "daz/formulas.h"
#include <cmath>

// 两侧不同朝向的静止手足，用于隔离测试形变定位、镜像和关节修正。
inline dfv::editor::Document extremity_fixture(){
  using namespace dfv;editor::Document d;d.generation=1;ir::Mesh mesh;mesh.id="body";runtime::Skin skin;skin.id="figure";
  auto cm=[](ir::Vec3 p){return ir::Vec3{p.x*100,p.z*100,-p.y*100};};
  auto bone=[&](std::string name,int parent,ir::Vec3 p,ir::Vec3 end){runtime::Joint j;j.id=j.name=name;j.parent=parent;j.center_cm=cm(p);j.end_cm=cm(end);skin.joints.push_back(j);return int(skin.joints.size()-1);};
  auto vertex=[&](ir::Vec3 p,int joint){mesh.positions.push_back(p);skin.weights.push_back({{uint32_t(joint),1}});};
  const auto hip=bone("hip",-1,{0,0,1},{0,0,1.2f});vertex({0,0,1.1f},hip);
  for(char side:{'l','r'}){
    const float sign=side=='l'?1.f:-1.f;const std::string s(1,side);
    auto h=[&](float x,float y,float z){return ir::Vec3{sign*(.3f+x),y,1.2f+z};};
    const auto hand=bone(s+"Hand",hip,h(0,0,0),h(.09f,0,0));
    for(int x=0;x<=8;++x)for(int y=-4;y<=4;++y)for(float z:{-.015f,.015f})vertex(h(x*.011f,y*.009f,z),hand);
    const char *names[]={"Thumb","Index","Mid","Ring","Pinky"};
    for(int f=0;f<5;++f){int parent=hand;const float x=f==0?.045f:.09f,y=(2-f)*.022f,len=.02f+(f==2?.008f:0);
      for(int k=0;k<3;++k){parent=bone(s+names[f]+std::to_string(k+1),parent,h(x+k*len,y,0),h(x+(k+1)*len,y,0));
        for(int u=0;u<5;++u)for(int a=0;a<12;++a){const float angle=a*6.2831853f/12;vertex(h(x+(k+u/4.f)*len,y+std::cos(angle)*.008f,std::sin(angle)*.008f),parent);}}
    }
    auto footp=[&](float x,float y,float z){return ir::Vec3{sign*(.10f+x),-y,z};};
    const auto foot=bone(s+"Foot",hip,footp(0,0,.065f),footp(0,.12f,.025f));
    for(int y=-4;y<=12;++y)for(int x=-4;x<=4;++x)for(float z:{.002f,.045f})vertex(footp(x*.009f,y*.01f,z),foot);
    const char *toes[]={"BigToe","SmallToe1","SmallToe2","SmallToe3","SmallToe4"};
    for(int f=0;f<5;++f){int parent=foot;const float x=(f-2)*.019f,len=.021f-f*.002f;
      for(int k=0;k<2;++k){parent=bone(s+toes[f]+(k?"_2":""),parent,footp(x,.12f+k*len,.018f),footp(x,.12f+(k+1)*len,.018f));
        for(int u=0;u<5;++u)for(int a=0;a<12;++a){const float angle=a*6.2831853f/12;vertex(footp(x+std::cos(angle)*.007f,.12f+(k+u/4.f)*len,.018f+std::sin(angle)*.007f),parent);}}
    }
  }
  skin.initial.resize(skin.joints.size());d.loaded.scene.meshes={mesh};ir::Instance instance;instance.id="figure/body";d.loaded.scene.instances={instance};
  runtime::Target target;target.id=instance.id;target.character=true;target.label="fixture";d.catalog.targets={target};d.catalog.formulas.resize(1);d.skeletons.skins={skin};
  d.formulas=daz::enable_formulas(d.catalog,d.skeletons,&d.loaded.scene);return d;
}
