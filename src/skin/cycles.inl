// 在 adapter.cpp 的 dfv 命名空间内包含。工作线程只持有几何快照，绝不访问
// Cycles 场景、编辑器或会被下一次增量更新覆盖的 source_。
namespace {
double skin_view_distance(const ir::Camera &a,const ir::Camera &b,double limit_sq,bool within,
                          const std::array<double,3> &movement={}){
  const auto reject=std::numeric_limits<double>::infinity();
  if(a.width!=b.width||a.height!=b.height||a.fov!=b.fov)return reject;
  double translation=0,rotation=0;
  for(int i=0;i<12;++i){
    const double d=double(a.transform.value[i])-b.transform.value[i]+(i%4==3?movement[i/4]:0.);
    (i%4==3?translation:rotation)+=d*d;
  }
  // 用视锥角和已有的完整细分余量约束误差。基准始终是首次生成的相机，
  // 超宽视口可容许的转角更小。抬头再低头时也允许少量手动定位误差。
  const double pixel=std::tan(.5*a.fov)/std::min(a.width,a.height);
  const double corner2=pixel*pixel*(double(a.width)*a.width+double(a.height)*a.height);
  const double angle=.017/(1+corner2);
  if(within&&(rotation>2*angle*angle||translation>limit_sq))return reject;
  return rotation/(2*angle*angle)+translation/std::max(1.e-30,limit_sq);
}
double skin_limit_sq(const ir::Transform &placement,const ir::Camera &camera,float mm){
  const double scale=skin::projected_scale(placement,camera);
  const double limit=scale*mm*.001;
  return limit*limit;
}
struct SkinInput {
  std::string name;
  struct Part {
    ir::Mesh mesh;
    std::vector<ir::Vec3> rest;
    uint32_t offset;
    bool visible;
    Part(const ir::Mesh &m,const std::vector<ir::Vec3> &reference,uint32_t slot=0,bool show=true)
      :rest(reference),offset(slot),visible(show){
      mesh.material_slots=m.material_slots;mesh.polygon_groups=m.polygon_groups;
      mesh.graft_target_vertices=m.graft_target_vertices;mesh.source_polygon_count=m.source_polygon_count;mesh.smooth=m.smooth;
      mesh.graft_vertex_pairs=m.graft_vertex_pairs;
      mesh.hidden_polygons=m.hidden_polygons;
    }
  };
  std::vector<Part> parts;
  // 两套模板内部均用 shared_ptr<const ...>，快照不复制已细分的拓扑。
  runtime::Subdivision subd;
  std::optional<runtime::GraftSurface> graft;
  ir::Transform xf;
  skin::Settings settings;
  skin::Surface surface(const ir::Camera &camera,bool topology_only,std::stop_token stop)const{
    skin::Surface s;
    if(graft){
      if(!topology_only&&!skin::near_surface(graft->positions(),xf,camera,settings.profile,settings.lod))return {};
      std::vector<std::span<const ir::Vec3>> refs;
      for(size_t i=0;i<parts.size();++i){
        if(stop.stop_requested())return {};
        const auto &part=parts[i];refs.emplace_back(part.rest);
        if(part.visible)s.append(part.mesh,graft->triangles(i),graft->vertices(i),part.offset,part.rest);
      }
      if(topology_only||s.faces.empty()||stop.stop_requested())return s;
      s.rest=graft->interpolate(refs);s.positions=graft->positions();
    }else{
      const auto &part=parts.front();const auto &mesh=part.mesh;
      if(!topology_only){
        if(!skin::near_surface(mesh.positions,xf,camera,settings.profile,settings.lod))return {};
        s.positions=subd.evaluate(mesh.positions);s.rest=subd.evaluate(part.rest);
      }
      s.append(mesh,subd.active()?subd.triangles():mesh.triangles,{},0,part.rest);
    }
    return s;
  }
};
}
struct CyclesAdapter::SkinBatch {
  std::vector<skin::Detail> details;
  std::vector<std::string> names;
  ir::Camera camera;
  double limit_sq=std::numeric_limits<double>::max();
  size_t bytes=0,reused=0;
  bool complete=true;
  void describe(std::vector<runtime::CacheModel> &models,const std::string &)const{
    for(size_t i=0;i<details.size();++i){
      const auto &d=details[i];
      if(!d.samples)continue;
      const auto &table=*d.samples;
      auto &m=models.emplace_back();
      m.name=names[i];m.lod=int(std::round(std::clamp(table.profile.lod,0.,3.)));
      m.vertices=table.address.size();m.triangles=table.triangles.size();
      m.pages=table.pages.size();m.reused=d.reused;m.uv=table.uv.size();m.seams=table.seams.size();
    }
  }
  void for_pages(auto visit)const{
    for(const auto &d:details)if(d.samples)
      for(const auto &page:d.samples->pages)visit(page.get(),sizeof(*page));
  }
};
// 后台只写尚未绑定场景和材质的网格。提交阶段只移交对象所有权与标记更新。
static std::unique_ptr<ccl::Mesh> skin_mesh(const skin::Detail &result,std::stop_token stop){
  using namespace ccl;
  const auto *table=result.samples.get();
  const auto vertex_count=table?table->address.size():result.positions.size();
  const auto face_count=table?table->triangles.size():result.faces.size();
  if(!face_count||stop.stop_requested())return {};
  auto detail=std::make_unique<Mesh>();
  detail->resize_mesh(int(vertex_count),int(face_count));
  auto *positions=detail->get_position_for_write();
  auto *normals=detail->attributes.add(ATTR_STD_VERTEX_NORMAL)->data_for_write<packed_normal>();
  for(size_t v=0;v<vertex_count;++v){
    if(!(v&16383)&&stop.stop_requested())return {};
    const auto *r=table?&table->at(v):nullptr;
    positions[v]=vector(r?r->position:result.positions[v]);
    const auto n=vector(r?r->normal:result.normals[v]);
    normals[v]=packed_normal(dot(n,n)>.5f?n:make_float3(0,0,1));
  }
  if(!result.base_normals.empty()){
    auto *normal=detail->attributes.add(ustring(skin_base_normal),TypeVector,ATTR_ELEMENT_VERTEX)->data_for_write<packed_float3>();
    for(size_t v=0;v<result.base_normals.size();++v)normal[v]=vector(result.base_normals[v]);
    for(size_t v=result.base_normals.size();v<vertex_count;++v)normal[v]=zero_float3();
  }
  auto attribute=[&](const char *name,const std::vector<ir::Vec2> &values){
    if(values.empty())return;
    auto *data=detail->attributes.add(ustring(name),TypeFloat2,ATTR_ELEMENT_VERTEX)->data_for_write<float2>();
    for(size_t v=0;v<values.size();++v)data[v]=make_float2(values[v].x,values[v].y);
    for(size_t v=values.size();v<vertex_count;++v)data[v]=make_float2(0,0);
  };
  attribute(skin_ridge,result.ridge);
  attribute(skin_complexion,result.complexion);
  auto *uv=detail->attributes.add(ATTR_STD_UV,ustring("UVMap"))->data_for_write<float2>();
  auto &indices=detail->get_triangles();
  auto &slots=detail->get_shader();
  auto &smooth=detail->get_smooth();
  // 先分配全部 Cycles 属性，再并行填不重叠的连续面段。跨 UV 缝的角最后覆盖。
  auto fill=[&](size_t begin,size_t end){
    for(size_t f=begin;f<end;++f){
      if(!(f&16383)&&stop.stop_requested())return;
      const auto &ids=table?table->triangles[f].vertices:result.faces[f].vertices;
      for(int j=0;j<3;++j){
        indices[3*f+j]=int(ids[j]);
        const auto tex=table?table->uv[ids[j]]:result.faces[f].uv[j];
        uv[3*f+j]=make_float2(tex.x,tex.y);
      }
      const auto flag=skin::SampleTable::smooth_bit;
      slots[f]=int(table?table->triangles[f].flags&~flag:result.faces[f].slot);
      smooth[f]=table?bool(table->triangles[f].flags&flag):result.faces[f].smooth;
    }
  };
  if(face_count>300000){
    constexpr size_t chunk=65536;
    concurrency::parallel_for(size_t(0),(face_count+chunk-1)/chunk,[&](size_t i){
      fill(i*chunk,std::min(face_count,(i+1)*chunk));
    });
  }else fill(0,face_count);
  if(stop.stop_requested())return {};
  if(table)for(const auto &seam:table->seams)uv[seam.corner]=make_float2(seam.uv.x,seam.uv.y);
  detail->tag_position_modified();detail->compute_bounds();
  return detail;
}
struct CyclesAdapter::SkinBase {
  size_t target=SIZE_MAX;
  skin::PreparedSurface data;
};
struct CyclesAdapter::SkinWork {
  ir::Camera requested;
  struct Target {ccl::Object *object;std::vector<ccl::Shader *> shaders;ir::Transform placement;};
  std::vector<Target> targets;
  double min_range=0,max_range=0;
  std::shared_ptr<const SkinBatch> cached;
  struct Built {
    std::shared_ptr<const SkinBatch> batch;
    // 合并历史视角时只有展示网格与当前采样不同。装配后只传递挂载所需信息，
    // 让临时面和顶点数组在后台释放，避免在场景锁内销毁数百 MB 的数据。
    struct Surface {
      size_t vertices,faces,hairs,filaments;
      bool ridge,complexion;
      ir::Vec3 origin;
      float reuse_mm;
      explicit Surface(const skin::Detail &d)
        :vertices(d.samples?d.samples->address.size():d.positions.size()),
         faces(d.samples?d.samples->triangles.size():d.faces.size()),
         hairs(d.hairs),filaments(d.filaments),ridge(!d.ridge.empty()),complexion(!d.complexion.empty()),origin(d.origin),reuse_mm(d.reuse_mm){}
    };
    std::vector<Surface> surfaces;
    size_t extra_vertices=0,extra_bytes=0;
    int pass=0;
    double mesh_ms=0;
    std::vector<std::unique_ptr<ccl::Mesh>> meshes;
    void assemble(std::stop_token stop,std::span<const skin::Detail> display={}){
      const auto start=std::chrono::steady_clock::now();
      meshes.reserve(batch->details.size());
      for(size_t i=0;i<batch->details.size()&&!stop.stop_requested();++i){
        const auto &d=!display.empty()&&!display[i].faces.empty()?display[i]:batch->details[i];
        surfaces.emplace_back(d);
        meshes.push_back(skin_mesh(d,stop));
      }
      mesh_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    }
  };
  // 只留最新一轮，避免首次加载材质时积压多个预览。
  using Mailbox=std::atomic<std::shared_ptr<Built>>;
  std::shared_ptr<Mailbox> mailbox=std::make_shared<Mailbox>();
  std::shared_ptr<Built> preview;
  std::future<Built> task;
  std::stop_source stop;
  ~SkinWork(){stop.request_stop();}
};
void CyclesAdapter::skin_lod(const skin::LodSettings &value){
  if(skin_lod_==value)return;
  value.validate();
  const bool affected=std::any_of(skin_profiles_.begin(),skin_profiles_.end(),[&](const auto &item){
    return item.second.enabled&&!skin_lod_.same_level(value,item.second.lod);
  });
  skin_lod_=value;
  if(!value.priority)skin_base_.reset();
  if(affected)update_skin();
  else if(skin_work_&&!skin_work_->cached)cancel_skin();
}
void CyclesAdapter::skin_cache_limit(size_t value){
  skin_base_.reset();
  skin_cache_.resize(value);stats_.skin_cache=skin_cache_.usage();
  if(skin_work_)cancel_skin();
  if(stats_.micro_history_bytes>skin_cache_.limit())skin_dirty_=true;
}
bool CyclesAdapter::skin_preview_ready()const{
  return skin_work_&&skin_work_->preview&&!skin_work_->stop.stop_requested();
}
bool CyclesAdapter::within_skin_view(const ir::Camera &camera,bool preview)const{
  if(!skin_camera_||skin_views_.empty())return false;
  // 逐个角色对照生成网格时的姿态和机位。相机与人物同向平移可以抵消，
  // 连续小步移动则累计计算。旋转及缩放会改变投影，必须重新评估。
  for(const auto &v:skin_views_){
    const auto &from=v.generated_placement.value,&to=v.placement.value;
    std::array<double,3> movement{};
    for(int i=0;i<12;++i){
      if(i%4==3)movement[i/4]=double(to[i])-from[i];
      else if(from[i]!=to[i])return false;
    }
    const float mm=preview?v.preview_mm:v.reuse_mm;
    if(mm<=0||!std::isfinite(skin_view_distance(*skin_camera_,camera,
        skin_limit_sq(v.placement,*skin_camera_,mm),true,movement)))return false;
  }
  return true;
}
bool CyclesAdapter::nearby_skin(const ir::Camera *pending)const{
  return priority_skin_&&skin_lod_.priority&&within_skin_view(pending?*pending:source_.camera,true);
}
bool CyclesAdapter::cached_skin_ready()const{
  return skin_work_&&skin_work_->cached&&!skin_work_->stop.stop_requested();
}
void CyclesAdapter::invalidate_skin_cache(const char *reason){
  skin_base_.reset();
  skin_cache_.clear(reason);stats_.skin_cache=skin_cache_.usage();stats_.micro_reused=0;
}

