#pragma once
#include "editor/document.h"
#include "runtime/weight.h"
#include <condition_variable>
#include <thread>

namespace dfv::editor {
bool growth_character(const Document &document,size_t target);
bool has_active_growth_genitalia(const Document &document,const Snapshot &snapshot,size_t host);
void normalize_object_extensions(const Document &document,Snapshot &snapshot);
bool updates_growth_morphs(const runtime::ObjectExtension &old,const runtime::ObjectExtension &next,bool apply_shape);
// scale_step 为仅按敏感度缩放的带符号步长；年龄编辑由实际年龄差计算。
std::vector<std::string> edit_growth(const Document &document,Snapshot &snapshot,size_t target,runtime::ObjectExtension next,bool apply_shape=true,double scale_step=0);
bool migrate_baby_decay(const Document &document,Snapshot &snapshot,size_t target);
void multiply_growth_scale(const Document &document,Snapshot &snapshot,size_t target,bool divide);
// 返回当前场景中所有可见且启用生长参数的角色 target 下标。
std::vector<size_t> global_growth_targets(const Document &document,const Snapshot &snapshot);
struct GlobalAgeEditResult {
  std::vector<size_t> edited;
  std::vector<std::pair<size_t,std::vector<std::string>>> missing;
};
// 对场景中所有可见且启用生长参数的角色同步增减年龄（+1 / -1）；保持原子性。
GlobalAgeEditResult edit_global_age(const Document &document,Snapshot &snapshot,double delta);
runtime::WeightResult measure_object(const Document &document,const Snapshot &snapshot,size_t target,std::optional<ir::Transform> world={},bool inspect=false);
// 返回的测量器在单个后台线程内复用网格拓扑。
using ObjectMeasurement=std::function<runtime::WeightResult(const Snapshot &,std::optional<ir::Transform>)>;
ObjectMeasurement make_object_measurement(std::shared_ptr<const Document> document,size_t target);
class MeasurementService {
public:
  struct Result {uint64_t serial=0;runtime::WeightResult weight;std::string error;};
private:
  struct Request {uint64_t serial=0;std::shared_ptr<const Document> document;Snapshot snapshot;size_t target=0;std::optional<ir::Transform> world;std::shared_ptr<const std::vector<ir::Vec3>> positions;};
  std::mutex mutex_;
  std::condition_variable_any ready_;
  Request pending_;
  Result result_;
  std::jthread worker_;
public:
  MeasurementService();
  ~MeasurementService();
  void request(uint64_t serial,std::shared_ptr<const Document> document,Snapshot snapshot,size_t target,std::optional<ir::Transform> world={},std::shared_ptr<const std::vector<ir::Vec3>> positions={});
  Result result();
};
}
