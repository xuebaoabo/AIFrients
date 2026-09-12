# 奶油针织 B01～B06 动画扩展

按用户要求，将 `image.zip` 的全部 51 张 PNG 先接入，用户体验后再决定返修范围。图片逐字节保留，不裁剪、不镜像、不重新对齐或修图；之前的图像审核结论仍记录于 `docs/cream-knit-full51-review/README_zh.md`，接入不表示画面已经通过最终验收。

`full51_manifest.json` 记录源文件、目标路径、SHA-256、PNG 元数据和动画配置。父目录的 `manifest.json` 仍记录 V0.3 基础包的 55 张资源，两份清单的来源独立。

| 目录 | 数量 | 用途 |
| --- | ---: | --- |
| `blink/` | 2 | 半闭眼、闭眼；睁眼共用原 `idle.png` |
| `mouth/` | 10 | MBP、AA、E、I、O、U、FV、SZ、SH、L 的口型索引库和预览 |
| `turn/` | 23 | 015～345 度，每 15 度一张；000 度共用原 `idle.png` |
| `walk/` | 16 | 左右各 8 帧 |

文件名按用户确认的实际出图顺序对应原计划。走路制作顺序为 01、05、02、03、04、06、07、08，但**播放顺序始终为 01～08**；不会按照 ZIP 枚举顺序或原数字文件名直接播放。

运行时配置：眨眼为 idle → half → closed → half → idle，共 200 ms；行走每帧 120 ms；转身每帧 55 ms，完整循环各 24 帧。向左/右转身与返回正面的过渡各 7 帧。口型预览依次播放 MBP、AA、E、I、O、U、FV、SZ、SH、L，每帧 200 ms；该预览顺序本身不代表语音音素对齐。

`EyesHalf`、`EyesClosed` 静态姿势改用这次提供的眨眼图，其余原有静态姿势及其他服装保留。所有新图继续使用 1024×1536 画布和原 (512,1510) 脚底锚点，因此原画的身形/脚底位置差异会如实显示，供体验后判断。

在项目根目录重新导入或校验（Python 标准库，无第三方依赖）：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"
python .\scripts\import-cream-full51.py "C:\Users\13959\Downloads\image.zip"
python .\scripts\import-cream-full51.py --verify
```

导入器固定源 ZIP 和每张 PNG 的 SHA-256；先校验全部图片，再写入受控目标目录。`--verify` 无需原 ZIP，核对每张原图字节、命名映射、静态 PNG 块 CRC、RGBA 格式、尺寸及四个新增目录中的文件集合。
