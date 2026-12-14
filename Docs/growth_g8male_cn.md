# G8M 生长与体态适配

G8M 的「生长与体重」用「整体体型」调节下文的男性身架和肌肉，用独立的「肥胖」调节全身胖瘦。在这个组合上，腰宽偏移调节腰线，胸部丰满偏移通过 Pectorals Under Curve、Pectorals Diameter 和 Pectorals Cleavage 调节胸肌。两项偏移的默认值都是 0。[生长面板说明](growth_weight_ui_cn.md)

## 参照场景

`H:/G1/Scenes/test7.duf` 中有两名 G8M，分别显示为 `Lee 8` 和 `Lee 8 (2)`。两者都有 `CTRLLee8 = 1`、`FBMLee8 = -1`；这些角色身份参数不由生长模块接管。

| 参数 | 较壮参照 | 较瘦参照 |
| --- | ---: | ---: |
| Bodybuilder | 0.5 | 0 |
| Stocky | 0.5 | -0.5（场景解除限位） |
| Lithe | 0 | 0.35 |
| Weight | 0 | -0.25 |
| Heavy（直接输入） | 0.05 | 0 |
| Portly | 0.25 | 0 |
| Body Size | 0.5 | -0.15 |
| Youth Morph | 0 | 0.5 |
| Youth Weight | 0 | -0.5 |
| Youth Head Proportion | 0 | 0.8 |
| Height | -1 | 0.3 |
| Legs Length | 0.25 | 0 |
| Hand Propagating Scale | 0.1 | -0.1 |
| Foot Propagating Scale | 0.1 | -0.1 |
| Head Propagating Scale | 0.05 | -0.05 |
| Fingers Length | 0.25 | 0.25 |
| Foot Length | 0.25 | 0.25 |
| 场景 Scale | 0.86 | 1.0825 |

这些数值作为体态端点的设计参照。对照生长配方时统一曲线 Scale，避免原场景的身高差掩盖体态差异。成年建议对照“体格 1、肥胖 0.5”与“体格 0、肥胖 0.25”；它们不是原场景全部参数的复制。

## 场景补充盘点

2026-11-16 补充检查了 `H:/G1/Scenes` 和 `H:/G3/Scenes` 下的 918 个 DUF，其中 64 个场景包含 Lee，共 122 条 Lee 实例记录；另检查 19 个 DUFEX，其中 14 个包含 Lee 的底稿，共 28 条实例记录。它们包含同一角色在不同存档中的重复记录，不是 122 个不同人物。读取均成功，原场景没有改写。

盘点同时读取角色根节点和 `#geometry`、`#geometry-1` 等几何节点上的通道。正式配方已接管 Stocky、Lithe、Youth Head Proportion 等身体参数，每次应用都写入绝对值，不再把原场景的这些输入作为隐含偏置。

在这些 Lee 实例记录中，未找到实际保存名称为 `Strong` 或 `Petite` 的全身通道；壮实、纤细方向的主要资产名称是 **Stocky** 和 **Lithe**。本机还安装了 Strong Shoulders、Strong Biceps 等局部参数，本次场景盘点未发现 Lee 启用这些参数。

| 参数 | 非零记录数 | 常见保存值 | 正式配方处理 |
| --- | ---: | --- | --- |
| Stocky | 114 | 0.5、-0.5，少量 0.25 | 纳入体格轴，负责全身粗壮程度；肩胸缩放降为局部修正 |
| Lithe | 63 | 0.35、0.85 | 纳入体格轴，补足纤细骨架端；与肥胖轴的 Thin 区分 |
| Bodybuilder | 58 | 主要 0.5 | 保留肌肉补充，与 Stocky 共同构建壮实端 |
| Youth Head Proportion | 64 | 主要 0.8，少量 1、-1 | 纳入年龄轴，随 Youth Morph 退出，成年归零 |
| Youth Shape Narrow | 2 | 1 | 纳入年龄轴，幼年最多 0.5，避免与 Lithe 过度收窄 |
| Youth Shape Adjust | 2 | 0.4 | 纳入年龄轴，幼年最多 0.2，成年归零 |
| Youth Posture | 2 | 1 | 保留为独立姿势选项，暂不自动并入体格或肥胖 |
| Heavy | 58 | 主要 0.05，个别 -0.25 | 清零直接输入，由 Weight 的 ERC 驱动；Thin 同样处理 |
| Portly | 58 | 0.25 | 已纳入肥胖轴，继续保留 |

`17.duf`、`17b.duf` 中较瘦的 Lee 同时使用 Youth Shape Narrow = 1、Youth Shape Adjust = 0.4、Youth Posture = 1、Youth Head Proportion = 1；test7 中没有前三项，头部比例为 0.8。因此真实场景验收同时覆盖 test7 与 17b。