void CyclesAdapter::skin_reference(const ir::Scene &rest,skin::Profiles profiles){
  cancel_skin();invalidate_skin_cache("切换场景或参考网格");
  skin_profiles_=std::move(profiles);
  skin_reference_.clear();
  if(!skin_enabled())return;
  for(const auto &m:rest.meshes)if(skin::figure(m)||m.graft_target_vertices)skin_reference_[m.id]=m.positions;
}
bool CyclesAdapter::skin_options(skin::Profiles profiles,const ir::Scene &rest){
  if(profiles==skin_profiles_)return false;
  invalidate_skin_cache("皮肤参数或 LOD 变化");
  if(skin_enabled()&&!profiles.empty())skin_profiles_=std::move(profiles);
  else skin_reference(rest,std::move(profiles));
  update_skin();return true;
}
void CyclesAdapter::cancel_skin(){
  if(skin_work_)skin_work_->stop.request_stop();
}
bool CyclesAdapter::clear_skin(bool invalidate){
  cancel_skin();
  if(invalidate)invalidate_skin_cache();
  skin_camera_.reset();all_skin_views_=false;
  stats_.micro_history_vertices=stats_.micro_history_bytes=0;
  stats_.micro_current_triangles=0;stats_.micro_budget_limited=false;stats_.micro_pass=0;
  stats_.micro_setup_ms=stats_.micro_split_ms=stats_.micro_sample_ms=stats_.micro_finish_ms=stats_.micro_mesh_ms=0;
  stats_.micro_retries=0;stats_.micro_progress_points=0;
  stats_.micro_range_min=stats_.micro_range_max=0;
  if(skin_views_.empty())return false;
  for(const auto &v:skin_views_){
    v.object->set_tfm(v.holder->get_tfm());
    v.object->set_geometry(v.base);v.object->tag_update(&scene_);
    // 用预览替换上千万面的网格时，释放宿主数组会让视口停顿几十毫秒。
    // 场景节点、着色器和设备资源仍在场景锁内销毁。最多异步回收一份独立的 CPU 数据。
    if(!invalidate&&deferred_skin_&&v.detail->num_triangles()>=2000000&&
       (!skin_release_.valid()||skin_release_.wait_for(std::chrono::seconds(0))==std::future_status::ready)){
      struct Buffers {
        ccl::array<int> triangles,shader;
        ccl::array<bool> smooth;
        ccl::list<ccl::Attribute> attributes;
      };
      auto old=std::make_unique<Buffers>();
      old->triangles.steal_data(v.detail->get_triangles());
      old->shader.steal_data(v.detail->get_shader());
      old->smooth.steal_data(v.detail->get_smooth());
      old->attributes.swap(v.detail->attributes.attributes);
      try{
        skin_release_=std::async(std::launch::async,[old=std::move(old)]()mutable{old.reset();});
      }catch(const std::system_error &){
        // 无法创建线程时，捕获的数组由当前线程正常析构。
      }
    }
    scene_.delete_node(v.holder);scene_.delete_node(v.detail);
  }
  skin_views_.clear();stats_.micro_triangles=stats_.micro_hairs=stats_.micro_cuticles=stats_.micro_ridge_bytes=0;
  return true;
}
void CyclesAdapter::update_skin(bool camera_only,bool moved){
  // 历史缓存按原世界变换建立，不能用于新位置。已有完整网格可在原容差内随角色移动。
  // 上次没有进入视野的角色可能刚移进镜头，缺少任一表面时仍重新求值。
  if(!camera_only)invalidate_skin_cache();
  if(deferred_skin_&&!stats_.micro_pass&&(camera_only||(moved&&all_skin_views_))&&within_skin_view(source_.camera,false)){
    cancel_skin();skin_dirty_=false;return;
  }
  // 纯实例移动尚未换掉曲面。保留它的生成机位，快速撤销时仍可验证并复用。
  if(!camera_only&&!moved)skin_camera_.reset();
  if(camera_only&&skin_work_&&!skin_work_->stop.stop_requested()&&
     runtime::same_view(skin_work_->requested,source_.camera))return;
  cancel_skin();
  skin_dirty_=skin_enabled()||!skin_views_.empty();
  if(!deferred_skin_&&skin_dirty_&&prepare_skin())commit_skin();
}
bool CyclesAdapter::prepare_skin(const ir::Camera *pending){
  const auto &camera=pending?*pending:source_.camera;
  // 仅相机在排队时可提前建网。场景尚未切换，不改动 source_ 或挂载的网格。
  if(skin_work_&&!runtime::same_view(skin_work_->requested,camera))cancel_skin();
  if(pending)skin_dirty_=true;
  // 不覆盖运行中的 future。即使用户马上又开始平移，也不会因析构 future 等待旧任务。
  if(skin_work_){
    auto &work=*skin_work_;
    if(work.task.valid()&&work.task.wait_for(std::chrono::seconds(0))!=std::future_status::ready){
      if(work.stop.stop_requested())return false;
      if(auto latest=work.mailbox->exchange({}))work.preview=std::move(latest);
      return bool(work.preview);
    }
    work.preview.reset();
    if(!work.stop.stop_requested())return true;
    skin_work_.reset();
  }
  if(!skin_dirty_)return false;
  auto work=std::make_shared<SkinWork>();work->requested=camera;
  // 仅保留纯 CPU 数据。每次取回时重新绑定当前场景的对象与材质，避免持有旧 GPU 资源。
  auto nearest=[&](bool within){
    return skin_cache_.nearest([&](const SkinBatch &b){
      return skin_view_distance(b.camera,camera,b.limit_sq,within);
    });
  };
  work->cached=nearest(true);
  const auto previous=work->cached?nullptr:nearest(false);
  // LRU 命中表示能直接恢复整幅。另取仍在内存中的相邻区域用于导航，
  // 这样抬头回看时不必等到镜头落在旧相机的容差内。
  auto history=deferred_skin_?skin_cache_.recent():std::vector<std::shared_ptr<const SkinBatch>>{};
  const auto &centre=work->cached?work->cached->camera:camera;
  std::erase_if(history,[&](const auto &old){
    if(old==work->cached)return true;
    // 三倍以内仍在两侧过渡带，过远的机位只在 CPU 留存，避免把整场景挂入显存。
    const auto d=skin_view_distance(old->camera,centre,old->limit_sq,false);
    return !std::isfinite(d)||d<9||d>512.*512.;
  });
  const bool geometry=!work->cached||!history.empty();
  std::vector<SkinInput> inputs;
  auto add=[&](ccl::Object *object,std::vector<ccl::Shader *> shaders,SkinInput input){
    const size_t i=work->targets.size();
    input.settings.lod=skin_lod_;
    const double range=skin::detail_range(input.settings.profile)*skin_lod_.multiplier;
    work->min_range=i?std::min(work->min_range,range):range;
    work->max_range=std::max(work->max_range,range);
    if(previous&&i<previous->details.size())input.settings.previous=previous->details[i].samples;
    if(!render_quality_.bump_and_normal)input.settings.profile.ridge_mid=0;
    input.settings.retain_samples=skin_cache_.enabled();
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
      SkinInput input;input.name=instance.id;input.settings.profile=profile;input.subd=subdivisions_[index];input.xf=instance.transform;
      if(geometry){
        auto &part=input.parts.emplace_back(mesh,it->second);part.mesh.positions=mesh.positions;
        if(!input.subd.active())part.mesh.triangles=mesh.triangles;
      }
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
      SkinInput input;input.name=source_.instances[owner].id+" + GeoGraft";input.settings.profile=profile->second;input.graft=group;input.xf=graft_transform(group,source_,render.parts);
      if(!geometry){add(render.object,render.shaders,std::move(input));continue;}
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
    const bool priority=priority_skin_&&skin_lod_.priority&&!work->cached;
    if(priority&&inputs.size()==1&&nearby_skin(pending))inputs.front().settings.keep_first=true;
    // 旧任务退出后才启动下一次求值。换姿势等操作只断开引用，不改写工作线程的数据。
    const bool prepare=priority&&skin_cache_.enabled();
    if(prepare&&!skin_base_)skin_base_=std::make_shared<SkinBase>();
    auto mailbox=work->mailbox;
    auto build=[inputs=std::move(inputs),camera=centre,stop=work->stop.get_token(),cached=work->cached,
                base=prepare?skin_base_:nullptr,
                history=std::move(history),limit=skin_cache_.limit(),priority,mailbox,geometry]{
      SkinWork::Built result;
      auto fresh=cached?nullptr:std::make_shared<SkinBatch>();
      if(fresh){fresh->camera=camera;fresh->details.resize(inputs.size());fresh->names.resize(inputs.size());}
      // 按投影步长排序，缓存和提交仍使用原来的角色索引。
      std::vector<std::pair<float,size_t>> order;
      for(size_t i=0;i<inputs.size();++i){
        const auto &input=inputs[i];
        float score=0;
        if(priority&&inputs.size()>1){
          const auto &points=input.graft?input.graft->positions():input.parts.front().mesh.positions;
          score=skin::priority_step(points,input.xf,camera,input.settings.profile,input.settings.lod);
        }
        order.emplace_back(score,i);
      }
      std::sort(order.begin(),order.end());
      bool sent=false;
      std::vector<std::vector<skin::Face>> bases(inputs.size());
      for(auto [score,i]:order){
        if(stop.stop_requested())return SkinWork::Built{};
        const auto &input=inputs[i];
        if(!geometry)continue;
        skin::PreparedSurface local;
        auto *prepared=&local;
        if(base&&!sent&&base->target==i)prepared=&base->data;
        else{
          local.surface=input.surface(camera,bool(cached),stop);
          if(stop.stop_requested())return SkinWork::Built{};
          if(base&&!sent&&!local.surface.faces.empty()&&local.fits(limit)){
            base->target=i;base->data=std::move(local);prepared=&base->data;
          }
        }
        auto &s=prepared->surface;
        if(fresh){
          fresh->names[i]=input.name;
          auto settings=input.settings;
          if(prepared!=&local)settings.prepared=prepared;
          settings.cache_limit=limit-std::min(limit,fresh->bytes);
          if(priority&&!sent)settings.preview=[&](skin::Detail &&preview,int pass){
            if(stop.stop_requested())return;
            auto batch=std::make_shared<SkinBatch>();batch->camera=camera;batch->complete=false;
            batch->details.resize(inputs.size());batch->details[i]=std::move(preview);sent=true;
            auto frame=std::make_shared<SkinWork::Built>();frame->batch=std::move(batch);frame->pass=pass;
            frame->assemble(stop);
            if(!stop.stop_requested())mailbox->store(std::move(frame));
          };
          auto &d=fresh->details[i];d=skin::refine(s,input.xf,camera,settings,stop);
          if(!d.samples&&!d.faces.empty())fresh->complete=false;
          if(!d.faces.empty())fresh->limit_sq=std::min(fresh->limit_sq,skin_limit_sq(input.xf,camera,d.reuse_mm));
          if(d.samples){
            std::vector<ir::Vec3>().swap(d.positions);std::vector<ir::Vec3>().swap(d.normals);
            std::vector<skin::Face>().swap(d.faces);
          }
          fresh->bytes+=d.bytes();fresh->reused+=d.reused;
        }
        if(!history.empty()){
          if(prepared==&local)bases[i]=std::move(s.faces);
          else bases[i]=s.faces;
        }
      }
      result.batch=cached?cached:fresh;
      if(history.empty()||!result.batch->complete||result.batch->bytes>=limit||result.batch->details.size()!=inputs.size()){
        result.assemble(stop);return result;
      }
      // 只从能与新视图一起驻留的历史记录中选择。预先按未去重的总顶点数
      // 给附加几何、UV、三角形和加速结构留空间，不挤占当前镜头的细分额度。
      // 每个历史顶点按两个三角形计，预留位置、法线、面角属性和 BVH 的开销。
      constexpr size_t bytes_per_vertex=320+2*sizeof(ir::Vec2);
      // 历史视图可能首次带入局部着色属性，届时当前网格也要为每个顶点留一项。
      size_t attribute_bytes=0;
      auto attributes=[](const skin::Detail &d){return unsigned(!d.ridge.empty())+2u*unsigned(!d.complexion.empty());};
      std::vector<unsigned> present;
      for(const auto &current:result.batch->details)present.push_back(attributes(current));
      size_t remaining=limit-result.batch->bytes,geometry_left=limit;
      std::vector<std::vector<const skin::Detail*>> layers(inputs.size());
      for(const auto &old:history){
        if(old->bytes>remaining)break;
        if(old->names!=result.batch->names)continue;
        remaining-=old->bytes;
        for(size_t i=0;i<inputs.size();++i){
          const auto &d=old->details[i];
          if(!d.samples||!result.batch->details[i].samples)continue;
          const auto extra=d.samples->address.size()-d.samples->base_vertices;
          const unsigned added=attributes(d)&~present[i];
          const auto attribute=((added&1u)+(added>>1))*result.batch->details[i].samples->address.size()*sizeof(ir::Vec2);
          if(attribute>geometry_left||extra>(geometry_left-attribute)/bytes_per_vertex)continue;
          present[i]|=added;attribute_bytes+=attribute;
          geometry_left-=extra*bytes_per_vertex+attribute;layers[i].push_back(&d);
        }
      }
      std::vector<skin::Detail> display(inputs.size());
      for(size_t i=0;i<inputs.size();++i)if(!layers[i].empty()){
        if(stop.stop_requested())return SkinWork::Built{};
        const auto &current=result.batch->details[i];
        auto &d=display[i];
        d=skin::compose(bases[i],inputs[i].xf,camera,current,layers[i],stop);
        if(d.positions.size()>current.samples->address.size())
          result.extra_vertices+=d.positions.size()-current.samples->address.size();
      }
      result.extra_bytes=result.extra_vertices*bytes_per_vertex+attribute_bytes;
      result.assemble(stop,display);
      return result;
    };
    work->task=std::async(deferred_skin_?std::launch::async:std::launch::deferred,std::move(build));
  }
  skin_work_=std::move(work);
  return !deferred_skin_||!skin_work_->task.valid();
}
bool CyclesAdapter::commit_skin(){
  using namespace ccl;
  if(!skin_work_||skin_work_->stop.stop_requested()||!runtime::same_view(skin_work_->requested,source_.camera))return false;
  auto work=std::move(skin_work_);
  auto built=work->preview?std::move(*work->preview):work->task.valid()?work->task.get():SkinWork::Built{work->cached};
  work->preview.reset();
  const auto &batch=built.batch;
  if(batch&&batch->details.size()!=work->targets.size())throw std::runtime_error("微观网格与角色数量不匹配");
  if(batch&&!built.pass&&!batch->bytes&&!stats_.micro_pass&&!skin_views_.empty()&&skin_camera_&&skin_cache_.enabled()&&
     stats_.micro_history_bytes<=skin_cache_.limit()&&
     std::all_of(skin_views_.begin(),skin_views_.end(),[](const auto &v){return v.placement==v.generated_placement;})&&
     std::isfinite(skin_view_distance(*skin_camera_,batch->camera,1,false))){
    // 原地转向空白处，原网格可一直留在场景中。远离角色则正常回收。
    double shift=0;
    for(int i:{3,7,11}){const double d=skin_camera_->transform.value[i]-batch->camera.transform.value[i];shift+=d*d;}
    if(shift<1.e-10){skin_dirty_=false;return false;}
  }
  bool changed=clear_skin(false);skin_dirty_=false;
  if(!batch)return changed;
  stats_.micro_range_min=work->min_range;stats_.micro_range_max=work->max_range;
  stats_.micro_pass=built.pass;stats_.micro_mesh_ms=built.mesh_ms;
  skin_camera_=batch->camera;
  const auto &results=batch->details;
  for(size_t i=0;i<results.size();++i){
    const auto &current=results[i];
    const auto result=built.surfaces.empty()?SkinWork::Built::Surface(current):built.surfaces[i];
    const auto vertex_count=result.vertices,face_count=result.faces;
    if(!face_count)continue;
    // 后续预览和最终网格共用目标。细毛和拉丝材质只追加到本轮的副本。
    auto [object,shaders,placement]=work->targets[i];
    // 两个附加槽位固定，历史机位可能单独带入细毛。
    if(result.hairs||result.filaments){
      if(!vellus_shader_){
        vellus_shader_=scene_.create_node<Shader>();
        ir::Material hair;hair.id="dfv/micro/vellus";hair.base_color={.25f,.142f,.072f};hair.roughness=.46f;
        material(*vellus_shader_,hair);
      }
      shaders.push_back(vellus_shader_);
    }
    if(result.filaments){
      if(!filament_shader_){
        filament_shader_=scene_.create_node<Shader>();
        ir::Material liquid;
        liquid.id="dfv/micro/filament";
        liquid.base_color={.99f,.966f,.94f};
        liquid.ior=1.34f;
        liquid.roughness=.09f;
        // 并入直通分量，细丝两侧的折射在低采样下也能透出壁面颜色。
        liquid.transmission=.78f;
        liquid.opacity=.68f;
        material(*filament_shader_,liquid);
      }
      shaders.push_back(filament_shader_);
    }
    auto mesh=built.meshes.empty()?skin_mesh(current,{}):std::move(built.meshes[i]);
    auto *detail=mesh.get();
    // 与 Scene::create_node<Mesh>() 一致，将已装配的离线节点挂入场景。
    detail->set_owner(&scene_);
    // OptiX 将全局起始面号写入 GAS。保持人群在皮肤之后，避免每次换人都重建几百万面皮肤。
    // 只移动拥有节点的指针，不移动节点本身。多个人群仍保留相对次序。
    auto &geometry=scene_.geometry;
    const size_t last=geometry.size();
    geometry.push_back(std::move(mesh));
    if(deferred_skin_){
      std::set<ccl::Geometry *> crowds;
      for(size_t m=0;m<source_.meshes.size();++m)if(source_.meshes[m].dynamic_palette)
        for(auto *part:meshes_[m])crowds.insert(part);
      if(!crowds.empty()){
        size_t dst=0;
        std::vector<std::unique_ptr<ccl::Geometry>> tail;
        tail.reserve(crowds.size());
        for(size_t j=0;j<=last;++j){
          if(crowds.contains(geometry[j]))tail.push_back(geometry.steal(j));
          else {if(dst<j)geometry.replace(dst,geometry.steal(j));++dst;}
        }
        for(auto &part:tail)geometry.replace(dst++,std::move(part));
      }
    }
    scene_.geometry_manager->tag_update(&scene_,GeometryManager::MESH_ADDED);
    if(result.ridge)stats_.micro_ridge_bytes+=vertex_count*sizeof(float2);
    bind_geometry_shaders(scene_,*detail,shaders);
    detail->tag_update(&scene_,true);
    // Cycles 对场景内全部被修改的 Mesh 执行真实置换，即使没有可见实例。
    // 原网格在近景仍供常规 Delta 复用。必须保留一个有效的 Object，否则
    // mesh_displace.cpp 将 OBJECT_NONE 传入 shader_eval_displace，导致 GPU 非法访存。
    auto *base=static_cast<Mesh *>(object->get_geometry());
    auto *holder=scene_.create_node<Object>();
    holder->set_geometry(base);holder->set_tfm(object->get_tfm());holder->set_visibility(0);holder->tag_update(&scene_);
    skin_views_.push_back({object,holder,base,detail,placement,placement,result.origin,result.reuse_mm,current.preview_mm});
    stats_.micro_setup_ms+=current.setup_ms;stats_.micro_split_ms+=current.split_ms;
    stats_.micro_sample_ms+=current.sample_ms;stats_.micro_finish_ms+=current.finish_ms;
    stats_.micro_retries+=current.retries;stats_.micro_progress_points+=current.progress_points;
    const size_t current_faces=current.samples?current.samples->triangles.size():current.faces.size();
    stats_.micro_current_triangles+=current_faces-std::min(current_faces,size_t(base->num_triangles()));
    stats_.micro_budget_limited|=current.budget_limited;
    if(current.samples){
      auto &view=skin_views_.back();
      const auto &now=*current.samples;
      view.history_vertices=vertex_count-std::min(vertex_count,now.address.size());
      view.history_faces=face_count-std::min(face_count,now.triangles.size());
      const size_t added=(result.ridge&&current.ridge.empty())+(result.complexion&&current.complexion.empty());
      view.history_float2=added*(vertex_count-view.history_vertices);
    }
    object->set_tfm(skin_transform(placement,render_origin_,result.origin));
    object->set_geometry(detail);object->tag_update(&scene_);
    stats_.micro_triangles+=face_count-base->num_triangles();stats_.micro_hairs+=result.hairs;
    stats_.micro_cuticles+=current.cuticle_steps;
    changed=true;
  }
  if(built.pass){
    skin_dirty_=true;skin_work_=std::move(work);
    return changed;
  }
  all_skin_views_=skin_views_.size()==work->targets.size();
  skin_cache_.commit(batch->camera,batch->complete?batch:nullptr,batch->bytes,bool(work->cached));
  stats_.skin_cache=skin_cache_.usage();
  stats_.micro_history_vertices=built.extra_vertices;stats_.micro_history_bytes=built.extra_bytes;
  stats_.micro_reused=work->cached?0:batch->reused;
  return changed;
}

