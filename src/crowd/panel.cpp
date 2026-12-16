#include "crowd/panel.h"
#include "editor/parameter_widgets.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QGridLayout>
#include <QImageReader>
#include <QMessageBox>
#include <QThreadPool>

namespace dfv::crowd {
namespace widgets=editor::parameter_widgets;
Panel::Panel(){
  setObjectName("CrowdPanel");hide();
  auto *stack=new QVBoxLayout(this);stack->setContentsMargins(0,0,0,0);
  auto group=[&](const QString &title){
    auto *box=new QGroupBox(title);stack->addWidget(box);
    auto *form=new QFormLayout(box);form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
  };
  auto *form=group(QStringLiteral("人群体积"));
  auto label=[&](const QString &message){
    auto *w=new QLabel(message);w->setWordWrap(true);w->setTextFormat(Qt::PlainText);form->addRow(w);return w;
  };
  auto *presets=new QHBoxLayout;
  auto preset=[&](QString name,double w,double d,double h){
    auto *button=new QPushButton(name);presets->addWidget(button);
    connect(button,&QPushButton::clicked,this,[=,this]{
      auto fit=[this](const char *id,double value){
        auto *spin=findChild<QDoubleSpinBox *>(id);QSignalBlocker block(spin);
        spin->setValue(value);return spin->value();
      };
      value_.width=fit("CrowdWidth",w);value_.depth=fit("CrowdDepth",d);value_.height=fit("CrowdHeight",h);
      submit();
    });
  };
  preset(QStringLiteral("单层"),20,8,1.9);preset(QStringLiteral("长条"),60,3,1.9);preset(QStringLiteral("方体"),10,10,10);
  form->addRow(presets);
  auto field=[&](const char *id,const char *title,bool integer,double lo,double hi,double step,bool identifier=false){
    const QString key=QString::fromLatin1(id);
    auto *spin=widgets::number("Crowd"+key);
    spin->set_input_decimals(integer?0:9);spin->setDecimals(integer?0:9);
    spin->setRange(lo,hi);spin->setSingleStep(step);spin->setKeyboardTracking(false);
    auto *caption=new QLabel(QString::fromUtf8(title));
    caption->setObjectName("Crowd"+key+"Label");
    if(identifier)spin->setProperty("fixedParameterSettings",true);
    form->addRow(caption,widgets::decorate_number(this,spin,"crowd/"+key.toStdString(),caption,{false,0,1,step,integer?0:-1}));
    return spin;
  };
  auto number=[&](const char *id,const char *title,auto member,double lo,double hi,double step){
    using T=std::remove_reference_t<decltype(value_.*member)>;
    auto *spin=field(id,title,std::is_integral_v<T>,lo,hi,step);
    readers_.push_back([this,spin,member]{spin->setValue(value_.*member);});
    connect(spin,&QDoubleSpinBox::valueChanged,this,[this,member](double v){
      if(binding_)return;
      value_.*member=T(v);submit();
    });
  };
  auto toggle=[&](QString id,QString title,bool Config::*member){
    auto *box=widgets::checkbox(title,id);form->addRow(box);
    readers_.push_back([this,box,member]{box->setChecked(value_.*member);});
    connect(box,&QCheckBox::toggled,this,[this,member](bool on){if(!binding_){value_.*member=on;submit();}});
  };
  number("Width","宽 X（米）",&Config::width,.001,100000,.1);
  number("Depth","深 Y（米）",&Config::depth,.001,100000,.1);
  number("Height","高 Z（米）",&Config::height,.001,100000,.1);
  toggle("CrowdProjectGround",QStringLiteral("强制投影到项目地面（XY）"),&Config::project_ground);
  number("Density","密度（人/立方米）",&Config::density,0,1.e12,.1);
  auto *density=findChild<QLabel *>("CrowdDensityLabel");
  auto *height=findChild<QWidget *>("CrowdHeightRow");
  auto *projection=label(QStringLiteral("沿世界 Z 轴投到地面，只按宽、深和每平方米密度生成一层。"));
  readers_.push_back([this,density,height,projection]{
    density->setText(value_.project_ground?QStringLiteral("密度（人/平方米）"):QStringLiteral("密度（人/立方米）"));
    height->setEnabled(!value_.project_ground);projection->setVisible(value_.project_ground);
  });
  number("Limit","人数上限",&Config::limit,0,max_people,1);
  number("Seed","随机种子",&Config::seed,0,2147483647,1);
  summary_=label({});summary_->setObjectName("CrowdCount");
  form=group(QStringLiteral("人物大小"));
  number("PersonScale","默认人物倍率",&Config::person_scale,min_scale,max_scale,.1);
  member_=field("Member","人物编号",true,1,max_people,1,true);
  member_scale_=field("MemberScale","此人倍率",false,min_scale,max_scale,.1);
  auto *actions=new QHBoxLayout;
  focus_=new QPushButton(QStringLiteral("定位此人"));focus_->setObjectName("CrowdFocusMember");
  inherit_=new QPushButton(QStringLiteral("跟随默认倍率"));inherit_->setObjectName("CrowdInheritScale");
  actions->addWidget(focus_);actions->addWidget(inherit_);form->addRow(actions);
  dimensions_=label({});dimensions_->setObjectName("CrowdMemberDimensions");
  label(QStringLiteral("点击视口中的人物或输入编号。单独设置的倍率优先于默认值。缩放以脚底为中心，体积和人数不变。"));
  connect(member_,&QDoubleSpinBox::valueChanged,this,[this]{if(!binding_)refresh_person();});
  connect(member_scale_,&QDoubleSpinBox::valueChanged,this,[this](double scale){
    if(binding_||!member_->isEnabled())return;
    const uint32_t index=uint32_t(member_->value())-1;
    value_.scale_overrides[index]=scale;submit();
  });
  connect(inherit_,&QPushButton::clicked,this,[this]{
    value_.scale_overrides.erase(uint32_t(member_->value())-1);submit();
  });
  connect(focus_,&QPushButton::clicked,this,[this]{
    if(focus_person)focus_person(uint32_t(member_->value())-1);
  });
  auto *distribution=group(QStringLiteral("俯视密度分布"));
  auto *mode=new QComboBox;mode->setObjectName("CrowdDistribution");
  mode->addItems({QStringLiteral("UV 贴图"),QStringLiteral("柏林分形噪声")});
  auto *source=new QLabel(QStringLiteral("分布模式"));
  for(QWidget *w:std::initializer_list<QWidget *>{source,mode}){
    w->setProperty("numericRow","crowd/Distribution");
    w->setProperty("numericLabel",QVariant::fromValue<QObject *>(source));
  }
  distribution->addRow(source,mode);
  auto section=[&]{
    auto *page=new QWidget;distribution->addRow(page);
    form=new QFormLayout(page);form->setContentsMargins(0,0,0,0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return page;
  };
  auto *noise_page=section();
  number("Frequency","基础频率",&Config::frequency,.000001,1.e6,.1);
  number("Octaves","分形层数",&Config::octaves,1,10,1);
  number("Threshold","留空阈值",&Config::threshold,0,1,.01);
  number("Contrast","密度对比度",&Config::contrast,0,1.e6,.1);
  number("EdgeFade","边缘衰减",&Config::edge_fade,0,.5,.01);
  label(QStringLiteral("每条边向内逐渐增加密度。0.15 表示左右各占宽度的 15%，上下各占深度的 15%。设为 0 可关闭。"));
  label(QStringLiteral("提高频率会缩小聚集范围，增加层数会细化边缘。提高阈值可留出更多空地，改变随机种子可换一组分布。"));
  auto *image_page=section();
  readers_.push_back([this,mode,noise_page,image_page]{
    mode->setCurrentIndex(int(value_.procedural));
    noise_page->setVisible(value_.procedural);image_page->setVisible(!value_.procedural);
  });
  connect(mode,&QComboBox::currentIndexChanged,this,[this](int index){
    if(!binding_){++mask_ticket_;value_.procedural=index==1;submit();}
  });
  auto *patterns=new QGridLayout;
  const auto add_mask=[&](MaskPreset kind,const char *id,int pos){
    Config sample;sample.width=sample.depth;
    const auto m=preset_mask(kind,sample);
    const QImage image(m->pixels.data(),m->width,m->height,m->width,QImage::Format_Grayscale8);
    auto *button=new QPushButton(QIcon(QPixmap::fromImage(image.scaled(36,36,Qt::KeepAspectRatio,Qt::SmoothTransformation))),QString::fromStdString(m->name));
    button->setObjectName(id);button->setIconSize({36,36});button->setCheckable(true);
    patterns->addWidget(button,pos/2,pos%2);
    readers_.push_back([this,button,kind]{button->setChecked(value_.mask&&value_.mask->preset==kind);});
    connect(button,&QPushButton::clicked,this,[this,kind,button]{
      ++mask_ticket_;
      const auto &old=value_.mask;
      const bool repeat=old&&old->preset==kind;
      if(repeat&&(kind==MaskPreset::circle||kind==MaskPreset::rounded)){
        button->setChecked(true);
        return;
      }
      value_.mask=preset_mask(kind,value_,repeat?old->variation+1:0);
      submit();
    });
  };
  add_mask(MaskPreset::clusters,"CrowdMaskClusters",0);
  add_mask(MaskPreset::noise,"CrowdMaskNoise",1);
  add_mask(MaskPreset::circle,"CrowdMaskCircle",2);
  add_mask(MaskPreset::rounded,"CrowdMaskRounded",3);
  form->addRow(patterns);
  label(QStringLiteral("自然聚集会留出空地。再次点击自然聚集或随机噪声可换一张，修改随机种子也可重新生成。"));
  auto *line=new QHBoxLayout;
  preview_=new QLabel;preview_->setFixedSize(76,54);preview_->setAlignment(Qt::AlignCenter);
  line->addWidget(preview_);mask_name_=new QLabel;mask_name_->setWordWrap(true);mask_name_->setTextFormat(Qt::PlainText);
  mask_name_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
  line->addWidget(mask_name_,1);distribution->addRow(line);
  auto *files=new QHBoxLayout;
  auto *load=new QPushButton(QStringLiteral("选择图片…"));load->setObjectName("CrowdMaskLoad");
  clear_=new QPushButton(QStringLiteral("清除"));clear_->setObjectName("CrowdMaskClear");
  files->addWidget(load);files->addWidget(clear_);form->addRow(files);
  label(QStringLiteral("上方为局部 +Y，右侧为 +X。白色按全密度生成，灰色按亮度减量，黑色和透明区域留空。"));
  connect(clear_,&QPushButton::clicked,this,[this]{++mask_ticket_;value_.mask.reset();submit();});
  connect(load,&QPushButton::clicked,this,[this]{
    const auto path=QFileDialog::getOpenFileName(this,QStringLiteral("选择人群密度遮罩"),{},QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff)"));
    if(path.isEmpty())return;
    load_mask(path);
  });
  form=group(QStringLiteral("外观与远景"));
  toggle("CrowdLibrary",QStringLiteral("近景优先使用 LoRez Crowds"),&Config::use_library);
  toggle("CrowdChildren",QStringLiteral("混合成人与儿童站姿"),&Config::children);
  templates_=label({});
  number("DrawLimit","绘制人数上限",&Config::draw_limit,1,max_people,1);
  label(QStringLiteral("每群最多布置 10 亿人，最多绘制 60 万个三角形。拉远后以分散的色点表示人群。"));
  form=group(QStringLiteral("胶囊碰撞"));
  number("Radius","原始成人半径（米）",&Config::radius,.01,.5,.01);
  number("Gravity","重力倍率",&Config::gravity,0,1000,.1);
  number("Steps","模拟帧数",&Config::steps,1,100000,1);
  label(QStringLiteral("30 步对应 1 秒模拟时间。使用项目重力与地面，体积只限定初始位置。减小半径可让人群堆得更密。"));
  auto *buttons=new QHBoxLayout;
  auto action=[&](QString id,QString title){
    auto *b=new QPushButton(title);b->setObjectName(id);buttons->addWidget(b);return b;
  };
  start_=action("CrowdStart",QStringLiteral("模拟"));
  stop_=action("CrowdStop",QStringLiteral("停止"));
  reset_=action("CrowdReset",QStringLiteral("重置"));
  form->addRow(buttons);
  connect(start_,&QPushButton::clicked,this,[this]{if(start)start();});
  connect(stop_,&QPushButton::clicked,this,[this]{if(stop)stop();});
  connect(reset_,&QPushButton::clicked,this,[this]{if(reset)reset();});
  progress_=label({});progress_->setObjectName("CrowdStatus");
  widgets::context(this)->wheel_selection();
}
static std::shared_ptr<const Mask> read_mask(const QString &path){
  QImageReader reader(path);reader.setAutoTransform(true);
  const auto size=reader.size();
  if(size.width()>2048||size.height()>2048)reader.setScaledSize(size.scaled(2048,2048,Qt::KeepAspectRatio));
  QImage source=reader.read();
  if(source.isNull())throw std::runtime_error(reader.errorString().toStdString());
  if(source.width()>2048||source.height()>2048)source=source.scaled(2048,2048,Qt::KeepAspectRatio,Qt::SmoothTransformation);
  const auto image=source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  std::vector<uint8_t> pixels(size_t(image.width())*image.height());
  for(int y=0;y<image.height();++y){
    const auto *row=reinterpret_cast<const QRgb *>(image.constScanLine(y));
    for(int x=0;x<image.width();++x)pixels[size_t(y)*image.width()+x]=uint8_t(qGray(row[x]));
  }
  return make_mask(QFileInfo(path).fileName().toStdString(),image.width(),image.height(),std::move(pixels));
}
void Panel::load_mask(const QString &path){
  const auto ticket=++mask_ticket_;
  QThreadPool::globalInstance()->start([panel=QPointer<Panel>(this),path,ticket]{
    std::shared_ptr<const Mask> image;
    QString error;
    try{image=read_mask(path);}catch(const std::exception &e){error=QString::fromUtf8(e.what());}
    QMetaObject::invokeMethod(qApp,[panel,ticket,image,error]{
      if(!panel||panel->mask_ticket_!=ticket)return;
      if(!image){QMessageBox::warning(panel,QStringLiteral("无法读取遮罩"),error);return;}
      panel->value_.mask=image;panel->submit();
    },Qt::QueuedConnection);
  });
}
void Panel::submit(){
  if(binding_)return;
  if(changed)changed(value_);
}
void Panel::refresh_summary(){
  const size_t n=count(value_);
  summary_->setText(QStringLiteral("生成 %L1 人 · 上限 %L2 人").arg(qulonglong(n)).arg(value_.limit));
  clear_->setEnabled(bool(value_.mask));
  if(const auto &m=value_.procedural?noise_preview(value_):value_.mask){
    if(preview_mask_.lock()==m)return;
    preview_mask_=m;
    const QImage image(m->pixels.data(),m->width,m->height,m->width,QImage::Format_Grayscale8);
    preview_->setPixmap(QPixmap::fromImage(image.scaled(preview_->size(),Qt::KeepAspectRatio,Qt::SmoothTransformation)));
    if(value_.procedural)mask_name_->setText(QStringLiteral("柏林分形噪声\n平均密度 %1%").arg(100.*m->weight/(255.*m->pixels.size()),0,'f',1));
    else mask_name_->setText(QStringLiteral("%1\n%2 × %3").arg(QString::fromStdString(m->name)).arg(m->width).arg(m->height));
  }else{preview_mask_.reset();preview_->clear();preview_->setText(QStringLiteral("全白"));mask_name_->setText(QStringLiteral("均匀分布"));}
}
void Panel::select_person(uint32_t index){
  if(index<count(value_))member_->setValue(index+1);
}
void Panel::refresh_person(){
  const auto n=count(value_);
  QSignalBlocker item(member_),scale(member_scale_);
  member_->setMaximum(double(std::max<size_t>(n,1)));
  member_->setEnabled(n>0);member_scale_->setEnabled(n>0);focus_->setEnabled(n>0);
  const auto index=uint32_t(member_->value())-1;
  const bool custom=n&&value_.scale_overrides.contains(index);
  inherit_->setEnabled(custom);
  member_scale_->setValue(n?value_.scale(index):value_.person_scale);
  if(!n){dimensions_->setText(QStringLiteral("当前体积内没有人物"));return;}
  const double h=appearance(value_,index).height;
  dimensions_->setText(QStringLiteral("%1 · 身高 %2 米 · 胶囊半径 %3 米")
    .arg(custom?QStringLiteral("单独设置"):QStringLiteral("跟随默认"))
    .arg(h,0,'g',6).arg(value_.radius*h/1.76,0,'g',5));
}
void Panel::bind(const Config *c,bool library){
  if(!c){++mask_ticket_;hide();value_={};return;}
  if(value_.mask!=c->mask||value_.procedural!=c->procedural)++mask_ticket_;
  binding_=true;value_=*c;
  const auto &owner=widgets::context(this)->owner;
  if(owner!=owner_){++mask_ticket_;owner_=owner;member_->setValue(1);}
  refresh_person();
  for(const auto &read:readers_)read();
  templates_->setText(!c->use_library?QStringLiteral("使用内置低模站姿"):
    library?QStringLiteral("近景使用内容库站姿模型"):QStringLiteral("近景按需读取内容库，缺失时使用内置低模"));
  refresh_summary();binding_=false;
  status(nullptr,false,c->settled?c->settled->number:0);show();
}
void Panel::status(const Stats *stats,bool busy,uint32_t frame){
  const auto n=count(value_);
  start_->setEnabled(!busy&&n>0&&n<=max_simulated);stop_->setEnabled(busy);reset_->setEnabled(busy||bool(value_.settled));
  QString message=QStringLiteral("%1 · 第 %L2 帧").arg(busy?QStringLiteral("模拟中"):QStringLiteral("已停止")).arg(frame);
  if(n>max_simulated)message=QStringLiteral("大规模布置 · 逐人碰撞和定格最多支持 100 万人");
  if(stats&&stats->detailed)templates_->setText(QStringLiteral("近景使用内容库站姿模型"));
  if(stats)message+=QStringLiteral("\n绘制 %L1 个代表 · %L2 个三角形").arg(qulonglong(stats->drawn)).arg(qulonglong(stats->triangles));
  if(progress_->text()!=message)progress_->setText(message);
}
}
