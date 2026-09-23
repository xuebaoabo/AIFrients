# 真人桌面生活互动候选

已从用户选定的同一张真人母图实际生成并检查 **11 段视频**：8 个首批动作、2 次点头返工和1次闭眼后睁眼返工。没有用静态图复制帧，也没有把同一段视频改名充当多个动作。

最终选择 **8 种不同动作、8 个不同视频哈希**，共776帧、约32.33秒。完整路径、SHA-256、实际动作与限制见 [selected-clips.json](selected-clips.json)。每个候选目录的 `qa/` 保存实际解码数据、9帧全景/脸部/手部联系表和助手观察记录；用户对自然度的验收仍待完成。

| 动作 | 推荐候选 | 帧数 / 秒 | 实际表现与限制 |
| --- | --- | --- | --- |
| 安静阅读 | reading_v1 | 97 / 4.041667 | 低头阅读、轻微呼吸与面部变化。九帧抽查未充分确认眨眼。 |
| 挥手招呼 | greet_v1 | 97 / 4.041667 | 抬眼向用户挥手，再放回书边并低头；末端手指略异。 |
| 喝一口茶 | tea_v1 | 121 / 5.041667 | 拿现有杯子喝后放回桌面；杯子落点更靠近书，手留杯旁。 |
| 翻页 | page_turn_v1 | 97 / 4.041667 | 明确抬起纸页翻过放平；页边略厚，末端掌心位置不同。 |
| 温柔微笑 | smile_v1 | 73 / 3.041667 | 明显闭嘴微笑后垂眼放松；结尾仍闭眼带笑。 |
| 闭眼休息 | rest_v1 | 97 / 4.041667 | 持续闭眼小憩，手和道具稳定；没有再次睁眼。 |
| 抬眼倾听 | listen_v1 | 97 / 4.041667 | 中性表情抬眼注意用户片刻后看书；末端头略低。 |
| 眨眨眼 | rest_v2 → blink | 97 / 4.041667 | 中段慢闭眼后重新睁眼看书；这是短眨眼，与持续闭眼休息不同。 |

`rest_v2` 的实际动作是短暂闭眼再睁眼，因此按真实表现重新分类为 `blink`，用于“眨眨眼”入口；没有称它是持续小憩或点头。原始job、prompt和视频SHA未改，原休息意图的观察记录已备份为 `qa/visual-review-rest-intent.json`，新的主review明确记录 `source_intent=rest_reopen` 和重分类原因。“闭眼休息”仍使用休息感更清楚的 `rest_v1`，由播放器淡回母图。

**点头未验收通过，未进入正式动作。** `acknowledge_v1` 主要微笑，`acknowledge_v2` 主要侧头，`acknowledge_v3` 主要垂头闭眼。三轮均没有足够清楚的垂直下上点头循环，已记录拒绝原因，不按“点头”导入或继续盲目重跑。正式入口以真实慢眨眼替代。拒绝候选的MP4、API、种子和QA全部保留。

所有推荐片段均为原生1024×576、24fps、H.264、CRF18、无音轨，使用本机Wan2.2 TI2V 5B、20步、CFG5。显式 `VAEDecodeTiled` 使用空间512/64、时间32/8的分块与重叠设置；提交前核对了本机 `object_info`。所有新模板与每段的 `.prompt.json` 均在本目录。

原始素材位于 `output/character-resources/desktop_life_pilot_v1/realistic/<candidate>/sample.mp4`。本目录只记录素材候选；运行资源导入与桌面播放由应用整合步骤负责。没有修改旧11张基础表情、已验收28表情或原始双风格pilot。

运行辅助工具：

```powershell
$lifePython = 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe'
& $lifePython -B scripts/generate-realistic-interactions.py --help
& $lifePython -B scripts/inspect-realistic-action.py --video <候选MP4路径> --label <候选名称>
```

首尾动作并未逐像素对齐，尤其喝茶后的杯子位置和翻页后的手势；不能声明无缝循环。所有安装映射都应保留这些真实QA意见。
