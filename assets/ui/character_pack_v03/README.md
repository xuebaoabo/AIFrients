# CharacterPack V0.3 UI 图片

所有文件均为附件原图，未改写栅格内容。统一溯源与校验见 `assets/characters/xiaomian/character_pack_v03/manifest.json` 和 `scripts/import-character-pack.py --verify`。

| 文件 | 原始尺寸 | 用途 |
| --- | --- | --- |
| `avatar.png` | 1254 × 1254 | 圆形头像，已有透明外角；仍可由控件裁切 |
| `portrait.png` | 1086 × 1448 | 透明半身招呼图；保持宽高比显示 |
| `banner.png` | 1672 × 941 | 横幅装饰背景；文字和按钮由界面控件提供 |
| `loading.png` | 1672 × 941 | 带静态文字的加载场景插图；实际进度另用控件呈现 |
| `welcome.png` | 1024 × 1536 | 透明全身欢迎姿势 |
| `privacy.png` | 1024 × 1536 | 透明全身隐私提示姿势，蓝色盾牌已画入原图 |

这些是图片资源，不是可编辑的界面模板。图中已有文字、装饰或符号属于原画。运行时不要拉伸人物、把静态加载文字当作动态进度，或宣称盾牌图代表用户已经作出隐私授权。
