# 用户暂停记录 · 2026-09-18

> 2026-09-20 用户已明确说“继续”，暂停已解除。本文件是历史交接记录，当前进展见 [参考版说明](DESKTOP_LIFE_REFERENCE_V2.md)。

用户明确要求“先暂停，明天再继续”。本任务暂停，不安排定时任务、不继续后台生成。恢复须等用户再次要求。

停止确认：高清 `run.json` 已标记 `paused_by_user`，最后完成 4/8 步；本次采样进程 7452 / 22300 / 10380 已退出。音频代理确认没有其运行中的构建、测试或 GPU 进程。音频 helper `.h/.cpp` 均已保存；CMake、独立 helper 测试及近景配置/UI 未完成，详见 `build/desktop-media-audio-clock-handoff.md`。root 的 AV 整合测试源码已保存但未编译。

## 已完成且需要保留

- MiniMax H3 五个文件共 44,426,778,471 字节，均完成大小及 SHA-256 校验，保存在 `C:\AI\ComfyUI-Shared\models` 的 diffusion_models / text_encoders / vae / loras 目录。不要重复下载或复制到项目。
- 用户要求先做真人版；可爱虚拟视频仍等待真人验收。已验收的三套各 28 种静态表情保持原样。
- 按用户视频调整为黑沙发、深色墙面、人物近景靠右、左侧真实字幕与操作；旧远景沙发只保留技术样例，不继续扩展。
- 已生成实际 H3 原生音视频：`output/character-resources/desktop_life_pilot_v1/realistic/sofaclose_h3_greet_staged_v4/sample.mp4`，512×288，107 帧，24 fps，4.458 秒，中文 AAC 立体声。SHA-256 `d370ea5399d2cec596eef814c00b4ddb7cfb69e0f3e4f476aec07f315ae51ac3`。已在对话内展示，尚未获得用户质量验收。
- 本地既有 whisper.cpp 独立识别为“你回来了今天想一起做什么”。ASR 不等于音色及口型质量验收。QA、运行阶段、失败尝试与监控都在该候选目录保留。
- 高清候选在 `output/character-resources/desktop_life_pilot_v1/realistic/sofaclose_h3_greet_1024_turbo8_v1`：1024×576、107 帧，官方 8 步 LoRA，独立首图和条件阶段已完成。暂停时尚在采样，具体中断点及恢复命令由资源代理落盘到候选记录；不能将其标成成片。

## 播放代码的边界

本轮较早完成并实际构建过：嵌套 dotnet 编译输出固定英文避免乱码；资源独立构建同步；真人画面等比 cover 消除播放器黑边；取消跨姿势透明混合，保持不透明末帧并预载下一段；本地真实字幕层、当前 TTS 实测音量反馈；阅读稳定解码及四秒安静循环。旧阅读其他七种动作的源视频曝光修复尚未重生成。

**暂停前最新声音接入还在开发，不能把此前通过的构建结果套到最新源码。** 尚未安装 H3 为默认桌面、没有自动启动主程序或修改用户场景及声音设置。明天必须先补齐并编译验证这些修改：

- `renderer/DesktopMediaAudioClock.h/.cpp`：代理 build_encoding 负责音频独立 MTA worker、Media Foundation AUDIOONLY 时钟、静音默认及过期通知隔离。暂停时头文件已写，CPP / CMake 完成情况看代理暂停记录，不可假定实现齐全。
- `renderer/DesktopVideoPlayer.h/.cpp`：root 已加入 helper、音轨探测、音频主时钟、暂停/停止联动、音频失败后静音画面回退。尚需实际 AV 整合测试；重点检查 Loading/Ready/Play 竞争、暂停位置、AAC 尾音、失败后时钟续接。
- `character/DesktopLifeCatalog.h`：新增近景 `realistic_sofa_close_v2` 的 `desktop.greet`；查找支持 sceneId，避免与阅读 greet 混淆。
- `character/DesktopLifeController.h/.cpp`：新增近景选择、双播放器音量传递、每段 `*.speech.json` 中 caption/fps/实测 RMS levels；测试目标需补 `MemoryJson.cpp`。
- `app/CharacterApplication.h/.cpp`：片段声音遵守 voice.enabled/volume，聊天或 TTS 时压制片段声音，下次明确互动恢复；片段原生字幕及真实音频 RMS 反馈接入，尚未编译验证。不得声称任意聊天的实时口型已实现。
- build_encoding 还负责场景配置及 UI：RealisticSofaCloseSceneId / IsRealisticScene / ControlCenterTuning 场景选项 / DesktopLifeWindow 介绍；检查是否完成。ControlCenterTuning 的 action 可用性查找要传 sceneId。
- 新增 `tests/DesktopVideoAudioTests.cpp`，全部静音，用实际 H3 MP4 验证预载、同步、暂停、恢复、完成和替换。CMake 应为所有引用 DesktopVideoPlayer 的目标添加 helper CPP 与依赖库。
- 新增 `scripts/install-h3-close-preview.py`：要求精确 SHA 绑定的 visual-review.json，实际解码校验音视频、提取真实首帧海报/头像及 PCM RMS 后安装独立近景文件夹。仅已写源码，尚未执行，不能声称资源已安装。

## 明天续接顺序

1. 核查代理保存的停止状态；当前用户请求是暂停，未收到恢复前不要运行生成或测试。
2. 恢复后补齐音频 helper / CMake / UI，跑静音 AV 测试和既有 player/controller/request 回归。适量并行，避免占用 H3 所需系统内存。
3. 使用 `scripts/h3-staged-runner.py` 恢复高清候选，复用已经完成的首图/条件阶段；未写出最终采样张量时需重做采样，不能承诺逐步断点恢复。
4. 检查高清人物、动作、曝光、中文语音，再为实际视频写视觉审核及台词；如通过，运行 installer 装入独立近景场景，使用用户原 Release 命令构建并核对部署哈希。
5. 展示实际高清结果，明确首批仅问候。站起、离场、换装、返回的近景连续动作尚未生成，后续沿真实末帧衔接扩展；不伪称本轮已完成全部互动。

用户原命令仍是 `cmake --build "C:\Projects\Personal\AIFriendsNext\build" --config Release --target AIFriendsCharacterHost AIFriendsControlCenter --parallel 4`。默认 ComfyUI 实例、全局包及用户声音设置都不应改动。没有提交或推送；保留整个已有工作区改动。
