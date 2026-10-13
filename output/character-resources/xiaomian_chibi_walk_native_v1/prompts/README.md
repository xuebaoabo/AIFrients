# 内置 image_gen 提示词记录

全部使用内置 image_gen，并要求透明背景；没有使用 CLI/API fallback。

- [初始方向母版](turnaround-v1.txt)：以已认可的正面 `xiaomian-cream-pixel-chibi-v1.png` 为参考，生成四列两行设计稿。最终采用格子 2（左）、3（左后）、7（左前）。
- [右前修正](front_right-v1.txt)：输入为已认可正面和格子 7，补画真正朝右的前斜向姿势。
- [右后修正](back_right-v1.txt)：输入为已认可正面和格子 3，补画向右远离视线的后斜向姿势。
- [背面鞋跟修正](back-v1.txt)：输入格子 4，去除错误出现在鞋跟上的蝴蝶结。
- [右侧包修正](right-v1.txt)：输入格子 6 和已认可正面，恢复同款云朵挎包。

正面继续使用已认可原图。生成文件原样副本在 `../source/`，方向母版在 `../masters/`。后续切分、连续动画和预览均通过 Aseprite 原生图层完成。
