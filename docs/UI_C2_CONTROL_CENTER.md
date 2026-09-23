# UI-C2 — WPF 控制中心完整迁移

本轮以 UI-C1 / T0-A 的未提交工作区及用户修复后的 WPF 启动代码为基线。
以下为代码实现说明；未执行 configure、build、publish、run、test、GUI 自动化、commit 或 push。

## 七个页面

| 页面 | 迁移来源与能力 |
| --- | --- |
| 常规 | ConsumerSettingsWindow：本机/DeepSeek、声音预设、主动陪伴预设、Floating/Desktop、浮窗置顶、自启动；并提供安全的 Key 管理入口 |
| AI | DialogueTuningPage：Provider、模型发现、地址状态、DeepSeek Key、主动陪伴与提醒开关/参数 |
| 声音 | TtsTuningPage：启用、模型/声线/指令、seed、sampling、playback、segmentation、模型应用、试听、推荐基线 |
| 角色 | CharacterTuningPage：独立的悬浮角色大小、桌面位置／大小／显示器、Life、Motion、Roam、行走帧、速度、六种表情预览及恢复运行时表情 |
| 数据 | DataManagementWindow：数据位置、文件状态、打开目录、Export、分别清除对话/长期记忆、双重确认 Reset |
| API 用量 | OnlineApiUsageWindow：Today/Month、全部 token 与缓存计数、成功/失败、费用、五类来源、最近调用、耗时/HTTP、手动余额刷新 |
| 系统诊断 | UI-C1 DiagnosticsPage + RuntimeDiagnosticsService：原有 13 项诊断及陪练新增 4 项只读 ASR 检查，真实逐项进度、状态与重新运行；T0-A 支持包仍为原 13 项白名单 |

迁移基线的调参表单由 C++ 输出 66 个字段描述：AI 16、声音 25、角色 25；后续新增的 `character.floatingScale` 同样通过 Native 元数据接入现有表单，详见 [Floating 大小](FLOATING_CHARACTER_SCALE.md)。
60 个原实时字段继续 live apply；API Key 保存后生效，其余 5 个字段显示只读状态。
WPF 的元数据 DTO 只包含显示、输入类型、选项、范围、值和动作，不实现 RuntimeTuningConfig schema。
NumberBox 与 Slider 使用 Native 范围，修改以 280 ms debounce 合并。
64 位 seed 使用精确整数文本编辑，避免 double 舍入。

Save / Reload / Restore Defaults 继续原调参窗口的**全局**语义。
三个页面共享临时草稿会话：全局保存先提交其他页有效草稿，重新加载/默认值会清理所有旧草稿。
推荐声音基线只恢复原有声音基线字段。模型应用、试听、角色表情预览仍调用原 C++ 方法。

## IPC 与边界

继续使用用户/SID/session 隔离的 Named Pipe、4 字节 little-endian 长度、UTF-8 JSON、protocolVersion 1。
所有帧最大 65,536 字节，不使用 HTTP、端口或其他 IPC 框架。

普通请求：`{protocolVersion,requestId,method,params}`；普通响应：`{protocolVersion,requestId,method:"<请求方法>.result",result}`。
诊断保留原 started/progress/item/completed 事件流。Native 输入有深度/成员/长度约束，错误在请求边界转换。
WPF 每次请求建立连接并串行使用 Native 单管道，带连接/帧/请求超时、页面或窗口取消。
未连接、Host 退出、坏帧和超时都显示可重试状态，主窗口独立正常打开。

| 领域 | 方法 |
| --- | --- |
| settings | get / save |
| tuning | get / preview / save / reload / defaults / models / action |
| data | get / open-folder / export / clear / reset |
| usage | get / balance-refresh |
| diagnostics | run，保留原流式事件 |

凭据仍由 C++ DialogueCredentialStore 使用 Windows Credential Manager 管理；不将已有 Key 返回 WPF。
普通设置仅返回 hasKey，调参密码框仅返回是否配置状态，value 始终为空。
空输入保留、非空替换、明确 Clear 才删除；不会将 Key 写入配置、用量或导出。
WPF 在保存/切页时清除密码输入，并清零发送字节；Native 清理请求与临时密钥内存，不记录请求正文。

数据操作调用原 CharacterApplication / UserDataManager / Coordinator，保留 P0-D 的导出白名单、
Credential/recovery 排除、reset config/data/usage/temp/autostart/recovery 及 migration marker 语义。
WPF 只选择导出父目录，唯一目标目录由 Native 创建；不直接读取或写入业务 JSON/JSONL/recovery。
清除/重置通过 ContentDialog 确认，重置保持两次确认；WPF 完整读取结果后在同一管道确认收讫，
Native 随后退出。收讫等待有短超时，客户端退出不会阻止 Native 结束；重置期间禁止数据重新写入。

用量汇总始终由 OnlineApiUsageService 生成。最近记录每页最多 20 条且正文另受 40 KiB 预算约束，
返回 offset/nextOffset/hasMore；WPF 按实际游标翻页。费用保留 8 位小数，失败调用的 token/费用显示“—”。
页面可见时每 3 秒刷新本地快照，余额只有手动触发 Native 网络查询。
模型/选项列表按每批约 12 KiB 分页，tuning.get 的 optionField/optionOffset 可读取后续列表；
当前选项始终保留，Native 使用完整发现结果校验选择。

## 窗口、主题与 Native 收口

