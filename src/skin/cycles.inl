// 在 adapter.cpp 的 dfv 命名空间内包含。工作线程只持有几何快照，绝不访问
// Cycles、编辑器或会被下一次增量更新覆盖的 source_。
namespace {
struct SkinInput {
  struct Part {
    ir::Mesh mesh;
    std::vector<ir::Vec3> rest;
    uint32_t offset;
    bool visible;
    Part(const ir::Mesh &m,const std::vector<ir::Vec3> &reference,uint32_t slot=0,bool show=true)
      :rest(reference),offset(slot),visible(show){
      mesh.material_slots=m.material_slots;mesh.polygon_groups=m.polygon_groups;
      mesh.graft_target_vertices=m.graft_target_vertices;mesh.smooth=m.smooth;
      mesh.hidden_polygons=m.hidden_polygons;
    }
  };
  std::vector<Part> parts;
  // 两套模板内部均用 shared_ptr<const ...>，快照不复制已细分的拓扑。
  runtime::Subdivision subd;
  std::optional<runtime::GraftSurface> graft;
  ir::Transform xf;
  skin::Settings settings;
  skin::Detail evaluate(const ir::Camera &camera,std::stop_token stop)const{
    skin::Surface s;
    if(graft){
      if(!skin::near_surface(graft->positions(),xf,camera))return {};
      std::vector<std::span<const ir::Vec3>> refs;
      for(size_t i=0;i<parts.size();++i){
        if(stop.stop_requested())return {};
        const auto &part=parts[i];refs.emplace_back(part.rest);
        if(part.visible)s.append(part.mesh,graft->triangles(i),graft->vertices(i),part.offset);
      }
      if(s.faces.empty()||stop.stop_requested())return {};
      s.rest=graft->interpolate(refs);s.positions=graft->positions();
    }else{
      const auto &part=parts.front();const auto &mesh=part.mesh;
      if(!skin::near_surface(mesh.positions,xf,camera))return {};
      s.positions=subd.evaluate(mesh.positions);s.rest=subd.evaluate(part.rest);
      s.append(mesh,subd.active()?subd.triangles():mesh.triangles);
    }
    return skin::refine(s,xf,camera,settings,stop);
  }
};
}
struct CyclesAdapter::SkinWork {
  struct Target {ccl::Object *object;std::vector<ccl::Shader *> shaders;ir::Transform placement;};
  std::vector<Target> targets;
  std::future<std::vector<skin::Detail>> task;
  std::stop_source stop;
  ~SkinWork(){stop.request_stop();}
};

