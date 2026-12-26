#pragma once
#include "editor/renderer.h"
#include <epoxy/wgl.h>
#include <cuew.h>
#include <QLocale>
#include <QPainter>
#include <condition_variable>
#if __has_include(<nvml.h>)
#include <nvml.h>
#endif

namespace dfv::editor {
// 只在用户打开面板时采样。NVML 可能等待驱动，不能阻塞呈现或 UI 线程。
class ViewportStats {
  struct Reading {
    size_t used=0,total=0,ram=0,ram_total=0;
    int load=-1;
  };
  std::mutex mutex_;
  std::condition_variable_any wake_;
  Reading latest_;
  bool enabled_=false;
  std::jthread sampler_;
  QImage panel_;
  static constexpr int width_=322,height_=235;
  double next_=0;
  float scale_=0;
  bool ready_=false;
  uint64_t epoch_=0;

  void sample(std::stop_token stop,std::string bus){
#if __has_include(<nvml.h>)
    // 序号在 CUDA 和 NVML 中可能不同。按视口选中的 OptiX 卡的 PCI 地址匹配。
    HMODULE lib=LoadLibraryExW(L"nvml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto symbol=[lib](const char *name){return lib?GetProcAddress(lib,name):nullptr;};
    auto init=reinterpret_cast<decltype(&nvmlInit_v2)>(symbol("nvmlInit_v2"));
    auto shutdown=reinterpret_cast<decltype(&nvmlShutdown)>(symbol("nvmlShutdown"));
    auto find=reinterpret_cast<decltype(&nvmlDeviceGetHandleByPciBusId_v2)>(symbol("nvmlDeviceGetHandleByPciBusId_v2"));
    auto usage=reinterpret_cast<decltype(&nvmlDeviceGetMemoryInfo)>(symbol("nvmlDeviceGetMemoryInfo"));
    auto load=reinterpret_cast<decltype(&nvmlDeviceGetUtilizationRates)>(symbol("nvmlDeviceGetUtilizationRates"));
    nvmlDevice_t card=nullptr;
    const bool initialized=!bus.empty()&&init&&shutdown&&find&&init()==NVML_SUCCESS;
    if(initialized&&find(bus.c_str(),&card)!=NVML_SUCCESS)card=nullptr;
#endif
    while(!stop.stop_requested()){
      std::unique_lock lock(mutex_);
      if(!wake_.wait(lock,stop,[&]{return enabled_;}))break;
      lock.unlock();
      Reading r;
      MEMORYSTATUSEX mem{};mem.dwLength=sizeof(mem);
      if(GlobalMemoryStatusEx(&mem)){r.ram_total=mem.ullTotalPhys;r.ram=r.ram_total-mem.ullAvailPhys;}
#if __has_include(<nvml.h>)
      nvmlMemory_t m{};nvmlUtilization_t u{};
      if(card&&usage&&usage(card,&m)==NVML_SUCCESS){r.used=m.used;r.total=m.total;}
      if(card&&load&&load(card,&u)==NVML_SUCCESS)r.load=int(u.gpu);
#endif
      lock.lock();latest_=r;
      wake_.wait_for(lock,stop,std::chrono::milliseconds(500),[&]{return !enabled_;});
    }
#if __has_include(<nvml.h>)
    if(initialized)shutdown();
    if(lib)FreeLibrary(lib);
#endif
  }
  static QString mib(size_t value){return QString::number(value/1048576.,'f',1)+" MiB";}
  static QString percent(size_t value,size_t total){return QString::number(100.*value/total,'f',1)+"%";}
  static QString ratio(size_t value,size_t total){
    if(!total)return QStringLiteral("不可用");
    return QStringLiteral("%1 / %2 GiB    %3").arg(value/1073741824.,0,'f',1).arg(total/1073741824.,0,'f',1).arg(percent(value,total));
  }
  void paint(RenderStatus &state,const runtime::CacheSummary &cache,float scale,bool ready){
    Reading r;{std::lock_guard lock(mutex_);r=latest_;}
    state.card_used_bytes=r.used;state.card_total_bytes=r.total;state.gpu_utilization=r.load;
    const auto total=r.total?r.total:cache.vram;
    panel_=QImage(qRound(width_*scale),qRound(height_*scale),QImage::Format_RGBA8888_Premultiplied);
    panel_.fill(Qt::transparent);
    QPainter p(&panel_);p.scale(scale,scale);p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);p.setBrush(QColor(17,23,30,225));p.drawRoundedRect(QRectF(0,0,width_,height_),7,7);
    QFont font(QStringLiteral("Microsoft YaHei UI"));
    font.setStyleStrategy(QFont::PreferAntialias);
    auto row=[&](int y,const QString &key,const QString &value,bool title=false){
      font.setPixelSize(title?14:13);font.setBold(title);p.setFont(font);
      const QColor accent(118,232,207);
      p.setPen(title?accent:QColor(187,202,218));p.drawText(13,y,key);
      p.setPen(title?accent:QColor(247,250,253));p.drawText(QRectF(8,y-17,301,22),Qt::AlignRight|Qt::AlignVCenter,value);
    };
    const QString waiting=QStringLiteral("更新中");
    auto frame=mib(state.frame_device_bytes);
    if(total)frame+="    "+percent(state.frame_device_bytes,total);
    row(23,QStringLiteral("当前帧显存 · 估算"),ready?frame:waiting,true);
    row(46,QStringLiteral("历史网格显存 · 估算"),ready?mib(state.history_device_bytes):waiting);
    row(68,QStringLiteral("视图缓存 · 内存"),mib(cache.bytes()));
    p.setPen(QColor(255,255,255,45));p.drawLine(13,80,309,80);
    row(100,QStringLiteral("整卡显存"),ratio(r.used,r.total));
    row(122,QStringLiteral("整卡 GPU 负载"),r.load<0?QStringLiteral("不可用"):QString::number(r.load)+"%");
    row(144,QStringLiteral("系统内存"),ratio(r.ram,r.ram_total));
    p.setPen(QColor(255,255,255,45));p.drawLine(13,156,309,156);
    const auto &a=state.adapter;
    QString range=QStringLiteral("未启用");
    if(a.micro_range_max>0){
      range=QString::number(a.micro_range_min,'g',4);
      if(a.micro_range_min!=a.micro_range_max)range+=QStringLiteral("–")+QString::number(a.micro_range_max,'g',4);
      range+=QStringLiteral("×");
      if(a.micro_pass)range+=QStringLiteral(" · 近处预览 %1").arg(a.micro_pass);
      else if(a.micro_budget_limited)range+=QStringLiteral(" · 受网格预算限制");
      else if(!a.micro_current_triangles)range+=QStringLiteral(" · 未新增细分");
    }
    const bool pending=state.skin_pending&&!(a.micro_pass&&ready);
    row(178,QStringLiteral("细节距离倍率"),pending?waiting:range);
    row(200,QStringLiteral("当前微观新增三角面"),pending?waiting:QLocale(QLocale::Chinese).toString(qulonglong(a.micro_current_triangles)));
    const auto ms=state.skin_build_ms+state.skin_commit_ms;
    row(222,QStringLiteral("上次微观准备与提交"),pending?waiting:ms>0?QString::number(ms,'f',1)+" ms":QStringLiteral("—"));
  }
public:
  void update(RenderStatus &state,const runtime::CacheSummary &cache,int device,double time,float dpi,bool ready){
    if(enabled_!=state.statistics_visible){
      {std::lock_guard lock(mutex_);enabled_=state.statistics_visible;latest_={};}
      next_=0;
      if(!sampler_.joinable()){
        char pci[32]{};
        if(!cuDeviceGetPCIBusId||cuDeviceGetPCIBusId(pci,sizeof(pci),device)!=CUDA_SUCCESS)pci[0]=0;
        sampler_=std::jthread([this,bus=std::string(pci)](std::stop_token stop){sample(stop,bus);});
      }
      wake_.notify_all();
    }
    if(!state.statistics_visible)return;
    const float scale=std::clamp(std::min({dpi,float(state.width-16)/width_,float(state.height-16)/height_}),.5f,4.f);
    if(time>=next_||ready!=ready_||scale_!=scale||(ready&&epoch_!=state.memory_epoch)){
      paint(state,cache,scale,ready);next_=time+.25;ready_=ready;scale_=scale;epoch_=state.memory_epoch;
    }
    draw(state.height);
  }
  void draw(int height)const{
    if(!enabled_||panel_.isNull())return;
    // 与视口的其他叠层共用兼容上下文。调试信息仅绘入后缓冲，不进入场景缩略图。
    GLint program=0;glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glPushAttrib(GL_ALL_ATTRIB_BITS);glPushClientAttrib(GL_CLIENT_PIXEL_STORE_BIT);
    glUseProgram(0);glDisable(GL_TEXTURE_2D);glDisable(GL_DEPTH_TEST);glDisable(GL_SCISSOR_TEST);glDisable(GL_ALPHA_TEST);
    glEnable(GL_BLEND);glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);glPixelStorei(GL_UNPACK_ALIGNMENT,4);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glWindowPos2i(8,height-8);glPixelZoom(1,-1);
    glDrawPixels(panel_.width(),panel_.height(),GL_RGBA,GL_UNSIGNED_BYTE,panel_.constBits());
    glPopClientAttrib();glPopAttrib();glUseProgram(program);
  }
};
}
