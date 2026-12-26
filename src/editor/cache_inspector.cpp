#include "editor/cache_inspector.h"
#include <QCheckBox>
#include <QDialog>
#include <QHeaderView>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <numbers>

namespace dfv::editor {
namespace {
QString size_text(size_t n){
  if(!n)return "0 MB";
  if(n<10000)return QString::number(n)+QStringLiteral(" 字节");
  const bool gb=n>=1000000000;
  return QString::number(double(n)/(gb?1.e9:1.e6),'f',gb?3:2)+(gb?" GB":" MB");
}
QString number(size_t n){return QLocale().toString(qulonglong(n));}
}
QString cache_summary(const runtime::CacheSummary &s,size_t requested){
  const auto device=QString::fromStdString(s.device);
  const auto header=s.vram?QStringLiteral("%1　显存 %2　设备允许上限 %3").arg(device,size_text(s.vram),size_text(s.ceiling())):
    (device.isEmpty()?QStringLiteral("等待渲染设备"):device+QStringLiteral("　无法读取显存容量，历史缓存已停用"));
  const auto budget=s.vram?size_text(std::min(requested,s.ceiling())):QStringLiteral("待计算");
  return header+QStringLiteral("\n历史缓存内存 %1 / %2　设置上限 %3　共享节省 %4")
      .arg(size_text(s.bytes()),budget,size_text(requested),size_text(s.skin.shared))+
    QStringLiteral("\nCycles 已分配显存 %1　映射内存 %2\n视口保留历史顶点 %3　附加几何显存估算 %4")
      .arg(size_text(s.device_bytes),size_text(s.mapped_bytes),number(s.history_vertices),size_text(s.history_device_estimate));
}

namespace {
// 一格是一页，编号跟随物理页直到最后一个视图释放，不依赖 LRU 排序。
class PageGrid final:public QWidget {
  static constexpr int columns=64,rows=16;
  std::vector<runtime::CachePage> pages_;
  size_t selected_=0;
  QLabel *text_;
  QPushButton *prev_,*next_;
  size_t begin()const{return selected_/(columns*rows)*(columns*rows);}
  void select(size_t i){
    selected_=i;
    const auto &page=pages_[i];
    text_->setText(QStringLiteral("逻辑页 %1 / %2　→　物理页 #%3　·　%4 字节　·　%5 个视图引用")
      .arg(i+1).arg(pages_.size()).arg(page.id).arg(page.bytes).arg(page.refs));
    prev_->setEnabled(begin()>0);next_->setEnabled(begin()+columns*rows<pages_.size());update();
  }
public:
  PageGrid(QLabel *text,QPushButton *prev,QPushButton *next):text_(text),prev_(prev),next_(next){
    setObjectName("VertexPageGrid");setFixedHeight(176);setMinimumWidth(512);
    connect(prev_,&QPushButton::clicked,this,[this]{select(begin()-columns*rows);});
    connect(next_,&QPushButton::clicked,this,[this]{select(begin()+columns*rows);});
  }
  void load(const runtime::CachedView &view,size_t first,size_t count,bool reset){
    pages_.assign(view.pages.begin()+first,view.pages.begin()+first+count);
    for(QWidget *w:{static_cast<QWidget*>(this),static_cast<QWidget*>(prev_),static_cast<QWidget*>(next_),static_cast<QWidget*>(text_)})
      w->setVisible(count>0);
    if(count)select(reset||selected_>=count?0:selected_);
  }
protected:
  void mousePressEvent(QMouseEvent *e)override{
    const int x=int(e->position().x()*columns/width()),y=int(e->position().y()*rows/height());
    const auto i=begin()+y*columns+x;
    if(i<pages_.size())select(i);
  }
  void paintEvent(QPaintEvent *)override{
    QPainter p(this);
    for(int n=0;n<columns*rows;++n){
      const double w=double(width())/columns,h=double(height())/rows;
      const auto i=begin()+n;
      const QRectF r(w*(n%columns),h*(n/columns),w-1,h-1);
      p.fillRect(r,i>=pages_.size()?palette().alternateBase().color():pages_[i].refs>1?QColor("#df9231"):QColor("#19879b"));
      if(i==selected_){p.setPen(QPen(palette().text(),2));p.drawRect(r.adjusted(1,1,-1,-1));}
    }
  }
};

class Inspector final:public QDialog {
  std::function<runtime::CacheSnapshot()> read_;
  runtime::CacheSnapshot data_;
  QTreeWidget *table_=new QTreeWidget;
  QLabel *memory_=new QLabel,*counts_=new QLabel,*info_=new QLabel,*events_=new QLabel;
  PageGrid *grid_;
  QCheckBox *pause_=new QCheckBox(QStringLiteral("暂停刷新"));
  size_t selected_=0,model_=0;
  void select(){
    const auto *row=table_->currentItem();
    if(!row){info_->clear();grid_->load({},0,0,true);selected_=model_=0;return;}
    const auto &view=data_.views.at(row->data(0,Qt::UserRole).toULongLong());
    const size_t index=row->data(1,Qt::UserRole).toULongLong();
    const auto &m=view.models.at(index);
    const auto &c=view.camera.transform.value;
    auto point=[&](size_t i){
      return QStringLiteral("(%1, %2, %3)").arg(c[i],0,'g',7).arg(c[i+4],0,'g',7).arg(c[i+8],0,'g',7);
    };
    QString text=QStringLiteral("#%1　%2　　%3 × %4　FOV %5°\n相机位置 %6 m　方向 %7")
      .arg(view.id).arg(QString::fromStdString(m.name)).arg(view.camera.width).arg(view.camera.height)
      .arg(view.camera.fov*180/std::numbers::pi,0,'f',2).arg(point(3),point(2));
    if(view.crowd)text+=QStringLiteral("\n人群批次　%1 人　精细 %2　中等 %3　保留顶点、三角面和人物编号").arg(m.people).arg(m.detailed).arg(m.medium);
    else text+=QStringLiteral("\n每页 128 个顶点，包含位置、法线和位移采样。UV %1　接缝角 %2　生成时复用 %3 个采样\n蓝绿色为独占页，橙色为共享页。点击色块查看物理页编号。")
      .arg(number(m.uv),number(m.seams),number(m.reused));
    info_->setText(text);
    size_t first=0;for(size_t i=0;i<index;++i)first+=view.models[i].pages;
    grid_->load(view,first,m.pages,selected_!=view.id||model_!=index);
    selected_=view.id;model_=index;
  }
  void refresh(){
    auto next=read_();
    const auto &s=next.summary;
    memory_->setText(cache_summary(s,s.requested));
    auto stats=[](const QString &name,const runtime::CacheUsage &u){
      return QStringLiteral("%1　%2　%3 个视图　命中 %4　未命中 %5　淘汰 %6　未缓存 %7")
        .arg(name,size_text(u.bytes)).arg(u.entries).arg(u.hits).arg(u.misses).arg(u.evictions).arg(u.skipped);
    };
    counts_->setText(stats(QStringLiteral("皮肤"),s.skin)+"\n"+stats(QStringLiteral("人群"),s.crowd));
    if(next.revision==data_.revision&&table_->topLevelItemCount())return;
    data_=std::move(next);
    const QSignalBlocker blocker(table_);
    table_->clear();
    QTreeWidgetItem *keep=nullptr;
    for(size_t i=0;i<data_.views.size();++i){
      const auto &v=data_.views[i];
      for(size_t j=0;j<v.models.size();++j){
        const auto &m=v.models[j];
        auto *row=new QTreeWidgetItem(table_,{QString("#%1").arg(v.id),v.active?QStringLiteral("当前"):QStringLiteral("历史"),
          QString::fromStdString(m.name),v.crowd?QStringLiteral("混合"):QString::number(m.lod),
          number(m.vertices),number(m.triangles),v.crowd?QStringLiteral("批次"):number(m.pages),
          j?QStringLiteral("同上"):size_text(v.bytes),number(v.hits)});
        row->setData(0,Qt::UserRole,qulonglong(i));row->setData(1,Qt::UserRole,qulonglong(j));
        row->setToolTip(2,row->text(2));row->setToolTip(7,QStringLiteral("整视图 %1 字节，含共享页").arg(number(v.bytes)));
        if(v.id==selected_&&j==model_)keep=row;
      }
    }
    table_->setCurrentItem(keep?keep:table_->topLevelItem(0));
    const auto rowHeight=table_->topLevelItemCount()?table_->sizeHintForRow(0):0;
    table_->setFixedHeight(6+table_->header()->sizeHint().height()+table_->topLevelItemCount()*rowHeight);
    select();
    QStringList list;
    for(const auto &event:data_.events)list<<QString::fromStdString(event);
    events_->setText(list.isEmpty()?QStringLiteral("等待皮肤或人群数据。"):list.join('\n'));
  }
public:
  Inspector(QWidget *parent,std::function<runtime::CacheSnapshot()> read):QDialog(parent),read_(std::move(read)){
    setAttribute(Qt::WA_DeleteOnClose);setObjectName("DeveloperCacheInspector");
    setWindowTitle(QStringLiteral("开发者选项 · Ultra Texture"));setWindowFlag(Qt::WindowMaximizeButtonHint);resize(996,800);
    auto *layout=new QVBoxLayout(this);auto *bar=new QHBoxLayout;
    bar->addWidget(new QLabel(QStringLiteral("<b>Ultra Texture　/　顶点页与人群缓存</b>")));
    bar->addStretch();bar->addWidget(pause_);pause_->setObjectName("PauseCacheRefresh");layout->addLayout(bar);
    auto *outer=new QScrollArea;outer->setWidgetResizable(true);outer->setFrameShape(QFrame::NoFrame);
    auto *body=new QWidget;auto *content=new QVBoxLayout(body);content->setAlignment(Qt::AlignTop);
    outer->setWidget(body);layout->addWidget(outer);
    for(auto *l:{memory_,counts_,info_,events_}){
      l->setTextFormat(Qt::PlainText);l->setWordWrap(true);l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    }
    memory_->setObjectName("CacheMemory");info_->setObjectName("CacheModelInfo");events_->setObjectName("CacheEvents");
    content->addWidget(memory_);content->addWidget(counts_);
    content->addWidget(new QLabel(QStringLiteral("<b>驻留视图</b>　按最近使用排序。整视图包含共享页，总占用只计一次。")));
    table_->setObjectName("ResidentViews");table_->setRootIsDecorated(false);table_->setUniformRowHeights(true);
    table_->setAlternatingRowColors(true);table_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);table_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table_->setHeaderLabels({"ID","状态","模型 / 节点","LOD","顶点","三角面","页数","整视图","命中"});
    table_->header()->setStretchLastSection(false);table_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    // 名称列吸收窗口宽度变化。预留数值列的空间，避免 125% 缩放下把命中列推到屏幕外。
    table_->header()->setSectionResizeMode(2,QHeaderView::Stretch);table_->setMinimumWidth(612);
    content->addWidget(table_);content->addWidget(info_);
    auto *line=new QHBoxLayout;auto *address=new QLabel;address->setObjectName("CachePageAddress");address->setWordWrap(true);
    auto *prev=new QPushButton(QStringLiteral("上一组"));auto *next=new QPushButton(QStringLiteral("下一组"));
    prev->setAutoDefault(false);next->setAutoDefault(false);
    grid_=new PageGrid(address,prev,next);content->addWidget(grid_);
    line->addWidget(address,1);line->addWidget(prev);line->addWidget(next);content->addLayout(line);
    content->addWidget(new QLabel(QStringLiteral("<b>最近事件</b>　最新在上")));content->addWidget(events_);content->addStretch(1);
    connect(table_,&QTreeWidget::currentItemChanged,this,[this]{select();});
    auto *timer=new QTimer(this);
    connect(timer,&QTimer::timeout,this,[this]{if(isVisible()&&!pause_->isChecked())refresh();});
    connect(pause_,&QCheckBox::toggled,this,[this](bool paused){if(!paused)refresh();});
    refresh();timer->start(500);
  }
};
}
void show_cache_inspector(QWidget *parent,std::function<runtime::CacheSnapshot()> read){
  if(auto *existing=parent->findChild<QDialog*>("DeveloperCacheInspector")){
    existing->showNormal();existing->raise();return;
  }
  (new Inspector(parent,std::move(read)))->show();
}
}
