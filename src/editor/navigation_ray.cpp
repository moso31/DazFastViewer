#include "editor/navigation_ray.h"
#include "editor/pose_surface.h"
#include "editor/navigation_scene.h"
#include "editor/gpu_monitor.h"
#include "device/optix/device_impl.h"
#include "bvh/optix.h"
#include "scene/mesh.h"
#include "scene/hair.h"
#include "scene/object.h"
#include "scene/shader.h"
#include "scene/scene.h"
#include "editor/navigation_ray_types.h"
#include "dfv_preview.ptx.h"

#include "bench/telemetry.h"
#include <epoxy/gl.h>
#include <immintrin.h>
#include <atomic>
#include <mutex>
#include <unordered_map>

namespace dfv::editor::navigation {
namespace {
using Device=ccl::OptiXDevice;
void check(CUresult code){
  if(code==CUDA_SUCCESS)return;
  const char *name=nullptr;cuGetErrorName(code,&name);
  throw std::runtime_error(name?name:"CUDA error "+std::to_string(int(code)));
}
void check(OptixResult result){
  if(result!=OPTIX_SUCCESS)throw std::runtime_error(optixGetErrorName(result));
}
struct Buffer {
  CUdeviceptr ptr=0;
  size_t size=0;
  Buffer()=default;
  Buffer(const Buffer &)=delete;
  ~Buffer(){if(ptr)cuMemFree(ptr);}
  void reserve(size_t bytes){
    if(bytes<=size)return;
    if(ptr){check(cuMemFree(ptr));ptr=0;size=0;}
    check(cuMemAlloc(&ptr,bytes));size=bytes;
  }
  template<class T> void upload(const std::vector<T> &data,CUstream stream=nullptr){
    const size_t bytes=data.size()*sizeof(T);
    if(!bytes)return;
    reserve(bytes);
    if(stream){
      // 拖动不在默认流上等待后台采样，只等本次上传读完宿主内存。
      check(cuMemcpyHtoDAsync(ptr,data.data(),bytes,stream));
      check(cuStreamSynchronize(stream));
    }else check(cuMemcpyHtoD(ptr,data.data(),bytes));
  }
};
struct Pipeline {
  OptixModule module=nullptr,curves=nullptr;
  OptixPipeline handle=nullptr;
  OptixProgramGroup groups[4]{};
  OptixShaderBindingTable sbt{};
  Buffer records;
  void init(Device *device){
    OptixModuleCompileOptions module_options{};
    OptixPipelineCompileOptions options{};
    options.traversableGraphFlags=OPTIX_TRAVERSABLE_GRAPH_FLAG_ALLOW_SINGLE_LEVEL_INSTANCING;
    options.numPayloadValues=4;options.numAttributeValues=2;
    options.pipelineLaunchParamsVariableName="view";
    options.usesPrimitiveTypeFlags=OPTIX_PRIMITIVE_TYPE_FLAGS_TRIANGLE|OPTIX_PRIMITIVE_TYPE_FLAGS_ROUND_CATMULLROM;
    char log[4096]={};size_t length=sizeof(log);
    auto code=optixModuleCreate(device->context,&module_options,&options,preview_ptx,sizeof(preview_ptx)-1,log,&length,&module);
    if(code!=OPTIX_SUCCESS)throw std::runtime_error(std::string(optixGetErrorName(code))+" "+log);
    // 预览加粗曲线和 Cycles 的 CURVE_THICK 共用同一个求交程序。
    OptixBuiltinISOptions builtin{};
    builtin.builtinISModuleType=OPTIX_PRIMITIVE_TYPE_ROUND_CATMULLROM;
    builtin.buildFlags=OPTIX_BUILD_FLAG_PREFER_FAST_TRACE|OPTIX_BUILD_FLAG_ALLOW_COMPACTION|OPTIX_BUILD_FLAG_ALLOW_UPDATE;
    builtin.curveEndcapFlags=OPTIX_CURVE_ENDCAP_DEFAULT;
    check(optixBuiltinISModuleGet(device->context,&module_options,&options,&builtin,&curves));
    OptixProgramGroupDesc desc[4]{};
    desc[0].kind=OPTIX_PROGRAM_GROUP_KIND_RAYGEN;
    desc[0].raygen={module,"__raygen__camera"};
    desc[1].kind=OPTIX_PROGRAM_GROUP_KIND_MISS;
    desc[1].miss={module,"__miss__sky"};
    desc[2].kind=OPTIX_PROGRAM_GROUP_KIND_HITGROUP;
    desc[2].hitgroup.moduleCH=module;desc[2].hitgroup.entryFunctionNameCH="__closesthit__surface";
    desc[2].hitgroup.moduleAH=module;desc[2].hitgroup.entryFunctionNameAH="__anyhit__cutout";
    desc[3].kind=OPTIX_PROGRAM_GROUP_KIND_HITGROUP;
    desc[3].hitgroup.moduleIS=curves;
    desc[3].hitgroup.moduleCH=module;desc[3].hitgroup.entryFunctionNameCH="__closesthit__strand";
    desc[3].hitgroup.moduleAH=module;desc[3].hitgroup.entryFunctionNameAH="__anyhit__strand";
    OptixProgramGroupOptions program_options{};
    check(optixProgramGroupCreate(device->context,desc,4,&program_options,nullptr,nullptr,groups));
    OptixPipelineLinkOptions link{};link.maxTraceDepth=1;
    check(optixPipelineCreate(device->context,&options,&link,groups,4,nullptr,nullptr,&handle));
    constexpr unsigned stride=OPTIX_SBT_RECORD_HEADER_SIZE;
    struct alignas(OPTIX_SBT_RECORD_ALIGNMENT) Entry {char bytes[stride];};
    std::vector<Entry> data(4);
    unsigned stack=0;
    for(int i=0;i<4;++i){
      OptixStackSizes sizes{};
      check(optixProgramGroupGetStackSize(groups[i],&sizes,handle));
      stack+=sizes.cssRG+sizes.cssCH+sizes.cssAH+sizes.cssMS+sizes.cssIS;
      check(optixSbtRecordPackHeader(groups[i],&data[i]));
    }
    check(optixPipelineSetStackSize(handle,0,0,stack,2));
    records.upload(data);sbt.raygenRecord=records.ptr;
    sbt.missRecordBase=records.ptr+stride;sbt.missRecordStrideInBytes=stride;sbt.missRecordCount=1;
    sbt.hitgroupRecordBase=records.ptr+2*stride;sbt.hitgroupRecordStrideInBytes=stride;sbt.hitgroupRecordCount=2;
  }
  ~Pipeline(){
    if(handle)optixPipelineDestroy(handle);
    for(auto group:groups)if(group)optixProgramGroupDestroy(group);
    if(curves)optixModuleDestroy(curves);
    if(module)optixModuleDestroy(module);
  }
};
struct Instances {
  Buffer list,scratch,output;
  OptixTraversableHandle root=0;
  void build(Device *device,CUstream stream,const std::vector<OptixInstance> &instances){
    list.upload(instances,stream);
    OptixBuildInput input{};input.type=OPTIX_BUILD_INPUT_TYPE_INSTANCES;
    input.instanceArray.instances=list.ptr;input.instanceArray.numInstances=unsigned(instances.size());
    OptixAccelBuildOptions options{};options.operation=OPTIX_BUILD_OPERATION_BUILD;
    options.buildFlags=OPTIX_BUILD_FLAG_PREFER_FAST_BUILD;
    OptixAccelBufferSizes sizes{};
    check(optixAccelComputeMemoryUsage(device->context,&options,&input,1,&sizes));
    scratch.reserve(sizes.tempSizeInBytes);output.reserve(sizes.outputSizeInBytes);
    check(optixAccelBuild(device->context,stream,&options,&input,1,scratch.ptr,scratch.size,output.ptr,output.size,&root,nullptr,0));
  }
};
// 一份控制网格工作区供所有拖动复用。细分三角形和材质仍由快照持有。
struct PoseGeometry {
  PoseSurface surface;
  Buffer points,faces,scratch,output;
  size_t bytes()const{return points.size+faces.size+scratch.size+output.size;}
  OptixInstance build(Device *device,CUstream stream,unsigned id){
    points.upload(surface.vertices,stream);
    faces.upload(surface.triangles,stream);
    OptixBuildInput input{};input.type=OPTIX_BUILD_INPUT_TYPE_TRIANGLES;
    auto &a=input.triangleArray;
    a.vertexBuffers=&points.ptr;a.numVertices=unsigned(surface.vertices.size());
    a.vertexFormat=OPTIX_VERTEX_FORMAT_FLOAT3;a.vertexStrideInBytes=sizeof(dfv_ray::PoseVertex);
    a.indexBuffer=faces.ptr;a.numIndexTriplets=unsigned(surface.triangles.size());
    a.indexFormat=OPTIX_INDICES_FORMAT_UNSIGNED_INT3;a.indexStrideInBytes=sizeof(dfv_ray::PoseTriangle);
    const unsigned flags=OPTIX_GEOMETRY_FLAG_NONE;a.flags=&flags;a.numSbtRecords=1;
    OptixAccelBuildOptions options{};options.operation=OPTIX_BUILD_OPERATION_BUILD;
    options.buildFlags=OPTIX_BUILD_FLAG_PREFER_FAST_BUILD;
    OptixAccelBufferSizes sizes{};
    check(optixAccelComputeMemoryUsage(device->context,&options,&input,1,&sizes));
    scratch.reserve(sizes.tempSizeInBytes);output.reserve(sizes.outputSizeInBytes);
    OptixInstance instance{};instance.transform[0]=instance.transform[5]=instance.transform[10]=1;
    instance.instanceId=id;instance.visibilityMask=1;
    check(optixAccelBuild(device->context,stream,&options,&input,1,scratch.ptr,scratch.size,output.ptr,output.size,
                          &instance.traversableHandle,nullptr,0));
    return instance;
  }
};
// 只保存着色属性。命中点与几何法线直接从 Cycles 的 GAS 取得。
// 不能借用会在人群切换期间重排的全场景属性数组或保存 Mesh 指针。
struct Attributes {
  std::shared_ptr<ccl::device_only_memory<char>> gas;
  Buffer faces,uv,wide_gas;
  OptixTraversableHandle wide_handle=0;
  float strand_width=1;
  std::vector<size_t> counts;
  bool textured=false;
  // OptiX 在构建时就固定了曲线包围盒和半径。只为非原始粗细的发丝建立
  // 独立的预览加速结构，按原几何版本和粗细复用，不改 Cycles 的控制点。
  void widen(Device *device,CUstream stream,ccl::Hair &hair,float width){
    if(width==1)return;
    strand_width=width;
    const auto *p=hair.get_position();
    const auto *r=hair.get_radius();
    std::vector<std::array<float,4>> keys;
    std::vector<unsigned> segments;
    keys.reserve(hair.num_keys()+2*hair.num_curves());segments.reserve(hair.num_segments());
    for(size_t c=0;c<hair.num_curves();++c){
      const auto curve=hair.get_curve(c);
      const unsigned first=unsigned(keys.size());
      // Catmull-Rom 的首尾各补一个端点，每段连续读取四个控制点。
      for(int k=-1;k<=curve.num_keys;++k){
        const int i=curve.first_key+std::clamp(k,0,curve.num_keys-1);
        keys.push_back({p[i].x,p[i].y,p[i].z,std::max(1.e-8f,r[i]*width)});
      }
      for(int k=0;k<curve.num_segments();++k)segments.push_back(first+k);
    }
    Buffer vertices,indices,scratch;
    vertices.upload(keys,stream);indices.upload(segments,stream);
    CUdeviceptr radii=vertices.ptr+3*sizeof(float);
    OptixBuildInput input{};input.type=OPTIX_BUILD_INPUT_TYPE_CURVES;
    auto &a=input.curveArray;
    a.curveType=OPTIX_PRIMITIVE_TYPE_ROUND_CATMULLROM;
    a.numPrimitives=unsigned(segments.size());a.numVertices=unsigned(keys.size());
    a.vertexBuffers=&vertices.ptr;a.widthBuffers=&radii;
    a.vertexStrideInBytes=a.widthStrideInBytes=sizeof(keys[0]);
    a.indexBuffer=indices.ptr;a.indexStrideInBytes=sizeof(unsigned);
    a.flag=OPTIX_GEOMETRY_FLAG_REQUIRE_SINGLE_ANYHIT_CALL;
    OptixAccelBuildOptions options{};options.operation=OPTIX_BUILD_OPERATION_BUILD;
    options.buildFlags=OPTIX_BUILD_FLAG_PREFER_FAST_TRACE|OPTIX_BUILD_FLAG_ALLOW_COMPACTION|OPTIX_BUILD_FLAG_ALLOW_UPDATE;
    OptixAccelBufferSizes sizes{};
    check(optixAccelComputeMemoryUsage(device->context,&options,&input,1,&sizes));
    scratch.reserve(sizes.tempSizeInBytes);wide_gas.reserve(sizes.outputSizeInBytes);
    check(optixAccelBuild(device->context,stream,&options,&input,1,scratch.ptr,scratch.size,
                          wide_gas.ptr,wide_gas.size,&wide_handle,nullptr,0));
    check(cuStreamSynchronize(stream));
    gas.reset();
  }
  void upload(ccl::Hair &hair,ccl::BVHOptiX &blas,size_t slots,bool use_uv){
    if(slots>65536)throw std::runtime_error("毛发材质槽超出预览索引范围");
    gas=blas.as_data;textured=use_uv;counts.resize(slots);
    // 每段只需一个材质槽和一条切线，宽度及交点均由曲线求交器处理。
    const auto *p=hair.get_position();
    const auto *coords=use_uv?hair.attributes.find(ccl::ATTR_STD_UV):nullptr;
    const auto *source=coords?coords->data<ccl::float2>():nullptr;
    std::vector<dfv_ray::Face> data(hair.num_segments());
    std::vector<uint32_t> compact(source?data.size():0);
    size_t index=0;
    for(size_t c=0;c<hair.num_curves();++c){
      const auto curve=hair.get_curve(c);
      const auto slot=hair.get_curve_shader()[c];
      if(unsigned(slot)>=slots)throw std::runtime_error("毛发材质槽无效");
      counts[slot]+=curve.num_segments();
      for(int k=0;k<curve.num_segments();++k,++index){
        const auto &a=p[curve.first_key+k],&b=p[curve.first_key+k+1];
        const auto t=normalized({b.x-a.x,b.y-a.y,b.z-a.z});
        auto component=[](float x){return static_cast<unsigned short>(int(x*32767));};
        data[index]={static_cast<unsigned short>(slot),component(t.x),component(t.y),component(t.z)};
        if(source)compact[index]=_mm_cvtsi128_si32(_mm_cvtps_ph(_mm_set_ps(0,0,source[c].y,source[c].x),0));
      }
    }
    faces.upload(data);uv.upload(compact);
  }
  void upload(ccl::Mesh &mesh,ccl::BVHOptiX &blas,size_t slots,bool use_uv){
    gas=blas.as_data;
    const size_t count=mesh.num_triangles();
    if(slots>65536)throw std::runtime_error("材质槽超出预览索引范围");
    const auto *attribute=mesh.attributes.find(ccl::ATTR_STD_VERTEX_NORMAL);
    const auto *normals=attribute?attribute->data<ccl::packed_normal>():nullptr;
    const auto &indices=mesh.get_triangles();
    const auto &materials=mesh.get_shader();const auto &smooth=mesh.get_smooth();
    std::vector<dfv_ray::Face> data(count);counts.resize(slots);
    auto normal=[&](int v){
      const unsigned p=normals[v].value;
      return static_cast<unsigned short>(((p>>8)&255)|((p>>16)&0xff00));
    };
    for(size_t i=0;i<count;++i){
      auto &f=data[i];
      if(unsigned(materials[i])>=slots)throw std::runtime_error("网格材质槽无效");
      f.slot=static_cast<unsigned short>(materials[i]);++counts[f.slot];
      if(normals&&smooth[i]){f.n0=normal(indices[3*i]);f.n1=normal(indices[3*i+1]);f.n2=normal(indices[3*i+2]);}
    }
    faces.upload(data);
    textured=use_uv;
    const auto *coords=mesh.attributes.find(ccl::ATTR_STD_UV);
    if(use_uv&&coords&&coords->element==ccl::ATTR_ELEMENT_CORNER){
      const auto *source=coords->data<ccl::float2>();
      std::vector<uint32_t> compact(count*3);
      for(size_t i=0;i<compact.size();++i){
        const auto a=source[i];
        compact[i]=_mm_cvtsi128_si32(_mm_cvtps_ph(_mm_set_ps(0,0,a.y,a.x),0));
      }
      uv.upload(compact);
    }
  }
};
struct Snapshot {
  Instances ias;
  Buffer meshes,materials;
  std::vector<OptixInstance> instances;
  std::vector<uint32_t> ids;
  std::vector<ir::Transform> placements;
  PoseSurface::Cages cages;
  PoseSurface::Groups groups;
  std::vector<uint32_t> palette;
  unsigned pose_id=0;
  std::vector<size_t> usage;
  std::unordered_map<uint64_t,std::shared_ptr<Attributes>> attributes;
  ir::Vec3 origin{};
  size_t triangles=0,segments=0,micro=0;
  bool crowds=false;
  uint64_t epoch=0;
};
struct Target {
  GLuint buffer=0,texture=0;
  CUgraphicsResource resource=nullptr;
  size_t pixels=0;
  void release(bool context){
    if(resource)cuGraphicsUnregisterResource(resource);
    if(context){glDeleteTextures(1,&texture);glDeleteBuffers(1,&buffer);}
    *this={};
  }
  void resize(size_t count){
    if(pixels==count)return;
    release(true);
    GLint old=0;glGetIntegerv(GL_TEXTURE_BUFFER_BINDING,&old);
    glGenBuffers(1,&buffer);glBindBuffer(GL_TEXTURE_BUFFER,buffer);
    glBufferData(GL_TEXTURE_BUFFER,count*16,nullptr,GL_DYNAMIC_COPY);
    glBindBuffer(GL_TEXTURE_BUFFER,old);
    glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_BUFFER,texture);
    glTexBuffer(GL_TEXTURE_BUFFER,GL_RGBA32UI,buffer);
    check(cuGraphicsGLRegisterBuffer(&resource,buffer,CU_GRAPHICS_REGISTER_FLAGS_WRITE_DISCARD));
    pixels=count;
  }
};
}
struct RayMaterials {
  Buffer paints,masks;
  unsigned count=0;
  bool translucent=false,cards=false;
};
struct RayViewport::State {
  Device *device=nullptr;
  CUstream draw=nullptr,build=nullptr;
  Pipeline pipeline;
  std::mutex mutex;
  std::shared_ptr<Snapshot> published,visible;
  std::vector<std::shared_ptr<Snapshot>> retired;
  std::atomic<bool> disabled=false;
  uint64_t synced=0;
  bool budget_logged=false;
  Buffer params;
  Target target;
  Instances moved;
  PoseGeometry pose;
  bool posing=false;
  bool moving=false;
  ~State(){
    if(draw)cuStreamDestroy(draw);
    if(build)cuStreamDestroy(build);
  }
};
RayViewport::RayViewport():state_(std::make_unique<State>()){}
RayViewport::~RayViewport(){release(false);}

