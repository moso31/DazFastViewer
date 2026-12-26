#include "editor/navigation_brdf.h"
#include <iostream>
#include <stdexcept>

using namespace dfv;
using namespace dfv::editor::navigation;
static void require(bool value,const char *message){
  if(!value)throw std::runtime_error(message);
}
int main(){
  try{
    ir::Material m;
    require(std::abs(specular(m).f0-.04f)<1e-5f,"默认介质正视反射率错误");
    m.specular=0;
    require(specular(m).f0==0,"禁用高光的材质仍反射环境");
    m.dual_weight=1;m.dual_specular=.25f;m.dual_roughness1=.3f;m.dual_roughness2=.7f;
    require(std::abs(specular(m).f0-.02f)<1e-5f&&std::abs(specular(m).roughness-.5f)<1e-5f,"双高光混合错误");
    m.subsurface=.65f;m.bump_texture=1;
    require(specular(m).roughness>.5f,"未计入皮肤凹凸对高光的展宽");
    m={};m.roughness_from_glossiness=true;m.roughness=.2f;
    require(std::abs(specular(m).roughness-.8f)<1e-5f,"未反转光泽度");
    const EnvironmentBrdf table;
    for(const auto &v:table.values)
      require(v.x>=0&&v.y>=0&&v.x+v.y<=1.01f,"积分系数非有限或反射能量过高");
    // 白色均匀环境下直接检查 GGX 反射的能量，分别覆盖掠射和正视。
    auto reflectance=[&](int x,int y){
      const auto v=table.values[y*table.side+x];return .04f*v.x+v.y;
    };
    const int middle=table.side/2,last=table.side-1;
    require(reflectance(0,middle)<.25f,"粗糙介质在轮廓上反射了过亮的天空");
    require(reflectance(0,0)>.8f,"光滑表面的掠射反射丢失");
    require(std::abs(reflectance(last,0)-.04f)<.001f,"正视反射率不匹配");
    require(reflectance(0,last)<reflectance(0,middle),"粗糙度未减弱掠射反射");
  }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
}