### 分工与权重

体格轴的壮实端采用 **Stocky + Bodybuilder**，分别负责全身体架和肌肉；纤细端以 **Lithe** 为主。中性端将这三个受管理的通道归零。角色身份控制、独立脸型混合和 Youth Posture 保留。

Stocky、Lithe 分别含 16384、12604 个非零顶点差值，且各有 532 条关节中心／末端修正公式。Thin 没有这组骨架修正，所以只降低 Weight 不能替代 Lithe。它们均可由现有 ERC 求值链处理，补充它们不需要移植女性 Morph。

Stocky 和 Lithe 的原始顶点位移方向高度相反。对本机 G8M 基础网格做线性最小二乘，`Stocky = -0.5 + Lithe = 0.35` 的顶点位移约可由 `Lithe = 1.013` 近似，仍有约 0.28 cm 的顶点残差 RMS。这个比较只包含原始 Morph 差值，**没有验证最终蒙皮、关节修正、姿势或衣物效果**；它说明不能把“负 Stocky + Lithe”与另一个完整纤细配方重复相加，不能当作等价替换结论。

Stocky 的安装资产默认范围为 0～1，test7 的负值来自场景解除限位。正式配方的纤细端使用 Lithe = 1、Stocky = 0，既接近上述原始位移的强度，也能在普通限位资产上工作；应用后不会残留原来的负 Stocky。它是通用纤细端，不承诺精确复刻 test7 的所有比例。

年龄轴同时接入 Youth Head Proportion、Youth Shape Narrow、Youth Shape Adjust，与 Youth Morph 按同一年龄进度退出，不受体格和肥胖控制。Narrow／Adjust 的幼年端取 17b 参照的一半，配合全身体架控制，避免直接叠加完整的场景配方。肥胖轴继续以 Weight 驱动 Heavy／Thin，Body Size、Portly、Glutes Size 补充分布。

完整场景记录见本机 `artifacts/g8male-audit/scene-audit.json`、`saved-audit.json`。以下系数是本项目的体态配方，不是男女解剖形态的一一对应关系。

## 当前配方与缺失能力

按 `Target::auto_fit_base` 的 `/Genesis 8/Male` 或 `/Genesis 8.1/Male` 选择男性配方。常规体态以 test7 和 17b 的 G8M 为参照，婴儿形态另覆盖原生 G8.1M。

| 调节用途 | G8M 实现 | 支持边界 |
| --- | --- | --- |
| 年龄成熟度 | Youth Morph、Youth Weight、Height、Legs Length，以及 Youth Head Proportion／Shape Narrow／Shape Adjust | 复用原年龄插值；Youth Morph 及三项幼态比例在 14 岁归零，不使用负幼态 |
| 全身体架 | Stocky、Lithe | 成年体格 1 对应 Stocky 0.5；体格 0 对应 Lithe 1；体格 0.5 时两者归零 |
| 肩胸骨架 | Shoulders Width、Chest Width | 承接 GHD Width 的年龄和体格变化，降低权重后作为局部修正 |
| 肌肉量 | Bodybuilder | 体格大于 0.5 时逐步增加，体格 1 的成年值为 0.5；8～16 岁渐入，8 岁及以下不加入成年肌肉 |
| 手脚和头部比例 | 原生 Propagating Scale、Foot Length、Fingers Length、Fingers Width、Palm Scale | 体格低于 0.5 时，手脚沿用同年龄 0.5 的比例。成年手脚 Scale 从体格 0.5 时的 0 增至体格 1 时的 0.1。手指长度为原表的四分之一，脚长为原表的 5/12 |
| 全身胖瘦 | Weight、Body Size | Weight 负值由资产 ERC 驱动 Thin，正值驱动 Heavy；清零 Heavy／Thin 的直接输入，避免叠加 |
| 局部丰满度 | Glutes Size、Portly | Portly 承接 BGM 的年龄与肥胖权重，以男性腰腹体积补充缺失的软组织表现 |
| 女性专属形变 | 不写入 Breasts Size、Voluptuous、BGM Big Girl Pear Shape | 不作为男性运行时的缺失错误报告 |
| 整组脚趾长度 | 暂不驱动 All Toes Length | 本机 G8M 标准 Body 资产没有对应控制器，保留已有脚趾形态 |
| 婴儿期衰减 | Sixus1 Genesis 8 Baby 的男性移植形态 | 在内容库找到完整的 Baby、男女基型和双向 Clone，并绑定到当前骨架后，面板开放衰减开关 |

