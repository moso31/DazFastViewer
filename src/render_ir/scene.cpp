#include "render_ir/scene.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dfv::ir {
Vec3 Transform::point(Vec3 p) const {
  return {value[0]*p.x+value[1]*p.y+value[2]*p.z+value[3],
          value[4]*p.x+value[5]*p.y+value[6]*p.z+value[7],
          value[8]*p.x+value[9]*p.y+value[10]*p.z+value[11]};
}
Transform Transform::translate(Vec3 p) {Transform t;t.value[3]=p.x;t.value[7]=p.y;t.value[11]=p.z;return t;}
Transform operator*(const Transform &a,const Transform &b) {
  Transform out;
  for(int r=0;r<3;++r) for(int c=0;c<4;++c) {
    out.value[r*4+c]=c==3?a.value[r*4+3]:0;
    for(int k=0;k<3;++k) out.value[r*4+c]+=a.value[r*4+k]*b.value[k*4+c];
  }
  return out;
}
double linear_determinant(const Transform &m) {
  const auto &a=m.value;
  return double(a[0])*(double(a[5])*a[10]-double(a[6])*a[9])-double(a[1])*(double(a[4])*a[10]-double(a[6])*a[8])+double(a[2])*(double(a[4])*a[9]-double(a[5])*a[8]);
}
Transform inverse(const Transform &m) {
  const auto &a=m.value;const double determinant=linear_determinant(m);
  const double volume=std::hypot(double(a[0]),double(a[4]),double(a[8]))*std::hypot(double(a[1]),double(a[5]),double(a[9]))*std::hypot(double(a[2]),double(a[6]),double(a[10]));
  // 小比例城市/散布对象的可逆矩阵可以有很小的行列式，应按轴长判定退化。
  if(!std::isfinite(determinant)||!std::isfinite(volume)||volume==0||std::abs(determinant)<=1e-14*volume) throw std::runtime_error("变换矩阵不可逆");
  ir::Transform result;auto &r=result.value;
  r[0]=float((double(a[5])*a[10]-double(a[6])*a[9])/determinant);r[1]=float((double(a[2])*a[9]-double(a[1])*a[10])/determinant);r[2]=float((double(a[1])*a[6]-double(a[2])*a[5])/determinant);
  r[4]=float((double(a[6])*a[8]-double(a[4])*a[10])/determinant);r[5]=float((double(a[0])*a[10]-double(a[2])*a[8])/determinant);r[6]=float((double(a[2])*a[4]-double(a[0])*a[6])/determinant);
  r[8]=float((double(a[4])*a[9]-double(a[5])*a[8])/determinant);r[9]=float((double(a[1])*a[8]-double(a[0])*a[9])/determinant);r[10]=float((double(a[0])*a[5]-double(a[1])*a[4])/determinant);
  const auto offset=result.point({-a[3],-a[7],-a[11]});r[3]=offset.x;r[7]=offset.y;r[11]=offset.z;return result;
}
void Bounds::add(Vec3 p) {
  if(empty) {minimum=maximum=p;empty=false;return;}
  minimum={std::min(minimum.x,p.x),std::min(minimum.y,p.y),std::min(minimum.z,p.z)};
  maximum={std::max(maximum.x,p.x),std::max(maximum.y,p.y),std::max(maximum.z,p.z)};
}
Vec3 Bounds::center() const {return {(minimum.x+maximum.x)*.5f,(minimum.y+maximum.y)*.5f,(minimum.z+maximum.z)*.5f};}
float Bounds::extent() const {return std::max({maximum.x-minimum.x,maximum.y-minimum.y,maximum.z-minimum.z});}
Bounds Scene::bounds() const {
  Bounds b;
  for(const auto &instance:instances) if(instance.visible) for(const auto p:meshes.at(instance.mesh).positions) b.add(instance.transform.point(p));
  return b;
}
void validate(const Camera &camera) {
  if(camera.width<=0 || camera.height<=0 || !std::isfinite(camera.fov) || camera.fov<=0 || camera.fov>=3.14f)
    throw std::runtime_error("IR: 无效相机");
  for(float f:camera.transform.value) if(!std::isfinite(f)) throw std::runtime_error("IR: 相机矩阵包含非有限值");
}
void validate(const Material &m,size_t texture_count) {
  if(m.cloud){const auto &c=*m.cloud;
    auto finite=[](Vec3 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);};
    auto positive=[&](Vec3 p){return finite(p)&&p.x>0&&p.y>0&&p.z>0;};
    if(m.water||!positive(c.half_extent)||!finite(c.offset)||!std::isfinite(c.density)||c.density<0||c.density>10||!std::isfinite(c.coverage)||c.coverage<0||c.coverage>1||!std::isfinite(c.scale)||c.scale<1||!std::isfinite(c.detail)||c.detail<0||c.detail>8||c.steps<16||c.steps>192||c.colliders.size()>16||c.distribution<0||c.distribution>1||!std::isfinite(c.distribution_threshold)||c.distribution_threshold<0||c.distribution_threshold>1||!std::isfinite(c.edge_fade)||c.edge_fade<.001f||c.edge_fade>1||!std::isfinite(c.distribution_scale)||c.distribution_scale<1||c.distribution_scale>1e6||!std::isfinite(c.distribution_detail)||c.distribution_detail<0||c.distribution_detail>8||!std::isfinite(c.warp)||c.warp<0||c.warp>2||!std::isfinite(c.erosion)||c.erosion<0||c.erosion>1)throw std::runtime_error("IR: 体积云参数无效");
    for(const auto &o:c.colliders){
      if(!finite(o.center)||!finite(o.tail)||!std::isfinite(o.padding)||o.padding<0||!std::isfinite(o.softness)||o.softness<0||!std::isfinite(o.decay)||o.decay<0||!std::isfinite(o.tail_length)||o.tail_length<0||o.planes.size()<4||o.planes.size()>max_cloud_planes)throw std::runtime_error("IR: 体积云碰撞体无效");
      for(const auto &p:o.planes)if(!finite(p.normal)||std::hypot(p.normal.x,p.normal.y,p.normal.z)==0||!std::isfinite(p.distance))throw std::runtime_error("IR: 体积云凸包平面无效");
    }
  }
  if(m.water){const auto &w=*m.water;for(float v:{w.depth,w.clarity,w.ripples,w.foam,w.time,w.foam_uv_scale})if(!std::isfinite(v))throw std::runtime_error("IR: 水体参数无效");if(w.depth<=0||w.clarity<=0||w.foam<0||w.foam>1||w.ripples<0||w.foam_uv_scale<.01f||w.foam_uv_scale>100)throw std::runtime_error("IR: 水体参数范围无效");}
  for(float f:{m.overlay_weight,m.overlay_roughness,m.overlay_color.x,m.overlay_color.y,m.overlay_color.z,m.coat_normal,m.coat_grazing,m.coat_exponent})if(!std::isfinite(f)||f<0)throw std::runtime_error("IR: 覆盖层或清漆参数无效");
  for(float f:{m.emission_color.x,m.emission_color.y,m.emission_color.z,m.emission_luminance,m.emission_temperature,m.emission_efficacy})
    if(!std::isfinite(f)||f<0) throw std::runtime_error("IR: 自发光参数无效");
  if(m.emission_units<0||m.emission_units>5) throw std::runtime_error("IR: 自发光亮度单位无效");
  for(float f:{m.displacement_strength,m.displacement_min,m.displacement_max}) if(!std::isfinite(f)) throw std::runtime_error("IR: 置换参数含非有限值");
  for(float f:{m.base_color.x,m.base_color.y,m.base_color.z,m.roughness,m.metallic,m.opacity,m.transmission,m.ior,m.normal_strength,m.bump_strength,m.bump_distance,m.refraction_roughness})
    if(!std::isfinite(f)) throw std::runtime_error("IR: 无效材质参数");
  for(float f:{m.specular,m.anisotropy,m.anisotropy_rotation,m.translucency,m.subsurface,m.subsurface_anisotropy,m.coat,m.coat_roughness,m.coat_ior,
      m.dual_weight,m.dual_ratio,m.dual_roughness1,m.dual_roughness2,m.dual_specular,m.hair_root_radius,m.hair_tip_radius,m.hair_radial_roughness,m.hair_melanin,m.hair_redness,m.uv_scale.x,m.uv_scale.y,m.uv_offset.x,m.uv_offset.y})
    if(!std::isfinite(f)) throw std::runtime_error("IR: 扩展材质参数无效");
  for(auto v:{m.subsurface_radius,m.subsurface_color,m.translucency_color,m.coat_color,m.specular_color,m.hair_tip_color,m.refraction_color}) for(float f:{v.x,v.y,v.z})
    if(!std::isfinite(f)||f<0) throw std::runtime_error("IR: 材质颜色或散射半径无效");
  if(m.hair_root_radius<0||m.hair_tip_radius<0) throw std::runtime_error("IR: 发丝半径不能为负");
  if(m.bump_strength<0 || m.bump_distance<0) throw std::runtime_error("IR: 凹凸强度或距离不能为负");
  for(const auto *t:texture_indices(m))
    if(*t< -1 || (*t>=0 && size_t(*t)>=texture_count)) throw std::runtime_error("IR: 贴图索引越界");
}
void Scene::validate() const {
  auto require=[](bool valid,const char *reason) {if(!valid) throw std::runtime_error(reason);};
  auto finite=[](Vec3 p) {return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);};
  ir::validate(camera);
  require(finite(environment),"IR: 无效环境颜色");
  for(const auto &m:materials) ir::validate(m,textures.size());
  for(const auto &mesh:meshes) {
    if(mesh.positions.empty()||(mesh.material_slots.empty()&&(!mesh.triangles.empty()||!mesh.curves.empty())))throw std::runtime_error("IR: 网格为空或可绘制表面没有材质槽："+mesh.id);
    for(auto p:mesh.positions) require(finite(p),"IR: 顶点包含非有限值");
    require(mesh.water_foam.empty()||mesh.water_foam.size()==mesh.positions.size(),"IR: 水体泡沫数量错误");
    for(float f:mesh.water_foam)require(std::isfinite(f)&&f>=0&&f<=1,"IR: 水体泡沫无效");
    require(mesh.displacement_rest.empty()||mesh.displacement_rest.size()==mesh.positions.size(),"IR: 置换基础顶点数量错误");
    require(mesh.displacement_rest.empty()||!mesh.subdivision.enabled,"IR: 预计算置换代理不能重复细分");
    for(auto p:mesh.displacement_rest)require(finite(p),"IR: 置换基础顶点包含非有限值");
    for(const auto &curve:mesh.curves) {
      require(curve.vertices.size()>=2&&curve.material_slot<mesh.material_slots.size(),"IR: 发丝长度或材质槽无效");
      for(auto v:curve.vertices) require(v<mesh.positions.size(),"IR: 发丝顶点索引越界");
      require(std::isfinite(curve.uv.x)&&std::isfinite(curve.uv.y),"IR: 发丝 UV 无效");
    }
    for(const auto &t:mesh.triangles) {
      require(t.material_slot<mesh.material_slots.size(),"IR: 三角形材质槽越界");
      for(auto v:t.vertices) require(v<mesh.positions.size(),"IR: 顶点索引越界");
      for(auto uv:t.uv) require(std::isfinite(uv.x)&&std::isfinite(uv.y),"IR: UV 包含非有限值");
    }
  }
  for(const auto &i:instances) {
    require(i.shell_source>=-1&&(i.shell_source<0||(size_t(i.shell_source)<instances.size()&& &instances[size_t(i.shell_source)]!=&i)),"IR: Geometry Shell 宿主引用无效");
    require(i.shell_source<0||(i.shell_root>=0&&size_t(i.shell_root)<instances.size()),"IR: Geometry Shell 根宿主引用无效");
    require(std::isfinite(i.shell_offset),"IR: Geometry Shell 偏移无效");
    require(i.graft_source>=-1&&(i.graft_source<0||(size_t(i.graft_source)<instances.size()&& &instances[size_t(i.graft_source)]!=&i)),"IR: GeoGraft 宿主引用无效");
    require(i.prototype>=-1&&(i.prototype<0||(size_t(i.prototype)<instances.size()&&instances[size_t(i.prototype)].prototype<0)),"IR: 实例原型引用无效");
    require(i.mesh<meshes.size(),"IR: 实例网格索引越界");
    require(i.materials.size()==meshes[i.mesh].material_slots.size(),"IR: 实例材质槽数量不匹配");
    for(auto m:i.materials) require(m<materials.size(),"IR: 实例材质索引越界");
    for(float f:i.transform.value) require(std::isfinite(f),"IR: 实例矩阵包含非有限值");
  }
  for(const auto &light:lights) {
    require(finite(light.power) && std::isfinite(light.width) && std::isfinite(light.height) && light.width>0 && light.height>0,"IR: 无效灯光");
    for(float f:light.transform.value) require(std::isfinite(f),"IR: 灯光矩阵包含非有限值");
  }
}
void add_studio(Scene &scene) {
  if(!scene.options.environment.id.empty()) return;
  const auto b=scene.bounds();if(b.empty) return;
  const float s=std::max(b.extent(),.05f);const auto c=b.center();
  Material floor;floor.id="preview-floor";floor.base_color={.18f,.18f,.18f};floor.roughness=.8f;
  const auto mat=uint32_t(scene.materials.size());scene.materials.push_back(floor);
  Mesh mesh;mesh.id="preview-floor";mesh.material_slots={floor.id};mesh.smooth=false;
  const float z=b.minimum.z-.003f*s;
  mesh.positions={{c.x-3*s,c.y-3*s,z},{c.x+3*s,c.y-3*s,z},{c.x+3*s,c.y+3*s,z},{c.x-3*s,c.y+3*s,z}};
  Triangle a,btri;a.vertices={0,1,2};btri.vertices={0,2,3};mesh.triangles={a,btri};
  Instance instance;instance.id=mesh.id;instance.mesh=uint32_t(scene.meshes.size());instance.materials={mat};
  scene.meshes.push_back(std::move(mesh));scene.instances.push_back(std::move(instance));
  for(int i=0;i<3;++i) {
    AreaLight light;light.id="preview-light-"+std::to_string(i);
    light.transform=Transform::translate({c.x+(i==0?-1.2f:1.2f)*s,c.y+(i==2?1.0f:-1.2f)*s,b.maximum.z+s});
    // 按面积缩放归一化功率，使厘米级道具与米级角色保持相近曝光。
    const float power=(i==0?20.0f:i==1?12.0f:16.0f)*s*s;
    light.width=light.height=s;light.power={power,.95f*power,.9f*power};scene.lights.push_back(light);
  }
}
}