void CyclesAdapter::skin_reference(const ir::Scene &rest,skin::Profiles profiles){
  skin_profiles_=std::move(profiles);
  skin_reference_.clear();
  if(!skin_enabled())return;
  for(const auto &m:rest.meshes)if(skin::figure(m)||m.graft_target_vertices)skin_reference_[m.id]=m.positions;
}
bool CyclesAdapter::skin_options(skin::Profiles profiles,const ir::Scene &rest){
  if(profiles==skin_profiles_)return false;
  if(skin_enabled()&&!profiles.empty())skin_profiles_=std::move(profiles);
  else skin_reference(rest,std::move(profiles));
  update_skin();return true;
}
void CyclesAdapter::cancel_skin(){
  if(skin_work_)skin_work_->stop.request_stop();
}
bool CyclesAdapter::clear_skin(){
  cancel_skin();
  skin_camera_.reset();
  if(skin_views_.empty())return false;
  for(const auto &v:skin_views_){
    v.object->set_tfm(v.holder->get_tfm());
    v.object->set_geometry(v.base);v.object->tag_update(&scene_);
    scene_.delete_node(v.holder);scene_.delete_node(v.detail);
  }
  skin_views_.clear();stats_.micro_triangles=stats_.micro_hairs=0;
  return true;
}
void CyclesAdapter::update_skin(bool camera_only){
  cancel_skin();
  if(!camera_only)skin_camera_.reset();
  if(deferred_skin_&&skin_camera_&&!skin_views_.empty()){
    const auto &a=*skin_camera_,&b=source_.camera;
    if(a.width==b.width&&a.height==b.height&&a.fov==b.fov){
      // 以已安装网格的相机为准，避免多次小步移动累积成越界。
      // 平移容差取可见区域最窄过渡带的一小部分，转向容差约为千分之二弧度。
      double translation=0,rotation=0;
      for(int i=0;i<12;++i){
        const double d=double(a.transform.value[i])-b.transform.value[i];
        (i%4==3?translation:rotation)+=d*d;
      }
      if(rotation<8.e-6&&std::all_of(skin_views_.begin(),skin_views_.end(),[&](const auto &v){
        const double scale=std::cbrt(std::abs(ir::linear_determinant(v.placement)));
        const double limit=scale*v.reuse_mm*.001;
        return translation<=limit*limit;
      })){
        skin_dirty_=false;return;
      }
    }
  }
  skin_dirty_=skin_enabled()||!skin_views_.empty();
  if(!deferred_skin_&&skin_dirty_&&prepare_skin())commit_skin();
}
bool CyclesAdapter::prepare_skin(){
  // 不覆盖运行中的 future。即使用户马上又开始平移，也不会因析构 future 等待旧任务。
  if(skin_work_){
    auto &work=*skin_work_;
    if(work.task.valid()&&work.task.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
    if(!work.stop.stop_requested())return true;
    skin_work_.reset();
  }
  if(!skin_dirty_)return false;
  auto work=std::make_shared<SkinWork>();
  std::vector<SkinInput> inputs;
  auto add=[&](ccl::Object *object,std::vector<ccl::Shader *> shaders,SkinInput input){
    input.settings.hair_slot=uint32_t(shaders.size());
    input.settings.need_base_normals=std::any_of(shaders.begin(),shaders.end(),[](auto *shader){
      return shader->get_displacement_method()!=ccl::DISPLACE_BUMP;
    });
    input.settings.local_origin=true;
    work->targets.push_back({object,std::move(shaders),input.xf});inputs.push_back(std::move(input));
  };
  if(skin_enabled()){
    for(const auto &[i,profile]:skin_profiles_){
      if(!profile.enabled||i>=source_.instances.size())continue;
      const auto &instance=source_.instances[i];
      if(!instance.visible||instance.shell_source>=0||graft_bindings_[i].group>=0||objects_[i].empty())continue;
      const auto index=instance.mesh;const auto &mesh=source_.meshes[index];
      auto it=skin_reference_.find(mesh.id);
      if(it==skin_reference_.end()||it->second.size()!=mesh.positions.size()||!skin::figure(mesh))continue;
      SkinInput input;input.settings.profile=profile;input.subd=subdivisions_[index];input.xf=instance.transform;
      auto &part=input.parts.emplace_back(mesh,it->second);part.mesh.positions=mesh.positions;
      if(!input.subd.active())part.mesh.triangles=mesh.triangles;
      std::vector<ccl::Shader *> shaders;for(auto m:instance.materials)shaders.push_back(shaders_[m]);
      // figure() 排除曲线网格，因此此处只有一个 Mesh 对象。
      add(objects_[i].front(),std::move(shaders),std::move(input));
    }
    for(const auto &render:graft_renders_){
      const auto &group=grafts_[render.group];
      const auto owner=render.parts[0]<0?group.members()[0]:uint32_t(render.parts[0]);
      auto profile=skin_profiles_.find(owner);
      if(profile==skin_profiles_.end()||!profile->second.enabled)continue;
      if(!skin::figure(source_.meshes[source_.instances[group.members()[0]].mesh]))continue;
      SkinInput input;input.settings.profile=profile->second;input.graft=group;input.xf=graft_transform(group,source_,render.parts);
      uint32_t offset=0;
      for(size_t p=0;p<group.members().size();++p){
        const auto &instance=source_.instances[group.members()[p]];const auto &mesh=source_.meshes[instance.mesh];
        auto it=skin_reference_.find(mesh.id);if(it==skin_reference_.end()||it->second.size()!=mesh.positions.size())break;
        input.parts.emplace_back(mesh,it->second,offset,render.visible[p]);offset+=uint32_t(instance.materials.size());
      }
      if(input.parts.size()==group.members().size())add(render.object,render.shaders,std::move(input));
    }
  }
  if(!inputs.empty()){
    auto build=[inputs=std::move(inputs),camera=source_.camera,stop=work->stop.get_token()]{
      std::vector<skin::Detail> results;results.reserve(inputs.size());
      for(const auto &input:inputs){
        if(stop.stop_requested())break;
        results.push_back(input.evaluate(camera,stop));
      }
      return results;
    };
    work->task=std::async(deferred_skin_?std::launch::async:std::launch::deferred,std::move(build));
  }
  skin_work_=std::move(work);
  return !deferred_skin_||!skin_work_->task.valid();
}
bool CyclesAdapter::commit_skin(){
  using namespace ccl;
  if(!skin_work_||skin_work_->stop.stop_requested())return false;
  auto work=std::move(skin_work_);
  auto results=work->task.valid()?work->task.get():std::vector<skin::Detail>{};
  bool changed=clear_skin();skin_dirty_=false;
  skin_camera_=source_.camera;
  for(size_t i=0;i<results.size();++i){
    const auto &result=results[i];if(result.faces.empty())continue;
    auto &[object,shaders,placement]=work->targets[i];
    if(result.hairs){
      if(!vellus_shader_){
        vellus_shader_=scene_.create_node<Shader>();
        ir::Material hair;hair.id="dfv/micro/vellus";hair.base_color={.25f,.142f,.072f};hair.roughness=.46f;
        material(*vellus_shader_,hair);
      }
      shaders.push_back(vellus_shader_);
    }
    auto *detail=scene_.create_node<Mesh>();
    detail->resize_mesh(int(result.positions.size()),int(result.faces.size()));
    auto *positions=detail->get_position_for_write();
    for(size_t v=0;v<result.positions.size();++v)positions[v]=vector(result.positions[v]);
    auto *normals=detail->attributes.add(ATTR_STD_VERTEX_NORMAL)->data_for_write<packed_normal>();
    for(size_t v=0;v<result.normals.size();++v){
      const auto n=vector(result.normals[v]);
      normals[v]=packed_normal(dot(n,n)>.5f?n:make_float3(0,0,1));
    }
    if(!result.base_normals.empty()){
      auto *normal=detail->attributes.add(ustring(skin_base_normal),TypeVector,ATTR_ELEMENT_VERTEX)->data_for_write<packed_float3>();
      for(size_t v=0;v<result.base_normals.size();++v)normal[v]=vector(result.base_normals[v]);
      for(size_t v=result.base_normals.size();v<result.positions.size();++v)normal[v]=zero_float3();
    }
    auto *uv=detail->attributes.add(ATTR_STD_UV,ustring("UVMap"))->data_for_write<float2>();
    for(size_t f=0;f<result.faces.size();++f){
      const auto &face=result.faces[f];
      for(int j=0;j<3;++j){
        detail->get_triangles()[3*f+j]=int(face.vertices[j]);
        uv[3*f+j]=make_float2(face.uv[j].x,face.uv[j].y);
      }
      detail->get_shader()[f]=int(face.slot);detail->get_smooth()[f]=face.smooth;
    }
    bind_geometry_shaders(scene_,*detail,shaders);
    detail->tag_position_modified();detail->compute_bounds();detail->tag_update(&scene_,true);
    // Cycles 对场景内全部被修改的 Mesh 执行真实置换，即使没有可见实例。
    // 原网格在近景仍供常规 Delta 复用。必须保留一个有效的 Object，否则
    // mesh_displace.cpp 将 OBJECT_NONE 传入 shader_eval_displace，导致 GPU 非法访存。
    auto *base=static_cast<Mesh *>(object->get_geometry());
    auto *holder=scene_.create_node<Object>();
    holder->set_geometry(base);holder->set_tfm(object->get_tfm());holder->set_visibility(0);holder->tag_update(&scene_);
    skin_views_.push_back({object,holder,base,detail,placement,result.origin,result.reuse_mm});
    object->set_tfm(skin_transform(placement,render_origin_,result.origin));
    object->set_geometry(detail);object->tag_update(&scene_);
    stats_.micro_triangles+=result.faces.size()-base->num_triangles();stats_.micro_hairs+=result.hairs;
    changed=true;
  }
  return changed;
}
