#include "editor/material_panel.h"
#include "editor/parameter_widgets.h"
#include "editor/material_numeric_settings.h"
#include "editor/material_channel_info.h"
#include "editor/object_hierarchy.h"
#include "editor/folder_icon.h"
#include "editor/numeric_slider.h"
#include "editor/numeric_spinbox.h"
#include "editor/hdr_color_dialog.h"
#include <QTreeWidget>
#include <QHeaderView>
#include <QLineEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QSplitter>
#include <QScrollArea>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QApplication>
#include <QTimer>
#include <QSignalBlocker>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QImageReader>
#include <QPixmapCache>
#include <QPointer>
#include <QThreadPool>
#include <QDateTime>
#include <QPainter>
#include <set>
#include <deque>
#include <QElapsedTimer>

namespace dfv::editor {
namespace {
using J=nlohmann::json;using P=MaterialParameter;
class ParameterLabel final:public QLabel {
public:using QLabel::QLabel;
protected:void paintEvent(QPaintEvent *)override{QPainter painter(this);painter.setPen(palette().color(isEnabled()?QPalette::Active:QPalette::Disabled,QPalette::WindowText));painter.drawText(rect(),Qt::AlignVCenter,fontMetrics().elidedText(text(),Qt::ElideRight,width()));}
};
QString text(const std::string &s){return QString::fromUtf8(s.data(),qsizetype(s.size()));}
using hdr_color::linear;
using hdr_color::srgb;
void color_swatch(QPushButton *button,const J &value,bool mixed=false){
  hdr_color::swatch(button,value.get<hdr_color::Color>(),mixed);
}
std::string utf8(const QString &s){return s.toUtf8().toStdString();}
void thumbnail(QLabel *label,const QString &file){
  label->setFixedSize(30,30);label->setAlignment(Qt::AlignCenter);label->setObjectName("materialThumbnail");
  if(file.isEmpty()){label->setText(QStringLiteral("—"));return;}
  const auto key="material-thumbnail/"+file+"/"+QString::number(QFileInfo(file).lastModified().toMSecsSinceEpoch());QPixmap cached;
  if(QPixmapCache::find(key,&cached)){label->setPixmap(cached);return;}label->setText(QStringLiteral("…"));label->setToolTip(file);
  QPointer<QLabel> guard(label);
  QThreadPool::globalInstance()->start([guard,file,key]{QImageReader reader(file);reader.setAutoTransform(true);auto size=reader.size();if(size.isValid())reader.setScaledSize(size.scaled(30,30,Qt::KeepAspectRatio));auto image=reader.read();
    QMetaObject::invokeMethod(qApp,[guard,key,image]{if(!image.isNull()){auto pixmap=QPixmap::fromImage(image).scaled(30,30,Qt::KeepAspectRatio,Qt::SmoothTransformation);QPixmapCache::insert(key,pixmap);if(guard)guard->setPixmap(pixmap);}else if(guard){guard->setText(QStringLiteral("?"));guard->setToolTip(guard->toolTip()+QStringLiteral("\n无法读取缩略图"));}},Qt::QueuedConnection);
  });
}
}
#include "editor/material_selection_sets.inl"
#include "editor/material_panel_uv.inl"
MaterialPanel::MaterialPanel(QWidget *parent):QWidget(parent){
  auto *binding=parameter_widgets::context(this);
  binding->read=[this](const std::string &key,const runtime::ParameterSettings &defaults){
    if(!document_||!snapshot_)return defaults;const auto selected=surfaces();if(selected.empty())return defaults;
    const auto s=selected.front();const auto &scene=document_->loaded.scene;const auto &i=scene.instances.at(s.instance);
    if(auto o=snapshot_->parameter_settings.find(i.id);o!=snapshot_->parameter_settings.end())if(auto p=o->second.find("material/"+scene.meshes.at(i.mesh).material_slots.at(s.slot)+"/"+key);p!=o->second.end())return p->second;return defaults;
  };
  binding->edit=[this](const std::string &key,const runtime::ParameterSettings &value,const std::function<void()> &apply){
    if(!document_||!snapshot_)return;auto change=[&]{const auto &scene=document_->loaded.scene;for(auto s:surfaces()){const auto &i=scene.instances.at(s.instance);snapshot_->parameter_settings[i.id]["material/"+scene.meshes.at(i.mesh).material_slots.at(s.slot)+"/"+key]=value;}apply();};
    if(edit_requested)edit_requested(QStringLiteral("修改材质参数范围与精度"),change);else change();
  };
  setObjectName("MaterialPanel");auto *layout=new QVBoxLayout(this);layout->setContentsMargins(4,4,4,4);
  auto *toolbar=new QHBoxLayout;scope_=new QComboBox;scope_->setObjectName("materialScope");scope_->addItems({QStringLiteral("所选角色 / 对象"),QStringLiteral("全部场景对象")});toolbar->addWidget(scope_);
  auto *reset_all=new QPushButton(QStringLiteral("还原所选材质"));reset_all->setToolTip(QStringLiteral("还原至加载场景或最近应用的材质预设"));toolbar->addWidget(reset_all);toolbar->addStretch();layout->addLayout(toolbar);
  auto *preset=new QPushButton(QStringLiteral("应用材质 / Shader 预设…"));layout->addWidget(preset);connect(preset,&QPushButton::clicked,this,[this]{const auto selected=surfaces();if(selected.empty()||!preset_requested)return;auto file=QFileDialog::getOpenFileName(this,QStringLiteral("应用到所选表面"),{},QStringLiteral("DAZ 材质预设 (*.duf *.djl)"));if(!file.isEmpty())preset_requested(std::filesystem::path(file.toStdWString()),selected);});
  auto *splitter=new QSplitter(Qt::Horizontal);splitter->setObjectName("materialSplitter");splitter->setChildrenCollapsible(false);layout->addWidget(splitter,1);
  tree_=new QTreeWidget;tree_->setObjectName("materialSurfaces");tree_->setHeaderLabel(QStringLiteral("对象与子材质"));tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);tree_->setMinimumWidth(100);tree_->setTextElideMode(Qt::ElideMiddle);splitter->addWidget(tree_);
  tree_->setIndentation(14);tree_->setMouseTracking(true);
  auto *right=new QWidget;auto *details=new QVBoxLayout(right);details->setContentsMargins(3,0,0,0);
  heading_=new QLabel(QStringLiteral("选择左侧子材质查看参数"));heading_->setWordWrap(true);details->addWidget(heading_);
  auto *filter_row=new QHBoxLayout;search_=new QLineEdit;search_->setObjectName("materialSearch");search_->setPlaceholderText(QStringLiteral("搜索属性 / DAZ 参数名"));search_->setClearButtonEnabled(true);filter_row->addWidget(search_);
  modified_=new QCheckBox(QStringLiteral("已修改"));modified_->setObjectName("materialModifiedOnly");filter_row->addWidget(modified_);details->addLayout(filter_row);
  properties_=new QScrollArea;properties_->setWidgetResizable(true);properties_->setMinimumWidth(310);details->addWidget(properties_,1);splitter->addWidget(right);splitter->setStretchFactor(1,1);splitter->setSizes({165,380});
  status_=new QLabel;status_->setWordWrap(true);layout->addWidget(status_);
  connect(properties_->verticalScrollBar(),&QScrollBar::valueChanged,this,[this](int value){if(!restoring_scroll_)scroll_position_=value;});
  tree_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tree_,&QWidget::customContextMenuRequested,this,[this](const QPoint &point){
    auto *item=tree_->itemAt(point);if(!item||(!item->data(0,Qt::UserRole+1).isValid()&&!item->data(0,Qt::UserRole+3).isValid())||!document_||!snapshot_)return;
    if(!item->isSelected())tree_->setCurrentItem(item,0,QItemSelectionModel::ClearAndSelect);
    QMenu menu(this);auto *copy=menu.addAction(QStringLiteral("复制材质"));copy->setObjectName("CopyMaterial");copy->setEnabled(item->data(0,Qt::UserRole+1).isValid());
    auto *paste=menu.addAction(QStringLiteral("粘贴材质"));paste->setObjectName("PasteMaterial");paste->setEnabled(!clipboard_.is_null()&&bool(paste_requested));
    auto *action=menu.exec(tree_->viewport()->mapToGlobal(point));
    if(action==copy){try{const auto instance=size_t(item->data(0,Qt::UserRole).toULongLong());clipboard_=copy_material(document_->loaded.scene,snapshot_->material_overrides,{instance,size_t(item->data(0,Qt::UserRole+1).toULongLong())});auto textures=document_->loaded.scene.textures;const auto uv=daz::material_uv_set(read_copied_material(clipboard_,textures));if(!uv.uri.empty())if(auto archive=material_archive(*document_,{instance,size_t(item->data(0,Qt::UserRole+1).toULongLong())},uv.owner))clipboard_["source_archive"]=archive->json();status_->setText(QStringLiteral("已复制材质：")+item->text(0));}catch(const std::exception &e){status_->setText(text(e.what()));}}
    else if(action==paste)paste_requested(clipboard_,surfaces());
  });
  connect(tree_,&QTreeWidget::itemSelectionChanged,this,[this]{wheel_selected_.clear();rebuild_properties();});
  connect(scope_,&QComboBox::currentIndexChanged,this,[this]{rebuild_tree();});
  connect(search_,&QLineEdit::textChanged,this,[this]{filter();});connect(modified_,&QCheckBox::toggled,this,[this]{filter();});
  connect(reset_all,&QPushButton::clicked,this,[this]{reset({});});
  qApp->installEventFilter(this);
}
void MaterialPanel::clear_hover(){hovered_.clear();if(hovered)hovered({});}
bool MaterialPanel::eventFilter(QObject *object,QEvent *event){
  const auto *widget=qobject_cast<QWidget *>(object);
  if(widget&&widget->window()->property("parameterSettingsPopup").toBool())return false;
  const bool owned=widget&&(widget==this||isAncestorOf(widget));
  if((event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick)&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton&&!wheel_selected_.isEmpty()&&object->property("materialWheelRow").toString().isEmpty()){
    const auto point=static_cast<QMouseEvent *>(event)->globalPosition().toPoint();const auto *under=childAt(mapFromGlobal(point));
    if(!owned||!under||under->property("materialWheelRow").toString()!=wheel_selected_){wheel_selected_.clear();filter();}
  }
  if(!owned)return false;
  if(event->type()==QEvent::Wheel)if(auto *w=qobject_cast<QWidget *>(object);w&&w->parentWidget()&&w->parentWidget()->objectName()=="materialSourceChannels"){auto *e=static_cast<QWheelEvent *>(event);QWheelEvent forward(properties_->viewport()->mapFromGlobal(e->globalPosition()),e->globalPosition(),e->pixelDelta(),e->angleDelta(),e->buttons(),e->modifiers(),e->phase(),e->inverted());QApplication::sendEvent(properties_->viewport(),&forward);return true;}
  if(object==this&&event->type()==QEvent::Hide){clear_hover();hover_suppressed_.clear();wheel_selected_.clear();filter();}
  if(object==tree_->viewport()){
    if(event->type()==QEvent::Leave){clear_hover();hover_suppressed_.clear();}
    if(event->type()==QEvent::MouseMove){auto *item=tree_->itemAt(static_cast<QMouseEvent *>(event)->position().toPoint());const auto key=item?item->data(0,Qt::UserRole+2).toString():QString{};
      if(key!=hover_suppressed_)hover_suppressed_.clear();if(key!=hovered_){clear_hover();hovered_=key;if(item&&key!=hover_suppressed_){if(hovered)hovered(item_surfaces(item));}}
    }
    if(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick){auto *item=tree_->itemAt(static_cast<QMouseEvent *>(event)->position().toPoint());hover_suppressed_=item?item->data(0,Qt::UserRole+2).toString():QString{};clear_hover();hovered_=hover_suppressed_;
      auto *mouse=static_cast<QMouseEvent *>(event);if(item&&item->data(0,Qt::UserRole+3).isValid()&&mouse->button()==Qt::LeftButton&&mouse->position().x()>=tree_->visualItemRect(item).left()){
        if(event->type()==QEvent::MouseButtonPress)choose_selection_set(item,mouse->modifiers().testFlag(Qt::ControlModifier));return true;
      }}
  }else if(const auto id=object->property("materialWheelRow").toString();!id.isEmpty()){
    if(event->type()==QEvent::Hide&&!restoring_scroll_&&wheel_selected_==id){wheel_selected_.clear();filter();}
    if((event->type()==QEvent::MouseButtonPress||event->type()==QEvent::MouseButtonDblClick)&&static_cast<QMouseEvent *>(event)->button()==Qt::LeftButton){wheel_selected_=id;filter();}
    if(event->type()==QEvent::Wheel&&wheel_selected_!=id){auto *wheel=static_cast<QWheelEvent *>(event);QWheelEvent forwarded(properties_->viewport()->mapFromGlobal(wheel->globalPosition().toPoint()),wheel->globalPosition(),wheel->pixelDelta(),wheel->angleDelta(),wheel->buttons(),wheel->modifiers(),wheel->phase(),wheel->inverted(),wheel->source());QApplication::sendEvent(properties_->viewport(),&forwarded);return true;}
  }
  return QWidget::eventFilter(object,event);
}
void MaterialPanel::bind(std::shared_ptr<const Document> document,Snapshot *snapshot,int target,const std::string &group,std::vector<size_t> targets,std::vector<std::string> groups){
  if(target>=0)targets.push_back(size_t(target));if(!group.empty())groups.push_back(group);
  auto unique=[](auto &values){std::sort(values.begin(),values.end());values.erase(std::unique(values.begin(),values.end()),values.end());};unique(targets);unique(groups);
  if(document_==document&&snapshot_==snapshot&&target_==target&&group_==group&&targets_==targets&&groups_==groups)return;
  if(targets_!=targets||groups_!=groups){QSignalBlocker block(tree_);tree_->clearSelection();}
  document_=std::move(document);snapshot_=snapshot;target_=target;group_=group;targets_=std::move(targets);groups_=std::move(groups);rebuild_tree();
}
std::vector<MaterialPanel::Surface> MaterialPanel::surfaces() const{
  if(surface_cache_)return *surface_cache_;
  std::set<std::pair<size_t,size_t>> selected;
  for(auto *item:tree_->selectedItems())for(auto surface:item_surfaces(item))selected.emplace(surface.instance,surface.slot);
  std::vector<Surface> result;for(auto [i,s]:selected)result.push_back({i,s});surface_cache_=result;return result;
}
void MaterialPanel::rebuild_tree(){
  surface_cache_.reset();
  QElapsedTimer elapsed;elapsed.start();
  clear_hover();hover_suppressed_.clear();wheel_selected_.clear();
  // 使用稳定身份恢复选中项，切换骨骼不会改变当前表面。
  std::set<QString> selected,expanded;for(QTreeWidgetItemIterator it(tree_);*it;++it){if((*it)->isSelected())selected.insert((*it)->data(0,Qt::UserRole+2).toString());if((*it)->isExpanded())expanded.insert((*it)->data(0,Qt::UserRole+2).toString());}
  QSignalBlocker blocker(tree_);tree_->setUpdatesEnabled(false);tree_->clear();
  if(!document_||!snapshot_){tree_->setUpdatesEnabled(true);rebuild_properties();return;}const auto &d=*document_;const auto &scene=d.loaded.scene;
  ObjectHierarchy hierarchy(d);
  std::set<std::string> focus(groups_.begin(),groups_.end());
  for(auto target:targets_)if(target<hierarchy.targets.size()){
    size_t host=target;try{host=attachment_host(d,host);}catch(const std::exception &){}
    focus.insert(hierarchy.targets[host]);
  }
  // 父对象与子对象同时选中时，只保留最外层根，避免拆散同一材质树。
  const auto roots=focus;for(const auto &id:roots)for(const auto &root:roots)if(id!=root&&hierarchy.contains(root,id)){focus.erase(id);break;}
  std::map<size_t,size_t> targets;for(size_t t=0;t<d.catalog.targets.size();++t)targets[d.catalog.targets[t].instance]=t;
  std::set<std::string> represented=hierarchy.groups;for(const auto &id:hierarchy.instances)represented.insert(id);
  std::map<std::string,QTreeWidgetItem *> families;
  std::set<std::string> building;
  std::function<QTreeWidgetItem *(const std::string &)> family=[&](const std::string &id)->QTreeWidgetItem * {
    if(auto f=families.find(id);f!=families.end())return f->second;
    if(!building.insert(id).second)return nullptr;
    QTreeWidgetItem *parent=nullptr;auto p=hierarchy.parents[id];std::set<std::string> seen{id};
    if(scope_->currentIndex()!=0||!focus.contains(id))while(!p.empty()&&seen.insert(p).second){if(represented.contains(p)){parent=family(p);break;}p=hierarchy.parents[p];}
    auto *item=parent?new QTreeWidgetItem(parent):new QTreeWidgetItem(tree_);item->setText(0,text(hierarchy.labels[id].empty()?id:hierarchy.labels[id]));
    item->setData(0,Qt::UserRole+2,"family/"+text(id));item->setToolTip(0,text(id));item->setExpanded(true);families[id]=item;building.erase(id);return item;
  };
  QTreeWidgetItem *first=nullptr;
  for(size_t i=0;i<scene.instances.size();++i){const auto &instance=scene.instances[i];if(instance.materials.empty()||water::find(document_->waters,instance.id)||!city::material_entry(document_->cities,instance.id))continue;
    auto target=targets.find(i);const auto &node=hierarchy.instances[i];
    if(scope_->currentIndex()==0&&!focus.empty()&&std::none_of(focus.begin(),focus.end(),[&](const auto &root){return hierarchy.contains(root,node);}))continue;
    auto *parent=family(node);
    auto label=target==targets.end()?text(instance.instance_label.empty()?instance.id:instance.instance_label):text(d.catalog.targets[target->second].label);
    label=QStringLiteral("自身 · ")+label;
    if(instance.graft_source>=0)label=QStringLiteral("GeoGraft · ")+label;
    auto *object=parent?new QTreeWidgetItem(parent,{label}):new QTreeWidgetItem(tree_,{label});object->setData(0,Qt::UserRole+2,"object/"+text(instance.id));object->setToolTip(0,text(instance.id));
    const auto &slots=scene.meshes.at(instance.mesh).material_slots;
    add_selection_sets(object,i);
    for(size_t slot=0;slot<instance.materials.size();++slot){auto *surface=new QTreeWidgetItem(object,{text(slots.at(slot))});surface->setData(0,Qt::UserRole,qulonglong(i));surface->setData(0,Qt::UserRole+1,qulonglong(slot));surface->setData(0,Qt::UserRole+2,text(instance.id)+"\n"+text(slots[slot]));surface->setToolTip(0,text(scene.materials.at(instance.materials[slot]).id));
      if(!first||(target!=targets.end()&&int(target->second)==target_&&slot==0))first=surface;
    }
    object->setExpanded(expanded.contains(object->data(0,Qt::UserRole+2).toString())||(target!=targets.end()&&std::binary_search(targets_.begin(),targets_.end(),target->second)));
  }
  bool restored=false;for(QTreeWidgetItemIterator it(tree_);*it;++it){const auto key=(*it)->data(0,Qt::UserRole+2).toString();if(expanded.contains(key))(*it)->setExpanded(true);if(selected.contains(key)){(*it)->setSelected(true);restored=true;}}
  if(!restored&&scope_->currentIndex()==0)for(const auto &root:focus)if(families.contains(root)){
    auto *item=families.at(root);if(!restored)tree_->setCurrentItem(item,0,QItemSelectionModel::NoUpdate);item->setSelected(true);restored=true;
  }
  if(!restored&&first){tree_->setCurrentItem(first);first->parent()->setExpanded(true);}tree_->setUpdatesEnabled(true);rebuild_properties();setProperty("lastBindMilliseconds",double(elapsed.nsecsElapsed())/1e6);
}
J MaterialPanel::value(Surface s,const P &p)const{auto textures=document_->loaded.scene.textures;auto m=effective_material(document_->loaded.scene,snapshot_->material_overrides,s.instance,s.slot,textures);return material_value(m,textures,p);}
std::vector<std::pair<std::string,std::string>> MaterialPanel::selection_ids() const {
  std::vector<std::pair<std::string,std::string>> result;if(!document_)return result;
  const auto &scene=document_->loaded.scene;for(auto s:surfaces()){const auto &i=scene.instances.at(s.instance);result.emplace_back(i.id,scene.meshes.at(i.mesh).material_slots.at(s.slot));}return result;
}
void MaterialPanel::restore_selection(const std::vector<std::pair<std::string,std::string>> &selection) {
  if(!document_)return;
  {QSignalBlocker block(tree_);tree_->clearSelection();surface_cache_.reset();for(QTreeWidgetItemIterator it(tree_);*it;++it){auto *item=*it;if(!item->data(0,Qt::UserRole+1).isValid())continue;
    const auto &scene=document_->loaded.scene;const auto &i=scene.instances.at(size_t(item->data(0,Qt::UserRole).toULongLong()));const auto &slot=scene.meshes.at(i.mesh).material_slots.at(size_t(item->data(0,Qt::UserRole+1).toULongLong()));
    if(std::find(selection.begin(),selection.end(),std::make_pair(i.id,slot))!=selection.end()){item->setSelected(true);for(auto *p=item->parent();p;p=p->parent())p->setExpanded(true);}}}
  if(scope_->currentIndex()==0&&selection_ids().size()<selection.size()){scope_->setCurrentIndex(1);restore_selection(selection);return;}
  rebuild_properties();
}
void MaterialPanel::schedule_properties(){if(refresh_pending_)return;refresh_pending_=true;QTimer::singleShot(0,this,[this]{refresh_pending_=false;rebuild_properties();});}
void MaterialPanel::commit(const P &p,const J &v,int component){
  if(!document_||!snapshot_)return;
  try{auto next=snapshot_->material_overrides;const auto &scene=document_->loaded.scene;auto textures=scene.textures;
    for(auto s:surfaces()){auto m=effective_material(scene,next,s.instance,s.slot,textures);auto input=v;if(component>=0){input=material_value(m,textures,p);input.at(size_t(component))=v;}set_material_value(m,textures,p,input);ir::validate(m,textures.size());const auto &i=scene.instances.at(s.instance);next[i.id][scene.meshes.at(i.mesh).material_slots.at(s.slot)][p.id]=input;}
    if(next==snapshot_->material_overrides)return;
    auto apply=[&]{snapshot_->material_overrides=std::move(next);status_->clear();if(changed)changed();};
    if(edit_requested)edit_requested(QStringLiteral("修改材质：")+text(p.label),apply);else apply();
    // 数字输入期间保留焦点和拖动状态；仅更新筛选状态。
    filter();refresh_source_channels();
    if(p.id=="hair"||p.id=="thin_walled"||p.id=="separate_refraction")schedule_properties();
  }catch(const std::exception &e){status_->setText(text(e.what()));schedule_properties();}
}
void MaterialPanel::reset(const std::string &parameter){
  if(edit_requested){auto callback=std::move(edit_requested);callback(parameter.empty()?QStringLiteral("还原所选表面"):QStringLiteral("还原材质参数"),[&]{reset(parameter);});edit_requested=std::move(callback);return;}
  if(!document_||!snapshot_)return;
  if((parameter.empty()||parameter=="uv_set")&&uv_reset_requested)uv_reset_requested(surfaces());if(parameter=="uv_set")return;
  auto previous=snapshot_->material_overrides;const auto &scene=document_->loaded.scene;
  for(auto s:surfaces()){const auto &i=scene.instances.at(s.instance);auto object=snapshot_->material_overrides.find(i.id);if(object==snapshot_->material_overrides.end())continue;const auto &slot=scene.meshes.at(i.mesh).material_slots.at(s.slot);if(parameter.empty())object->second.erase(slot);else if(auto patch=object->second.find(slot);patch!=object->second.end())patch->second.erase(parameter);}
  prune_material_overrides(scene,snapshot_->material_overrides);if(previous!=snapshot_->material_overrides&&changed)changed();schedule_properties();
}
void MaterialPanel::render_quality(RenderQuality quality){
  if(render_quality_==quality)return;render_quality_=quality;rebuild_properties();
}
void MaterialPanel::rebuild_properties(){
  surface_cache_.reset();
  if(interaction_changed)interaction_changed(false);
  const auto generation=++properties_generation_;restoring_scroll_=true;
  // setWidget destroys the old controls and temporarily collapses the range.
  // Restore only after the new layout has settled, including rapid selection changes.
  QTimer::singleShot(0,this,[this,generation]{if(generation!=properties_generation_)return;auto *body=properties_->widget();if(body&&body->layout()){body->layout()->activate();body->resize(body->width(),std::max(properties_->viewport()->height(),body->sizeHint().height()));}properties_->verticalScrollBar()->setValue(scroll_position_);restoring_scroll_=false;});
  auto *body=new QWidget;auto *layout=new QVBoxLayout(body);layout->setContentsMargins(6,6,6,6);layout->setSpacing(5);properties_->setWidget(body);status_->clear();
  const auto selected=surfaces();if(!document_||!snapshot_||selected.empty()){heading_->setText(QStringLiteral("选择左侧子材质查看参数"));layout->addStretch();return;}
  const auto &scene=document_->loaded.scene;const auto first=selected.front();const auto &instance=scene.instances.at(first.instance);
  if(selected.size()==1&&liquid_properties)if(auto *physics=liquid_properties(instance.id))layout->addWidget(physics);
  heading_->setText(selected.size()==1?QStringLiteral("表面：%1").arg(text(scene.meshes.at(instance.mesh).material_slots.at(first.slot))):QStringLiteral("已选 %1 个表面 · 不同数值标记为“多值”").arg(selected.size()));
  // 实例共享材质时只读取一次。纹理表最多复制一次且仅发生在有覆盖时，
  // 避免“大量表面 × 全场纹理表”的内存和主线程开销。
  std::vector<std::pair<const ir::Material *,const std::vector<ir::Texture> *>> resolved;
  std::deque<ir::Material> edited;std::optional<std::vector<ir::Texture>> edited_textures;
  std::set<std::pair<uint32_t,std::string>> unique;
  for(auto s:selected){const auto &i=scene.instances.at(s.instance);const MaterialPatch *patch=nullptr;
    if(auto object=snapshot_->material_overrides.find(i.id);object!=snapshot_->material_overrides.end())if(auto p=object->second.find(scene.meshes.at(i.mesh).material_slots.at(s.slot));p!=object->second.end()&&!p->second.empty())patch=&p->second;
    const auto material=i.materials.at(s.slot);if(!unique.emplace(material,patch?J(*patch).dump():std::string{}).second)continue;
    if(patch){if(!edited_textures)edited_textures=scene.textures;edited.push_back(effective_material(scene,snapshot_->material_overrides,s.instance,s.slot,*edited_textures));resolved.emplace_back(&edited.back(),&*edited_textures);}
    else resolved.emplace_back(&scene.materials.at(material),&scene.textures);
  }
  setProperty("resolvedMaterialCount",qulonglong(resolved.size()));setProperty("textureTableCopies",edited_textures?1:0);
  const auto authored_settings=material_numeric_settings(*resolved.front().first);
  const bool any_hair=std::any_of(resolved.begin(),resolved.end(),[](const auto &r){return r.first->hair;});
  const bool any_curves=std::any_of(selected.begin(),selected.end(),[&](const auto &s){const auto &curves=scene.meshes.at(scene.instances.at(s.instance).mesh).curves;return std::any_of(curves.begin(),curves.end(),[&](const auto &c){return c.material_slot==s.slot;});});
  const bool any_sss=std::any_of(resolved.begin(),resolved.end(),[](const auto &r){return r.first->subsurface>0;});
  std::string group;QWidget *group_body=nullptr;QVBoxLayout *rows=nullptr;
  for(const auto &p:material_parameters()){
    if(group!=p.group){group=p.group;auto *header=new QToolButton;header->setText(text(group).section('/',0,0).trimmed());header->setToolTip(text(group));header->setCheckable(true);header->setChecked(true);header->setArrowType(Qt::DownArrow);header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);header->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);header->setProperty("materialGroupHeader",true);layout->addWidget(header);
      const bool hair_group=group==material_parameter("hair").group,sss_group=group==material_parameter("subsurface").group;
      const bool inactive=(hair_group&&!any_hair&&!any_curves)||(sss_group&&(!render_quality_.subsurface||!any_sss));
      const auto collapse_key=group+(inactive?"/inactive":"/active");
      const bool collapsed=collapsed_.contains(collapse_key)?collapsed_.at(collapse_key):inactive;
      header->setObjectName("materialGroup/"+text(hair_group?"hair":sss_group?"subsurface":p.id));
      if(sss_group&&!render_quality_.subsurface){header->setText(header->text()+QStringLiteral("（设置已禁用）"));header->setToolTip(QStringLiteral("应用设置已禁用次表面散射。可展开预先编辑，重新启用后才影响渲染。"));}
      if(hair_group&&!any_hair)header->setToolTip(QStringLiteral("当前所选表面未启用毛发着色。展开可手动启用。"));
      group_body=new QWidget;group_body->setProperty("materialGroup",true);rows=new QVBoxLayout(group_body);rows->setContentsMargins(0,0,0,4);rows->setSpacing(4);layout->addWidget(group_body);header->setChecked(!collapsed);group_body->setVisible(header->isChecked());header->setArrowType(header->isChecked()?Qt::DownArrow:Qt::RightArrow);connect(header,&QToolButton::toggled,group_body,[this,header,group_body,collapse_key](bool open){collapsed_[collapse_key]=!open;group_body->setVisible(open);header->setArrowType(open?Qt::DownArrow:Qt::RightArrow);});}
    const auto current=material_value(*resolved.front().first,*resolved.front().second,p);bool mixed=false;for(const auto &r:resolved)if(material_value(*r.first,*r.second,p)!=current){mixed=true;break;}
    auto *row=new QWidget;row->setObjectName("materialRow/"+text(p.id));row->setProperty("materialParameter",text(p.id));row->setProperty("materialSearchText",text(p.label+" "+p.id+" "+p.group));auto *row_layout=new QVBoxLayout(row);row_layout->setContentsMargins(3,1,3,1);row_layout->setSpacing(1);auto *horizontal=new QHBoxLayout;horizontal->setSpacing(4);row_layout->addLayout(horizontal);
    auto *label=new ParameterLabel(text(p.label).section(QStringLiteral(" · "),0,0));label->setFixedWidth(84);label->setToolTip(text(p.label));horizontal->addWidget(label);auto *reset_button=new QToolButton;reset_button->setObjectName("materialRevert/"+text(p.id));reset_button->setText(QStringLiteral("↺"));reset_button->setToolTip(QStringLiteral("还原此参数"));reset_button->setFixedWidth(22);connect(reset_button,&QToolButton::clicked,this,[this,id=p.id]{reset(id);});
    auto *controls=new QHBoxLayout;controls->setSpacing(3);if(p.kind==P::number){row_layout->addLayout(controls);label->setMaximumWidth(QWIDGETSIZE_MAX);horizontal->setStretch(0,1);}else horizontal->addLayout(controls,1);horizontal->addWidget(reset_button);const auto *parameter=&p;
    if(p.kind==P::number){auto *spin=new NumericSpinBox(true);spin->setFixedWidth(110);spin->setObjectName("material/"+text(p.id));spin->setDecimals(6);spin->setRange(std::min(p.minimum,current.get<double>()),std::max(p.maximum,current.get<double>()));spin->setSingleStep(p.step);spin->setKeyboardTracking(false);spin->sync(current.get<double>());if(mixed)spin->setSuffix(QStringLiteral("（多值）"));auto *slider=new NumericSlider;slider->setMinimumWidth(30);slider->sync(spin->value(),p.minimum,std::min(p.maximum,std::max(1.,std::abs(spin->value())*2)),p.step);controls->addWidget(slider,1);controls->addWidget(spin);
      auto *settings=new parameter_widgets::SettingsButtons(parameter_widgets::context(this),p.id,spin,authored_settings.contains(p.id)?authored_settings.at(p.id):runtime::ParameterSettings{false,0,1,p.step},slider,p.minimum,std::min(p.maximum,std::max(1.,std::abs(spin->value())*2)),row);horizontal->insertWidget(horizontal->count()-1,settings);
      auto *favorite=new QToolButton;favorite->setObjectName("favoriteButton");favorite->setAutoRaise(true);favorite->setCheckable(true);favorite->setToolTip(QStringLiteral("收藏参数"));const auto scope="material/"+instance.id+"/"+scene.meshes.at(instance.mesh).material_slots.at(first.slot);if(snapshot_->control_favorites)if(auto f=snapshot_->control_favorites->nodes.find(scope);f!=snapshot_->control_favorites->nodes.end())if(auto v=f->second.find(p.id);v!=f->second.end())favorite->setChecked(v->second);favorite->setText(favorite->isChecked()?QStringLiteral("★"):QStringLiteral("☆"));horizontal->insertWidget(horizontal->count()-1,favorite);
      connect(favorite,&QToolButton::clicked,this,[this,favorite,scope,id=p.id](bool on){auto apply=[&]{if(!snapshot_->control_favorites)snapshot_->control_favorites.emplace();snapshot_->control_favorites->nodes[scope][id]=on;favorite->setText(on?QStringLiteral("★"):QStringLiteral("☆"));};if(edit_requested)edit_requested(QStringLiteral("修改材质参数收藏"),apply);else apply();});
      auto sync=[settings]{settings->sync_slider();};
      connect(spin,&QDoubleSpinBox::valueChanged,this,[this,parameter,spin,sync](double v){spin->setSuffix({});commit(*parameter,v);sync();});connect(spin->findChild<QLineEdit *>(),&QLineEdit::textEdited,spin,[spin]{spin->setProperty("materialTyped",true);});
      connect(spin,&QDoubleSpinBox::editingFinished,this,[this,parameter,spin,sync]{if(!spin->property("materialTyped").toBool())return;spin->setProperty("materialTyped",false);spin->setSuffix({});commit(*parameter,spin->value());sync();});
      slider->edited=[spin](double v){spin->setValue(v);};slider->wheeled=[spin](QWheelEvent *event){QApplication::sendEvent(spin,event);};
      connect(slider,&QSlider::sliderPressed,this,[this]{if(interaction_changed)interaction_changed(true);});connect(slider,&QSlider::sliderReleased,this,[this]{if(interaction_changed)interaction_changed(false);});
    }else if(p.kind==P::boolean){auto *check=new QCheckBox(mixed?QStringLiteral("多值"):QStringLiteral("启用"));check->setObjectName("material/"+text(p.id));check->setTristate(mixed);check->setCheckState(mixed?Qt::PartiallyChecked:(current.get<bool>()?Qt::Checked:Qt::Unchecked));controls->addWidget(check);connect(check,&QCheckBox::checkStateChanged,this,[this,parameter,check](Qt::CheckState state){if(state==Qt::PartiallyChecked)return;check->setTristate(false);check->setText(QStringLiteral("启用"));commit(*parameter,state==Qt::Checked);});
    }else if(p.kind==P::choice){auto *combo=new QComboBox;combo->setObjectName("material/"+text(p.id));for(const auto &name:p.choices)combo->addItem(text(name));combo->setCurrentIndex(mixed?-1:current.get<int>());combo->setPlaceholderText(QStringLiteral("多值"));controls->addWidget(combo,1);connect(combo,&QComboBox::currentIndexChanged,this,[this,parameter](int index){if(index>=0)commit(*parameter,index);});
    }else if(p.kind==P::color||p.kind==P::vector){
      QPushButton *swatch=nullptr;
      if(p.kind==P::color){swatch=new QPushButton;swatch->setObjectName("material/"+text(p.id));controls->addWidget(swatch);color_swatch(swatch,current,mixed);
        connect(swatch,&QPushButton::clicked,this,[this,parameter]{const auto selected=surfaces();if(selected.empty())return;const auto initial=value(selected.front(),*parameter).get<hdr_color::Color>();
          HdrColorDialog dialog(initial,linear(parameter->maximum),this);
          if(dialog.exec()==QDialog::Accepted&&dialog.color()!=initial){commit(*parameter,J(dialog.color()));schedule_properties();}
        });}
      for(int component=0;component<3;++component){auto *spin=new NumericSpinBox(true);spin->setMinimumWidth(42);spin->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);spin->setObjectName("material/"+text(p.id)+"/"+QString::number(component));spin->setDecimals(6);const double shown=p.kind==P::color?srgb(current[size_t(component)]):current[size_t(component)].get<double>();spin->setRange(0,std::max(p.maximum,shown));spin->setMinimumWidth(42);spin->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);spin->setSingleStep(p.step);spin->setKeyboardTracking(false);spin->setPrefix(QString("%1 ").arg("RGB"[component]));spin->sync(shown);if(mixed)spin->setSuffix(QStringLiteral(" *"));controls->addWidget(spin,1);controls->addWidget(new parameter_widgets::SettingsButtons(parameter_widgets::context(this),p.id+"/"+std::to_string(component),spin,runtime::ParameterSettings{false,0,1,p.step},nullptr,0,1,row));connect(spin,&QDoubleSpinBox::valueChanged,this,[this,parameter,component,spin,swatch](double v){spin->setSuffix({});commit(*parameter,parameter->kind==P::color?linear(v):v,component);if(swatch){const auto selected=surfaces();if(!selected.empty()){const auto c=value(selected.front(),*parameter);bool mixed=false;for(auto s:selected)mixed|=value(s,*parameter)!=c;color_swatch(swatch,c,mixed);}}});}
    }else if(p.kind==P::texture){auto *button=new QPushButton;button->setObjectName("material/"+text(p.id));button->setText(mixed?QStringLiteral("多张贴图"):current.is_null()?QStringLiteral("无贴图 · 点击选择"):QFileInfo(text(current.at("file").get<std::string>())).fileName());button->setToolTip(current.is_null()?QStringLiteral("选择场景贴图或图像文件"):text(current.dump(2)));controls->addWidget(button,1);
      connect(button,&QPushButton::clicked,this,[this,parameter,button]{QMenu menu;auto *browse=menu.addAction(QStringLiteral("浏览图像文件…"));auto *clear=menu.addAction(QStringLiteral("移除贴图"));menu.addSeparator();std::map<QAction *,J> available;const auto &scene=document_->loaded.scene;for(size_t i=0;i<scene.textures.size();++i){ir::Material m;m.*parameter->texture_member=int(i);auto v=material_value(m,scene.textures,*parameter);auto *action=menu.addAction(QFileInfo(text(v["file"].get<std::string>())).fileName());action->setToolTip(text(v["file"].get<std::string>()));available.emplace(action,std::move(v));}auto *action=menu.exec(button->mapToGlobal(QPoint(0,button->height())));if(!action)return;
        if(action==clear)commit(*parameter,J{});else if(action==browse){
          QString directory;for(auto surface:surfaces()){const auto current=value(surface,*parameter);if(current.is_null())continue;const QFileInfo texture(text(current.at("file").get<std::string>()));if(texture.dir().exists()){directory=texture.absolutePath();break;}}
          auto file=QFileDialog::getOpenFileName(this,QStringLiteral("选择材质贴图"),directory,QStringLiteral("图像 (*.png *.jpg *.jpeg *.tif *.tiff *.exr *.hdr *.bmp *.tga *.webp);;所有文件 (*)"));if(file.isEmpty())return;commit(*parameter,J{{"file",utf8(QFileInfo(file).absoluteFilePath())}});
        }else commit(*parameter,available.at(action));schedule_properties();});
    }
    if(p.kind==P::texture){auto *preview=new QLabel;thumbnail(preview,!mixed&&!current.is_null()?text(current.at("file").get<std::string>()):QString{});controls->addWidget(preview);if(auto *button=row->findChild<QPushButton *>()){button->setMinimumWidth(45);button->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);}}
    if(p.kind==P::texture){auto *locate=new QToolButton;locate->setObjectName("materialLocate/"+text(p.id));locate->setIcon(folder_icon());locate->setToolTip(QStringLiteral("在内容库中定位"));locate->setFixedWidth(22);locate->setEnabled(!mixed&&!current.is_null());horizontal->insertWidget(horizontal->count()-1,locate);connect(locate,&QToolButton::clicked,this,[this,parameter]{const auto selected=surfaces();if(selected.empty()||!locate_file)return;const auto v=value(selected.front(),*parameter);if(!v.is_null())locate_file(text(v.at("file").get<std::string>()));});}
    if(p.kind==P::choice)if(auto *combo=row->findChild<QComboBox *>()){combo->setMinimumWidth(40);combo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);}
    if(p.id.starts_with("refraction_")){
      const bool independent=std::any_of(resolved.begin(),resolved.end(),[](const auto &r){return r.first->separate_refraction;});
      row->setEnabled(independent);row->setToolTip(QStringLiteral("独立折射层开启时使用这些颜色与粗糙度；关闭时折射共用基础色与高光粗糙度。"));
    }
    if(p.group==material_parameter("hair").group&&p.id!="hair")row->setEnabled(p.id=="hair_root_radius"||p.id=="hair_tip_radius"?any_curves:any_hair);
    if(p.id=="transmission")row->setToolTip(QStringLiteral("折射权重控制该表面的透射。清晰玻璃还需低折射粗糙度、明亮折射颜色；模型内部其他表面仍可遮挡视线。"));
    auto children=row->findChildren<QWidget *>();children.push_back(row);for(auto *child:children){child->setProperty("materialWheelRow",text(p.id));}
    rows->addWidget(row);
  }
  auto *uv_row=new QWidget;uv_row->setObjectName("materialRow/uv_set");uv_row->setProperty("materialParameter","uv_set");uv_row->setProperty("materialSearchText",QStringLiteral("UV Set UV ? ???? ??"));
  auto *uv_layout=new QHBoxLayout(uv_row);uv_layout->setContentsMargins(3,1,3,1);auto *uv_label=new ParameterLabel(QStringLiteral("UV Set"));uv_label->setFixedWidth(84);uv_layout->addWidget(uv_label);
  auto *uv_combo=new QComboBox;uv_combo->setObjectName("material/uv_set");uv_combo->setMinimumWidth(40);uv_combo->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);uv_layout->addWidget(uv_combo,1);rows->insertWidget(0,uv_row);populate_uv_combo(uv_combo);
  auto *uv_revert=new QToolButton;uv_revert->setObjectName("materialRevert/uv_set");uv_revert->setText(QStringLiteral("↺"));uv_revert->setFixedWidth(22);uv_revert->setToolTip(QStringLiteral("还原至加载场景或最近应用的材质 UV Set"));uv_layout->addWidget(uv_revert);connect(uv_revert,&QToolButton::clicked,this,[this]{reset("uv_set");});
  connect(uv_combo,&QComboBox::activated,this,[this,uv_combo](int index){const auto data=uv_combo->itemData(index).toString();if(data.isEmpty()||!uv_requested)return;const auto j=J::parse(utf8(data));uv_requested({j.at("uri"),j.at("owner"),j.at("label")},surfaces());});
  for(auto *widget:{uv_row,static_cast<QWidget *>(uv_combo),static_cast<QWidget *>(uv_label)}){widget->setProperty("materialWheelRow","uv_set");}
  auto *source=new QTreeWidget;source->setObjectName("materialSourceChannels");source->setHeaderLabels({QStringLiteral("源通道"),QStringLiteral("源值"),QStringLiteral("转换 / 作用域")});source->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);source->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);source->setAutoScroll(false);source->setRootIsDecorated(false);source->header()->setSectionResizeMode(QHeaderView::Stretch);
  auto *source_header=new QToolButton;source_header->setObjectName("materialSourceHeader");source_header->setText(QStringLiteral("源通道与兼容信息（只读）"));source_header->setCheckable(true);source_header->setArrowType(Qt::RightArrow);source_header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);layout->addWidget(source_header);layout->addWidget(source);source->hide();connect(source_header,&QToolButton::toggled,source,[this,source_header,source](bool on){source->setVisible(on);if(on)refresh_source_channels();source_header->setArrowType(on?Qt::DownArrow:Qt::RightArrow);});
  source_header->setToolTip(QStringLiteral("第一个所选表面的源值和作用域。悬停查看转换后的当前值（含编辑覆盖）。未支持的源值不会参与渲染；关闭的层和未采用的源模式分别标记。"));refresh_source_channels();layout->addStretch();filter();
}
void MaterialPanel::refresh_source_channels(){
  auto *source=findChild<QTreeWidget *>("materialSourceChannels");if(!source||source->isHidden()||!document_||!snapshot_)return;
  const auto selected=surfaces();if(selected.empty())return;const auto &scene=document_->loaded.scene;const auto first=selected.front();
  auto textures=scene.textures;const auto m=effective_material(scene,snapshot_->material_overrides,first.instance,first.slot,textures);
  const auto channels=m.source_definition.empty()?J::object():J::parse(m.source_definition).value("channels",J::object());
  const auto &curves=scene.meshes.at(scene.instances.at(first.instance).mesh).curves;
  const bool uses_curves=std::any_of(curves.begin(),curves.end(),[&](const auto &c){return c.material_slot==first.slot;});
  source->clear();
  for(const auto &c:m.source_channels){
    const auto info=material_channel_info(m,c,channels,render_quality_,uses_curves);
    auto *item=new QTreeWidgetItem(source,{text(c.label),text(c.value),text(info.status)});item->setData(0,Qt::UserRole,text(c.id));
    QString detail=text(c.id+"\n"+info.detail);
    for(const auto &id:info.parameters){const auto &p=material_parameter(id);const auto v=material_value(m,textures,p);detail+="\n"+text(p.label)+" = "+text(v.dump());}
    if(!c.image.empty())detail+=QStringLiteral("\n源贴图：")+text(c.image);
    for(int column=0;column<3;++column)item->setToolTip(column,detail);
    if(info.unsupported)item->setForeground(2,QColor(180,110,30));
  }
  source->doItemsLayout();int height=source->header()->height()+2*source->frameWidth();for(int r=0;r<source->topLevelItemCount();++r)height+=source->sizeHintForRow(r);source->setFixedHeight(std::max(40,height));
}
void MaterialPanel::filter(){
  if(!properties_->widget()||!document_||!snapshot_)return;const auto query=search_->text().trimmed();const auto selected=surfaces();const auto &scene=document_->loaded.scene;
  for(auto *row:properties_->widget()->findChildren<QWidget *>()){auto id=row->property("materialParameter");if(!id.isValid())continue;bool edited=false;
    if(id.toString()=="uv_set"){std::set<uint32_t> checked;for(auto s:selected){const auto m=scene.instances.at(s.instance).materials.at(s.slot);if(checked.insert(m).second&&daz::material_uv_baseline(scene.materials.at(m)).has_value()){edited=true;break;}}}
    for(auto s:selected){const auto &i=scene.instances.at(s.instance);auto object=snapshot_->material_overrides.find(i.id);if(object==snapshot_->material_overrides.end())continue;auto slot=object->second.find(scene.meshes.at(i.mesh).material_slots.at(s.slot));edited|=slot!=object->second.end()&&slot->second.contains(utf8(id.toString()));}
    row->setVisible((!modified_->isChecked()||edited)&&(query.isEmpty()||row->property("materialSearchText").toString().contains(query,Qt::CaseInsensitive)));
    if(auto *label=row->findChild<QLabel *>()){auto font=label->font();font.setBold(edited);label->setFont(font);}
    if(auto *label=row->findChild<QLabel *>()){auto palette=properties_->palette();const bool active=id.toString()==wheel_selected_;palette.setColor(QPalette::Window,palette.color(QPalette::Highlight));for(auto group:{QPalette::Active,QPalette::Inactive})palette.setColor(group,QPalette::WindowText,active?palette.color(group,QPalette::HighlightedText):properties_->palette().color(group,QPalette::WindowText));label->setPalette(palette);label->setAutoFillBackground(active);}
  }
  auto *layout=properties_->widget()->layout();for(int i=1;i<layout->count();++i){auto *group=layout->itemAt(i)->widget();if(!group||!group->property("materialGroup").toBool())continue;auto *header=qobject_cast<QToolButton *>(layout->itemAt(i-1)->widget());if(!header)continue;bool any=false;for(auto *row:group->findChildren<QWidget *>(QString{},Qt::FindDirectChildrenOnly))if(row->property("materialParameter").isValid()&&!row->isHidden())any=true;header->setVisible(any);group->setVisible(any&&(header->isChecked()||!query.isEmpty()));}
}
}
