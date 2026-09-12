# 奶油针织表情制作：ComfyUI 本地工作流

这套工作流使用已经安装的 **Qwen Image Edit 2511 INT8 + Lightning 四步 LoRA**，编辑现有奶油针织角色的面部。已实际生成 10 张新表情，加上原始待机图，共 11 张候选；生成队列全部成功。第一次运行总耗时约 101.74 秒，其中采样约 29.25 秒。全部候选的尺寸、透明通道和面部遮罩外像素已检查；已检查整套面部预览，实际桌面大小下的效果仍可由用户选择调整。

本次成品目录：`C:\Projects\Personal\AIFriendsNext\output\character-resources\cream_knit_comfyui_v1`。`sprites` 中是规范命名的 11 张透明 PNG，`expression_preview.jpg` 是整套预览，`audit` 保存逐张像素检查。

目前继续保持 **32GB 系统内存 + 32GB 显存**，无需为这套已验证的工作流调整分配。

## 已配置的位置

| 内容 | 路径 |
|---|---|
| Comfy Desktop | `C:\Users\13959\AppData\Local\Programs\Comfy Desktop\Comfy Desktop.exe` |
| ComfyUI 实例 | `C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI` |
| 共用模型 | `C:\AI\ComfyUI-Shared\models` |
| 本工作流文件夹 | `C:\Projects\Personal\AIFriendsNext\docs\comfyui-cream-knit` |
| 本项目生成输出 | `C:\Projects\Personal\AIFriendsNext\build\comfyui-validation\output` |

所需主模型、文本编码器、VAE 和 LoRA 已存在。启动脚本会读取 Desktop 的模型路径配置，并使用项目自己的输入、输出和临时目录。

## 打开工作流

在 PowerShell 中运行以下命令，并保留这个窗口。若本项目的 8190 服务已经运行，直接打开下方地址即可。

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"
.\docs\comfyui-cream-knit\start-comfyui.ps1
```

打开 [本地 ComfyUI](http://127.0.0.1:8190)。推荐使用 [qwen_expression_sprite.workflow.json](C:/Projects/Personal/AIFriendsNext/docs/comfyui-cream-knit/qwen_expression_sprite.workflow.json)：拖入画布，或在左侧工作流中打开。它包含生成面部、贴回原立绘、恢复透明通道、保存完整 PNG 的步骤，完整图保存在 `build\comfyui-validation\output\cream_knit_sprites`。

启动脚本会准备三张输入：`cream_knit_face_input.png`、`cream_knit_idle_rgba.png`、`cream_knit_feature_mask.png`，并把两种工作流加入左侧列表。完整工作流当前默认制作闭眼笑脸；修改表情时，同时修改末尾保存节点的文件名前缀。其局部合成和透明恢复分支已经通过实际保存验证：1024×1536，透明通道零误差，遮罩外像素相同。

如果你在 ComfyUI 已打开之后新增了输入图片，界面可能暂时报“缺少输入”，即使图片预览正常。点击左上角菜单 → 编辑 → 刷新节点定义（快捷键 `R`），再重新打开工作流即可更新图片下拉列表。本次已实际验证完整工作流能够载入且不再报缺少输入。

如果只想查看面部编辑，也可以使用 [qwen_expression_edit.workflow.json](C:/Projects/Personal/AIFriendsNext/docs/comfyui-cream-knit/qwen_expression_edit.workflow.json)：

1. `LoadImage` 选择 `cream_knit_face_input.png`。原文件在本工作流文件夹内；启动脚本会将它复制到项目输入目录，也可以在节点中手动上传。
2. 修改绿色正向提示词节点中的表情要求，保留角色身份、脸的位置和画风要求。当前内容是已经验证过的闭眼笑脸提示词。
3. 点击运行。已配好 **4 steps、CFG 1、Euler、simple、denoise 1、LoRA 强度 1**，先保持这些参数。
4. 从保存节点预览结果，或到上表输出目录查看 PNG。固定种子便于比较提示词变化；需要新候选时再改变种子。

这个步骤生成的是方形面部编辑图，尚不是可直接替换角色立绘的透明图片。

## 批量提交表情

另开 PowerShell，使用 ComfyUI 自带 Python。以下命令只列出准备提交的表情，**不会开始生成**：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"
& "C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe" `
  ".\docs\comfyui-cream-knit\submit-expressions.py" --names smile shy thinking
```

确认名称后加 `--submit` 才会提交本地生成队列：

```powershell
& "C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe" `
  ".\docs\comfyui-cream-knit\submit-expressions.py" --names smile shy thinking --submit
```

可用名称为 `smile`、`happy`、`shy`、`thinking`、`surprised`、`sad`、`sleepy`、`wink`、`starry`、`question`。对应提示词保存在 [expressions.json](C:/Projects/Personal/AIFriendsNext/docs/comfyui-cream-knit/expressions.json)。每种表情都使用同一原始面部图，分别编辑。

脚本返回后，ComfyUI 仍会继续处理队列。到网页队列查看进度；批量 PNG 位于 `build\comfyui-validation\output\cream_knit_expressions`，提交记录位于 `build\comfyui-validation\batches\时间戳\manifest.json`。重复提交会新增任务，不会复用已生成结果。

`collect-expressions.py --manifest "实际的manifest.json绝对路径" --watch` 会等待这批任务，依次合成候选和生成预览。它使用同一个 ComfyUI Python，默认写入本次成品目录；该目录已有同名 PNG 时会跳过。重新制作一批时，用 `--output "新的候选目录绝对路径"` 指定新目录，避免误看旧结果。

## 合成为透明角色候选

先检查方形编辑图：眼睛、嘴巴是否符合目标，脸部位置和比例是否一致。下面用已经生成的闭眼笑脸演示合成，输出到一个新的候选文件：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"
& "C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe" `
  ".\docs\comfyui-cream-knit\assemble-expression.py" `
  --edited ".\build\comfyui-validation\output\cream_knit_smile_pilot_00001_.png" `
  --output ".\output\character-resources\cream_knit_comfyui_pilot\happy_review.png"
```

制作其他表情时，把 `--edited` 改成本次生成的方形 PNG，把 `--output` 改成对应的新候选名称。

合成脚本以当前 `cream_knit_v1\idle.png` 为底图，只替换限定的眼部和嘴部区域，保留原透明通道以及遮罩外的像素。它同时输出 `.validation.json` 检查记录和 `_mask.png` 遮罩图。

**这套裁剪坐标和遮罩只适用于当前 1024×1536 的奶油针织 idle 立绘。** 换人物、服装、姿态，或编辑结果改变脸部位置时，需要重新设置；提示词要求的腮红等变化也可能落在现有遮罩之外。合成后仍须逐张检查接缝、五官位置和实际桌面大小下的表情。

已验证的首张候选是 [smile_closed_eyes.png](C:/Projects/Personal/AIFriendsNext/output/character-resources/cream_knit_comfyui_pilot/smile_closed_eyes.png)。新资源先保存在 `output\character-resources` 供查看，**不会直接覆盖项目原有角色资源**；确认效果后再接入。
