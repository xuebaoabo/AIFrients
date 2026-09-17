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

1. 打开工具，选择 AI Friends 项目目录。工具会读取当前产品版本。
2. 选择“完整安装包”，设置产品版本和输出目录。
3. 点击“检查环境”。首次缺少语音载荷时，展开“语音载荷准备”，选择 Python 3.12、冻结的 site-packages、算法目录、参考音频，以及准备脚本要求的两份许可/来源材料，然后点击“准备语音依赖”。文件要求见 [External Alpha 准备说明](EXTERNAL_ALPHA_READINESS.md)。
4. 环境检查通过后点击“开始打包”。工具会同步源代码版本、构建、运行测试、压缩、完整校验并导出产物。
5. 将 `AIFriendsNext-Setup-<版本>.exe` 交给使用者。自己保留同目录的 `AIFriendsNext-Release-<版本>.aifrelease`，这是后续增量更新的基线。

已经准备的语音载荷会复用。只改业务代码时无需重新准备 Python/TTS；修改语音依赖或清理该载荷后才需重新准备。

## 后续生成增量更新包

例如从 0.1.1 更新到 0.1.2：

1. 修改代码，在打包工坊中把产品版本设为 `0.1.2`。
2. 选择“增量更新包”，选择先前保留的 `AIFriendsNext-Release-0.1.1.aifrelease`。
3. 检查环境，点击“开始打包”。
4. 输出 `AIFriendsNext-Update-0.1.1-to-0.1.2.exe`，以及完整的 `AIFriendsNext-Release-0.1.2.aifrelease`。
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

测试目标：`AIFriendsInstallerTests`、`AIFriendsInstallerTransactionTests`、`AIFriendsDeltaPackageTests`，以及 `tests/package-studio/PackageStudioTests.csproj`。`--self-test-ui` 只执行布局自检，不保存配置或启动打包。

本次开发已验证独立工具编译、布局和环境检查、业务层测试、原生增量算法，以及小型全包/增量包的实际生成与校验。完整 TTS 产品包与真实目标机安装验收仍需使用准备好的实际语音载荷进行。