令 `m = clamp((年龄 - 8) / 8, 0, 1)`，`f = 0.35 + 0.65m`。Stocky 为 `max(0, 体格 - 0.5) × f`，Lithe 为 `max(0, 0.5 - 体格) × 2f`，Bodybuilder 为 `max(0, 体格 - 0.5) × m`。幼年仍可调整骨架，成年肌肉只在 8～16 岁渐入。

肩胸宽度使用原 `GHD Width` 表值减去 `0.25m`，再分别乘以 0.3、0.2。Youth Head Proportion 等于非负 Youth Morph，Narrow 为其 0.625 倍，Adjust 为其 0.25 倍。1～6 岁对应 0.8／0.5／0.2，随后逐年减小，14 岁归零。0～1 岁的常规配方沿用 1 岁形态，启用婴儿期后可叠加或混合 Baby。

幼年 Head Propagating Scale 使用原表 30% 的缩头修正，并在 8～16 岁过渡到成年配方，保留 Growing Up 的头身比例变化；成年值仍随体格由 -0.05 变化到 0.05。

Heavy、Thin、Bodybuilder Size、Bodybuilder Details 每次清零的是**直接输入**；最终求值仍由 Weight、Bodybuilder 的 ERC 决定，子项不是禁用状态。清理后恢复子项资产限位，防止增肥时同时产生负 Thin，或减肥时同时产生负 Heavy。`Body Size` 与 `Glutes Size` 仍沿用原肥胖轴；`Portly` 不能重现 BGM 的梨形臀腿分布。

体格和肥胖不共享被驱动的输入通道。体格变小主要改变骨架及肌肉，肥胖变小通过 Weight 增加消瘦；两者都可能影响实际体积。用户可以组合成壮而瘦、壮而胖、纤细而瘦或纤细而胖。两项输入仍允许超出建议的 0～1，实际 Morph 写入遵守资产自身限位。缺少、锁定或无法求值的男性必要 Morph 仍在界面报告。

## 生长曲线和存档

“使用生长曲线”按当前年龄计算绝对 Scale，并补偿男性 Morph 的根缩放 ERC。规划年龄之后固定最终缩放与年龄形态，调整体格或肥胖仍然生效。

### 男性婴儿形态

选中 G8M 或 G8.1M 角色，在生长面板勾选“启用婴儿期衰减”。默认起始强度为 0.6，从 0 岁线性衰减到 7 岁。勾选“与原生长参数混合”时，男性常规生长形变乘以剩余权重。取消勾选时，两套形变叠加。Baby 自带的整体缩小由生长模块接管，仍可单独设置曲线或每年增长。

打开角色时，程序从配置的内容库读取 Sixus1 的 Genesis 8 Baby 和 Genesis 8 男女基础角色的异性 Clone。两套 Clone 和材质区域共同确定对应顶点，其余区域在对应的三角面内插值。生成的男性形态使用男性顶点编号，关节中心、末端和朝向以男性静止骨架为起点。随包的闭眼和关节弯曲修正从当前男性角色的表情或姿势通道取值，按 Baby 权重混入。转换在内存中完成。

DUFEX 保存每个角色的衰减设置和形态权重。以前版本保存的男性开关按当时的关闭状态恢复。如果重开时内容库缺少移植资产，程序在兼容性记录中提示，并恢复常规男性生长形态。

男性首次应用生长形态或启用曲线后，单独隔离 Youth Morph 对根节点的 `scale/general` 公式。该公式按 `-0.445 × Youth Morph` 扣减原始 Scale；例如 17b 中一名 Lee 的原始 Scale 只有 6.1%，幼年值会将它减成负数，无法再靠外层倍率补偿。隔离仅针对整体缩放，保留顶点和局部骨骼修正，整体尺寸由生长模块控制；关闭曲线后仍保留隔离，继续支持原有按年增长方式。

首次添加生长组不改变现有外形；编辑年龄、体格或肥胖时才应用配方。首次勾选曲线沿用既有行为，先应用曲线缩放。仅关闭曲线不重写形体。角色身份、表情、姿势和其他实例保持独立。

复用现有 DUFEX 存储，增加内部字段 `male_scale_isolated` 保存男性根缩放隔离状态，不存储独立性别。旧文件缺少此字段时默认关闭隔离；加载只恢复保存的 Morph，下一次编辑生长参数才使用新配方。待应用的 Morph 编辑同步清理男性配方接管的通道，避免旧待提交值覆盖生长结果。

## 实施和验收

