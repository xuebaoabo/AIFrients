# 奶油针织 26 张原件审查

审查日期：2026-09-10。原包：`cream_knit_v1_originals_all_26.zip`。

## 结论

这批有可保留成果，无需全部重做。共 **26 张真实原件、21 张单人图、5 张图集**。
目前筛出 **2 张眨眼＋6 张基础口型试用候选**；另外保留 **9 张静态姿势候选**。
**4 张口型需要修正，5 张图集只作参考。连续转身、左右走路、精确口型尚未验收通过。**

“试用候选”表示图像形态可用于下一步播放检查，不代表已经接入程序或完成动画验收。
本次没有修改应用、TTS、现有素材或生成新的角色图。

## 各类资源如何使用

| 类别 | 数量 | 使用方式与限制 |
|---|---:|---|
| 眨眼 | 2 | 半闭眼、闭眼均清楚，可与原 idle 试组开→半闭→闭→半闭→开；需检查整图切换时的非眼部变化。 |
| 基础口型 | 6 | MBP、AA、E、I、O、SZ 可作为简化说话动画候选；I 与 SZ 相近，不宣称精确音素区分。 |
| 待修口型 | 4 | U、FV、SH、L 的目标口腔形态不清楚，详见逐图表。 |
| 静态姿势 | 9 | 可作独立侧身、斜身、回头立绘及后续参考；不按生成顺序赋予精确角度。优先保留 18（朝画面右侧侧面）、14、17、22。 |
| 图集 | 5 | 留作动作设计参考，尚未裁切。不能按十格直接算十个独立合格资源。 |

## 技术检查

- 26 张 PNG 均可完整解码，26 个 SHA-256 互不重复。原包 manifest 与 SHA256SUMS 的文件大小、哈希全部吻合。
- 25 张为 1024×1536；23 号为 1536×1024。所有文件均为 RGBA，并确实含 Alpha=0 的透明像素，不是只凭文件名宣称透明。
- Alpha 最大值均为 254。眼口候选的非零 Alpha 中位数为 253，主体接近不透明；现有母图也有类似情况，不能仅凭“没有 Alpha=255”就判整图报废。最终仍需检查不同背景上的边缘。
- 01～12 号的人物大小、站姿总体接近母图，但并非严格只改五官。白底合成后，对母图中 y≥380 且 Alpha≥128 的身体区域，约5.6%～9.4%的像素有任一 RGB 通道差值超过16。这个指标证明非编辑区域也发生变化，不等同于一定出现明显闪烁。
- 两张眼部图的主体下边界接近母图；转身候选的头脚位置、重心、手势有变化，仍需对齐与连续播放检查。

## 为什么不能直接按原清单导入

前20张的 `checklist_target_by_output_order` 只是原包按生成顺序恢复的目标，所有原始验收状态都为 `not_asserted`。第三批6张没有可证实的任务映射。

13→18 按清单本应逐步向画面右侧转身，实际出现头脸方向反复，交握双手又变为垂手。26号图集里标注090的角色朝画面左侧，与18号的右侧面及原定规范相反。改文件名或重排顺序无法消除这些差异。

25号图集下排约五个朝画面右侧步态候选，后几格腿势相近；缺少清楚的左右腿交替八帧闭环，也没有配套左行循环。

四张竖向图集每格名义画布约205×768；横向图集每格约307×512，人物有效像素更少。部分头发还接近或跨越分格边界，不能盲目等分切图。裁出再放大到1024×1536不能恢复原本没有的细节。

## 整理包结构

整理包内26张 PNG 全部是原始字节，仅分类和重命名；没有去背景、缩放、裁图或重新编码。

```text
cream_knit_v1/
  trial_candidates/blink/      2张
  trial_candidates/mouth/      6张
  needs_revision/mouth/        4张
  static_pose_candidates/      9张（语义/审查序号名，不冒充精确角度）
  reference_sheets/            5张
review_manifest.json           每张原路径、批次、哈希、候选目标及审查结论
README_zh.md
```

## 逐图清单

编号对应原ZIP条目顺序，联系表也使用同一编号。目标名称只在所属审查目录内有效。

