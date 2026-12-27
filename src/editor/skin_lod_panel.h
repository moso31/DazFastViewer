#pragma once
#include "editor/parameter_widgets.h"
#include "skin/lod.h"
#include <QFormLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace dfv::editor {
// 全部四档共用项目设置的滚动页。每个参数保留独立的控件和编辑规则。
class SkinLodPanel final:public QWidget {
  skin::LodSettings draft_;
  QWidget *dialog_;
  QTabWidget *tabs_=nullptr;
  QLabel *summary_=nullptr;
  std::array<std::vector<std::function<void()>>,5> resets_;

  void preview(){
    if(!summary_||tabs_->currentIndex()<0)return;
    const auto &q=draft_.levels[size_t(tabs_->currentIndex())];
    const auto mm=[&](double v){return QString::number(v*draft_.multiplier,'g',7);};
    summary_->setText(QStringLiteral("角色倍率为 1× 时，%1–%2 mm 过渡到中景，%3–%4 mm 逐渐淡出。")
      .arg(mm(q.blend_start),mm(q.blend_end),mm(q.fade_start),mm(q.fade_end)));
  }
  void number(QFormLayout *form,int group,const QString &id,const QString &caption,double &value,double initial,
              double step,const QString &hint){
    auto *spin=parameter_widgets::number(id);
    spin->setValue(value);spin->setToolTip(hint);
    auto *label=new QLabel(caption);label->setToolTip(hint);
    const auto key="project/"+id.toStdString();
    parameter_widgets::Settings rules;rules.step=step;
    spin->setProperty("numericDecorated",true);
    auto *row=parameter_widgets::decorate_number(dialog_,spin,key,label,rules);
    form->addRow(label,row);value=spin->value();
    connect(spin,&QDoubleSpinBox::valueChanged,this,[this,&value](double v){value=v;preview();});
    resets_[group].push_back([spin,initial,rules,row]{
      for(auto *widget:row->findChildren<QWidget *>())
        if(auto *buttons=dynamic_cast<parameter_widgets::SettingsButtons *>(widget))buttons->commit(rules);
      spin->setValue(initial);
    });
  }
  void count(QFormLayout *form,int group,const QString &id,const QString &caption,int &value,int initial,
             int step,const QString &hint,int minimum=1,int maximum=std::numeric_limits<int>::max()){
    auto *spin=new QSpinBox;spin->setObjectName(id);spin->setRange(minimum,maximum);
    spin->setKeyboardTracking(false);spin->setFocusPolicy(Qt::StrongFocus);spin->setSingleStep(step);
    spin->setValue(value);spin->setToolTip(hint);
    auto *label=new QLabel(caption);label->setToolTip(hint);form->addRow(label,spin);
    for(QWidget *w:{static_cast<QWidget *>(spin),static_cast<QWidget *>(label)}){
      w->setProperty("numericRow","project/"+id);w->setProperty("numericLabel",QVariant::fromValue<QObject *>(label));
    }
    connect(spin,&QSpinBox::valueChanged,this,[&value](int v){value=v;});
    resets_[group].push_back([spin,initial]{spin->setValue(initial);});
  }
public:
  SkinLodPanel(QWidget *dialog,const skin::LodSettings &lod):draft_(lod),dialog_(dialog){
    auto *body=new QVBoxLayout(this);body->setContentsMargins(0,0,0,0);
    auto *priority=parameter_widgets::checkbox(QStringLiteral("大网格优先显示近处细节"),"SkinLodPriority");
    priority->setChecked(draft_.priority);body->addWidget(priority);
    auto *options=new QWidget;auto *fields=new QFormLayout(options);fields->setContentsMargins(0,0,0,0);body->addWidget(options);
    const auto &defaults=skin::default_lod;
    count(fields,4,"SkinLodTiles",QStringLiteral("每边分区数"),draft_.tiles,defaults.tiles,1,
      QStringLiteral("按画面深度和离中心的距离选取优先区域。8 表示 8 × 8 个分区，分区越多，首轮越集中。"),2,128);
    count(fields,4,"SkinLodFirstBudget",QStringLiteral("首轮新增中点上限"),draft_.first_budget,defaults.first_budget,10000,
      QStringLiteral("首轮临时网格的中点预算。降低可以更快看到纹理，增加可以保留更多细节。"));
    count(fields,4,"SkinLodPasses",QStringLiteral("快速预览轮数"),draft_.passes,defaults.passes,1,
      QStringLiteral("先显示近处，再扩大精细区域。每轮都会重新采样。使用 1 轮可尽快开始最终网格。"),1,3);
    auto *progress=parameter_widgets::checkbox(QStringLiteral("最终细分时提前显示部分结果"),"SkinLodProgress");
    progress->setChecked(draft_.progress);
    progress->setToolTip(QStringLiteral("在足够大的网格上优先计算一批最终顶点，先显示更清晰的近处细节，再补齐其余部分。会增加一次网格上传。"));
    fields->addRow(progress);
    connect(progress,&QCheckBox::toggled,this,[this](bool on){draft_.progress=on;});
    resets_[4].push_back([progress]{progress->setChecked(skin::default_lod.progress);});
    options->setEnabled(draft_.priority);
    connect(priority,&QCheckBox::toggled,this,[this,options](bool on){draft_.priority=on;options->setEnabled(on);});
    resets_[4].push_back([priority]{priority->setChecked(skin::default_lod.priority);});
    auto *guide=new QLabel(QStringLiteral("仅在高预算视图首次细分时预览，移动镜头会取消旧任务。最终网格仍按下方 LOD 参数生成。"));
    guide->setWordWrap(true);body->addWidget(guide);
    auto *note=new QLabel(QStringLiteral("按画面短边覆盖的皮肤基型尺寸（毫米）切换。每个角色自动计入自身和父级缩放，分轴缩放按画面上拉伸最大的方向折算。全局倍率与角色的细节距离倍率相乘，数值越大，细节保留得越远。"));
    note->setWordWrap(true);body->addWidget(note);
    auto *global=new QFormLayout;body->addLayout(global);
    number(global,4,"SkinLodMultiplier",QStringLiteral("全局距离倍率"),draft_.multiplier,1,.1,
      QStringLiteral("所有档位共用。全局 2 倍、角色 4 倍时，视口性能统计显示 8 倍。"));
    tabs_=new QTabWidget;tabs_->setObjectName("SkinLodTabs");body->addWidget(tabs_);
    const QStringList names{QStringLiteral("轻量"),QStringLiteral("标准"),QStringLiteral("精细"),QStringLiteral("超精细")};
    for(int i=0;i<4;++i){
      auto &q=draft_.levels[i];
      const auto &d=skin::default_lod.levels[i];
      const QString id="SkinLod"+QString::number(i);
      auto *page=new QWidget;auto *form=new QFormLayout(page);
      tabs_->addTab(page,QStringLiteral("LOD %1 · %2").arg(i).arg(names[i]));
      number(form,i,id+"BlendStart",QStringLiteral("近景过渡开始（mm）"),q.blend_start,d.blend_start,1,
        QStringLiteral("在这个尺寸以内使用近景网格与预算。"));
      number(form,i,id+"BlendEnd",QStringLiteral("完全进入中景（mm）"),q.blend_end,d.blend_end,1,
        QStringLiteral("过渡期间逐渐改变网格间距和可用中点数。"));
      number(form,i,id+"FadeStart",QStringLiteral("远景淡出开始（mm）"),q.fade_start,d.fade_start,1,
        QStringLiteral("从这里开始逐渐减弱微观起伏。"));
      number(form,i,id+"FadeEnd",QStringLiteral("完全淡出（mm）"),q.fade_end,d.fade_end,1,
        QStringLiteral("达到此尺寸后使用原网格。"));
      auto *line=new QFrame;line->setFrameShape(QFrame::HLine);form->addRow(line);
      count(form,i,id+"Grid",QStringLiteral("近景长边分段目标"),q.grid,d.grid,10,
        QStringLiteral("沿画面长边的目标网格密度。实际细分也受采样密度、最小步长与预算限制。"));
      count(form,i,id+"MidGrid",QStringLiteral("中景短边分段目标"),q.mid_grid,d.mid_grid,10,
        QStringLiteral("沿画面短边的目标网格密度。中景保留按实际像素过滤的下限。"));
      number(form,i,id+"Samples",QStringLiteral("近景每像素采样数"),q.samples,d.samples,.1,
        QStringLiteral("每像素沿单一方向的网格采样目标。只控制微观细分，与路径追踪采样次数独立。"));
      number(form,i,id+"MinStep",QStringLiteral("最小步长（μm）"),q.min_step_um,d.min_step_um,.01,
        QStringLiteral("极近景细分的基础间距下限。越小越精细，越容易达到预算。"));
      const auto budgetHint=QStringLiteral("单个角色表面或焊接组合的新增中点上限。每个中点通常新增约 2 个三角面。");
      count(form,i,id+"Budget",QStringLiteral("近景新增中点上限"),q.budget,d.budget,10000,budgetHint);
      count(form,i,id+"MidBudget",QStringLiteral("中景新增中点上限"),q.mid_budget,d.mid_budget,1000,budgetHint);
    }
    tabs_->setCurrentIndex(2);
    summary_=new QLabel;summary_->setObjectName("SkinLodSummary");summary_->setWordWrap(true);body->addWidget(summary_);
    connect(tabs_,&QTabWidget::currentChanged,this,[this]{preview();});preview();
    auto *warning=new QLabel(QStringLiteral("调高距离、密度或预算会增加准备时间和显存开销。可在视口的“性能统计”中查看是否触及预算。"));
    warning->setWordWrap(true);body->addWidget(warning);
    auto *buttons=new QHBoxLayout;body->addLayout(buttons);buttons->addStretch();
    for(bool all:{false,true}){
      auto *reset=new QPushButton(all?QStringLiteral("恢复全部 LOD 默认值"):QStringLiteral("恢复本档默认值"));
      reset->setObjectName(all?"SkinLodResetAll":"SkinLodResetLevel");buttons->addWidget(reset);
      reset->setToolTip(all?QStringLiteral("恢复全局倍率和四档的数值、范围与步长。"):QStringLiteral("只恢复当前档的数值、范围与步长，保留全局倍率。"));
      connect(reset,&QPushButton::clicked,this,[this,all]{
        for(int i=0;i<int(resets_.size());++i)if(all||i==tabs_->currentIndex())for(auto &reset:resets_[i])reset();
      });
    }
  }
  skin::LodSettings value()const{draft_.validate();return draft_;}
};
}
