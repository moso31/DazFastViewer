#include "editor/weight_inspection.h"
#include "runtime/measurement_units.h"
#include <set>
#include <map>
#include <stdexcept>

namespace dfv::editor {
nlohmann::json weight_inspection_json(const runtime::WeightResult &result,const std::string &scale){
  if(!result.inspection||result.parts.size()!=result.inspection->parts.size())throw std::runtime_error("当前测量没有可查看的面片，请等待测量完成");
  using J=nlohmann::json;const auto &mesh=*result.inspection;
  J data={{"schema",1},{"label",result.object_label},{"height",runtime::measurement_height(result.height_cm,scale)},{"mass",runtime::measurement_mass(result.kg,scale)},{"coefficient",result.coefficient},{"liters",result.liters},{"groups",mesh.groups},{"positions",J::array()},{"faces",J::array()},{"parts",J::array()},{"notes",result.notes}};
  for(auto p:mesh.positions)data["positions"].push_back({p.x,p.y,p.z});
  for(const auto &f:mesh.faces)data["faces"].push_back({f.vertices[0],f.vertices[1],f.vertices[2],f.group,f.polygon});
  for(size_t i=0;i<result.parts.size();++i){const auto &part=result.parts[i];const auto &geometry=mesh.parts[i];J caps=J::array(),groups=J::array();
    std::map<uint32_t,std::set<uint32_t>> polygons;std::map<uint32_t,size_t> triangles;
    for(auto f:geometry.faces){const auto &face=mesh.faces.at(f);polygons[face.group].insert(face.polygon);++triangles[face.group];}
    for(const auto &[g,ids]:polygons)groups.push_back({{"id",g},{"name",g<mesh.groups.size()?mesh.groups[g]:"未命名"},{"polygons",ids.size()},{"triangles",triangles[g]}});
    for(const auto &face:geometry.caps){J vertices=J::array();for(auto p:face)vertices.push_back({p.x,p.y,p.z});caps.push_back(std::move(vertices));}
    data["parts"].push_back({{"label",part.label},{"mass",runtime::measurement_mass(part.kg,scale)},{"kg",part.kg},{"liters",part.liters},{"polygons",part.polygons},{"triangles",part.triangles},{"boundary_edges",part.boundary_edges},{"nonmanifold_edges",part.nonmanifold_edges},{"cap_triangles",part.cap_triangles},{"cap_winding_conflicts",part.cap_winding_conflicts},{"faces",geometry.faces},{"boundary",geometry.boundary},{"caps",caps},{"groups",groups}});
  }
  return data;
}
std::string weight_inspection_html(const runtime::WeightResult &result,const std::string &scale){
  static constexpr auto page=
#include "editor/weight_inspection_page.inl"
  ;
  // 阻止资产名称中的 HTML 结束标签终止 JSON script 元素。
  auto json=weight_inspection_json(result,scale).dump(-1,' ',true);for(size_t p=0;(p=json.find('<',p))!=std::string::npos;p+=6)json.replace(p,1,"\\u003c");
  std::string html=page;const auto marker=html.find("@@DATA@@");html.replace(marker,8,json);return html;
}
}
