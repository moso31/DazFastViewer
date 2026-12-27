#pragma once
#include <windows.h>
#include <cstddef>
#if __has_include(<nvml.h>)
#include <nvml.h>
#endif

namespace dfv::editor {
// 在后台线程按 PCI 地址查询当前 OptiX 卡。CUDA 和 NVML 的卡序号可能不同。
class GpuMonitor {
#if __has_include(<nvml.h>)
  HMODULE lib_=LoadLibraryExW(L"nvml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
  FARPROC symbol(const char *name)const{return lib_?GetProcAddress(lib_,name):nullptr;}
  decltype(&nvmlShutdown) shutdown_=nullptr;
  decltype(&nvmlDeviceGetMemoryInfo) usage_=nullptr;
  decltype(&nvmlDeviceGetUtilizationRates) load_=nullptr;
  nvmlDevice_t card_=nullptr;
#endif
public:
  explicit GpuMonitor(const char *bus){
#if __has_include(<nvml.h>)
    auto init=reinterpret_cast<decltype(&nvmlInit_v2)>(symbol("nvmlInit_v2"));
    auto shutdown=reinterpret_cast<decltype(&nvmlShutdown)>(symbol("nvmlShutdown"));
    auto find=reinterpret_cast<decltype(&nvmlDeviceGetHandleByPciBusId_v2)>(symbol("nvmlDeviceGetHandleByPciBusId_v2"));
    if(!bus||!*bus||!init||!shutdown||!find||init()!=NVML_SUCCESS)return;
    shutdown_=shutdown;
    if(find(bus,&card_)!=NVML_SUCCESS)return;
    usage_=reinterpret_cast<decltype(usage_)>(symbol("nvmlDeviceGetMemoryInfo"));
    load_=reinterpret_cast<decltype(load_)>(symbol("nvmlDeviceGetUtilizationRates"));
#endif
  }
  GpuMonitor(const GpuMonitor &)=delete;
  GpuMonitor &operator=(const GpuMonitor &)=delete;
  ~GpuMonitor(){
#if __has_include(<nvml.h>)
    if(shutdown_)shutdown_();
    if(lib_)FreeLibrary(lib_);
#endif
  }
  struct Memory {size_t total=0,used=0,free=0;};
  Memory memory()const{
#if __has_include(<nvml.h>)
    nvmlMemory_t m{};
    if(usage_&&usage_(card_,&m)==NVML_SUCCESS)return {m.total,m.used,m.free};
#endif
    return {};
  }
  int utilization()const{
#if __has_include(<nvml.h>)
    nvmlUtilization_t u{};
    if(load_&&load_(card_,&u)==NVML_SUCCESS)return int(u.gpu);
#endif
    return -1;
  }
};
}
