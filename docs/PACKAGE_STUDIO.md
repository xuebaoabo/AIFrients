# AI Friends 打包工坊

这是独立的 Windows 桌面打包工具，不属于小棉或控制中心，也不会进入产品安装包。

## 启动与构建

双击仓库根目录的 `启动打包工坊.cmd`，或运行：

```text
build/tools/AIFriendsPackageStudio/AIFriendsPackageStudio.exe
```

发布的 EXE 自带 .NET 运行时，可以单独复制。制作 AI Friends 安装包的电脑仍需有完整源代码、CMake 3.24+、Visual C++ x64/Windows SDK、.NET 10 SDK 和已准备的语音运行环境。

重新编译打包工坊本身：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-package-studio.ps1
```

## 第一次生成完整安装包

1. **选择交付**：选择“完整安装包”。项目会自动识别；需要切换源码时点击更换项目。
2. **设置版本**：填写版本编号和保存位置，按需使用下一个版本。
3. **准备内容**：已有声音来源会自动识别，已准备的声音内容直接复用。首次只需补齐页面提示的材料。Python、site-packages 等路径收在详细设置里；两份许可/来源材料使用明确的选择入口。文件要求见 [External Alpha 准备说明](EXTERNAL_ALPHA_READINESS.md)。
4. **确认生成**：核对交付类型、版本、保存位置和内容后，点击“确认生成安装包”。之前的步骤只收集与校验选择，不准备大体积文件或编译。此时工具开始自动检查环境、按需准备内容、同步源码版本、编译、测试、压缩、校验并导出。
5. **领取安装包**：本页显示制作进度。成功后可打开输出目录，将 `AIFriendsNext-Setup-<版本>.exe` 交给使用者。保留同目录的 `AIFriendsNext-Release-<版本>.aifrelease`，供下次制作更新包。

向导一次只显示当前步骤。可用“上一步”修改选择，输入会保留；版本或材料不完整时显示本页需要处理的内容。生成中锁定前后导航，可以取消。失败或取消后点击“返回并调整”回到相应步骤。详细路径、环境检查和制作日志默认折叠，成功状态以真实交付文件校验完成为准。

已经准备的语音载荷会复用。只改业务代码时无需重新准备 Python/TTS；修改语音依赖或清理该载荷后才需重新准备。

语音发现只检查项目内 `third_party/Qwen3-TTS`、项目同级 `Qwen3-TTS`、`C:\AI\Qwen3-TTS` 和当前用户的 Python 3.12 安装目录，也会读取有限大小的 `.venv/pyvenv.cfg` 基础 Python 路径。不会递归扫描磁盘或模型目录，也不会覆盖手动填写的非空路径。

两份许可/来源材料可手动选择 `.txt`/`.md` 文件；自动发现只识别准确命名的 `Parity-Algorithms-LICENSE.txt` 和 `Xiaomian-Voice-LICENSE.txt`，候选位置为算法目录、TTS 根目录、项目 `config/release-materials` 或 `licenses`。Python/Qwen 软件包许可证不会被当作自有算法、参考音频与文本的来源材料。

向导会预览安装包和发布清单文件名。“使用下一个版本”仅修改表单版本；确认生成后才同步到项目源码。环境检查会验证输出目录或最近已有父目录的写入能力，并检查现有 CMake 缓存是否仍属于当前项目、是否指向可用的 Visual Studio 安装；不会自动删除构建缓存。

## 后续生成增量更新包

例如从 0.1.1 更新到 0.1.2：

1. 在“选择交付”中选择“增量更新包”，选择先前保留的 `AIFriendsNext-Release-0.1.1.aifrelease`。
2. 在“设置版本”中使用 `0.1.2`；版本必须高于上次发布。
3. 完成“准备内容”，在“确认生成”中点击“确认生成更新包”。
4. 在“领取安装包”中取得 `AIFriendsNext-Update-0.1.1-to-0.1.2.exe`，以及完整的 `AIFriendsNext-Release-0.1.2.aifrelease`。
5. 0.1.1 的使用者关闭小棉和控制中心后运行更新 EXE；下一次生成更新时使用新的 0.1.2 清单。

更新包按文件比较长度和 SHA-256，只携带新增、变化的文件，以及表达删除项所需的版本清单。未变的 Python、模型相关运行依赖和角色文件不会重复装进更新包。变化的单个文件完整交付，当前不做文件内部的二进制差分。

应用更新时会验证已安装基线的完整性，然后在临时目录中合并新文件和未变文件，验证后切换版本。这个安全暂存过程仍需要足够的磁盘空间，并会读取/复制未变文件；下载体积减少不意味着零本地 I/O。用户数据、外置 TTS 模型与手动补充的 ASR 资源遵循既有保留规则，发布清单管理的文件删除会被执行。

旧安装器生成的安装目录没有 `.aifriends-release`。这些安装需先通过新版完整安装包升级一次，才能应用对应基线的增量包。版本不匹配或已安装文件损坏时，更新会停止并提示使用完整包。

同一个版本的发布清单不能被不同内容覆盖。代码或资源变化后请递增版本。可为同一个目标版本生成完整包和不同基线的更新包，但目标文件必须保持一致。

## 结果与取消

- 成功后显示 EXE、版本清单、SHA-256、文件大小，并可打开输出目录。
- 同目录保留 `.build.json` 构建记录和 `.log` 日志。工具自己的设置和运行日志位于 `%LOCALAPPDATA%\AIFriendsPackageStudio`，与产品配置隔离。
- “取消任务”只终止本工具启动的构建进程树。关闭运行中的工具会先取消并等待收尾。
- 打包失败不会把旧包冒充为新产物；不同内容的同名发布清单不会被覆盖。
- 交付文件、发布清单和构建记录保存完成后，日志副本导出失败或随后取消不会把已完成的安装包改报为失败；原始完整日志仍保留在工具日志目录。
- 未知耗时阶段显示动态进度，不显示估算的完成百分比。
- 当前工具不上传或在线分发安装包，也不自动选择证书签名。

## 命令行与验证

完整包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-installer.ps1
```

增量包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-installer.ps1 -PackageKind Update -BaseManifest '<旧版本.aifrelease的完整路径>'
```

`-OutputManifest` 可将本次结果写到项目 build 目录内新的 JSON 文件；`-StatusPrefix` 为图形工具提供带前缀的阶段事件。图形工具逐项传递进程参数，不拼接可执行命令字符串。

测试目标：`AIFriendsInstallerTests`、`AIFriendsInstallerTransactionTests`、`AIFriendsDeltaPackageTests`，以及 `tests/package-studio/PackageStudioTests.csproj`。打包工坊测试包含语音自动发现、输出写入与缓存检查、一键准备顺序、材料缺失与取消，以及已完成交付状态。`--self-test-ui` 检查向导导航、版本/材料/基线的阻断、生成时导航锁定和五页布局，不保存配置或启动打包；可加 `--self-test-output <目录>` 导出五个步骤在默认和最小窗口下的截图与自动发现状态，便于视觉验证。

本次开发已验证独立工具编译、布局和环境检查、业务层测试、原生增量算法，以及小型全包/增量包的实际生成与校验。完整 TTS 产品包与真实目标机安装验收仍需使用准备好的实际语音载荷进行。