| 编号 | 原批次序号 | 整理后路径 | 判断 |
|---|---|---|---|
| img_01 | 1-01 | `trial_candidates/blink/idle_blink_half.png` | 半闭眼状态清楚；整图仍有非眼部差异。 |
| img_02 | 1-02 | `trial_candidates/blink/idle_blink_closed.png` | 自然闭眼状态清楚；整图仍有非眼部差异。 |
| img_03 | 1-03 | `trial_candidates/mouth/mouth_mbp.png` | 可作为闭合嘴；不代表精确音素映射已验收。 |
| img_04 | 1-04 | `trial_candidates/mouth/mouth_aa.png` | 大开口形态可辨。 |
| img_05 | 1-05 | `trial_candidates/mouth/mouth_e.png` | 中等开口形态可辨。 |
| img_06 | 1-06 | `trial_candidates/mouth/mouth_i.png` | 横向窄开口；与 SZ 相近，先用于简化口型。 |
| img_07 | 1-07 | `trial_candidates/mouth/mouth_o.png` | 圆形开口可辨。 |
| img_08 | 1-08 | `needs_revision/mouth/mouth_u.png` | 小嘴呈圈状纹理，未清楚表现自然小圆口。 |
| img_09 | 1-09 | `needs_revision/mouth/mouth_fv.png` | 更像露齿微笑，缺少清楚的上齿接触下唇。 |
| img_10 | 1-10 | `trial_candidates/mouth/mouth_sz.png` | 可作为窄齿缝；与 I 相近，不宣称精确区分。 |
| img_11 | 2-01 | `needs_revision/mouth/mouth_sh.png` | 更像横向露齿开口，略噘嘴的目标不清楚。 |
| img_12 | 2-02 | `needs_revision/mouth/mouth_l.png` | 更像普通张嘴，舌尖目标不清楚。 |
| img_13 | 2-03 | `static_pose_candidates/pose_candidate_13.png` | 接近正面歪头，不能确认为右转 15°。 |
| img_14 | 2-04 | `static_pose_candidates/oblique_screen_right_14.png` | 可保留向画面右侧斜身；不认证 30°。 |
| img_15 | 2-05 | `static_pose_candidates/pose_candidate_15.png` | 姿势、手势有变化，不按 45°连续帧验收。 |
| img_16 | 2-06 | `static_pose_candidates/pose_candidate_16.png` | 可保留斜身立绘，不按 60°连续帧验收。 |
| img_17 | 2-07 | `static_pose_candidates/oblique_screen_left_17.png` | 可保留向画面左侧斜身；与原定右转 75°不一致。 |
| img_18 | 2-08 | `static_pose_candidates/profile_screen_right_18.png` | 清楚的朝画面右侧全身侧面，优先保留作侧面参考。 |
| img_19 | 2-09 | `static_pose_candidates/pose_candidate_19.png` | 不认证 345°，需单独判断相邻帧姿势关系。 |
| img_20 | 2-10 | `static_pose_candidates/pose_candidate_20.png` | 不认证 330°，需单独判断相邻帧姿势关系。 |
| img_21 | 3-01 | `reference_sheets/sheet_21.png` | 十人物图集；没有独立目标文件映射。 |
| img_22 | 3-02 | `static_pose_candidates/look_back_22.png` | 回头侧背立绘；目标角度未能证实。 |
| img_23 | 3-03 | `reference_sheets/sheet_23.png` | 1536×1024 横向十人物图集，单格画布约307×512。 |
| img_24 | 3-04 | `reference_sheets/sheet_24.png` | 图内角度标签不可靠，不能按标签导入。 |
| img_25 | 3-05 | `reference_sheets/sheet_25.png` | 下排约五个朝画面右侧步态候选，未组成左右各八帧循环。 |
| img_26 | 3-06 | `reference_sheets/sheet_26.png` | 图内 090 标签朝画面左侧，与约定方向相反。 |

## 下一步与补图范围

用户在本次审查后明确决定：先补齐奶油针织一个主题，再做程序接入。当前制作单为4张口型修正＋23张转身＋16张步行，共43项；原8张眼口候选暂保留，最后一起验收。不先制作运行小样。

最新提示词与参考图见项目docs/cream-knit-completion-v2/START_HERE.md，打包文件为docs/cream_knit_v1_completion_v2.zip。新转身规范全程保留身前交握，替代旧版逐角放手；步行单独摆臂，方向01和05先确认换腿，再补中间帧。

素材齐备后再检查自然闭眼时长、身体闪动与实际显示尺寸。必要时以固定母图为底，仅合成眼部或嘴部，避免整幅立绘随说话重绘；这一步尚未实施。

现有 TTS 可以保留。按真实播放状态或音量驱动开合口可先做基础联动；精准口型还需要音素/口型时间戳与播放时钟对齐，图片本身不会自动提供这些能力。

本主题继续修正 U、FV、SH、L 四张，并补完转身和左右步行；暂不重复生成8张眼口候选。
转身和步行先检查同方向关键帧的身份、手势、尺寸与重心，再扩展全部目标；这些是补图期间的素材检查，当前这批不能宣称凑齐。

按原包的顺序候选映射，还有31个目标没有独立文件候选：315/300/285/270四张、105～255每15度的背向十一张、左右步行各八张。前20张候选中尚有未通过项，**31不等于最终只需补31张**。

较早提示词中的331张是六主题完整愿望清单，不应再作为网页版一次持续续批的默认操作要求。

## 预览

图片中的棋盘格是审查时添加的透明背景显示，原PNG未改动。嘴部细节图有2倍最近邻放大，只供查看，不作为生产素材。

![原母图与眼口候选对照](previews/faces_01_12.jpg)

![第一批](previews/contact_01_10.jpg)

![第二批](previews/contact_11_20.jpg)

![第三批](previews/contact_21_26.jpg)
