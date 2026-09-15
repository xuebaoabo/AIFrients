# Floating memo paper — revision 2

`memo-paper-v2.png` 是本次 F1 视觉返工实际使用的空白纸页素材，1137 × 1383 像素。只有纸面、四个装订环和叶片，不含文字、卡片、输入框、按钮或演示数据。来源是用户最初提供的 Floating 原图，使用内置 imagegen 生成并作背景修正，没有使用 CLI、下载模型或新人物素材。

图片外部是白色 RGB 背景，**不是带 alpha 的透明 PNG**。`FloatingPaperArt::CreateRegion` 按这张图的轮廓排除外部与装订孔隙；不能把图片直接当矩形窗口背景而省掉该裁剪。纸页阴影复用同一轮廓。已查看生成素材，尚未由实际运行窗口验证贴合程度。

运行位置：可执行文件旁的 `assets/ui/floating/memo-paper-v2.png`。现有 CMake 的 assets 复制/安装规则包含此 PNG；资源从安装位置加载，不引用用户的临时目录。资源缺失或尺寸不匹配时本窗口打开失败，由现有局部错误提示处理，不写入备忘录数据。

布局唯一来源：`FloatingToolVisuals.h/.cpp` 的 `MemoLayout / ArrangeMemo`。所有子控件重绘相同坐标下的纸页，卡片与实时文字再独立绘制。没有单独的“设计稿参数”，本素材也不是运行截图。

常规 96 DPI 布局：

| 元素 | 实际参数 |
| --- | --- |
| 备忘录 / 待办窗口 | 432 × 504 DIP，按显示器 DPI 缩放；沿用相同无文字纸页素材 |
| 菜单 | 176 × 384 DIP |
| 标题 | 左 88、顶 43 DIP；副标题位于 x236–366、y44–72 DIP |
| 列表 | 左 51、顶 96、右 391、底 336 DIP；正常短输入、无反馈消息时显示三行 |
| 卡片 | 行距 80 DIP，背景和文本一起向右上倾斜 2°；半透明米白底 |
| 圆形标记 | 行内圆心 (23, 35)、半径 8.5 DIP；两页均为空心圆，待办完成后填绿并绘勾选 |
| 标题 / 卡片首行 / 摘要 / 时间 | 26 / 20 / 16 / 14 DIP |
| 副标题 | 16 DIP；系统有 KaiTi 则使用，否则回退微软雅黑 UI |
| 输入框 | 左 52、顶 350、右 390、底 402 DIP；正文 20 DIP，占位提示复用原生 EDIT 的 HFONT 和格式矩形 |
| 操作按钮 | 顶 414、底 462 DIP；每个宽 163、高 48 DIP，中间距 12 DIP；两按钮均为 20 DIP 单行文字 |
| 编辑辅助操作 | 移至 y474–494 DIP 页脚，12 DIP 字号；空白新建状态隐藏新建按钮，编辑/有草稿时恢复；状态文字和删除条件沿用原行为 |
| 扩展输入 / 错误 | 保留有界展开和整页滚动，不扩大数据范围 |

以上参数针对用户提供的原图纸页局部作同比例调整，直接供实际窗口使用。正常三行列表与输入框之间保留 14 DIP，输入与按钮之间保留 12 DIP。只有一条记录或没有第二行正文时保留真实留白，不补演示内容。备忘录的圆圈仅为视觉标记，点击仍选择正文；只有待办的圆圈切换完成状态。转换按钮不再绘制“保留备忘录”等第二行小字；转换时保留源记录的业务规则不变。

## 生成提示词

第一步（原图作为编辑参考，内置 imagegen）：

```text
Use case: background-extraction
Asset type: production PNG backplate for a native desktop memo window; this is an empty paper material asset, NOT a UI mockup.
Input image: the attached Floating concept is the ONLY edit target and visual reference. Extract and faithfully reconstruct ONLY the small cream notebook paper in the middle (approximately x658 to1090,y207 to722 in the1672x941 source).
Primary request: create an isolated, tightly framed, completely BLANK version of that exact notebook. Preserve its gently sloping upper edge (left about20px lower thanright), soft rounded organic corners, subtle layered cream page rim on right/bottom, very fine natural warm off-white paper fibers, four small pale ivory metal loops on the left at roughly16%,30%,47%,63% of page height. Preserve the small sage leaf near upper left and pair of small leaves in the lower right corner, matching the source.
Remove ALL text, hearts, cards, fields, icons, buttons, and checkbox circles from the paper. Reconstruct the clean blank paper surface under them. Do not include the menu, character, focus bar, scene, desk, plants or background. No text anywhere, no faux UI content.
Composition: output portrait PNG, aspect ratio about432:524. Notebook and binding should fill nearly the entire canvas with only2-4px of clear margin. Leftmost loops at1%width, paper left at3%width, right edge99%width; top right at1%height, top left at5%height; bottom at99%height. Header leaf at14%width,12%height; corner leaves at92%width,96%height. Preserve the exact restrained photographic/illustrative paper material, light warm white (not yellow/brown) and soft sage palette of the supplied notebook. Near frontal, slight perspective as in the reference, no dramatic angle.
Background: genuinely transparent alpha outside the notebook and rings, including the spaces between rings. No baked checkerboard, no colored backdrop, no long drop shadow; only local contact shading on the page and binding. Keep paper center near-white and quiet for live editable text. Do not invent other decoration.
```

第二步（仅修正第一次生成素材的棋盘格背景）：

```text
Use case: precise-object-edit. Production notebook backplate asset for a native desktop application.
Edit ONLY the background in this image. Keep the exact notebook silhouette, dimensions, slanted top edge, cream paper, paper texture, four binding loops and leaves identical in placement. Replace ALL grey checkerboard OUTSIDE the notebook with perfectly uniform pure white #FFFFFF. There must be NO checkerboard anywhere, including inside the binder holes. The background must have no gradient and no drop shadow. Do not add text, lines, cards, buttons or UI. Keep the whole notebook tightly framed at the same scale. The app will apply its own vector silhouette clipping to the white exterior, so do not draw simulated transparency.
```

第三步（缩小页脚叶片，给真实按钮留出空间；最终采用此结果）：

```text
Use case: precise-object-edit. Edit only the lower-right pair of leaves on this blank notebook production asset.
The lower-right leaves currently extend too far upward into the space needed for the live app's buttons. Reduce that entire two-leaf sprig to65%of its current size, anchored at the existing bottom end of its stem. Keep it at the bottom-right corner on the paper, with a small clear margin to the paper edge. Reconstruct the clean matching cream paper where the previous larger leaves were.
Keep EVERYTHING else identical: exact canvas1137x1383, notebook silhouette and position, slanted top edge, the four binding loops, upper-left leaf, paper texture, layered page rim, white exterior background. No text, cards, fields, icons or buttons. Do not add anything. This is a production background material for real native controls.
```

## 验收边界

素材检查和源码自查不等于实机视觉验收。本轮未执行 build/run/test/benchmark。下一次由用户构建运行后，在相同 DPI、相同显示比例下对照最初 Floating 原图，重点查看纸页/环孔裁剪、字体大小、斜卡片、页脚叶片与按钮间距、输入自动换行和阴影。真实数据保持原样，不为让界面看起来有三张卡片而写入示例记录。