// 在 Session 持有 scene->mutex 且设备同步成功时发布。快照内没有可变的 Cycles 节点。
void RayViewport::sync(ccl::Device &device,const CyclesAdapter &adapter,uint64_t epoch,Telemetry &log,
                       std::span<const uint32_t> actors,float strand_width){
  auto &s=*state_;
  if(s.disabled)return;
  if(s.device){
    if(!s.budget_logged&&s.device->dfv_preview_divisor){
      log.event("optix_queue_divisor",{uint64_t(s.device->dfv_preview_divisor),epoch});
      s.budget_logged=true;
    }
    std::vector<std::shared_ptr<Snapshot>> retired;
    {
      std::lock_guard lock(s.mutex);
      if(!s.retired.empty())retired.swap(s.retired);
    }
    // 回收与场景换代分开。即使相机一直静止，也不保留被替换的细分网格。
    if(!retired.empty()){
      ccl::CUDAContextScope scope(s.device);
      retired.clear();
    }
  }
  if(s.synced==epoch)return;
  s.synced=epoch;
  const double start=now();
  try{
    auto *gpu=dynamic_cast<Device*>(&device);
    if(!gpu||!gpu->context)throw std::runtime_error("没有可共享的 OptiX 上下文");
    ccl::CUDAContextScope scope(gpu);
    if(!s.device){
      s.device=gpu;
      check(cuStreamCreate(&s.build,CU_STREAM_NON_BLOCKING));
      check(cuStreamCreateWithPriority(&s.draw,CU_STREAM_NON_BLOCKING,-1));
      s.pipeline.init(gpu);s.params.reserve(sizeof(dfv_ray::Params));
      gpu->dfv_preview_active=true;
    }
    auto next=std::make_shared<Snapshot>();
    std::shared_ptr<Snapshot> previous;
    {
      std::lock_guard lock(s.mutex);
      previous=s.published;
    }
    const auto &scene=adapter.source_;
    auto input=material_input(scene);
    std::unordered_map<const ccl::Node*,unsigned> palette;
    for(size_t i=0;i<adapter.shaders_.size();++i)palette.emplace(adapter.shaders_[i],input.palette.at(i));
    next->usage.resize(input.materials.size());
    next->origin=adapter.render_origin_;next->epoch=epoch;
    next->placements.reserve(scene.instances.size());
    for(const auto &instance:scene.instances)next->placements.push_back(instance.transform);
    next->palette=input.palette;
    std::set<uint32_t> skinned(actors.begin(),actors.end());
    std::unordered_map<ccl::Object*,uint32_t> owners;
    for(uint32_t i=0;i<adapter.objects_.size();++i)
      for(auto *object:adapter.objects_[i])owners[object]=i;
    for(const auto &render:adapter.graft_renders_){
      const auto owner=std::find_if(render.parts.begin(),render.parts.end(),[](int i){return i>=0;});
      if(owner==render.parts.end())continue;
      owners[render.object]=uint32_t(*owner);
      if(!skinned.contains(*owner))continue;
      for(size_t j=0;j<render.parts.size();++j)
        if(render.parts[j]>=0&&render.visible[j])next->groups[*owner].push_back(render.parts[j]);
    }
    std::vector<dfv_ray::Mesh> meshes;
    std::vector<unsigned> slots,instance_flags;
    std::unordered_map<ccl::Geometry*,unsigned> shared;
    size_t bytes=0,shared_bytes=0,changed=0;
    for(auto *object:adapter.scene_.objects){
      if(!object->is_traceable()||!(object->visibility_for_tracing()&ccl::PATH_RAY_VISIBILITY_CAMERA))continue;
      auto *geometry=object->get_geometry();
      if(!geometry)continue;
      auto *mesh=geometry->is_mesh()?static_cast<ccl::Mesh*>(geometry):nullptr;
      auto *hair=geometry->is_hair()?static_cast<ccl::Hair*>(geometry):nullptr;
      if(hair&&hair->curve_shape!=ccl::CURVE_THICK)continue;
      const size_t count=hair?hair->num_segments():mesh?mesh->num_triangles():0;
      if(!count)continue;
      for(const auto &v:adapter.skin_views_)if(mesh&&v.object==object&&v.detail==mesh){
        const size_t faces=mesh->num_triangles();
        next->micro+=faces-std::min(faces,v.history_faces+size_t(v.base->num_triangles()));
      }
      auto *blas=static_cast<ccl::BVHOptiX*>(geometry->bvh.get());
      if(!blas||!blas->traversable_handle||!blas->as_data||!blas->dfv_revision)
        throw std::runtime_error("有未完成构建的可见网格");
      const auto owner=owners.find(object);
      const uint32_t id=owner==owners.end()?UINT32_MAX:owner->second;
      if(id<scene.instances.size()){
        const auto &o=scene.instances[id];
        if(o.prototype<0&&(skinned.contains(id)||(o.shell_source>=0&&skinned.contains(o.shell_source)))){
          auto &parts=next->groups[id];if(parts.empty())parts.push_back(id);
          for(auto part:parts)next->cages.try_emplace(part,scene.meshes[scene.instances[part].mesh].positions);
        }
      }
      if(id<scene.instances.size()&&scene.meshes[scene.instances[id].mesh].dynamic_palette)next->crowds=true;
      auto [it,fresh]=shared.try_emplace(geometry,unsigned(meshes.size()));
      if(fresh){
        const auto offset=slots.size();
        bool textured=false,alpha=false;
        for(auto *shader:geometry->get_used_shaders()){
          const auto found=palette.find(shader);
          unsigned index=found==palette.end()?0:found->second;
          const auto &paint=input.materials.at(index);
          textured|=paint.properties[2]>=0||paint.properties[3]>=0||paint.emission[3]>=0;
          alpha|=paint.color[3]<=0||paint.translucent();
          slots.push_back(index);
        }
        if(offset==slots.size())throw std::runtime_error("预览材质槽为空");
        auto &attr=next->attributes[blas->dfv_revision];
        if(previous){
          auto old=previous->attributes.find(blas->dfv_revision);
          if(old!=previous->attributes.end()&&old->second->textured==textured&&
             (!hair||old->second->strand_width==strand_width)&&
             old->second->counts.size()==slots.size()-offset)attr=old->second;
        }
        if(!attr){
          attr=std::make_shared<Attributes>();
          if(hair){
            attr->upload(*hair,*blas,slots.size()-offset,textured);
            attr->widen(gpu,s.build,*hair,strand_width);
          }
          else attr->upload(*mesh,*blas,slots.size()-offset,textured);
          ++changed;
        }
        for(size_t j=0;j<attr->counts.size();++j)next->usage[slots[offset+j]]+=attr->counts[j];
        bytes+=attr->faces.size+attr->uv.size+attr->wide_gas.size;
        if(!attr->wide_handle)shared_bytes+=blas->as_data->device_size;
        meshes.push_back({attr->faces.ptr,attr->uv.ptr,offset*sizeof(unsigned),
                          attr->wide_handle?0u:unsigned(hair?hair->curve_segment_offset:mesh->prim_offset),unsigned(count)});
        instance_flags.push_back(alpha?0u:OPTIX_INSTANCE_FLAG_DISABLE_ANYHIT);
      }
      auto &instance=next->instances.emplace_back();
      instance={};instance.instanceId=it->second;instance.visibilityMask=255;
      instance.sbtOffset=hair?1:0;
      instance.flags=instance_flags[it->second];
      const auto wide=hair?next->attributes.at(blas->dfv_revision)->wide_handle:0;
      instance.traversableHandle=wide?wide:blas->traversable_handle;
      if(geometry->is_instanced())std::memcpy(instance.transform,&object->get_tfm(),sizeof(instance.transform));
      else instance.transform[0]=instance.transform[5]=instance.transform[10]=1;
      next->ids.push_back(id);
      if(hair)next->segments+=count;
      else next->triangles+=count;
    }
    if(next->instances.empty()){
      std::lock_guard lock(s.mutex);if(!s.disabled)s.published=std::move(next);return;
    }
    next->materials.upload(slots);
    next->pose_id=unsigned(meshes.size());
    for(auto &mesh:meshes)mesh.slots+=next->materials.ptr;
    next->meshes.upload(meshes);
    next->ias.build(gpu,s.build,next->instances);
    check(cuStreamSynchronize(s.build));
    const auto &ias=next->ias;
    bytes+=ias.list.size+ias.output.size+ias.scratch.size+next->materials.size+next->meshes.size;
    if(!previous&&!next->cages.empty()){
      s.moved.list.reserve(ias.list.size+sizeof(OptixInstance));s.moved.output.reserve(ias.output.size);s.moved.scratch.reserve(ias.scratch.size);
    }
    // 只在首次同步计入固定工作区，呈现线程随后可独立扩展移动实例索引。
    if(!previous)log.event("optix_pose_reserved_bytes",
      {s.moved.list.size+s.moved.output.size+s.moved.scratch.size,epoch});
    if(!previous){
      // 路径状态在首次同步后才分配。Windows 下 CUDA 与整卡可用显存的读数有时相差数 GiB。
      size_t total=0,available=0;
      gpu->get_device_memory_info(total,available);
      log.event("optix_cuda_free_bytes",{available,epoch});
      char pci[32]{};
      if(cuDeviceGetPCIBusId&&cuDeviceGetPCIBusId(pci,sizeof(pci),gpu->cuDevice)==CUDA_SUCCESS){
        const auto memory=GpuMonitor(pci).memory();
        if(memory.total)gpu->dfv_preview_free=memory.free;
      }
      log.event("optix_initial_free_bytes",{std::min(available,gpu->dfv_preview_free),epoch});
    }
    log.event("optix_shared_gas_bytes",{shared_bytes,epoch});
    log.event("optix_preview_bytes",{bytes,epoch});
    log.event("optix_micro_triangles",{next->micro,epoch});
    if(next->segments)log.event("optix_strand_segments",{next->segments,epoch});
    log.event("optix_scene",{next->triangles,epoch,int(changed)},1000*(now()-start));
    std::lock_guard lock(s.mutex);if(!s.disabled)s.published=std::move(next);
  }catch(const std::exception &e){
    s.disabled=true;log.graphics("optix_preview_unavailable",e.what());
  }
}
void RayViewport::release(bool context){
  if(!state_)return;
  if(!state_->device){state_->disabled=false;state_->synced=0;return;}
  ccl::CUDAContextScope scope(state_->device);
  state_->device->dfv_preview_active=false;
  if(state_->draw)cuStreamSynchronize(state_->draw);
  if(state_->build)cuStreamSynchronize(state_->build);
  state_->target.release(context);state_=std::make_unique<State>();
}
bool RayViewport::unavailable()const{return state_->disabled;}
void RayViewport::disable(){
  auto &s=*state_;s.disabled=true;
  if(!s.device)return;
  ccl::CUDAContextScope scope(s.device);
  s.device->dfv_preview_active=false;
  if(s.draw)cuStreamSynchronize(s.draw);
  s.target.release(true);
  std::lock_guard lock(s.mutex);
  s.retired.clear();s.visible.reset();s.published.reset();
}
bool RayViewport::acquire(uint64_t min_epoch){
  auto &s=*state_;
  std::lock_guard lock(s.mutex);
  if(!s.published||s.published->epoch<min_epoch||s.disabled)return false;
  if(s.published!=s.visible){
    if(s.visible)s.retired.push_back(std::move(s.visible));
    s.visible=s.published;s.moving=s.posing=false;
  }
  return true;
}
uint64_t RayViewport::revision()const{return state_->visible?state_->visible->epoch:0;}
size_t RayViewport::triangles()const{return state_->visible?state_->visible->triangles+state_->visible->segments:0;}
size_t RayViewport::micro()const{return state_->visible?state_->visible->micro:0;}
size_t RayViewport::pose_bytes()const{return state_->pose.bytes();}
bool RayViewport::crowds()const{return state_->visible&&state_->visible->crowds;}
std::vector<size_t> RayViewport::usage()const{return state_->visible->usage;}
std::shared_ptr<RayMaterials> RayViewport::materials(const Prepared &input){
  auto &s=*state_;ccl::CUDAContextScope scope(s.device);
  // 准备贴图与绘制基础色可以同时进行，两个版本各自持有材质表和镂空掩码。
  std::shared_ptr<RayMaterials> result(new RayMaterials,[gpu=s.device](RayMaterials *p){
    ccl::CUDAContextScope scope(gpu);delete p;
  });
  std::map<int,int> layers;
  std::vector<dfv_ray::Material> paints;
  std::vector<unsigned char> masks;
  if(input.materials.size()>dfv_ray::material_limit)throw std::runtime_error("预览材质数量超出索引范围");
  for(const auto &m:input.materials){
    dfv_ray::Material out{{m.scale.x,m.scale.y},{m.offset.x,m.offset.y},m.color[3],-1};
    if(m.properties[1]<0)result->cards=true;
    else result->translucent|=m.translucent();
    auto mask=[&](int layer){
      if(layer<0)return -1;
      auto [it,added]=layers.emplace(layer,int(layers.size()));
      if(added){
        constexpr int n=dfv_ray::mask_side;
        const auto &image=input.textures.at(layer);
        for(int y=0;y<n;++y)for(int x=0;x<n;++x)masks.push_back(image.constScanLine(y)[4*x]);
      }
      return it->second;
    };
    static_assert(Prepared::side==dfv_ray::mask_side);
    out.mask=mask(int(m.properties[3]));
    out.transmission=m.properties[1];out.refraction=mask(int(m.emission[3]));
    if(out.refraction<0&&out.transmission>0)out.alpha*=1-out.transmission;
    paints.push_back(out);
  }
  result->paints.upload(paints);result->masks.upload(masks);result->count=unsigned(paints.size());
  return result;
}
bool RayViewport::move(std::span<const uint32_t> ids,const ir::Transform &delta,
                       std::span<const ir::Instance> placements,const Pose *pose){
  auto &s=*state_;
  if(!s.visible||s.disabled||(ids.empty()&&placements.empty()))return false;
  ccl::CUDAContextScope scope(s.device);
  const auto &snapshot=*s.visible;
  if(!placements.empty()&&placements.size()!=snapshot.placements.size())return false;
  auto instances=snapshot.instances;
  if(pose){
    if(!snapshot.groups.contains(pose->host)||pose->host>=placements.size()||
       !s.pose.surface.build(*pose,snapshot.cages,snapshot.groups,snapshot.palette,snapshot.origin))return false;
  }
  const bool guide=pose&&!s.pose.surface.triangles.empty();
  bool changed=false,found=ids.empty();
  bool have_host=false;
  for(size_t i=0;i<instances.size();++i){
    const auto id=snapshot.ids[i];
    if(pose){
      have_host|=id==pose->host;
      if(guide)instances[i].visibilityMask=!instances[i].sbtOffset&&s.pose.surface.replaced.contains(id)?2:1;
    }
    const bool selected=std::find(ids.begin(),ids.end(),id)!=ids.end();
    found|=selected;
    ir::Transform motion;
    if(!placements.empty()){
      if(id>=placements.size())continue;
      const auto &from=snapshot.placements[id],&to=placements[id].transform;
      if(from!=to){
        bool translated=true;
        for(int j=0;j<12;++j)if(j%4!=3&&from.value[j]!=to.value[j])translated=false;
        if(translated){
          for(int j:{3,7,11})motion.value[j]=to.value[j]-from.value[j];
        }else motion=to*ir::inverse(from);
      }
    }
    if(pose){
      const auto it=pose->preview.motion.find(id);
      if(it!=pose->preview.motion.end())motion=it->second*motion;
    }
    if(selected)motion=delta*motion;
    if(motion==ir::Transform{})continue;
    // 大比例角色的原点可能远离当前皮肤。纯平移直接在渲染坐标里加差值，
    // 避免从数万米的世界坐标中减回几毫米。
    auto linear=motion;
    for(int j:{3,7,11})linear.value[j]=0;
    if(linear==ir::Transform{}){
      for(int j:{3,7,11})instances[i].transform[j]+=motion.value[j];
      changed=true;continue;
    }
    ir::Transform world;auto &m=world.value;
    std::memcpy(m.data(),instances[i].transform,sizeof(instances[i].transform));
    m[3]+=snapshot.origin.x;m[7]+=snapshot.origin.y;m[11]+=snapshot.origin.z;
    world=motion*world;
    m[3]-=snapshot.origin.x;m[7]-=snapshot.origin.y;m[11]-=snapshot.origin.z;
    std::memcpy(instances[i].transform,m.data(),sizeof(instances[i].transform));
    changed=true;
  }
  if(!found||(pose&&!have_host))return false;
  if(pose&&(!s.pose.surface.follows.empty()||!s.pose.surface.strands.empty())){
    for(size_t i=0;i<instances.size();++i){
      const auto &follows=instances[i].sbtOffset&&s.pose.surface.strands.contains(snapshot.ids[i])?
        s.pose.surface.strands:s.pose.surface.follows;
      const auto it=follows.find(snapshot.ids[i]);
      if(it==follows.end()||it->second==ir::Transform{})continue;
      auto &m=instances[i].transform;
      ir::Transform placed;std::memcpy(placed.value.data(),m,sizeof(m));
      placed=it->second*placed;std::memcpy(m,placed.value.data(),sizeof(m));changed=true;
    }
  }
  if(guide){
    instances.push_back(s.pose.build(s.device,s.draw,snapshot.pose_id));
    changed=true;
  }
  if(changed)s.moved.build(s.device,s.draw,instances);
  s.moving=changed;s.posing=guide;
  // 调回原值时直接用原 IAS，仍需覆盖上一张移动画面。
  return true;
}
void RayViewport::reset_move(){state_->moving=state_->posing=false;}
unsigned RayViewport::trace(const CameraState &camera,int w,int h,const Lighting &light,const RayMaterials &material,float card_width){
  auto &s=*state_;const auto &scene=*s.visible;
  struct Submission {
    std::atomic<bool> &flag;
    explicit Submission(std::atomic<bool> &value):flag(value){flag=true;}
    ~Submission(){flag=false;}
  } submitting(s.device->dfv_preview_submitting);
  ccl::CUDAContextScope scope(s.device);
  if(material.count!=scene.usage.size())throw std::runtime_error("导航材质与几何版本不一致");
  dfv_ray::Params p{};
  p.card_width=card_width;
  p.layers=material.translucent||(material.cards&&card_width>0)?dfv_ray::max_layers:1;
  s.target.resize(size_t(w)*h*p.layers);
  p.root=s.moving?s.moved.root:scene.ias.root;p.meshes=scene.meshes.ptr;
  if(s.posing){
    p.pose_vertices=s.pose.points.ptr;p.pose_triangles=s.pose.faces.ptr;p.pose_id=scene.pose_id;
  }
  p.materials=material.paints.ptr;p.masks=material.masks.ptr;
  auto put=[](float *a,Vec3 b){a[0]=b.x;a[1]=b.y;a[2]=b.z;};
  const auto eye=camera.eye(),f=camera.forward(),r=camera.right_axis();
  const float extent=std::tan(.4f)/std::min(w,h);
  put(p.eye,{eye.x-scene.origin.x,eye.y-scene.origin.y,eye.z-scene.origin.z});
  put(p.right,r*(extent*w));put(p.up,cross(r,f)*(extent*h));put(p.forward,f);
  p.near_z=std::clamp(camera.distance*.003f,.000001f,.05f);
  if(!light.lights.empty()){
    const auto &l=light.lights.front();const auto &m=l.transform.value;
    if(l.kind==ir::LightKind::distant){p.lighting=2;put(p.light,normalized({m[2],m[6],m[10]}));}
    else {p.lighting=1;put(p.light,{m[3]-scene.origin.x,m[7]-scene.origin.y,m[11]-scene.origin.z});}
  }
  auto &resource=s.target.resource;
  check(cuGraphicsMapResources(1,&resource,s.draw));
  try{
    size_t bytes=0;CUdeviceptr output=0;
    check(cuGraphicsResourceGetMappedPointer(&output,&bytes,resource));p.output=output;
    if(bytes<size_t(w)*h*16*p.layers)throw std::runtime_error("预览缓冲区长度不足");
    check(cuMemcpyHtoDAsync(s.params.ptr,&p,sizeof(p),s.draw));
    check(optixLaunch(s.pipeline.handle,s.draw,s.params.ptr,sizeof(p),&s.pipeline.sbt,w,h,1));
  }catch(...){cuGraphicsUnmapResources(1,&resource,s.draw);throw;}
  check(cuGraphicsUnmapResources(1,&resource,s.draw));
  return s.target.texture;
}

}
