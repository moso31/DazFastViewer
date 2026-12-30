// 在 adapter.cpp 的 dfv 命名空间内包含，复用材质和坐标转换辅助函数。
static bool same_topology(const ir::Mesh &a,const ir::Mesh &b) {
  return runtime::same_mesh_topology(a,b);
}
bool CyclesAdapter::update_dynamic_meshes(const ir::Scene &source,const std::vector<uint32_t> &indices){
  using namespace ccl;
  if(!loaded_||source.instances.size()!=source_.instances.size()||source.meshes.size()!=source_.meshes.size())return false;
  std::vector<ir::Mesh> prepared;prepared.reserve(indices.size());
  for(auto index:indices){
    if(index>=source.meshes.size())return false;const auto &data=source.meshes[index],&old=source_.meshes[index];
    if(data.id!=old.id||data.material_slots!=old.material_slots||subdivisions_[index].active()||!hairs_[index].empty())return false;
    const bool palette=data.dynamic_palette;
    if(palette!=old.dynamic_palette||!data.hidden_polygons.empty()||!data.displacement_rest.empty())return false;
    if(palette){
      // 从空网格创建对象或销毁最后一个面时，仍由完整同步负责节点的生命周期。
      if(data.triangles.empty()||meshes_[index].empty()||!data.water_foam.empty())return false;
    }else if(data.water_foam.size()!=data.positions.size())return false;
    for(size_t i=0;i<source.instances.size();++i)if(source.instances[i].mesh==index){
      const auto &instance=source.instances[i];
      if(graft_bindings_[i].group>=0||source_.instances[i].materials!=instance.materials)return false;
      if(!palette&&(instance.materials.size()!=1||!source.materials[instance.materials[0]].water))return false;
      if(instance.visible&&meshes_[index].empty()&&!data.triangles.empty())return false;
    }
    for(auto *mesh:meshes_[index])if(mesh->transform_applied)return false;
    ir::Scene check;check.meshes.push_back(data);check.validate();prepared.push_back(std::move(check.meshes[0]));
  }
  for(size_t k=0;k<indices.size();++k){const auto index=indices[k];auto &data=prepared[k];const auto old_count=source_.meshes[index].triangles.size();
    for(auto *mesh:meshes_[index]){
      // 上面已核对材质槽和实例绑定，保留原引用，只更新面对应的槽编号。
      const auto old_triangles=mesh->num_triangles();
      mesh->clear(true);mesh->resize_mesh(int(data.positions.size()),int(data.triangles.size()));
      auto *uv=mesh->attributes.add(ATTR_STD_UV,ustring("UVMap"))->data_for_write<float2>();
      for(size_t face=0;face<data.triangles.size();++face){const auto &t=data.triangles[face];for(size_t c=0;c<3;++c){mesh->get_triangles()[face*3+c]=int(t.vertices[c]);uv[face*3+c]=make_float2(t.uv[c].x,t.uv[c].y);}mesh->get_shader()[face]=t.material_slot;mesh->get_smooth()[face]=data.smooth;}
      auto *positions=mesh->get_position_for_write();for(size_t v=0;v<data.positions.size();++v)positions[v]=vector(data.positions[v]);
      if(!data.water_foam.empty()){
        auto *foam=mesh->attributes.add(ustring("dfv_water_foam"),TypeFloat,ATTR_ELEMENT_VERTEX)->data_for_write<float>();
        std::copy(data.water_foam.begin(),data.water_foam.end(),foam);
      }
      mesh->tag_position_modified();mesh->compute_bounds();mesh->tag_update(&scene_,true);
      stats_.unique_triangles=stats_.unique_triangles-old_triangles+mesh->num_triangles();++stats_.geometry_updates;++stats_.topology_updates;
    }
    for(size_t i=0;i<source_.instances.size();++i)if(source_.instances[i].mesh==index&&!objects_[i].empty())stats_.triangles=stats_.triangles-old_count+data.triangles.size();
    vertex_counts_[index]=data.positions.size();source_.meshes[index]=std::move(data);
  }
  return true;
}
void CyclesAdapter::load(const ir::Scene &source) {
  if(loaded_) throw std::runtime_error("同一 CyclesAdapter 只允许一次完整加载，请使用同步接口");
  synchronize(source);
}
bool CyclesAdapter::synchronize(const ir::Scene &source) {
  using namespace ccl;
  diagnostics::Scope scope("adapter_sync");
  source.validate();
  cloud_quality(source);
  std::set<std::string> identities;
  for(const auto &mesh:source.meshes) if(!identities.insert(mesh.id).second) throw std::runtime_error("网格身份重复，无法安全增量同步："+mesh.id);
  // 所有模板及快照先准备完毕。非法等级、拓扑和主要 CPU 分配失败不会破坏现有节点。
  ir::Scene saved=source;
  std::vector<runtime::GraftSurface> grafts;std::vector<GraftBinding> graft_bindings(source.instances.size());
  std::vector<bool> graft_topology_changed,graft_positions_changed;
  {
    diagnostics::Scope scope("graft_subdivision_build");
    for(auto members:runtime::graft_groups(source)) {
      auto old=std::find_if(grafts_.begin(),grafts_.end(),[&](const auto &g){return g.compatible(source,source_,members);});
      const bool rebuild=old==grafts_.end();bool changed=true;
      if(rebuild) grafts.emplace_back(source,members,final_render_);
      else {grafts.push_back(*old);grafts.back().rebind(members);changed=grafts.back().evaluate(source);}
      for(size_t part=0;part<members.size();++part) graft_bindings[members[part]]={int(grafts.size()-1),part};
      graft_topology_changed.push_back(rebuild);graft_positions_changed.push_back(changed);
    }
    for(size_t i=0;i<source.instances.size();++i) if(source.instances[i].prototype>=0) graft_bindings[i]=graft_bindings[size_t(source.instances[i].prototype)];
  }
  std::vector<bool> ordinary_mesh(source.meshes.size());
  for(size_t i=0;i<source.instances.size();++i) if(graft_bindings[i].group<0&&(!prune_hidden_||source.instances[i].visible)) ordinary_mesh[source.instances[i].mesh]=true;
  std::map<std::string,size_t> old_meshes;
  for(size_t i=0;i<source_.meshes.size();++i) old_meshes.emplace(source_.meshes[i].id,i);
  std::vector<runtime::Subdivision> subdivisions(source.meshes.size());std::vector<int> previous_mesh(source.meshes.size(),-1);
  std::vector<uint8_t> topology_changed(source.meshes.size(),true);
  {
    diagnostics::Scope scope("subdivision_build");
    Concurrency::parallel_for(size_t(0),source.meshes.size(),[&](size_t i) {
      if(auto old=old_meshes.find(source.meshes[i].id);old!=old_meshes.end()) {
        previous_mesh[i]=int(old->second);topology_changed[i]=!same_topology(source.meshes[i],source_.meshes[old->second]);
      }
      if(!ordinary_mesh[i])return;
      if(!topology_changed[i]&&subdivisions_.at(size_t(previous_mesh[i])).active()==(source.meshes[i].subdivision.enabled&&source.meshes[i].subdivision.level>0)) subdivisions[i]=subdivisions_.at(size_t(previous_mesh[i]));
      else subdivisions[i]=runtime::Subdivision(source.meshes[i],final_render_);
    });
  }
  std::vector<std::vector<ir::Vec3>> refined(source.meshes.size());
  Concurrency::parallel_for(size_t(0),source.meshes.size(),[&](size_t i) {if(subdivisions[i].active()&&(topology_changed[i]||source.meshes[i].positions!=source_.meshes[size_t(previous_mesh[i])].positions)) refined[i]=subdivisions[i].evaluate(source.meshes[i].positions);});
  const bool origin_changed=set_render_origin(source.camera);
  // 人群从空网格变为可见（或反过来）会走整场同步。此时仍需解绑旧的
  // Cycles 对象，但只要所有皮肤输入保持一致，就可以保留 CPU 历史页。
  auto same_skin_inputs=[&]{
    if(!loaded_||!skin_cache_.usage().entries||source.instances.size()!=source_.instances.size()||
       source.meshes.size()!=source_.meshes.size()||source.materials!=source_.materials)return false;
    for(size_t i=0;i<source.instances.size();++i){
      const auto &a=source.instances[i],&b=source_.instances[i];
      if(a.id!=b.id||a.mesh!=b.mesh||a.prototype!=b.prototype||a.graft_enabled!=b.graft_enabled||
         a.graft_source!=b.graft_source||a.shell_source!=b.shell_source||a.materials!=b.materials||
         a.visible!=b.visible||a.transform!=b.transform)return false;
    }
    for(size_t i=0;i<source.meshes.size();++i){
      const auto &a=source.meshes[i],&b=source_.meshes[i];
      if(a.id!=b.id||a.dynamic_palette!=b.dynamic_palette)return false;
      if(a.dynamic_palette&&!a.graft_target_vertices&&!b.graft_target_vertices)continue;
      if(topology_changed[i]||a.positions!=b.positions||a.polygon_groups!=b.polygon_groups||
         a.graft_hidden_polygons!=b.graft_hidden_polygons)return false;
    }
    return true;
  };
  const bool keep_history=same_skin_inputs();
  bool changed=clear_skin(!keep_history)||!loaded_;
  std::vector<int> texture_map;
  for(auto texture:source.textures) {
    texture.id.clear();auto found=std::find(textures_.begin(),textures_.end(),texture);
    if(found==textures_.end()) {texture_map.push_back(int(textures_.size()));textures_.push_back(std::move(texture));}else texture_map.push_back(int(found-textures_.begin()));
  }
  auto emission=ir::emission_strengths(source);
  std::vector<bool> active_materials(source.materials.size(),!prune_hidden_);
  if(prune_hidden_) for(const auto &instance:source.instances) if(instance.visible) {
    const auto &mesh=source.meshes[instance.mesh];
    if(mesh.dynamic_palette)for(auto slot:instance.materials)active_materials[slot]=true;
    else for(const auto &t:mesh.triangles) if(mesh.draws(t)) active_materials[instance.materials[t.material_slot]]=true;
    for(const auto &c:mesh.curves) active_materials[instance.materials[c.material_slot]]=true;
  }
  std::vector<Shader *> shaders;std::vector<ir::Material> canonical;std::vector<float> bumps;
  // 一次遍历累计所有材质的面积，避免为每个凹凸材质重扫整个场景。
  std::vector<std::pair<double,double>> bump_areas;
  std::map<std::filesystem::path,std::pair<int,int>> image_dimensions;
  auto prepare_bump_areas=[&] {
    if(!bump_areas.empty())return;bump_areas.resize(source.materials.size());
    for(size_t i=0;i<source.instances.size();++i) {const auto &instance=source.instances[i];if(instance.prototype>=0)continue;
      // GeoGraft 合并后用宿主的对象坐标；普通网格直接使用本地坐标。
      const auto group=graft_bindings[i].group;
      const auto root=group>=0?grafts[size_t(group)].members()[0]:i;
      const auto local=root!=i?ir::inverse(source.instances[root].transform)*instance.transform:ir::Transform{};
      for(const auto &t:source.meshes[instance.mesh].triangles) {
      const auto m=instance.materials[t.material_slot];const auto &material=source.materials[m];if(!material.bump_from_texel_density||material.bump_texture<0||material.bump_strength<=0)continue;
      auto &[area,uv]=bump_areas[m];const auto &p=source.meshes[instance.mesh].positions;const auto a=local.point(p[t.vertices[0]]),b=local.point(p[t.vertices[1]]),c=local.point(p[t.vertices[2]]);
      const double x1=b.x-a.x,y1=b.y-a.y,z1=b.z-a.z,x2=c.x-a.x,y2=c.y-a.y,z2=c.z-a.z;
      area+=std::hypot(y1*z2-z1*y2,z1*x2-x1*z2,x1*y2-y1*x2);
      uv+=std::abs(((t.uv[1].x-t.uv[0].x)*(t.uv[2].y-t.uv[0].y)-(t.uv[1].y-t.uv[0].y)*(t.uv[2].x-t.uv[0].x))*material.uv_scale.x*material.uv_scale.y);
    }}
  };
  // 换肤后材质名称不可靠，按模型的手脚槽位识别。缺失属性的普通网格振幅为零。
  std::vector<uint8_t> skin_slots(source.materials.size());
  std::map<uint32_t,std::vector<uint8_t>> graft_slots;
  for(const auto &inst:source.instances){
    const auto &mesh=source.meshes[inst.mesh];
    const bool body=skin::figure(mesh);
    if(!body&&!mesh.graft_target_vertices)continue;
    // 按源面找出需要属性的附件槽。同一网格的多个实例共用分区，材质索引各自映射。
    if(mesh.graft_target_vertices){
      auto [it,inserted]=graft_slots.try_emplace(inst.mesh,mesh.material_slots.size(),0);
      auto &slots=it->second;
      if(inserted){
        const auto rest=skin_reference_.find(mesh.id);
        const auto kind=skin::locate_graft(mesh,rest==skin_reference_.end()?mesh.positions:rest->second).kind;
        if(kind!=skin::GraftKind::none)for(const auto &t:mesh.triangles){
          if(t.material_slot>=slots.size()||slots[t.material_slot])continue;
          const auto zone=skin::region(mesh,t.material_slot,t.polygon_group);
          if(skin::graft_area(kind,mesh,t,zone)!=skin::GraftArea::none)slots[t.material_slot]=complexion_flag;
        }
      }
      for(size_t j=0;j<inst.materials.size();++j)skin_slots[inst.materials[j]]|=slots[j];
    }
    for(size_t j=0;j<inst.materials.size();++j){
      const auto &name=mesh.material_slots[j];
      auto &flags=skin_slots[inst.materials[j]];
      if(body&&render_quality_.bump_and_normal&&(name=="Arms"||name=="Legs"))flags|=ridge_flag;
      if((body&&(name=="Body"||name=="Torso"))||name=="HD Nipples L"||name=="HD Nipples R")flags|=complexion_flag;
    }
  }
  std::set<Shader *> used_shaders,modified_shaders;
  for(auto value:source.materials) {
    // 保留材质索引和原场景快照；未使用的占位着色器不引用纹理。
    if(!active_materials[canonical.size()]) {const auto id=value.id;value={};value.id=id;emission[canonical.size()]=0;}
    for(auto *index:ir::texture_indices(value)) if(*index>=0) *index=texture_map.at(size_t(*index));
    int previous=-1;
    for(size_t j=0;j<canonical_materials_.size();++j) if(!used_shaders.contains(shaders_[j])&&canonical_materials_[j].id==value.id) {previous=int(j);break;}
    Shader *shader=previous>=0?shaders_[size_t(previous)]:nullptr;
    float bump=previous>=0?bump_distances_[size_t(previous)]:0;
    const auto flags=skin_slots[canonical.size()];
    const bool modified=previous<0||skin_materials_[size_t(previous)]!=flags||canonical_materials_[size_t(previous)]!=value||emission_strengths_[size_t(previous)]!=emission[canonical.size()];
    if(modified&&value.bump_from_texel_density&&value.bump_texture>=0&&value.bump_strength>0) {
      prepare_bump_areas();const auto [area,uv]=bump_areas[canonical.size()];const auto &path=textures_[size_t(value.bump_texture)].file;
      auto [dimensions,inserted]=image_dimensions.try_emplace(path);if(inserted){const auto p=path.u8string();auto image=OIIO::ImageInput::open(std::string(p.begin(),p.end()));if(image)dimensions->second={image->spec().width,image->spec().height};}
      const auto [width,height]=dimensions->second;if(width>0&&height>0&&area>0&&uv>0)bump=float(2*std::sqrt(area/(uv*double(width)*height)));
    }
    if(!shader) {if(retired_shaders_.empty()) shader=scene_.create_node<Shader>();else {shader=retired_shaders_.back();retired_shaders_.pop_back();}}
    if(modified) {material(*shader,value,bump,emission[canonical.size()],flags);modified_shaders.insert(shader);if(loaded_) ++stats_.material_updates;changed=true;}
    shaders.push_back(shader);canonical.push_back(std::move(value));bumps.push_back(bump);used_shaders.insert(shader);
  }
  using Key=std::pair<std::string,std::vector<Shader *>>;
  struct Existing {Mesh *mesh=nullptr;Hair *hair=nullptr;};
  std::map<Key,Existing> old_geometry,new_geometry;
  std::map<std::string,std::vector<Object *>> old_objects;
  std::set<Object *> retired_objects;std::set<Geometry *> retired_geometry;
  for(size_t i=0;i<source_.instances.size();++i) {
    const auto &instance=source_.instances[i];Key key;key.first=source_.meshes[instance.mesh].id;if(graft_bindings_[i].group>=0) key.first+="/graft-curves";for(auto m:instance.materials) key.second.push_back(shaders_[m]);
    old_objects[instance.id]=objects_[i];
    for(auto *object:objects_[i]) {
      auto *g=object->get_geometry();retired_objects.insert(object);retired_geometry.insert(g);
      if(g->is_mesh()) old_geometry[key].mesh=static_cast<Mesh *>(g);else if(g->is_hair()) old_geometry[key].hair=static_cast<Hair *>(g);
    }
  }
  std::vector<std::vector<Mesh *>> meshes(source.meshes.size());std::vector<std::vector<HairBinding>> hairs(source.meshes.size());
  std::vector<std::vector<Object *>> objects;std::vector<size_t> counts;
  for(const auto &m:source.meshes) counts.push_back(m.positions.size());
  stats_.meshes=stats_.curves=stats_.unique_triangles=stats_.triangles=0;
  for(const auto &instance:source.instances) {
    if(prune_hidden_&&!instance.visible) {objects.emplace_back();continue;}
    const auto index=instance.mesh;const auto &data=source.meshes[index];const auto &subdivision=subdivisions[index];
    Key key;key.first=data.id;if(graft_bindings[size_t(&instance-source.instances.data())].group>=0) key.first+="/graft-curves";for(auto m:instance.materials) key.second.push_back(shaders[m]);
    auto [it,inserted]=new_geometry.try_emplace(key);auto &geometry=it->second;
    if(inserted) {
      const auto old=old_geometry.find(key);if(old!=old_geometry.end()) geometry=old->second;
      const bool shader_changed=std::any_of(key.second.begin(),key.second.end(),[&](auto *s){return modified_shaders.contains(s);});
      const bool positions_changed=previous_mesh[index]<0||data.positions!=source_.meshes[size_t(previous_mesh[index])].positions||data.displacement_rest!=source_.meshes[size_t(previous_mesh[index])].displacement_rest||data.water_foam!=source_.meshes[size_t(previous_mesh[index])].water_foam;
      if(!data.triangles.empty()&&graft_bindings[size_t(&instance-source.instances.data())].group<0) {
        const bool rebuild=topology_changed[index]||!geometry.mesh;
        if(!geometry.mesh) geometry.mesh=scene_.create_node<Mesh>();auto *mesh=geometry.mesh;retired_geometry.erase(mesh);
        if(rebuild||positions_changed||shader_changed) {
          const auto &triangles=subdivision.active()?subdivision.triangles():data.triangles;
          if(subdivision.active()&&refined[index].empty()) refined[index]=subdivision.evaluate(data.positions);
          const auto &points=subdivision.active()?refined[index]:data.displacement_rest.empty()?data.positions:data.displacement_rest;
          if(rebuild) {
            mesh->clear(true);const auto visible=std::count_if(triangles.begin(),triangles.end(),[&](const auto &t){return data.draws(t);});mesh->resize_mesh(int(points.size()),int(visible));
            auto *uv=mesh->attributes.add(ATTR_STD_UV,ustring("UVMap"))->data_for_write<float2>();size_t face=0;
            for(const auto &t:triangles) if(data.draws(t)) {for(size_t c=0;c<3;++c) {mesh->get_triangles()[face*3+c]=int(t.vertices[c]);uv[face*3+c]=make_float2(t.uv[c].x,t.uv[c].y);}mesh->get_shader()[face]=t.material_slot;mesh->get_smooth()[face]=data.smooth;++face;}
            ++stats_.topology_updates;
          }
          auto *positions=mesh->get_position_for_write();if(size_t(mesh->num_verts())!=points.size()) throw std::runtime_error("细分顶点数量与设备网格不一致");
          for(size_t v=0;v<points.size();++v) positions[v]=vector(points[v]);
          if(!data.water_foam.empty()){
            if(data.water_foam.size()!=points.size())throw std::runtime_error("水体泡沫顶点数量不一致");
            auto *foam=mesh->attributes.add(ustring("dfv_water_foam"),TypeFloat,ATTR_ELEMENT_VERTEX)->data_for_write<float>();
            std::copy(data.water_foam.begin(),data.water_foam.end(),foam);
          }
          for(auto attribute:{ATTR_STD_VERTEX_NORMAL,ATTR_STD_POSITION_UNDISPLACED,ATTR_STD_NORMAL_UNDISPLACED,ATTR_STD_UV_TANGENT_UNDISPLACED,ATTR_STD_UV_TANGENT_SIGN_UNDISPLACED}) mesh->attributes.remove(attribute);
          bind_geometry_shaders(scene_,*mesh,key.second);mesh->tag_position_modified();mesh->compute_bounds();mesh->tag_update(&scene_,rebuild);if(loaded_) ++stats_.geometry_updates;changed=true;
        }
        meshes[index].push_back(mesh);++stats_.meshes;stats_.unique_triangles+=mesh->num_triangles();
      } else geometry.mesh=nullptr;
      if(!data.curves.empty()) {
        const bool rebuild=topology_changed[index]||!geometry.hair;
        if(!geometry.hair) geometry.hair=scene_.create_node<Hair>();auto *hair=geometry.hair;retired_geometry.erase(hair);
        HairBinding binding;binding.hair=hair;for(const auto &curve:data.curves) binding.vertices.insert(binding.vertices.end(),curve.vertices.begin(),curve.vertices.end());
        if(rebuild||positions_changed||shader_changed) {
          hair->clear(true);hair->resize_curves(int(data.curves.size()),int(binding.vertices.size()));hair->curve_shape=CURVE_THICK;
          auto *positions=hair->get_position_for_write();auto *radii=hair->get_radius_for_write();auto *uv=hair->attributes.add(ATTR_STD_UV,ustring("UVMap"))->data_for_write<float2>();auto *intercept=hair->attributes.add(ATTR_STD_CURVE_INTERCEPT)->data_for_write<float>();size_t first=0;
          for(size_t c=0;c<data.curves.size();++c) {const auto &curve=data.curves[c];const auto &m=source.materials[instance.materials[curve.material_slot]];
            hair->get_curve_first_key()[c]=int(first);hair->get_curve_shader()[c]=int(curve.material_slot);uv[c]=make_float2(curve.uv.x,curve.uv.y);
            for(size_t k=0;k<curve.vertices.size();++k) {const float t=float(k)/float(curve.vertices.size()-1);positions[first]=vector(data.positions[curve.vertices[k]]);radii[first]=std::max(1e-8f,m.hair_root_radius*(1-t)+m.hair_tip_radius*t);intercept[first]=t;++first;}
          }
          bind_geometry_shaders(scene_,*hair,key.second);hair->tag_position_modified();hair->compute_bounds();hair->tag_update(&scene_,true);if(loaded_) ++stats_.geometry_updates;changed=true;
        }
        hairs[index].push_back(std::move(binding));stats_.curves+=data.curves.size();
      } else geometry.hair=nullptr;
    }
    objects.emplace_back();
    for(Geometry *g:std::array<Geometry *,2>{geometry.mesh,geometry.hair}) if(g) {
      Object *object=nullptr;if(auto old=old_objects.find(instance.id);old!=old_objects.end()) for(auto *o:old->second) if(o->get_geometry()==g&&retired_objects.contains(o)) {object=o;break;}
      if(!object) {object=scene_.create_node<Object>();object->name=ustring(instance.id);object->set_geometry(g);changed=true;}
      const auto matrix=transform(instance.transform,render_origin_);const auto visibility=instance.visible?PATH_RAY_VISIBILITY_ALL:0;
      if(object->get_dfv_local_shadow()!=instance.local_shadow) {object->set_dfv_local_shadow(instance.local_shadow);object->tag_update(&scene_);changed=true;}
      if(object->get_tfm()!=matrix||object->get_visibility()!=visibility) {object->set_tfm(matrix);object->set_visibility(visibility);object->tag_update(&scene_);if(loaded_) ++stats_.instance_updates;changed=true;}
      objects.back().push_back(object);retired_objects.erase(object);
    }
    if(geometry.mesh) stats_.triangles+=geometry.mesh->num_triangles();
  }
  // 一个宿主组合使用一个 Cycles Object，使 SSS 可以跨越 GeoGraft 交界。
  std::map<std::string,GraftRender> assemblies;
  for(size_t i=0;i<source.instances.size();++i) if(graft_bindings[i].group>=0) {
    const auto &binding=graft_bindings[i];const auto &surface=grafts[size_t(binding.group)];const auto &object=source.instances[i];
    const auto placement=object.prototype<0?std::string("original"):object.instance_group.empty()?object.id:object.instance_group;
    const auto id=source.instances[surface.members()[0]].id+"/graft/"+placement;auto [it,inserted]=assemblies.try_emplace(id);auto &render=it->second;
    if(inserted) {render.id=id;render.group=size_t(binding.group);render.parts.assign(surface.members().size(),-1);}render.parts[binding.part]=int(i);
  }
  std::map<Key,Mesh *> old_graft_geometry,new_graft_geometry;
  for(const auto &render:graft_renders_) {old_graft_geometry[{render.geometry_key,render.shaders}]=render.mesh;retired_objects.insert(render.object);retired_geometry.insert(render.mesh);}
  std::vector<GraftRender> graft_renders;
  for(auto &[id,render]:assemblies) {
    const auto &surface=grafts[render.group];render.visible=graft_visibility(source,render.parts);render.geometry_key=source.instances[surface.members()[0]].id+"/graft";
    if(prune_hidden_&&std::none_of(render.visible.begin(),render.visible.end(),[](bool visible){return visible;})) continue;
    for(size_t p=0;p<render.parts.size();++p) {render.geometry_key+=render.visible[p]?"/1":"/0";const auto i=render.parts[p]<0?surface.members()[p]:uint32_t(render.parts[p]);for(auto m:source.instances[i].materials) render.shaders.push_back(shaders[m]);}
    Key key{render.geometry_key,render.shaders};auto [geometry,inserted]=new_graft_geometry.try_emplace(key,nullptr);
    if(inserted) {
      if(auto old=old_graft_geometry.find(key);old!=old_graft_geometry.end()) geometry->second=old->second;
      const bool rebuild=graft_topology_changed[render.group]||!geometry->second;
      if(!geometry->second) geometry->second=scene_.create_node<Mesh>();
      const bool shader_changed=std::any_of(render.shaders.begin(),render.shaders.end(),[&](auto *s){return modified_shaders.contains(s);});
      if(rebuild||graft_positions_changed[render.group]||shader_changed) {graft_mesh(scene_,*geometry->second,surface,source,render.parts,render.shaders,rebuild);if(rebuild) ++stats_.topology_updates;if(loaded_) ++stats_.geometry_updates;changed=true;}
      ++stats_.meshes;stats_.unique_triangles+=geometry->second->num_triangles();
    }
    render.mesh=geometry->second;retired_geometry.erase(render.mesh);
    auto old=std::find_if(graft_renders_.begin(),graft_renders_.end(),[&](const auto &r){return r.id==id;});
    render.object=old==graft_renders_.end()?scene_.create_node<Object>():old->object;
    bool local_shadow=false;for(size_t p=0;p<render.parts.size();++p) local_shadow|=source.instances[render.parts[p]<0?surface.members()[p]:uint32_t(render.parts[p])].local_shadow;
    if(render.object->get_dfv_local_shadow()!=local_shadow) {render.object->set_dfv_local_shadow(local_shadow);render.object->tag_update(&scene_);changed=true;}
    if(old==graft_renders_.end()||render.object->get_geometry()!=render.mesh) {render.object->name=ustring(id);render.object->set_geometry(render.mesh);changed=true;}
    const auto matrix=transform(graft_transform(surface,source,render.parts),render_origin_);const auto visible=std::any_of(render.visible.begin(),render.visible.end(),[](bool v){return v;})?PATH_RAY_VISIBILITY_ALL:0;
    if(render.object->get_tfm()!=matrix||render.object->get_visibility()!=visible) {render.object->set_tfm(matrix);render.object->set_visibility(visible);render.object->tag_update(&scene_);if(loaded_) ++stats_.instance_updates;changed=true;}
    retired_objects.erase(render.object);stats_.triangles+=render.mesh->num_triangles();graft_renders.push_back(std::move(render));
  }
  for(auto *o:retired_objects) scene_.delete_node(o);
  for(auto *g:retired_geometry) scene_.delete_node(g);
  changed|=!retired_objects.empty()||!retired_geometry.empty();
  for(auto *shader:shaders_) if(!used_shaders.contains(shader)) {shader->set_graph(make_unique<ShaderGraph>());shader->tag_update(&scene_);scene_.delete_node(shader);retired_shaders_.push_back(shader);changed=true;}
  if(!loaded_) {auto graph=make_unique<ShaderGraph>();auto *emission=graph->create_node<EmissionNode>();emission->set_color(one_float3());emission->set_strength(1);graph->connect(emission->output("Emission"),graph->output()->input("Surface"));scene_.default_light->set_graph(std::move(graph));scene_.default_light->tag_update(&scene_);}
  if(source.lights!=source_.lights||!loaded_||origin_changed) {
    for(auto *o:light_objects_) scene_.delete_node(o);for(auto *l:lights_) scene_.delete_node(l);lights_.clear();light_objects_.clear();light_power_.clear();
    for(const auto &data:source.lights) {Light *light=nullptr;
      if(data.kind==ir::LightKind::point) light=scene_.create_node<PointLight>();
      else if(data.kind==ir::LightKind::spot) {auto *spot=scene_.create_node<SpotLight>();spot->set_angle(data.angle);light=spot;}
      else if(data.kind==ir::LightKind::distant) light=scene_.create_node<SunLight>();
      else {auto *area=scene_.create_node<AreaLight>();area->set_sizeu(data.width);area->set_sizev(data.height);light=area;}
      light_power_.push_back(data.power);light->set_strength(ir::scene_lights(source.options)?vector(data.power):zero_float3());light->set_use_mis(true);lights_.push_back(light);
      auto *object=scene_.create_node<Object>();object->set_geometry(light);object->set_tfm(transform(data.transform,render_origin_));light_objects_.push_back(object);
    }changed=true;
  }
  if(!loaded_||environment_!=source.environment||origin_changed||!ir::same_environment_except_headlamp(options_,source.options)) {
    environment_=source.environment;environment(source.options);changed=true;
  }else if(options_!=source.options){
    options_=source.options;changed=true;
  }
  const bool camera_changed=origin_changed||!loaded_||source_.camera.transform!=source.camera.transform||source_.camera.width!=source.camera.width||source_.camera.height!=source.camera.height||source_.camera.fov!=source.camera.fov;
  texture_map_=std::move(texture_map);shaders_=std::move(shaders);skin_materials_=std::move(skin_slots);canonical_materials_=std::move(canonical);bump_distances_=std::move(bumps);emission_strengths_=emission;subdivisions_=std::move(subdivisions);meshes_=std::move(meshes);hairs_=std::move(hairs);objects_=std::move(objects);vertex_counts_=std::move(counts);source_=std::move(saved);loaded_=true;
  grafts_=std::move(grafts);graft_bindings_=std::move(graft_bindings);graft_renders_=std::move(graft_renders);
  stats_.instances=source.instances.size();stats_.materials=source.materials.size();stats_.textures=source.textures.size();++stats_.scene_updates;
  if(camera_changed) {ir::Delta delta;delta.camera=source.camera;apply(delta);changed=true;}
  else {
    update_headlamp();
    if(skin_enabled()){update_skin(keep_history);changed|=!skin_views_.empty();}
  }
  return changed;
}