size_t CyclesAdapter::skin_history_device_bytes()const{
  using namespace ccl;
  // 合并后的视图只有一张网格。按实际增量和本次同步的设备数组估算历史开销，
  // 不能把 CPU 页字节数或准入时给 BVH 留的最坏预算直接从显存中扣除。
  const auto &d=scene_.dscene;
  auto bytes=[](const ccl::device_memory &m,size_t count){
    return m.device_pointer&&!m.shared_pointer&&m.data_size?
      std::min(count,m.data_size)*(m.device_size/m.data_size):size_t(0);
  };
  size_t total=0;
  for(const auto &view:skin_views_){
    const size_t v=view.history_vertices,f=view.history_faces;
    if(!v&&!f&&!view.history_float2)continue;
    total+=bytes(d.attributes_float2,view.history_float2);
    total+=bytes(d.tri_vindex,f)+bytes(d.tri_shader,f);
    // 使用 Cycles 实际提交的属性表。命名 UV、切线和逐角法线都可能随材质变化。
    for(size_t i=view.detail->attr_map_offset;i<d.attributes_map.size();i+=ATTR_PRIM_TYPES){
      const auto &a=d.attributes_map.data()[i];
      if(a.id==ATTR_STD_NONE)break;
      size_t n=(a.element&ATTR_ELEMENT_VERTEX)?v:(a.element&ATTR_ELEMENT_CORNER)?3*f:(a.element&ATTR_ELEMENT_FACE)?f:0;
      if(!n)continue;
      if(a.element&ATTR_ELEMENT_IS_NORMAL)total+=bytes(d.attributes_normal,n);
      else if(a.element&ATTR_ELEMENT_IS_BYTE)total+=bytes(d.attributes_uchar4,n);
      else if(a.type==NODE_ATTR_FLOAT)total+=bytes(d.attributes_float,n);
      else if(a.type==NODE_ATTR_FLOAT2)total+=bytes(d.attributes_float2,n);
      else if(a.type==NODE_ATTR_FLOAT3){
        if(a.id==ATTR_STD_POSITION)total+=bytes(d.tri_verts,n);
        else total+=bytes(d.attributes_float3,n);
      }else total+=bytes(d.attributes_float4,a.type==NODE_ATTR_MATRIX?3*n:n);
    }
#ifdef WITH_OPTIX
    // OptiX 的压缩加速结构没有逐面账目，按额外三角形的比例分摊该网格的实际大小。
    if(auto *bvh=dynamic_cast<const ccl::BVHOptiX *>(view.detail->bvh.get());
       bvh&&bvh->as_data&&bvh->as_data->device_pointer&&!bvh->as_data->shared_pointer&&f)
      total+=size_t(double(bvh->as_data->device_size)*f/view.detail->num_triangles());
#endif
  }
  return total;
}
