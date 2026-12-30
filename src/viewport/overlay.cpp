#include "viewport/overlay.h"
#include "runtime/geometry_key.h"
#include "runtime/conform.h"
#include "runtime/rigid_follow.h"
#include <set>

namespace dfv {
// 负的绘制索引已用于材质槽，局部面组从正整数的高端分配，和骨骼分开。
static int overlay_part(int key){return runtime::local_surface(key)?std::numeric_limits<int>::max()+key:key;}
static uint64_t overlay_key(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,size_t i){
  const auto &instance=scene.instances[i];const auto &mesh=scene.meshes[instance.mesh];runtime::GeometryKey key;key.points(mesh.positions);key.topology(mesh);
  for(const auto &face:mesh.triangles)key.add(uint64_t(face.material_slot));for(auto face:mesh.hidden_polygons)key.add(uint64_t(face));
  key.add(uint64_t(mesh.curves.size()));for(const auto &curve:mesh.curves){key.add(uint64_t(curve.material_slot));key.add(curve.uv.x);key.add(curve.uv.y);key.add(uint64_t(curve.vertices.size()));for(auto v:curve.vertices)key.add(uint64_t(v));}
  key.add(uint64_t(std::any_of(instance.materials.begin(),instance.materials.end(),[&](auto m){return m<scene.materials.size()&&scene.materials[m].cloud.has_value();})));
  if(i<regions.size())for(const auto *values:{&regions[i].detail,&regions[i].body,&regions[i].parents}){key.add(uint64_t(values->size()));for(auto v:*values)key.add(uint64_t(v));}
  if(i<regions.size())for(auto v:regions[i].surfaces)key.add(uint64_t(v));
  return key.value;
}
// 交互预览使用固定的三角形采样。选取遮罩始终使用完整的面、骨骼分区和发丝索引。
struct HoverOverlay::Geometry {
  struct Part {
    std::vector<uint32_t> indices;
    size_t triangles=0,lines=0;
    GLuint buffer=0;
    void draw(bool include_lines) {
      if(!triangles&&(!include_lines||!lines))return;
      if(!buffer){
        glGenBuffers(1,&buffer);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffer);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,indices.size()*sizeof(uint32_t),indices.data(),GL_STATIC_DRAW);
        std::vector<uint32_t>().swap(indices);
      }else glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffer);
      if(triangles)glDrawElements(GL_TRIANGLES,GLsizei(triangles*3),GL_UNSIGNED_INT,nullptr);
      if(include_lines&&lines)glDrawElements(GL_LINES,GLsizei(lines*2),GL_UNSIGNED_INT,reinterpret_cast<const void *>(triangles*3*sizeof(uint32_t)));
    }
  };
  struct ClayVertex {ir::Vec3 position;std::array<int8_t,4> normal;ir::Vec2 uv;float slot;};
  std::vector<uint32_t> clay_faces;
  GLsizei line_vertices=0;
  std::map<int,Part> parts;
  size_t triangle_count=0,source_faces=0,source_curves=0;
  bool volume=false,clay_dirty=true,exact_dirty=true,bounds_dirty=true;
  ir::Bounds bounds;
  GLuint clay_buffer=0,positions_buffer=0;
  ~Geometry(){
    if(clay_buffer)glDeleteBuffers(1,&clay_buffer);
    if(positions_buffer)glDeleteBuffers(1,&positions_buffer);
    for(auto &[id,part]:parts)if(part.buffer)glDeleteBuffers(1,&part.buffer);
  }
  void positions_changed(){clay_dirty=exact_dirty=bounds_dirty=true;}
  void prepare_clay(const ir::Mesh &mesh){
    if(clay_faces.empty()&&mesh.curves.empty())return;
    if(!clay_buffer)glGenBuffers(1,&clay_buffer);
    glBindBuffer(GL_ARRAY_BUFFER,clay_buffer);
    if(clay_dirty){
      std::vector<ClayVertex> vertices;vertices.reserve(clay_faces.size()*3);
      for(auto index:clay_faces){
        const auto &t=mesh.triangles[index];const auto &face=t.vertices;
        const auto a=mesh.positions[face[0]],b=mesh.positions[face[1]],c=mesh.positions[face[2]];
        const auto normal=normalized(cross({b.x-a.x,b.y-a.y,b.z-a.z},{c.x-a.x,c.y-a.y,c.z-a.z}));
        const std::array<int8_t,4> n{int8_t(127*normal.x),int8_t(127*normal.y),int8_t(127*normal.z),0};
        for(int j=0;j<3;++j)vertices.push_back({mesh.positions[face[j]],n,t.uv[j],float(t.material_slot)});
      }
      for(const auto &curve:mesh.curves){
        for(size_t i=1;i<curve.vertices.size();++i)
          for(auto j:{i-1,i})vertices.push_back({mesh.positions[curve.vertices[j]],{0,-127,0,0},curve.uv,float(curve.material_slot)});
      }
      line_vertices=GLsizei(vertices.size()-clay_faces.size()*3);
      glBufferData(GL_ARRAY_BUFFER,vertices.size()*sizeof(ClayVertex),vertices.data(),GL_STREAM_DRAW);clay_dirty=false;
    }
  }
  const ir::Bounds &local_bounds(const ir::Mesh &mesh){
    if(bounds_dirty){bounds={};for(auto p:mesh.positions)bounds.add(p);bounds_dirty=false;}
    return bounds;
  }
  void draw_clay(const ir::Mesh &mesh){
    if(clay_faces.empty()&&mesh.curves.empty())return;
    prepare_clay(mesh);
    glVertexPointer(3,GL_FLOAT,sizeof(ClayVertex),nullptr);
    glNormalPointer(GL_BYTE,sizeof(ClayVertex),reinterpret_cast<const void *>(offsetof(ClayVertex,normal)));
    glClientActiveTexture(GL_TEXTURE0);glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(3,GL_FLOAT,sizeof(ClayVertex),reinterpret_cast<const void *>(offsetof(ClayVertex,uv)));
    glEnableClientState(GL_NORMAL_ARRAY);glDrawArrays(GL_TRIANGLES,0,GLsizei(clay_faces.size()*3));
    if(line_vertices)glDrawArrays(GL_LINES,GLint(clay_faces.size()*3),line_vertices);
  }
  void draw_exact(const ir::Mesh &mesh,int part){
    if(!positions_buffer)glGenBuffers(1,&positions_buffer);
    glBindBuffer(GL_ARRAY_BUFFER,positions_buffer);
    if(exact_dirty){
      glBufferData(GL_ARRAY_BUFFER,mesh.positions.size()*sizeof(ir::Vec3),mesh.positions.data(),GL_DYNAMIC_DRAW);exact_dirty=false;
    }
    glVertexPointer(3,GL_FLOAT,sizeof(ir::Vec3),nullptr);glDisableClientState(GL_NORMAL_ARRAY);
    if(part==-1){if(!volume)for(auto &[id,group]:parts)if(id<-1)group.draw(false);}
    else if(auto it=parts.find(part);it!=parts.end()){glLineWidth(2);it->second.draw(true);}
  }
};
void HoverOverlay::draw_gizmo(const editor::GizmoShape &shape,int width,int height,int active,float dpi) {
  if(shape.lines.empty()) return;
  glPushAttrib(GL_ALL_ATTRIB_BITS);glUseProgram(0);glDisable(GL_TEXTURE_2D);glDisable(GL_LIGHTING);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
  glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();glOrtho(0,width,height,0,-1,1);glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
  const float colors[][3]={{1,.3f,.28f},{.38f,.9f,.38f},{.3f,.6f,1},{.88f,.9f,.94f}};
  for(const auto &plane:shape.planes) {const auto *c=colors[plane.handle-4];if(plane.handle==active) glColor4f(1,.86f,.2f,.55f);else glColor4f(c[0],c[1],c[2],.3f);glBegin(GL_QUADS);for(auto p:plane.corners) glVertex2f(p.x,p.y);glEnd();}
  for(int pass=0;pass<2;++pass) {
    glLineWidth((pass?2.5f:5.5f)*dpi);glBegin(GL_LINES);
    for(const auto &line:shape.lines) {
      if(!pass)glColor4f(.03f,.04f,.06f,.9f);
      else if(line.handle>=editor::first_rotation_arc){
        const auto *axis=colors[line.handle-editor::first_rotation_arc];
        if(line.handle==active)glColor4f(1,1,0,1);
        else glColor4f(.7f*axis[0]+.3f,.7f*axis[1]+.3f,.7f*axis[2]+.3f,1);
      }
      else if(line.handle==active)glColor4f(1,.86f,.2f,1);
      else {
        const auto *c=colors[line.handle>=4?line.handle-4:std::clamp(line.handle,0,3)];
        glColor4f(c[0],c[1],c[2],1);
      }
      glVertex2f(line.a.x,line.a.y);glVertex2f(line.b.x,line.b.y);
    }
    glEnd();
  }
  if(shape.rotation_center) {
    // 在旋转环之上绘制屏幕等大的轴心菱形；不占用任何手柄编号或命中区域。
    for(int pass=0;pass<2;++pass) {const float r=(pass?3.5f:5.5f)*dpi;const auto p=shape.center;
      if(pass) glColor4f(.95f,.96f,1,1);else glColor4f(.03f,.04f,.06f,1);
      glBegin(GL_QUADS);glVertex2f(p.x,p.y-r);glVertex2f(p.x+r,p.y);glVertex2f(p.x,p.y+r);glVertex2f(p.x-r,p.y);glEnd();}
  }
  glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);glPopAttrib();
}
static void pose_view(const CameraState &camera){
  const auto m=camera.matrix();const float view[]={m[0],m[1],-m[2],0,m[4],m[5],-m[6],0,m[8],m[9],-m[10],0,
    -(m[0]*m[3]+m[4]*m[7]+m[8]*m[11]),-(m[1]*m[3]+m[5]*m[7]+m[9]*m[11]),m[2]*m[3]+m[6]*m[7]+m[10]*m[11],1};
  glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadMatrixf(view);
}
void HoverOverlay::draw_handles(const CameraState &camera,int width,int height,
  const std::vector<std::pair<ir::Vec3,ir::Vec3>> &bones,ir::Vec3 goal){
  glPushAttrib(GL_ALL_ATTRIB_BITS);glUseProgram(0);glDisable(GL_TEXTURE_2D);glDisable(GL_LIGHTING);glDisable(GL_DEPTH_TEST);
  glMatrixMode(GL_PROJECTION);glPushMatrix();projection(camera,width,height);pose_view(camera);
  glLineWidth(3);glColor3f(1,.75f,.18f);glBegin(GL_LINES);
  for(const auto &[a,b]:bones){glVertex3f(a.x,a.y,a.z);glVertex3f(b.x,b.y,b.z);}glEnd();
  glPointSize(9);glColor3f(.25f,1,.45f);glBegin(GL_POINTS);glVertex3f(goal.x,goal.y,goal.z);glEnd();
  glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);glPopAttrib();
}
void HoverOverlay::draw_pose(const CameraState &camera,int width,int height,PreviewPaint paint,
  const ir::Mesh &proxy,const ir::Transform &world,const std::vector<uint32_t> &excluded,int actor) {
  glPushAttrib(GL_ALL_ATTRIB_BITS);glUseProgram(paint.program);glDisable(GL_TEXTURE_2D);glDisable(GL_LIGHTING);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);
  glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthMask(GL_TRUE);glClearColor(.055f,.065f,.08f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);
  glMatrixMode(GL_PROJECTION);glPushMatrix();projection(camera,width,height,&proxy,&world);pose_view(camera);
  GLint slots_location=-1,count_location=-1;
  if(paint.program){
    glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_BUFFER,paint.paints);
    glUniform1i(glGetUniformLocation(paint.program,"paints"),1);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D_ARRAY,paint.maps);
    glUniform1i(glGetUniformLocation(paint.program,"maps"),0);
    glUniform1f(glGetUniformLocation(paint.program,"card_width"),paint.hair.card_width());
    slots_location=glGetUniformLocation(paint.program,"slots[0]");
    count_location=glGetUniformLocation(paint.program,"count");
  }else{
    glEnable(GL_LIGHTING);glEnable(GL_LIGHT0);glEnable(GL_NORMALIZE);glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK,GL_AMBIENT_AND_DIFFUSE);glLightModeli(GL_LIGHT_MODEL_TWO_SIDE,GL_TRUE);
    const GLfloat ambient[]={.46f,.46f,.46f,1},diffuse[]={.52f,.52f,.52f,1},direction[]={.3f,-.5f,.8f,0};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT,ambient);glLightfv(GL_LIGHT0,GL_DIFFUSE,diffuse);glLightfv(GL_LIGHT0,GL_POSITION,direction);
  }
  auto tint=[&](uint32_t id){
    if(!scene_||id>=scene_->materials.size()){glColor3f(.5f,.5f,.5f);return;}
    const auto &m=scene_->materials[id];const auto c=m.base_color;
    glColor4f(c.x,c.y,c.z,m.opacity*(m.water?1.f:1-.96f*m.transmission));
  };
  auto paint_id=[&](uint32_t id){return id<paint.palette.size()?int(paint.palette[id]):-1;};
  auto resolve=[&](uint32_t slot){
    if(actor<0||size_t(actor)>=scene_->instances.size())return slot;
    const auto &ids=scene_->instances[actor].materials;
    return slot<ids.size()?ids[slot]:UINT32_MAX;
  };
  const bool alpha=scene_&&std::any_of(scene_->materials.begin(),scene_->materials.end(),[](const auto &m){
    return m.opacity<1||m.opacity_texture>=0||(!m.water&&m.transmission>0);
  });
  glLineWidth(std::clamp(paint.hair.width*.35f,1.f,8.f));
  auto draw=[&](){
    for(size_t i=0;i<geometry_.size();++i){
      if(!visible_[i]||std::find(excluded.begin(),excluded.end(),uint32_t(i))!=excluded.end())continue;
      const auto &materials=scene_->instances[i].materials;
      tint(materials.empty()?UINT32_MAX:materials.front());
      if(paint.program){
        std::array<GLint,256> ids;
        const auto count=std::min(ids.size(),materials.size());
        for(size_t j=0;j<count;++j)ids[j]=paint_id(materials[j]);
        glUniform1i(count_location,GLint(count));glUniform1iv(slots_location,GLsizei(count),ids.data());
      }
      draw_instance(i,true);
    }
    // 合并的群组已将材质号展平。单一骨骼代理仍保留实例的局部材质槽。
    if(paint.program)glUniform1i(count_location,-1);
    glBegin(GL_TRIANGLES);
    for(const auto &t:proxy.triangles) {
      const auto material=resolve(t.material_slot);
      tint(material);const float paint_index=float(paint_id(material));
      const ir::Vec3 p[]={world.point(proxy.positions[t.vertices[0]]),world.point(proxy.positions[t.vertices[1]]),world.point(proxy.positions[t.vertices[2]])};
      const auto a=p[0],b=p[1],c=p[2];
      const auto n=normalized(cross({b.x-a.x,b.y-a.y,b.z-a.z},{c.x-a.x,c.y-a.y,c.z-a.z}));
      glNormal3f(n.x,n.y,n.z);
      for(int j=0;j<3;++j){
        glTexCoord3f(t.uv[j].x,t.uv[j].y,paint_index);glVertex3f(p[j].x,p[j].y,p[j].z);
      }
    }
    glEnd();
    glNormal3f(0,-1,0);
    glBegin(GL_LINES);
    for(const auto &curve:proxy.curves){
      const auto id=resolve(curve.material_slot);
      tint(id);glTexCoord3f(curve.uv.x,curve.uv.y,float(paint_id(id)));
      for(size_t i=1;i<curve.vertices.size();++i)for(auto j:{i-1,i}){
        const auto p=world.point(proxy.positions[curve.vertices[j]]);
        glVertex3f(p.x,p.y,p.z);
      }
    }
    glEnd();
  };
  const auto pass=paint.program?glGetUniformLocation(paint.program,"transparent"):-1;
  if(paint.program)glUniform1i(pass,0);
  else if(alpha){glEnable(GL_ALPHA_TEST);glAlphaFunc(GL_GEQUAL,.998f);}
  draw();
  if(alpha){
    if(paint.program)glUniform1i(pass,1);
    else glAlphaFunc(GL_LESS,.998f);
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);
    draw();
  }
  glUseProgram(0);glDisable(GL_LIGHTING);
  glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);glPopAttrib();
}
void HoverOverlay::release() {
  crowd_layer_.reset();
  geometry_.clear();transforms_.clear();visible_.clear();identities_.clear();geometry_keys_.clear();follow_frames_.clear();sampled_instances_.clear();scene_=nullptr;
}
void HoverOverlay::update(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const std::vector<runtime::AttachmentPreview> *attachments) {
  auto previous=std::move(*this);*this=HoverOverlay{};geometry_builds_=previous.geometry_builds_;scene_=&scene;
  if(attachments)for(const auto &a:*attachments)sampled_instances_.insert(a.follower);
  const auto n=scene.instances.size();geometry_.resize(n);transforms_.resize(n);visible_.resize(n);identities_.resize(n);geometry_keys_.resize(n);
  std::map<std::string,size_t> by_id;
  for(size_t i=0;i<previous.identities_.size();++i)if(!previous.identities_[i].empty())by_id.emplace(previous.identities_[i],i);
  for(size_t i=0;i<n;++i){
    const auto &instance=scene.instances[i];transforms_[i]=instance.transform;visible_[i]=instance.visible;identities_[i]=instance.id;
    if(instance.prototype>=0)continue;
    geometry_keys_[i]=overlay_key(scene,regions,i);
    const auto found=by_id.find(instance.id);
    if(found!=by_id.end()&&previous.geometry_keys_[found->second]==geometry_keys_[i]&&previous.sampled_instances_.contains(uint32_t(found->second))==sampled_instances_.contains(uint32_t(i)))geometry_[i]=previous.geometry_[found->second];
    else rebuild(scene,regions,i);
  }
  for(size_t i=0;i<n;++i)if(scene.instances[i].prototype>=0)geometry_[i]=geometry_.at(scene.instances[i].prototype);
  glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
  for(size_t i=0;i<n;++i)if(visible_[i]&&geometry_[i]){
    const auto &mesh=scene.meshes[scene.instances[i].mesh];geometry_[i]->prepare_clay(mesh);geometry_[i]->local_bounds(mesh);
  }
  glPopClientAttrib();
}
void HoverOverlay::rebuild(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,size_t i) {
  ++geometry_builds_;auto &g=geometry_[i]=std::make_shared<Geometry>();
  const auto &instance=scene.instances[i];const auto &mesh=scene.meshes[instance.mesh];
  g->volume=std::any_of(instance.materials.begin(),instance.materials.end(),[&](auto m){return m<scene.materials.size()&&scene.materials[m].cloud.has_value();});
  g->source_faces=mesh.triangles.size();g->source_curves=mesh.curves.size();
  constexpr size_t max_clay_faces=40000;
  const size_t stride=sampled_instances_.contains(uint32_t(i))?std::max<size_t>(1,(mesh.triangles.size()+max_clay_faces-1)/max_clay_faces):1;
  for(size_t t=0;t<mesh.triangles.size();++t){
    const auto &face=mesh.triangles[t];if(!mesh.draws(face))continue;
    if(!g->volume&&g->triangle_count++%stride==0)g->clay_faces.push_back(uint32_t(t));
    auto append=[&](int id){auto &part=g->parts[id];part.indices.insert(part.indices.end(),face.vertices.begin(),face.vertices.end());++part.triangles;};
    append(-int(face.material_slot)-2);
    if(i<regions.size()){
      const int local=regions[i].surface(int(t));
      if(runtime::local_surface(local))append(overlay_part(local));
    }
    if(i>=regions.size()||t>=regions[i].detail.size())continue;
    const auto &region=regions[i];int joint=region.detail[t];
    for(size_t depth=0;joint>=0&&depth<=region.parents.size();++depth){
      append(joint);if(joint==region.body[t]||size_t(joint)>=region.parents.size())break;joint=region.parents[size_t(joint)];
    }
  }
  for(const auto &curve:mesh.curves){
    auto &part=g->parts[-int(curve.material_slot)-2];
    for(size_t v=1;v<curve.vertices.size();++v){part.indices.push_back(curve.vertices[v-1]);part.indices.push_back(curve.vertices[v]);++part.lines;}
  }
}
void HoverOverlay::apply(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const ir::Delta &delta) {
  scene_=&scene;std::set<uint32_t> changed,masks;
  for(const auto &edit:delta.meshes)changed.insert(edit.index);
  for(const auto &edit:delta.masks){changed.insert(edit.index);masks.insert(edit.index);}
  for(size_t i=0;i<scene.instances.size();++i){
    const auto &instance=scene.instances[i];if(instance.prototype>=0||!changed.contains(instance.mesh))continue;
    const auto &mesh=scene.meshes[instance.mesh];auto &g=geometry_[i];
    // 水面 LOD 可以在相同顶点数下更换连接关系。普通形变的 MeshEdit 只修改坐标。
    if(!g||masks.contains(instance.mesh)||g->source_faces!=mesh.triangles.size()||g->source_curves!=mesh.curves.size()||!mesh.water_foam.empty())rebuild(scene,regions,i);
    else g->positions_changed();
    geometry_keys_[i].reset();
  }
  for(size_t i=0;i<scene.instances.size();++i)if(scene.instances[i].prototype>=0)geometry_[i]=geometry_.at(scene.instances[i].prototype);
  for(const auto &e:delta.instances)transforms_.at(e.index)=e.transform;
  for(const auto &e:delta.visibility)visible_.at(e.index)=e.visible;
}
void HoverOverlay::prepare_indices(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const ir::Delta &delta) {
  const auto n=scene.instances.size();geometry_.resize(n);geometry_keys_.resize(n);transforms_.resize(n);visible_.resize(n);
  apply(scene,regions,delta);
}
void HoverOverlay::prepare_delta(const ir::Scene &scene,const std::vector<runtime::JointRegions> &regions,const ir::Delta &delta,const std::vector<runtime::AttachmentPreview> *attachments) {
  if(attachments)for(const auto &a:*attachments)sampled_instances_.insert(a.follower);
  const auto n=scene.instances.size();
  prepare_indices(scene,regions,delta);
  glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
  for(size_t i=0;i<n;++i)if(scene.instances[i].visible&&geometry_[i]){
    const auto &mesh=scene.meshes[scene.instances[i].mesh];geometry_[i]->prepare_clay(mesh);geometry_[i]->local_bounds(mesh);
  }
  glPopClientAttrib();
}
void HoverOverlay::follow_attachments(const ir::Scene &scene,const std::vector<runtime::AttachmentPreview> &attachments,bool pending) {
  for(const auto &a:attachments){
    auto &frame=follow_frames_[a.follower];const auto &source=scene.instances[a.source];
    if(!scene.instances[a.follower].visible&&!frame.reference.empty())continue;
    const auto relative=ir::inverse(scene.instances[a.follower].transform)*source.transform;
    const auto &vertices=scene.meshes[source.mesh].positions;
    std::vector<ir::Vec3> points;points.reserve(a.anchors.size());
    for(auto v:a.anchors)points.push_back(relative.point(vertices[v]));
    frame.offset={};
    if(!pending||frame.reference.empty()){frame.reference=std::move(points);continue;}
    if(points==frame.reference)continue;
    auto spread=[](const auto &samples){
      Vec3 center{};for(auto p:samples)center=center+Vec3{p.x,p.y,p.z};center=center*(1.f/float(samples.size()));
      double sum=0;for(auto p:samples){const auto d=Vec3{p.x,p.y,p.z}-center;sum+=double(d.x)*d.x+double(d.y)*d.y+double(d.z)*d.z;}return sum;
    };
    const double before=spread(frame.reference),after=spread(points);
    const float scale=before>0&&after>0?float(std::sqrt(after/before)):1.f;
    ir::Transform resize;resize.value[0]=resize.value[5]=resize.value[10]=scale;
    auto scaled=frame.reference;for(auto &p:scaled)p=resize.point(p);
    frame.offset=runtime::fit_rigid(scaled,points)*resize;
  }
}
void HoverOverlay::swap_delta(HoverOverlay &prepared,const ir::Scene &scene,const ir::Delta &delta) {
  scene_=&scene;
  std::set<uint32_t> changed;for(const auto &edit:delta.meshes)changed.insert(edit.index);
  for(const auto &edit:delta.masks)changed.insert(edit.index);
  for(size_t i=0;i<scene.instances.size();++i)if(changed.contains(scene.instances[i].mesh)){
    geometry_[i].swap(prepared.geometry_[i]);geometry_keys_[i].reset();
  }
  for(const auto &e:delta.instances)transforms_[e.index]=e.transform;
}
size_t HoverOverlay::triangle_count(int hovered,int joint) const {
  if(hovered<0||size_t(hovered)>=geometry_.size()||!geometry_[hovered])return 0;
  const auto &g=*geometry_[hovered];if(joint==-1)return g.triangle_count;
  auto it=g.parts.find(overlay_part(joint));return it==g.parts.end()?0:it->second.triangles;
}
size_t HoverOverlay::surface_count(size_t instance,size_t slot) const {
  if(instance>=geometry_.size()||!visible_[instance]||!geometry_[instance])return 0;
  const auto &parts=geometry_[instance]->parts;const auto it=parts.find(-int(slot)-2);
  return it==parts.end()?0:it->second.triangles+it->second.lines;
}
void HoverOverlay::draw(const CameraState &camera,int width,int height,int hovered,int joint,const std::vector<uint32_t> *members,const std::vector<std::pair<size_t,size_t>> *surfaces) {
  if(surfaces){if(surfaces->empty())return;hovered=int(surfaces->front().first);joint=-1;members=nullptr;}
  if(hovered<0||size_t(hovered)>=geometry_.size()||(!surfaces&&!members&&!visible_[size_t(hovered)])) return;
  if(joint!=-1&&!triangle_count(hovered,joint))return;
  glPushAttrib(GL_ALL_ATTRIB_BITS);glUseProgram(0);glDisable(GL_TEXTURE_2D);glDisable(GL_LIGHTING);glDisable(GL_CULL_FACE);
  glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();
  projection(camera,width,height);
  const auto m=camera.matrix();const float view[]={m[0],m[1],-m[2],0,m[4],m[5],-m[6],0,m[8],m[9],-m[10],0,
    -(m[0]*m[3]+m[4]*m[7]+m[8]*m[11]),-(m[1]*m[3]+m[5]*m[7]+m[9]*m[11]),m[2]*m[3]+m[6]*m[7]+m[10]*m[11],1};
  glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadMatrixf(view);
  glDepthMask(GL_FALSE);glStencilMask(0xff);glClearStencil(0);glClear(GL_STENCIL_BUFFER_BIT);glDisable(GL_DEPTH_TEST);glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);
  glEnable(GL_STENCIL_TEST);glStencilFunc(GL_ALWAYS,1,0xff);glStencilOp(GL_KEEP,GL_KEEP,GL_REPLACE);
  // 选区始终透过衣服和其他遮挡物显示；只绘制选中几何的遮罩并合成一次黄色，
  // 避免深度竞争，也避免前后表面及重叠三角形反复混色。
  if(surfaces){for(const auto &[i,slot]:*surfaces)if(surface_count(i,slot))draw_instance(i,false,-int(slot)-2);}
  else for(size_t i=0;i<geometry_.size();++i)if(visible_[i]){
    const bool selected=members?std::find(members->begin(),members->end(),uint32_t(i))!=members->end():i==size_t(hovered);
    if(selected)draw_instance(i,false,overlay_part(joint));
  }
  glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthMask(GL_FALSE);glDisable(GL_DEPTH_TEST);glStencilFunc(GL_EQUAL,1,0xff);glStencilOp(GL_KEEP,GL_KEEP,GL_KEEP);glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
  glColor4f(1.f,.88f,.32f,.22f);
  glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();glBegin(GL_QUADS);glVertex2f(-1,-1);glVertex2f(1,-1);glVertex2f(1,1);glVertex2f(-1,1);glEnd();
  glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);glPopAttrib();
}
// 使用光追预览的实际分辨率。只在相机或补点变化时重画深度，连续呈现复用透明纹理。
struct HoverOverlay::CrowdLayer {
  GLuint framebuffer=0,color=0,depth=0;
  int width=0,height=0;
  uint64_t view=0,source=0;
  ~CrowdLayer(){
    glDeleteFramebuffers(1,&framebuffer);glDeleteTextures(1,&color);glDeleteRenderbuffers(1,&depth);
  }
  void bind(int w,int h){
    if(!framebuffer){
      glGenFramebuffers(1,&framebuffer);glGenTextures(1,&color);glGenRenderbuffers(1,&depth);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,framebuffer);
    if(width==w&&height==h)return;
    glBindTexture(GL_TEXTURE_2D,color);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
    glBindRenderbuffer(GL_RENDERBUFFER,depth);
    glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,w,h);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);
    glBindRenderbuffer(GL_RENDERBUFFER,0);
    width=w;height=h;
  }
};
void HoverOverlay::draw_crowd(const CameraState &camera,int width,int height,int render_width,int render_height,
                              uint64_t source_epoch,std::span<const CrowdVertex> vertices) {
  if(vertices.empty()||!scene_)return;
  if(!crowd_layer_)crowd_layer_=std::make_shared<CrowdLayer>();
  auto &layer=*crowd_layer_;
  glPushAttrib(GL_ALL_ATTRIB_BITS);glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
  glUseProgram(0);glDisable(GL_TEXTURE_2D);glDisable(GL_LIGHTING);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);
  glMatrixMode(GL_PROJECTION);glPushMatrix();glMatrixMode(GL_MODELVIEW);glPushMatrix();
  if(layer.view!=camera.epoch||layer.source!=source_epoch||layer.width!=render_width||layer.height!=render_height){
    GLint target;glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&target);
    layer.bind(render_width,render_height);
    glViewport(0,0,render_width,render_height);
    glClearColor(0,0,0,0);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    draw_crowd_depth(camera,width,height,vertices);
    layer.view=camera.epoch;layer.source=source_epoch;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(target));glViewport(0,0,width,height);
  }
  glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
  glDisable(GL_DEPTH_TEST);glEnable(GL_BLEND);glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
  glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,layer.color);glColor4f(1,1,1,1);
  glBegin(GL_QUADS);
  glTexCoord2f(0,0);glVertex2f(-1,-1);glTexCoord2f(1,0);glVertex2f(1,-1);
  glTexCoord2f(1,1);glVertex2f(1,1);glTexCoord2f(0,1);glVertex2f(-1,1);
  glEnd();
  glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glPopClientAttrib();glPopAttrib();
}
// 场景颜色沿用光追画面，只用已有白模缓冲遮挡墙后、地面下的临时人物。
void HoverOverlay::draw_crowd_depth(const CameraState &camera,int width,int height,std::span<const CrowdVertex> vertices)const {
  const double z=std::max(.00001,camera.distance*.001);
  const double extent=z*std::tan(.4)/std::min(width,height);
  glMatrixMode(GL_PROJECTION);glLoadIdentity();
  glFrustum(-width*extent,width*extent,-height*extent,height*extent,z,z*1.e8);
  const auto m=camera.matrix();const float view[]={m[0],m[1],-m[2],0,m[4],m[5],-m[6],0,m[8],m[9],-m[10],0,
    -(m[0]*m[3]+m[4]*m[7]+m[8]*m[11]),-(m[1]*m[3]+m[5]*m[7]+m[9]*m[11]),m[2]*m[3]+m[6]*m[7]+m[10]*m[11],1};
  glMatrixMode(GL_MODELVIEW);glLoadMatrixf(view);
  glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);
  const auto to_view=ir::inverse(ir::Transform{m});
  for(size_t i=0;i<geometry_.size();++i){
    if(!visible_[i]||!geometry_[i]||geometry_[i]->volume)continue;
    const auto &mesh=scene_->meshes[scene_->instances[i].mesh];
    if(mesh.dynamic_palette)continue;
    const auto &b=geometry_[i]->local_bounds(mesh);
    if(b.empty)continue;
    // 大地图中多数物体不在当前画面里，跳过视锥外的深度绘制。
    const auto transform=to_view*transforms_[i];
    ir::Bounds box;
    for(float x:{b.minimum.x,b.maximum.x})for(float y:{b.minimum.y,b.maximum.y})for(float h:{b.minimum.z,b.maximum.z})
      box.add(transform.point({x,y,h}));
    const auto span=box.maximum.z*extent/z;
    if(box.maximum.z<z||box.minimum.x>width*span||box.maximum.x<-width*span||
       box.minimum.y>height*span||box.maximum.y<-height*span)continue;
    draw_instance(i,true);
  }
  glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
  glBindBuffer(GL_ARRAY_BUFFER,0);glEnableClientState(GL_VERTEX_ARRAY);glEnableClientState(GL_COLOR_ARRAY);
  glDisableClientState(GL_NORMAL_ARRAY);glDisableClientState(GL_TEXTURE_COORD_ARRAY);
  glVertexPointer(3,GL_FLOAT,sizeof(CrowdVertex),&vertices.front().position);
  glColorPointer(4,GL_UNSIGNED_BYTE,sizeof(CrowdVertex),vertices.front().color.data());
  glDrawArrays(GL_TRIANGLES,0,GLsizei(vertices.size()));
}
void HoverOverlay::draw_instance(size_t i,bool clay,int part) const {
  if(!geometry_[i])return;const auto &mesh=scene_->meshes[scene_->instances[i].mesh];
  const auto follow=follow_frames_.find(uint32_t(i));
  const auto transform=clay&&follow!=follow_frames_.end()?transforms_[i]*follow->second.offset:transforms_[i];
  const auto &m=transform.value;const float matrix[]={m[0],m[4],m[8],0,m[1],m[5],m[9],0,m[2],m[6],m[10],0,m[3],m[7],m[11],1};
  glPushMatrix();glMultMatrixf(matrix);glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
  glEnableClientState(GL_VERTEX_ARRAY);glDisableClientState(GL_COLOR_ARRAY);glDisableClientState(GL_TEXTURE_COORD_ARRAY);
  if(clay)geometry_[i]->draw_clay(mesh);else geometry_[i]->draw_exact(mesh,part);
  glPopClientAttrib();glPopMatrix();
}
void HoverOverlay::projection(const CameraState &camera,int width,int height,const ir::Mesh *proxy,const ir::Transform *world) const {
  const auto eye=camera.eye(),forward=camera.forward();double closest=1e30,farthest=0;bool crossing=false;
  auto add=[&](const ir::Bounds &b,const ir::Transform &transform){if(b.empty)return;double lo=1e30,hi=-1e30;
    for(float x:{b.minimum.x,b.maximum.x})for(float y:{b.minimum.y,b.maximum.y})for(float z:{b.minimum.z,b.maximum.z}) {
      const auto p=transform.point({x,y,z});const double d=(p.x-eye.x)*forward.x+(p.y-eye.y)*forward.y+(p.z-eye.z)*forward.z;lo=std::min(lo,d);hi=std::max(hi,d);
    }
    if(hi<=0)return;farthest=std::max(farthest,hi);if(lo<=0)crossing=true;else closest=std::min(closest,lo);
  };
  for(size_t i=0;i<geometry_.size();++i)if(visible_[i]&&geometry_[i]){
    auto &g=*geometry_[i];
    const auto follow=follow_frames_.find(uint32_t(i));
    add(g.local_bounds(scene_->meshes[scene_->instances[i].mesh]),proxy&&follow!=follow_frames_.end()?transforms_[i]*follow->second.offset:transforms_[i]);
  }
  if(proxy&&world){ir::Bounds b;for(auto p:proxy->positions)b.add(p);add(b,*world);}
  // 按实际几何收紧裁切范围，避免原来的极小 near / 极大 far 浪费深度精度。
  double near=closest<1e30?closest*.5:std::max(.00001,double(camera.distance)*.005);
  if(crossing)near=std::min(near,std::max(.00001,std::min(.01,double(camera.distance)*.005)));
  near=std::max(.00001,near);const double far=std::max(near*2,farthest*1.1);
  const double e=std::tan(.4)*near,x=e*std::max(1.,double(width)/height),y=e*std::max(1.,double(height)/width);glLoadIdentity();glFrustum(-x,x,-y,y,near,far);
}
}