1. 在运行时增加男性配方和基型识别，保留女性算法入口及旧表。
2. 将正式编辑与待提交参数清理接到同一配方，在面板显示男性体格含义和婴儿形态可用性。
3. 验证男女识别、女性值不变、两个轴独立、超范围输入、资产锁定、往返编辑和规划年龄边界；增加旧身体输入清理、Heavy／Thin 正负向 ERC、6.1% 小缩放、曲线关闭、撤销及旧存档兼容检查。
4. 使用 test7 和 17b 各两名男性检查实际网格、体积、骨骼缩放、GeoGraft 接缝及其他对象隔离；覆盖规划年龄 8、18、25 岁的曲线及 DUFEX 保存重开。导出标准站姿网格对照，单看 Morph 写值不算验收。
5. 用真实 Qt 事件回归点击后滚轮调参、外层滚动、原生箭头及男女面板切换；按项目脚本构建 Release 并核对部署清单。

真实场景命令：

```powershell
build/vs2022/bin/Release/GrowthWeightTest.exe H:/G1/Scenes/test7.duf --male artifacts/g8male-v2/test7
build/vs2022/bin/Release/GrowthWeightTest.exe H:/G1/Scenes/17b.duf --male artifacts/g8male-v2/17b
build/vs2022/bin/Release/GrowthWeightTest.exe H:/G1/Scenes/test7.duf --male-baby artifacts/g8male-baby/test7
```

输出包括 `report.json`、各体态的网格检查页面，以及独立的 `test7-male-growth.dufex`、`17b-male-growth.dufex`；原场景不改写。

2026-11-16 最终真实场景验收通过：test7 与 17b 共 4 个男性实例、28 组体态、84 次年龄与曲线检查，男性配方无缺失通道，其他对象输入及姿势不变，两份 DUFEX 保存重开一致。旧身体输入清理检查全部通过；Heavy／Thin、Bodybuilder 子项最终 ERC 值正确。检查的骨骼缩放均为正，体态及附件网格坐标有限，GeoGraft 接缝误差低于 0.01 mm 的阈值。固定肥胖时增大体格、固定体格时增大肥胖，所有男性实例的实际体积都单调增加。

| Lee 8 (2) 成年对照 | 体格 | 肥胖 | 体积 L |
| --- | ---: | ---: | ---: |
| 纤细骨架 | 0 | 0.5 | 78.71 |
| 中性 | 0.5 | 0.5 | 102.13 |
| 壮实体格 | 1 | 0.5 | 134.95 |
| 偏瘦 | 0.5 | 0 | 79.20 |
| 偏胖 | 0.5 | 1 | 166.83 |

test7 实际网格的统一比例正侧面对照见 [Lee 8](../artifacts/g8male-v2/test7/comparison-5.png)、[Lee 8 (2)](../artifacts/g8male-v2/test7/comparison-9.png)，年龄对照见 [3、8、18 岁](../artifacts/g8male-v2/test7/ages-9.png)。这些验收产物保存在本机忽略目录，可按上述命令重新生成网格数据。角色原本的身份形变、未接管的局部修正和骨骼参数保留，因此两名角色使用同一配方后也不必具有相同体积。

17b 的 [纤细参照体态对照](../artifacts/g8male-v2/17b/comparison-6.png) 和 [原始小缩放角色的年龄对照](../artifacts/g8male-v2/17b/ages-0.png) 同样通过；6.1% 的原始 Scale 不再阻止应用幼年形态和生长曲线。图中整体尺寸按当前曲线重新计算，未保留原始 6.1% 尺寸。

已按 `tools/build.ps1 -VisualStudio 2022 -Configuration Release` 完成构建，全部 59 项 CTest 通过，包括生长运行时和 Qt 参数交互。`out/vs2022/Release/build-manifest.json` 的 500 项源码散列和 101 项运行文件散列均与当前文件一致。正式入口为 `out/vs2022/Release/DazFastViewer.exe`。

2026-11-16 的窗口验收使用当时的男性常规生长版本，记录位于 `artifacts/g8male-v2/editor-final/`。

2026-11-22 的男性 Baby 验收覆盖 test7、17b 的四个 Lee 8 实例和一个原生 G8.1M。50 组年龄与混合模式检查覆盖了形体、根缩放、闭眼、屈肘和屈膝。关闭后恢复原网格，三个场景保存重开后的男性网格均与保存前一致。test7 和 17b 合计检查了 14 个可见的直接跟随对象，并检查了 GeoGraft 接缝。部署版编辑器打开 test7 的保存副本后，Lee 8 (2) 的婴儿期控件可用。示例使用原场景姿势和 0.6 起始强度，可直接打开 [test7 验证副本](../artifacts/g8male-baby/test7/test7-male-baby.dufex)。

同次 VS2022 Release 验证通过全部 59 项 CTest。两名女性的 108 次婴儿期编辑及保存重开对照通过。部署清单覆盖 509 个源码文件和 101 个运行文件，散列与本机文件一致。
