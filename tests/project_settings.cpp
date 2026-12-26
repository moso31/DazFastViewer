#include "editor/project.h"
#include "editor/cache_inspector.h"
#include <QTreeWidget>
#include "editor/physics_panel.h"
#include "editor/ground_panel.h"
#include "render_ir/material_quality.h"
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QTabWidget>
#include <QToolButton>
#include <QComboBox>
#include <QSpinBox>
#include <QSlider>
#include <QLabel>
#include <QCheckBox>
#include <QListWidget>
#include <QLineEdit>
#include <QScrollBar>
#include <QPushButton>
#include <QTimer>
#include <QSettings>
#include <QFontDatabase>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>
#include <functional>
static void require(bool ok,const char *why) {if(!ok) throw std::runtime_error(why);}
int main(int argc,char **argv) {
  QApplication app(argc,argv);QFontDatabase::addApplicationFont("C:/Windows/Fonts/msyh.ttc");app.setFont(QFont(QStringLiteral("Microsoft YaHei"),9));
  try {
    {
      QScrollArea scroll;auto *content=new QWidget;auto *layout=new QVBoxLayout(content);auto *panel=new dfv::editor::GroundPanel;layout->addWidget(panel);auto *filler=new QWidget;filler->setMinimumHeight(600);layout->addWidget(filler);scroll.setWidget(content);scroll.setWidgetResizable(true);scroll.resize(420,260);
      double ratio=0,offset=0;bool body=false;int changes=0,aligns=0;
      panel->changed=[&](double r,double o,bool b){ratio=r;offset=o;body=b;++changes;};panel->align=[&]{panel->commit();++aligns;};panel->bind(true,.01,2.5,false);scroll.show();app.processEvents();
      auto *r=panel->findChild<QDoubleSpinBox *>("GroundAlignmentRatio"),*o=panel->findChild<QDoubleSpinBox *>("GroundAlignmentOffset");auto *b=panel->findChild<QCheckBox *>("GroundBodyOnly");
      require(changes==0&&r->value()==1&&o->value()==2.5&&!b->isChecked(),"地面对齐绑定或百分比单位错误");
      auto wheel=[&](QDoubleSpinBox *spin,int delta){QWheelEvent e(QPointF(2,2),spin->mapToGlobal(QPoint(2,2)),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(spin,&e);};
      wheel(o,-120);require(changes==0&&scroll.verticalScrollBar()->value()>0,"未选中地面对齐属性时滚轮修改了数值");scroll.verticalScrollBar()->setValue(0);
      QMouseEvent press(QEvent::MouseButtonPress,QPointF(2,2),o->mapToGlobal(QPoint(2,2)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(o,&press);wheel(o,120);require(offset==2.6,"选中固定偏移后滚轮不能调参");wheel(r,120);require(r->value()==1,"滚轮修改了未选中的另一个属性");
      b->setChecked(true);r->setValue(-2);require(ratio==-.02&&body,"地面对齐选项未通知对象");
      o->findChild<QLineEdit *>()->setText("-3.75");panel->findChild<QPushButton *>("GroundAlign")->click();require(offset==-3.75&&aligns==1,"对齐按钮未提交尚未回车的固定偏移");
      auto *header=panel->findChild<QToolButton *>("GroundCollapse");header->setChecked(false);require(!o->isVisible(),"地面对齐不能折叠");header->setChecked(true);panel->bind(true,0,0,false);require(!b->isChecked()&&r->value()==0&&o->value()==0,"切换对象未恢复独立设置");panel->bind(false,0,0,false);require(!o->isEnabled(),"无对象仍可编辑地面对齐");
    }
    {
      QScrollArea scroll;auto *content=new QWidget;auto *layout=new QVBoxLayout(content);auto *panel=new dfv::editor::PhysicsPanel;layout->addWidget(panel);layout->addStretch();scroll.setWidget(content);scroll.setWidgetResizable(true);scroll.resize(380,360);
      dfv::runtime::PhysicsObjectSettings value;int changes=0,runs=0,resets=0,hover=-1;
      panel->changed=[&](auto next){value=next;++changes;};panel->simulate=[&](bool reset){if(reset)++resets;else ++runs;};panel->hovered=[&](int slot){hover=slot;};panel->bind(value,{"heel","laces","top","sole","long material name"});panel->show();scroll.show();app.processEvents();
      auto *enabled=panel->findChild<QCheckBox *>("PhysicsEnabled");auto surfaces=panel->findChildren<QCheckBox *>("PhysicsSurface");auto *joined=panel->findChild<QCheckBox *>("PhysicsJoined");auto *rounds=panel->findChild<QSpinBox *>("PhysicsRounds");auto *mass=panel->findChild<QDoubleSpinBox *>("PhysicsMass");
      require(enabled&&!enabled->isChecked()&&surfaces.size()==5&&joined->isChecked()&&mass->isVisible(),"未启用物理时应展示全部参数");
      require(surfaces[0]->y()==surfaces[1]->y()&&surfaces[4]->y()>surfaces[0]->y(),"子材质未按可用宽度横向铺开并换行");
      require(changes==0&&rounds->value()==20,"绑定物理面板产生了编辑，或默认轮数不是 20");enabled->setChecked(true);surfaces[1]->setChecked(false);joined->setChecked(false);rounds->setValue(30);panel->findChild<QPushButton *>("PhysicsRun")->click();panel->findChild<QPushButton *>("PhysicsReset")->click();
      require(changes==4&&runs==1&&resets==1&&value.enabled&&value.rounds==30&&!value.joined&&value.excluded_surfaces==std::set<std::string>{"laces"},"轮数、重置或子材质编辑失效");
      QEnterEvent enter(QPointF(2,2),QPointF(2,2),surfaces[0]->mapToGlobal(QPoint(2,2)));QApplication::sendEvent(surfaces[0],&enter);require(hover==0,"悬停未发送材质槽");QEvent leave(QEvent::Leave);QApplication::sendEvent(surfaces[0],&leave);require(hover==-1,"离开未清除高亮");
      auto wheel=[&](int delta){QWheelEvent e(QPointF(2,2),mass->mapToGlobal(QPoint(2,2)),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(mass,&e);};
      const double before=mass->value();scroll.verticalScrollBar()->setValue(0);wheel(-120);require(mass->value()==before&&scroll.verticalScrollBar()->value()>0,"未选中物理参数时滚轮没有滚动公共页面");
      QMouseEvent press(QEvent::MouseButtonPress,QPointF(2,2),mass->mapToGlobal(QPoint(2,2)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(mass,&press);wheel(120);require(mass->value()!=before,"选中物理参数后滚轮不能调值");
      panel->bind(value,{"heel","laces"});require(!panel->findChildren<QCheckBox *>("PhysicsSurface")[1]->isChecked(),"重新绑定丢失材质范围");

    }
    QTemporaryDir temp;require(temp.isValid(),"临时目录失败");
    const auto a=temp.path()+QStringLiteral("/中文内容库"),b=temp.path()+"/second",file=temp.path()+QStringLiteral("/项目.json");
    {QFile legacy(file);require(legacy.open(QIODevice::WriteOnly),"无法创建旧项目");legacy.write(R"({"version":1,"content_roots":[]})");}
    require(dfv::editor::ProjectSettings::load(file).abdomen_compression,"旧项目应默认启用腹部补偿");
    dfv::editor::ProjectSettings settings{file,{a,b,a.toUpper(),QDir::toNativeSeparators(b)}};settings.save();
    auto loaded=dfv::editor::ProjectSettings::load(file);require(loaded.content_roots==QStringList{a,b},"根目录顺序 / Unicode / 去重失效");
    loaded.content_roots={b,a};loaded.save();require(dfv::editor::ProjectSettings::load(file).content_roots==QStringList{b,a},"重新打开丢失优先级");
    bool rejected=false;try {loaded.content_roots={"relative/path"};loaded.save();} catch(...) {rejected=true;}
    require(rejected && dfv::editor::ProjectSettings::load(file).content_roots==QStringList{b,a},"无效写入损坏已有配置");
    loaded.content_roots={b,a};
    require(loaded.history_limit==50,"旧项目默认历史条数不是 50");loaded.history_limit=80;loaded.save();require(dfv::editor::ProjectSettings::load(file).history_limit==80,"历史上限没有保存");
    loaded.history_limit=0;rejected=false;try{loaded.save();}catch(...){rejected=true;}require(rejected&&dfv::editor::ProjectSettings::load(file).history_limit==80,"无效历史上限损坏配置");loaded.history_limit=80;
    const auto preferences_file=temp.filePath("application.ini");
    {QSettings legacy(preferences_file,QSettings::IniFormat);legacy.setValue("render/viewCacheMultiplier",0);}
    require(dfv::editor::ApplicationSettings::load(preferences_file).view_cache_mb==0,"旧配置关闭的缓存被重新启用");
    {QSettings legacy(preferences_file,QSettings::IniFormat);legacy.setValue("render/viewCacheMultiplier",8);}
    require(dfv::editor::ApplicationSettings::load(preferences_file).view_cache_mb==1024,"旧倍率被当作 MB 读取");
    {QSettings legacy(preferences_file,QSettings::IniFormat);legacy.setValue("ui/scalePercent",125);legacy.setValue("viewport/renderPercent",67);legacy.setValue("viewport/reconstruction","bilinear");}
    auto preferences=dfv::editor::ApplicationSettings::load(preferences_file);
    require(preferences.ui_percent==125&&preferences.viewport.percent==67&&preferences.viewport.reconstruction==dfv::Reconstruction::bilinear,"旧菜单偏好没有继承");
    require(preferences.render==dfv::RenderQuality{},"默认画质必须保持无限制纹理和原材质");
    require(preferences.viewport.sharpen==0,"旧偏好应默认关闭锐化");
    {QSettings legacy(preferences_file,QSettings::IniFormat);legacy.setValue("viewport/sharpenPercent",75);}
    require(dfv::editor::ApplicationSettings::load(preferences_file).viewport.sharpen==.75f,"旧百分数锐化未换算为小数");
    int apply_count=0,save_count=0;dfv::editor::ApplicationSettings active_preferences=preferences;QStringList active_roots=loaded.content_roots;
    auto dialog_test=[&](auto action) {
      std::exception_ptr failure;
      QTimer::singleShot(30,[&]{auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());try{require(dialog,"项目设置没有创建对话框");action(dialog);}catch(...){failure=std::current_exception();if(dialog)dialog->reject();}});
      const bool accepted=dfv::editor::edit_project_settings(nullptr,loaded,preferences,preferences_file,true,[&](bool saved){++apply_count;if(saved)++save_count;active_preferences=preferences;active_roots=loaded.content_roots;},
        []{dfv::runtime::CacheSummary s;s.vram=64000000;s.device="OptiX Test";return s;});
      if(failure)std::rethrow_exception(failure);return accepted;
    };
    auto buttons=[](QDialog *d){return d->findChild<QDialogButtonBox *>("ProjectSettingsButtons");};
    require(dialog_test([&](QDialog *d){
      auto *tabs=d->findChild<QTabWidget *>("ProjectSettingsTabs");require(tabs&&tabs->count()==4&&tabs->tabText(1)==QStringLiteral("渲染")&&tabs->tabText(2)==QStringLiteral("物理")&&tabs->tabText(3)==QStringLiteral("角色"),"项目设置未按功能拆成选项卡");
      auto *ground=d->findChild<QCheckBox *>("PhysicsGround");require(ground&&ground->isChecked(),"缺少虚拟地面设置");ground->setChecked(false);auto *refresh=d->findChild<QLineEdit *>("PhysicsRefreshHz");require(refresh&&refresh->text()=="4","物理刷新率默认值错误");refresh->setText("7.5e1");
      auto *history=d->findChild<QSpinBox *>("HistoryLimit");require(history&&history->value()==80,"资源与保存缺少历史上限");history->setValue(60);
      auto *libraries=d->findChild<QToolButton *>("librariesCollapse"),*save_file=d->findChild<QToolButton *>("saveFileCollapse");
      require(libraries&&save_file&&libraries->isChecked()&&save_file->isChecked(),"资源页缺少两个折叠模块");
      if(argc>1){QDir().mkpath(QString::fromLocal8Bit(argv[1]));d->grab().save(QString::fromLocal8Bit(argv[1])+"/resources.png");}
      libraries->click();require(d->findChild<QWidget *>("librariesSection")->isHidden(),"资源路径模块没有折叠");tabs->setCurrentIndex(1);
      auto *cache=d->findChild<QDoubleSpinBox *>("ViewCacheMB");
      auto *usage=d->findChild<QLabel *>("ViewCacheUsage");
      auto *page=qobject_cast<QScrollArea *>(tabs->currentWidget());
      require(page&&cache&&usage&&cache->value()==1024&&usage->text().contains("/ 32.00 MB"),"缓存容量或估算错误");
      d->resize(760,490);QApplication::processEvents();
      auto *editor=cache->findChild<QLineEdit *>();page->verticalScrollBar()->setValue(0);
      auto wheel=[&](int delta){QWheelEvent e(QPointF(2,2),editor->mapToGlobal(QPoint(2,2)),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(editor,&e);};
      wheel(-120);require(cache->value()==1024&&page->verticalScrollBar()->value()>0,"未选中缓存参数时滚轮未滚动渲染页");
      page->ensureWidgetVisible(cache);QApplication::processEvents();
      const auto style=cache->styleSheet();
      QMouseEvent press(QEvent::MouseButtonPress,QPointF(2,2),editor->mapToGlobal(QPoint(2,2)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
      QApplication::sendEvent(editor,&press);wheel(120);
      require(cache->value()>1024&&style==cache->styleSheet(),"点击选中后未调节缓存容量或数值框样式改变");
      tabs->setCurrentIndex(0);tabs->setCurrentIndex(1);const double amount=cache->value();wheel(120);
      require(cache->value()==amount,"切换页签未清除缓存参数选择");
      editor->setText("12.5");cache->interpretText();
      require(cache->value()==12.5&&usage->text().contains("/ 12.50 MB"),"设置的物理容量未生效");
      d->resize(760,660);QApplication::processEvents();page->verticalScrollBar()->setValue(page->verticalScrollBar()->maximum());
      auto *limit=d->findChild<QComboBox *>("RenderTextureLimit");require(limit&&limit->count()==5&&limit->currentData().toInt()==0,"纹理档位或默认值错误");
      for(int value:{512,1024,2048,4096,0}) require(limit->findData(value)>=0,"纹理档位缺失");
      limit->setCurrentIndex(limit->findData(2048));d->findChild<QSpinBox *>("UiScalePercent")->setValue(140);
      d->findChild<QSpinBox *>("ViewportRenderPercent")->setValue(75);d->findChild<QComboBox *>("ViewportReconstruction")->setCurrentIndex(0);
      auto *sharpen=d->findChild<QSlider *>("ViewportSharpenStrength");require(sharpen&&d->findChild<QWidget *>("displaySection")->isAncestorOf(sharpen),"锐化没有放在界面与视口模块");sharpen->setValue(350);
      auto *sharpen_value=d->findChild<QLabel *>("ViewportSharpenValue");require(sharpen->orientation()==Qt::Horizontal&&sharpen->maximum()==2000&&sharpen_value&&sharpen_value->text()=="3.50","锐化滑块范围或小数显示错误");
      sharpen->triggerAction(QAbstractSlider::SliderSingleStepAdd);require(sharpen_value->text()=="3.51","滑块微调没有更新小数显示");sharpen->setValue(2000);require(sharpen_value->text()=="20.00","滑块上限未显示 20.00");sharpen->setValue(350);
      d->findChild<QCheckBox *>("RenderSubsurface")->setChecked(false);d->findChild<QCheckBox *>("RenderBumpNormal")->setChecked(false);d->findChild<QSpinBox *>("RenderTransparentBounces")->setValue(8);
      if(argc>1)d->grab().save(QString::fromLocal8Bit(argv[1])+"/render.png");
      buttons(d)->button(QDialogButtonBox::Save)->click();
    }),"保存项目选项卡失败");
    require(dfv::editor::ApplicationSettings::load(preferences_file)==preferences,"重开丢失画质、界面、选项卡或折叠状态");
    require(preferences.viewport.sharpen==3.5f,"锐化强度没有保存");
    require(!loaded.physics.ground&&!dfv::editor::ProjectSettings::load(file).physics.ground&&dfv::editor::ProjectSettings::load(file).physics.refresh_hz==75,"物理项目设置没有保存");
    require(preferences.render.texture_limit==2048&&!preferences.render.subsurface&&!preferences.render.bump_and_normal&&preferences.render.transparent_bounces==8,"渲染参数没有保存");
    require(dfv::editor::ApplicationSettings::load(preferences_file).view_cache_mb==12.5,"缓存容量没有保存");
    const auto before=preferences;const auto before_roots=loaded.content_roots;
    require(!dialog_test([&](QDialog *d){
      require(d->findChild<QTabWidget *>("ProjectSettingsTabs")->currentIndex()==1&&!d->findChild<QToolButton *>("librariesCollapse")->isChecked(),"对话框没有恢复页签与折叠状态");
      require(d->findChild<QComboBox *>("RenderTextureLimit")->currentData().toInt()==2048,"对话框纹理值没有恢复");
      auto *cache=d->findChild<QDoubleSpinBox *>("ViewCacheMB");require(cache->value()==12.5,"缓存容量没有恢复");cache->setValue(0);
      require(d->findChild<QSlider *>("ViewportSharpenStrength")->value()==350,"对话框锐化值没有恢复");d->findChild<QSlider *>("ViewportSharpenStrength")->setValue(900);
      d->findChild<QComboBox *>("RenderTextureLimit")->setCurrentIndex(0);d->findChild<QListWidget *>("ProjectContentRoots")->clear();buttons(d)->button(QDialogButtonBox::Cancel)->click();
    }),"取消错误地保存了设置");
    require(preferences==before&&loaded.content_roots==before_roots&&dfv::editor::ApplicationSettings::load(preferences_file)==before,"取消污染当前或持久设置");
    require(apply_count==1&&save_count==1,"保存没有通知主窗口，或取消错误地应用设置");
    require(!dialog_test([&](QDialog *d){
      auto *box=buttons(d);require(box->button(QDialogButtonBox::Apply)&&box->button(QDialogButtonBox::Apply)->text()==QStringLiteral("应用")&&box->button(QDialogButtonBox::Save)->text()==QStringLiteral("保存"),"应用和保存按钮没有拆分");
      d->findChild<QComboBox *>("RenderTextureLimit")->setCurrentIndex(0);d->findChild<QSpinBox *>("UiScalePercent")->setValue(160);
      d->findChild<QSlider *>("ViewportSharpenStrength")->setValue(1625);
      auto *tabs=d->findChild<QTabWidget *>("ProjectSettingsTabs");tabs->setCurrentIndex(3);
      auto *abdomen=tabs->currentWidget()->findChild<QCheckBox *>("AbdomenCompression");
      require(abdomen&&abdomen->isVisible()&&abdomen->isChecked(),"角色页缺少默认勾选的腹部补偿");
      if(argc>1)d->grab().save(QString::fromLocal8Bit(argv[1])+"/character.png");
      abdomen->click();require(loaded.abdomen_compression,"未应用的腹部设置已影响项目");
      auto *roots=d->findChild<QListWidget *>("ProjectContentRoots");roots->clear();roots->addItem(a);
      box->button(QDialogButtonBox::Apply)->click();require(d->isVisible()&&apply_count==2&&save_count==1,"应用没有保持窗口打开或通知主窗口");
      require(!loaded.abdomen_compression&&dfv::editor::ProjectSettings::load(file).abdomen_compression,"应用未关闭当前补偿或提前写入项目文件");
      abdomen->click();
      require(active_preferences.viewport.sharpen==16.25f,"应用没有更新视口锐化");d->findChild<QSlider *>("ViewportSharpenStrength")->setValue(0);
      require(active_preferences.render.texture_limit==512&&active_preferences.ui_percent==160&&active_roots==QStringList{a},"应用未将最新画质、界面和资源路径传给主窗口");
      require(dfv::editor::ApplicationSettings::load(preferences_file)==before&&dfv::editor::ProjectSettings::load(file).content_roots==before_roots,"应用不应写入磁盘配置");
      d->findChild<QComboBox *>("RenderTextureLimit")->setCurrentIndex(1);roots->clear();box->button(QDialogButtonBox::Cancel)->click();
    }),"应用后取消错误地执行保存");
    require(preferences==active_preferences&&loaded.content_roots==active_roots&&apply_count==2,"取消没有丢弃未应用的改动，或撤销了已应用的设置");
    require(dialog_test([&](QDialog *d){
      require(d->findChild<QComboBox *>("RenderTextureLimit")->currentData().toInt()==512&&d->findChild<QListWidget *>("ProjectContentRoots")->count()==1,"重新打开没有保留当前已应用设置");
      require(d->findChild<QTabWidget *>("ProjectSettingsTabs")->currentIndex()==3&&!d->findChild<QCheckBox *>("AbdomenCompression")->isChecked(),"取消未保留已应用的腹部补偿状态");
      d->findChild<QToolButton *>("characterDeformationCollapse")->click();
      buttons(d)->button(QDialogButtonBox::Save)->click();
    }),"先应用后保存失败");
    require(apply_count==3&&save_count==2&&dfv::editor::ApplicationSettings::load(preferences_file)==preferences&&dfv::editor::ProjectSettings::load(file).content_roots==QStringList{a},"先应用后保存没有持久化全部参数与资源路径");
    loaded=dfv::editor::ProjectSettings::load(file);preferences=dfv::editor::ApplicationSettings::load(preferences_file);
    require(!loaded.abdomen_compression&&preferences.settings_tab==3&&!preferences.expanded.value("characterDeformation",true),"重启后角色页、折叠或腹部补偿设置丢失");
    require(dialog_test([&](QDialog *d){
      d->findChild<QToolButton *>("characterDeformationCollapse")->click();
      auto *abdomen=d->findChild<QCheckBox *>("AbdomenCompression");require(abdomen->isVisible()&&!abdomen->isChecked(),"重开项目后腹部补偿未保持关闭");
      abdomen->click();buttons(d)->button(QDialogButtonBox::Save)->click();
    })&&dfv::editor::ProjectSettings::load(file).abdomen_compression,"重新启用腹部补偿后保存失败");
    require(preferences.skin_lod==dfv::skin::default_lod,"旧设置未沿用四档微观皮肤默认值");
    require(dialog_test([&](QDialog *d){
      auto *tabs=d->findChild<QTabWidget *>("ProjectSettingsTabs");tabs->setCurrentIndex(1);
      auto *page=qobject_cast<QScrollArea *>(tabs->currentWidget());
      auto *levels=d->findChild<QTabWidget *>("SkinLodTabs");
      auto *start=d->findChild<QDoubleSpinBox *>("SkinLod2BlendStart");
      auto *range=d->findChild<QDoubleSpinBox *>("SkinLodMultiplier");
      auto *last=d->findChild<QSpinBox *>("SkinLod2MidBudget");
      auto *group=d->findChild<QWidget *>("viewCacheSection");
      auto *collapse=d->findChild<QToolButton *>("viewCacheCollapse");
      auto *priority=d->findChild<QCheckBox *>("SkinLodPriority");
      auto *tiles=d->findChild<QSpinBox *>("SkinLodTiles");
      auto *first=d->findChild<QSpinBox *>("SkinLodFirstBudget");
      auto *passes=d->findChild<QSpinBox *>("SkinLodPasses");
      auto *progress=d->findChild<QCheckBox *>("SkinLodProgress");
      require(group&&collapse&&!d->findChild<QToolButton *>("skinLodCollapse")&&group->isAncestorOf(levels)&&
              group->isAncestorOf(priority)&&group->findChild<QDoubleSpinBox *>("ViewCacheMB"),"微观皮肤与视图缓存未共用折叠组");
      require(priority&&priority->isChecked()&&progress&&progress->isChecked()&&tiles&&first&&passes&&tiles->value()==8&&
              first->value()==dfv::skin::default_lod.first_budget&&passes->value()==2,"近处优先的默认设置错误");
      collapse->click();require(!priority->isVisible()&&!levels->isVisible(),"折叠缓存时仍显示 LOD");
      collapse->click();priority->click();require(!tiles->isEnabled()&&!first->isEnabled()&&!passes->isEnabled()&&!progress->isEnabled(),"关闭预览仍可编辑分区");
      priority->click();QApplication::processEvents();
      if(argc>1){
        page->ensureWidgetVisible(priority,50,210);QApplication::processEvents();
        d->grab().save(QString::fromLocal8Bit(argv[1])+"/priority.png");
      }
      require(levels&&levels->count()==4&&levels->currentIndex()==2&&!levels->findChild<QScrollArea *>()&&
              range&&start&&last&&start->value()==76&&last->value()==105000,"微观皮肤全局页的档位、滚动区或默认值错误");
      d->resize(760,460);QApplication::processEvents();page->ensureWidgetVisible(start);QApplication::processEvents();
      auto *edit=start->findChild<QLineEdit *>();
      auto wheel=[&]{QWheelEvent e(QPointF(3,3),edit->mapToGlobal(QPoint(3,3)),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(edit,&e);};
      const int y=page->verticalScrollBar()->value();wheel();
      require(start->value()==76&&page->verticalScrollBar()->value()<y,"未选中 LOD 行时未滚动外层页面");
      page->ensureWidgetVisible(start);QApplication::processEvents();
      const auto style=start->styleSheet();
      QMouseEvent click(QEvent::MouseButtonPress,QPointF(3,3),edit->mapToGlobal(QPoint(3,3)),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
      QApplication::sendEvent(edit,&click);wheel();
      require(start->value()==77&&style==start->styleSheet(),"选中 LOD 数值框后未调参或改写了箭头样式");
      if(argc>1)d->grab().save(QString::fromLocal8Bit(argv[1])+"/lod-selected.png");
      levels->setCurrentIndex(0);levels->setCurrentIndex(2);wheel();
      require(start->value()==77,"切换微观档位后没有清除滚轮选择");
      auto *input=range->findChild<QLineEdit *>();input->setText("32.125");range->interpretText();
      require(range->value()==32.125,"全局距离倍率手动输入被截断");
      auto *row=d->findChild<QWidget *>("SkinLodMultiplierRow");
      auto *rules=dynamic_cast<dfv::editor::parameter_widgets::SettingsButtons *>(row->findChild<QWidget *>("parameterSettings"));
      require(rules,"全局倍率缺少范围或精度按钮");
      rules->commit({true,1,10,.25});require(range->value()==10,"全局距离自定义范围未生效");
      rules->commit({false,1,10,.25});input->setText("24.25");range->interpretText();
      require(range->value()==24.25,"关闭限制后全局距离仍被截断");
      auto *end=d->findChild<QDoubleSpinBox *>("SkinLod2FadeEnd");end->setValue(100);
      buttons(d)->button(QDialogButtonBox::Apply)->click();
      require(active_preferences.skin_lod==dfv::skin::default_lod&&d->findChild<QLabel *>("ProjectSettingsStatus")->text().contains("LOD 2"),
              "乱序的距离覆盖了当前配置或没有提示具体档位");
      end->setValue(680);last->setValue(215000);
      tiles->setValue(12);first->setValue(72000);passes->setValue(1);progress->click();priority->click();
      d->findChild<QSpinBox *>("SkinLod0Grid")->setValue(444);
      buttons(d)->button(QDialogButtonBox::Apply)->click();
      require(active_preferences.skin_lod.multiplier==24.25&&active_preferences.skin_lod.levels[2].fade_end==680&&
          dfv::editor::ApplicationSettings::load(preferences_file).skin_lod==dfv::skin::default_lod,"应用 LOD 未生效或提前写入了磁盘");
      page->ensureWidgetVisible(last);QApplication::processEvents();
      require(page->viewport()->rect().contains(last->mapTo(page->viewport(),last->rect().center())),"外层滚动条无法到达最后一个 LOD 参数");
      buttons(d)->button(QDialogButtonBox::Save)->click();
    }),"保存微观皮肤设置失败");
    loaded=dfv::editor::ProjectSettings::load(file);preferences=dfv::editor::ApplicationSettings::load(preferences_file);
    require(preferences.skin_lod==active_preferences.skin_lod&&preferences.skin_lod.levels[0].grid==444&&
            !preferences.skin_lod.priority&&!preferences.skin_lod.progress&&preferences.skin_lod.tiles==12&&preferences.skin_lod.first_budget==72000&&preferences.skin_lod.passes==1&&
            preferences.skin_lod.levels[2].mid_budget==215000&&preferences.skin_lod.levels[1]==dfv::skin::default_lod.levels[1],
            "微观设置重载丢失或不同档位串值");
    require(!dialog_test([&](QDialog *d){
      auto *global=d->findChild<QDoubleSpinBox *>("SkinLodMultiplier");
      require(global->value()==24.25&&global->singleStep()==.25&&global->maximum()>32,"全局倍率精度和范围未随设置重载");
      d->findChild<QPushButton *>("SkinLodResetLevel")->click();
      require(d->findChild<QDoubleSpinBox *>("SkinLod2FadeEnd")->value()==448&&global->value()==24.25&&
              d->findChild<QSpinBox *>("SkinLod0Grid")->value()==444,"恢复本档影响了其他档位");
      d->findChild<QPushButton *>("SkinLodResetAll")->click();
      require(d->findChild<QCheckBox *>("SkinLodPriority")->isChecked()&&d->findChild<QCheckBox *>("SkinLodProgress")->isChecked()&&
              d->findChild<QSpinBox *>("SkinLodTiles")->value()==8&&
              d->findChild<QSpinBox *>("SkinLodPasses")->value()==2&&global->value()==1&&d->findChild<QSpinBox *>("SkinLod0Grid")->value()==388,"恢复全部微观档位失败");
      buttons(d)->button(QDialogButtonBox::Cancel)->click();
    })&&preferences.skin_lod.multiplier==24.25,"取消错误地保存了重置后的微观设置");
    for(int limit:{512,1024,2048,4096,0}){preferences.render.texture_limit=limit;preferences.save(preferences_file);require(dfv::editor::ApplicationSettings::load(preferences_file).render.texture_limit==limit,"纹理精度重新启动后被重置");}
    for(float value:{0.f,0.35f,20.f}){preferences.viewport.sharpen=value;preferences.save(preferences_file);require(dfv::editor::ApplicationSettings::load(preferences_file).viewport.sharpen==value,"锐化边界值未持久保存");}
    preferences.viewport.sharpen=20.01f;rejected=false;try{preferences.save(preferences_file);}catch(...){rejected=true;}require(rejected&&dfv::editor::ApplicationSettings::load(preferences_file).viewport.sharpen==20,"非法锐化值覆盖了配置");
    dfv::ir::Material material;material.subsurface=.7f;material.translucency_texture=3;material.bump_texture=4;material.normal_texture=5;material.displacement_texture=6;
    require(dfv::ir::viewport_material(material,{})==material,"默认材质画质发生变化");
    const auto simplified=dfv::ir::viewport_material(material,{0,32,false,false});
    require(simplified.subsurface==0&&simplified.translucency_texture==3&&simplified.bump_texture==-1&&simplified.normal_texture==-1&&simplified.displacement_texture==6,"视口材质降级范围错误");
    require(material.subsurface==.7f&&material.bump_texture==4,"渲染质量写回了原场景材质");
    material.thin_walled=true;material.translucency=.4f;
    const auto thin=dfv::ir::viewport_material(material,{0,32,false,true});require(thin.translucency_texture==3&&thin.translucency==.4f,"关闭皮肤 SSS 破坏薄壁透光");
    {
      dfv::runtime::CacheSnapshot data;
      data.summary.device="OptiX Test";data.summary.vram=16000000000ull;
      data.summary.device_bytes=1900000000;
      data.summary.skin.bytes=160000000;data.summary.skin.entries=2;
      for(int i=0;i<2;++i){
        auto &view=data.views.emplace_back();
        view.id=2-i;view.active=i==0;view.bytes=100000000;
        view.models.push_back({"Hand",2,196608,392000,1536,96500,196608,215});
        for(int j=0;j<1536;++j)view.pages.push_back({size_t(j+1),4608,size_t(1+(j%3==0))});
      }
      data.events={"写入 #2","写入 #1"};
      QWidget host;
      auto open=[&]{dfv::editor::show_cache_inspector(&host,[&]{return data;});};
      open();open();QApplication::processEvents();
      auto *d=host.findChild<QDialog*>("DeveloperCacheInspector");
      require(d&&host.findChildren<QDialog*>("DeveloperCacheInspector").size()==1&&!d->isModal(),"开发者窗口没有复用");
      auto *tree=d->findChild<QTreeWidget*>("ResidentViews");
      auto *address=d->findChild<QLabel*>("CachePageAddress");
      require(tree&&tree->topLevelItemCount()==2&&address&&address->text().contains("#1"),"缺少驻留数据或物理页映射");
      require(!tree->verticalScrollBar()->maximum()&&!tree->horizontalScrollBar()->maximum(),"开发者表格有嵌套滚动条");
      if(argc>1)d->grab().save(QString::fromLocal8Bit(argv[1])+"/cache.png");
      tree->setCurrentItem(tree->topLevelItem(1));
      require(d->findChild<QLabel*>("CacheModelInfo")->text().startsWith("#1"),"切换历史视图失败");
      for(auto *b:d->findChildren<QPushButton*>())if(b->text()==QStringLiteral("下一组"))b->click();
      require(address->text().contains("#1025"),"下一组顶点页未显示");
      auto *pause=d->findChild<QCheckBox*>("PauseCacheRefresh");pause->click();
      for(int id=3;id<=45;++id){
        auto &v=data.views.emplace_back();v.id=id;v.crowd=true;v.bytes=15371236;
        v.models.push_back({"Crowd",-1,21832,41601});
      }
      ++data.revision;pause->click();QApplication::processEvents();
      // 表格高度改变后，Qt 在下一轮事件中更新外层滚动范围。
      QApplication::processEvents();
      auto *outer=d->findChild<QScrollArea*>();
      require(outer&&outer->verticalScrollBar()->maximum()>0,"长列表外层页面未展开");
      require(!tree->verticalScrollBar()->maximum(),"长列表内部发生垂直滚动");
      require(!tree->horizontalScrollBar()->maximum(),"长列表内部发生水平滚动");
      require(!outer->horizontalScrollBar()->maximum(),"长列表超出页面宽度");
      outer->ensureWidgetVisible(tree->viewport());
      const auto last=tree->visualItemRect(tree->topLevelItem(44));
      require(!last.isEmpty()&&tree->viewport()->rect().contains(last.center()),"最后一个缓存节点被截断");
      pause->click();
      data.views.clear();++data.revision;pause->click();
      require(tree->topLevelItemCount()==0&&!address->isVisible(),"缓存清空后仍显示旧顶点页");
      d->close();
    }
    QFile corrupt(file);require(corrupt.open(QIODevice::WriteOnly),"无法写入损坏用例");corrupt.write("{");corrupt.close();
    rejected=false;try {dfv::editor::ProjectSettings::load(file);} catch(...) {rejected=true;}require(rejected,"损坏配置被静默覆盖");
    std::cout<<"项目选项卡、折叠模块、应用/保存/取消、旧偏好继承、全部纹理档位、材质降级与原场景保护：PASS\n";
  } catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
