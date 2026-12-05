#include "runtime/ragdoll_ground.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace dfv::runtime {
namespace {
using Microsoft::WRL::ComPtr;
constexpr char shader_source[]=
#include "runtime/ragdoll_ground_shader.inl"
;
struct ComputeDevice {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  ComPtr<ID3D11ComputeShader> shader;
  std::mutex mutex;
  ComputeDevice(){
    const D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,&level,1,D3D11_SDK_VERSION,&device,nullptr,&context)))return;
    ComPtr<ID3DBlob> code;
    if(SUCCEEDED(D3DCompile(shader_source,sizeof(shader_source)-1,nullptr,nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,nullptr)))
      device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader);
  }
};
ComputeDevice &hardware(){static ComputeDevice device;return device;}
struct Vertex {ir::Vec3 point;uint32_t start,count,reference;};
struct Weight {uint32_t joint;float weight;};
struct Parameters {float world_z[4];uint32_t count,dual,reserved[2];};
static_assert(sizeof(Vertex)==24&&sizeof(Weight)==8&&sizeof(ComputeSkinJoint)==80&&sizeof(Parameters)==32);
}
struct RagdollGround::Impl {
  ComputeDevice &gpu=hardware();
  ComPtr<ID3D11ShaderResourceView> vertices,weights,bones;
  ComPtr<ID3D11Buffer> palette,constants,output,download;
  ComPtr<ID3D11UnorderedAccessView> result;
  UINT count=0,groups=0;
  HRESULT buffer(UINT bytes,UINT stride,UINT bind,const void *initial,ID3D11Buffer **dest){
    D3D11_BUFFER_DESC d{};d.ByteWidth=bytes;d.BindFlags=bind;d.StructureByteStride=stride;
    d.MiscFlags=stride?D3D11_RESOURCE_MISC_BUFFER_STRUCTURED:0;
    d.Usage=initial?D3D11_USAGE_IMMUTABLE:D3D11_USAGE_DEFAULT;
    D3D11_SUBRESOURCE_DATA data{initial};
    return gpu.device->CreateBuffer(&d,initial?&data:nullptr,dest);
  }
  bool input(UINT n,UINT stride,const void *data,ID3D11ShaderResourceView **view,ComPtr<ID3D11Buffer> &storage){
    return SUCCEEDED(buffer(n*stride,stride,D3D11_BIND_SHADER_RESOURCE,data,&storage))&&
      SUCCEEDED(gpu.device->CreateShaderResourceView(storage.Get(),nullptr,view));
  }
  bool prepare(const Skin &skin,const std::vector<ir::Vec3> &source){
    if(!gpu.shader||source.empty()||source.size()>128ull*D3D11_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION||source.size()!=skin.weights.size())return false;
    std::vector<Vertex> v;v.reserve(source.size());std::vector<Weight> w;
    for(size_t i=0;i<source.size();++i){
      const auto &p=source[i];const auto &entries=skin.weights[i];double total=0,largest=0;uint32_t ref=0;
      for(const auto &e:entries){total+=e.weight;if(e.weight>largest){largest=e.weight;ref=e.joint;}}
      v.push_back({{100*p.x,100*p.z,-100*p.y},uint32_t(w.size()),uint32_t(entries.size()),ref});
      for(const auto &e:entries)w.push_back({e.joint,float(e.weight/total)});
    }
    if(w.empty())w.push_back({});
    count=UINT(v.size());groups=(count+127)/128;
    ComPtr<ID3D11Buffer> vb,wb;
    if(!input(count,sizeof(Vertex),v.data(),&vertices,vb)||!input(UINT(w.size()),sizeof(Weight),w.data(),&weights,wb)||
       !input(UINT(skin.joints.size()),sizeof(ComputeSkinJoint),nullptr,&bones,palette)||
       FAILED(buffer(sizeof(Parameters),0,D3D11_BIND_CONSTANT_BUFFER,nullptr,&constants))||
       FAILED(buffer(groups*sizeof(float),sizeof(float),D3D11_BIND_UNORDERED_ACCESS,nullptr,&output))||
       FAILED(gpu.device->CreateUnorderedAccessView(output.Get(),nullptr,&result)))return false;
    D3D11_BUFFER_DESC stage{};stage.ByteWidth=groups*sizeof(float);stage.Usage=D3D11_USAGE_STAGING;stage.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    return SUCCEEDED(gpu.device->CreateBuffer(&stage,nullptr,&download));
  }
  std::optional<float> lowest(const Skin &skin,const std::vector<JointPose> &pose,const ir::Transform &world){
    const auto transforms=compute_skin_palette(skin,pose);
    Parameters params{};std::copy_n(world.value.begin()+8,4,params.world_z);params.count=count;params.dual=skin.method==SkinMethod::dual_quaternion;
    std::lock_guard lock(gpu.mutex);auto *ctx=gpu.context.Get();
    ctx->UpdateSubresource(palette.Get(),0,nullptr,transforms.data(),0,0);
    ctx->UpdateSubresource(constants.Get(),0,nullptr,&params,0,0);
    ID3D11ShaderResourceView *inputs[]={vertices.Get(),weights.Get(),bones.Get()};
    ctx->CSSetShader(gpu.shader.Get(),nullptr,0);ctx->CSSetShaderResources(0,3,inputs);
    ctx->CSSetConstantBuffers(0,1,constants.GetAddressOf());ctx->CSSetUnorderedAccessViews(0,1,result.GetAddressOf(),nullptr);
    ctx->Dispatch(groups,1,1);
    ctx->ClearState();ctx->CopyResource(download.Get(),output.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};if(FAILED(ctx->Map(download.Get(),0,D3D11_MAP_READ,0,&mapped)))return {};
    const auto *values=static_cast<const float *>(mapped.pData);
    const float low=*std::min_element(values,values+groups);ctx->Unmap(download.Get(),0);
    return std::isfinite(low)?std::optional(low):std::nullopt;
  }
};
RagdollGround::RagdollGround(const Skin &skin,const std::vector<ir::Vec3> &source):impl_(std::make_unique<Impl>()){
  if(!impl_->prepare(skin,source))impl_.reset();
}
RagdollGround::~RagdollGround()=default;
std::optional<float> RagdollGround::minimum(const Skin &skin,const std::vector<JointPose> &pose,const ir::Transform &world){
  if(!impl_)return {};
  auto low=impl_->lowest(skin,pose,world);if(!low)impl_.reset();return low;
}
}
