# 三套外观：新增 17 种表情

`catalog.json` 定义本轮 17 个固定 ID、中文名称和面部提示词；`profiles.json` 定义奶油针织、冬装、圣诞各自的原图 SHA-256、裁剪区域与已使用过的眼嘴遮罩。制作使用现有 Qwen Image Edit 2511 INT8 + Lightning 4 步工作流。

鼓嘴目前只通过嘴唇形状表达，泪水限定在眼睛内部。没有扩大脸颊轮廓或沿脸颊流泪；较大眉毛位移也可能落在原遮罩之外。自动像素检查不等于表情清楚、自然或可辨识，必须查看脸部及桌面大小的联系表。

## 准备与小样

在项目根目录使用 ComfyUI Python。`prepare` 只写输入、提示词、工作流和记录，不提交任务；所有新批次使用独立目录，不覆盖已有批次。

```powershell
$expressionPython = 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe'
& $expressionPython -B scripts/generate-expanded-expressions.py prepare `
  --style cream_knit winter christmas --batch expansion_20260917 --seed 2026091701
```

每套 17 项的批次路径是 `output/character-resources/<style>_expressions_v2/batches/<batch>/`。省略 `--batch` 会产生唯一名称。`--names` 可限定准备范围；需要最后得到完整 17 项时，应准备全部，再选择性提交小样。

```powershell
$expressionManifest = 'output/character-resources/cream_knit_expressions_v2/batches/expansion_20260917/jobs.json'
& $expressionPython -B scripts/generate-expanded-expressions.py submit `
  --manifest $expressionManifest --names laughing angry crying pouting
& $expressionPython -B scripts/generate-expanded-expressions.py collect `
  --manifest $expressionManifest --watch
```

检查 `references/mask-preview.png`、`expression-preview.png` 和 `desktop-preview.png`。确认小样后，同一记录执行 `submit --manifest ...` 即可提交剩余项目；已经提交或收集的项目不会重复排队。冬装与圣诞只需替换路径中的 style。三个记录可以一起传给 `--manifest`，仍然顺序提交到同一个本地服务。

默认服务为 `http://127.0.0.1:8190`，可在准备时用 `--url` 指定其他本机端口。脚本只接受本机 HTTP 地址。它不会启动 ComfyUI，也不会下载模型。没有 `--watch` 的 `collect` 只检查一次；`--watch` 每 8 秒检查已提交项目，尚未提交的项目不阻止结束。

## 恢复与记录

- `jobs.json` 保存批次和每张图的状态；每次提交前后都会原子更新，同时保留 `jobs/<id>.job.json`、工作流、完整提示词和种子。
- 提交前生成固定 `prompt_id`。如果网络响应不确定，重新执行提交会从服务队列和历史找回该 ID；无法确认时停止，不盲目重发。
- 对同一批次依次执行 `submit` 与 `collect`，不要让两个进程同时写同一个 `jobs.json`。
- 生成失败或需要不同候选时，使用新的 `--batch` 和 `--seed`。不要编辑已经准备的工作流，也不要删除状态后重复排队。
- 收集验证原图、输入、工作流、遮罩及输出 SHA-256，限制 ComfyUI 返回路径在该项目、该批次之内，检查 RGBA 尺寸、alpha 完全一致、遮罩外像素完全一致及至少有一个像素变化。
- `references/source.png` 保留原文件字节，`references/<id>_generated.png` 保留实际生成的方形面部，`audit/<id>.json` 保存每张检查证据。
- `manifest.json` 保存实际收集的 `assets`。只有预期项目全部收集时 `complete` 才为 `true`，其状态仍是 `candidate_visual_review_required`。

收集只写候选目录，不写 `assets/characters`。旧 11 张表情保持原样；人工检查新图后，由独立导入步骤登记到运行资源。

## 审核与导入

完整批次使用 `scripts/import-expanded-expressions.py` 预检。默认只检查，加 `--install` 才复制到对应的 `assets/characters/xiaomian/<style>_expressions_v2`；可用 `--runtime-root` 同时更新指定的本地运行目录。

```powershell
& $expressionPython -B scripts/import-expanded-expressions.py `
  --batch 'output/character-resources/cream_knit_expressions_v2/batches/expansion_20260917'
```

每个批次需在实际看图后保存 `visual-review.json`，包含 `schema_version: 1`、`style`、`batch`、`status: "assistant_reviewed"`、`user_acceptance: "待用户验收"`、`manifest_sha256`，以及完整 17 项 `assets`，每项含 `name`、`sha256` 和 `verdict: "pass"`。完整格式见导入工具的 `--help`。审核记录绑定当前图和 manifest 的哈希，修改素材后必须重新检查并更新记录。

导入会重新检查完整 17 项、RGBA 尺寸、原图与候选哈希、透明通道、遮罩外像素和审核记录；缺图、坏图、过期审核与覆盖冲突会使导入停止。原有 11 张图不参与覆盖。

## 修正合成遮罩

`scripts/recompose-expanded-expressions.py` 只处理 17 项均已收集的完整批次，复用已保存的真实生成面部，不重新推理。先停止 collector，再传入待修复批次与单独审查过的 profiles：

```powershell
& $expressionPython -B scripts/recompose-expanded-expressions.py `
  --batch 'output/character-resources/cream_knit_expressions_v2/batches/expansion_20260917' `
  --profiles 'build/expressions-v2-mask-study/proposed-profiles.json' `
  --revision brows-mouth-v2
```

默认仅预检，增加 `--apply` 才会先备份旧候选和记录到 `revisions/<revision>`，然后替换该批次的遮罩、合成图、审核记录及对应 style 的正式 profile。原始生成面部、历史、prompt ID、种子和工作流哈希保留。生成/收集与重合成共用文件锁；旧版无锁 collector 进程也会阻止重合成。

重合成后必须重新看图并重新创建哈希绑定的 `visual-review.json`。不要再将已经完成并审核的 style 传给 collector，否则重写的 manifest 会使既有审核哈希失效。

额外检查完整 17 张在 192×288 显示尺寸的透明边缘与表情时，可以执行：

```powershell
& $expressionPython -B scripts/preview-expanded-expressions.py `
  --batch 'output/character-resources/cream_knit_expressions_v2/batches/expansion_20260917'
```

该命令只写入批次中的 `desktop-white.png` 和 `desktop-dark.png`，不修改原 PNG 或审核 manifest。
