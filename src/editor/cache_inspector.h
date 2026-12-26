#pragma once
#include "runtime/view_cache.h"
#include <QString>
#include <functional>
class QWidget;
namespace dfv::editor {
QString cache_summary(const runtime::CacheSummary &info,size_t requested);
void show_cache_inspector(QWidget *parent,std::function<runtime::CacheSnapshot()> read);
}