ControlCenterLauncher 统一处理 `--page general|ai|voice|character|data|usage|diagnostics`。
Tray Settings 和设置热键进入 general；Tray API Usage 进入 usage。
保留当前用户/session Mutex，新增仅用于页面激活的小型本地 activation pipe（32 字节页面名上限、CurrentUserOnly）。
第二次启动授权已有进程前台激活，发送目标页并等确认；已有窗口恢复、激活并导航。
关闭主窗口取消工作并退出 WPF，不建立托盘或后台常驻进程。

WPF 固定 net10.0-windows / C# 14 / WPF-UI 4.3.0。
App.xaml 合并 WPF UI Light/Controls 和 Resources/AIFriendsTheme.xaml。
FluentWindow、NavigationView、SymbolIcon、NumberBox、ToggleSwitch、ContentDialog、Snackbar 使用 WPF UI；
AI Friends 主题统一绿灰色、间距、字体、圆角、卡片与状态。窗口支持缩放/滚动，并在较窄宽度折叠导航。
全部 Control Center 文本源为 UTF-8，中文标签使用正常汉字。

已删除旧 Win32 UI 的 .h/.cpp：ConsumerSettingsWindow、CharacterTuningWindow、DialogueTuningPage、
CharacterTuningPage、TtsTuningPage、DataManagementWindow、OnlineApiUsageWindow。
DiagnosticsWindow 已在 UI-C1 删除，本轮无残留。RuntimeUiTheme.h 因 FirstRun 仍使用而保留。
CharacterApplication 不再持有这些管理窗口或其 Show/Destroy/callback 生命周期，
改为 ControlCenterIpcServer / ControlCenterManagement / ControlCenterTuning 与原业务方法衔接。
CharacterHost 保持纯 Native C++；Character/Renderer/Composer/Reply Bubble/Tray/FirstRun/安装卸载与业务核心保持 Native。

关键文件：

- 新增 `apps/character-host/src/controlcenter/ControlCenterManagement.*`、`ControlCenterTuning.*`。
- 扩展 `ControlCenterIpcServer.*`、`ControlCenterLauncher.*`、`CharacterApplication.*` 和 Native CMake 源列表。
- WPF 新增 `GeneralPage/GeneralViewModel`、`DataPage/DataViewModel`、`UsagePage/UsageViewModel`、`TuningPage/TuningViewModel/TuningSnapshot`、`ManagementViewModel`、`ControlCenterActivation`。
- 更新 `App.xaml/.cs`、`MainWindow.xaml/.cs`、`ControlCenterClient.cs`、项目 PackageReference；统一为 `Resources/AIFriendsTheme.xaml`，删除旧 `Theme.xaml`。
- `scripts/build-installer.ps1` 增加 Wpf.Ui / Wpf.Ui.Abstractions 随包文件检查。

## 用户构建与人工验收

产品版本只取顶层 CMake PROJECT_VERSION，沿用工作区已有版本解析修复。
Debug 为 framework-dependent；Release / Installer 为 win-x64 self-contained，关闭 trimming、AOT、single-file。
CMake 安装完整 publish 输出到 `<InstallRoot>/control-center/`；Installer 的包格式、SHA-256、rollback、uninstall 不变。

```text
<InstallRoot>/
  AIFriendsCharacterHost.exe
  AIFriendsNextUninstaller.exe
  assets/
  workers/
  control-center/
    AIFriendsControlCenter.exe
    Wpf.Ui.dll
    Wpf.Ui.Abstractions.dll
    ...完整发布依赖与 Release 运行时
```

用户从项目根目录执行：

```powershell
cmake -S . -B build -A x64
cmake --build build --config Debug --target AIFriendsCharacterHost AIFriendsControlCenter
```

Control Center 的 CMake 构建子进程固定使用英文工具诊断（`DOTNET_CLI_UI_LANGUAGE=en-US`、`VSLANG=1033`），避免原生 MSBuild 以旧代码页解码 .NET 的 UTF-8 中文输出而产生乱码。沿用原来的 `cmake --build` 命令即可，不需要修改 PowerShell 编码或系统区域设置；程序界面仍使用中文。

完整 Release 安装包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-installer.ps1
```

一次人工验收重点：

1. 七页全部打开；中文、窗口 resize、125%/150%/200% DPI、滚动与键盘焦点；快速切页及重复入口保持单实例并切正确页面。
2. 常规各 preset 保存，Floating/Desktop/置顶/自启动；Key 留空保留、替换、清除，AI 页面状态同步。
3. 三个调参页全部字段、实时预览、跨页草稿、全局 Save/Reload/Defaults；Int64 大 seed 精确回读；发现/翻页选模型、应用/试听与角色预览。
4. 数据 Export 内容及排除项、分别清除对话/记忆；用可丢弃数据验证双重确认 Reset、关闭、首次运行与 marker/autostart/recovery 语义。
5. 用量 Today/Month/五类来源、成功失败、缓存/HTTP/耗时/费用、翻页和可见自动刷新；余额手动刷新。
6. 13 项诊断与真实进度；Host 未运行/中途退出，关闭 WPF 时 Host 继续运行；断连重试和操作中关闭窗口。
7. Release 在无预装 .NET Desktop Runtime 的机器安装运行，关闭两进程后卸载并检查完整 control-center 子目录与原用户数据保留规则。

本轮仅进行了修改范围内的源码/协议对照、XML 语法与差异静态检查；未将这些检查表述为编译或实机通过。
