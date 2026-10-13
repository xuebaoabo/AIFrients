# F2 · 待办小页与备忘录转待办

> 2026-09-30：用户要求重新优化界面与操作逻辑，当前实现见 [备忘录、待办与提醒](FLOATING_PRODUCTIVITY.md)。下文保留此前阶段的历史验收记录。

> 当前状态 · 2026-09-15：用户已实机验收，**PASS / Frozen**。本轮 T0-A 仅在明确的手动操作成功点接入本地事件，原业务、界面与删除边界冻结；事件旁路仍为源码完成、待用户验收。详见 [T0-A](T0_A_LOCAL_EVENTS_AND_SUPPORT.md)。下文为历史实现与验收记录。

> F3 后续接入：用户已同意继续，专注入口现已在源码中启用，详见 [F3_FLOATING_FOCUS.md](F3_FLOATING_FOCUS.md)。备忘录与待办仍为独立页面和存储；下文的 F2 阶段范围与人工验收清单作为历史记录保留。

2026-09-14：源码实现完成，待用户 Build / Run / 实机验收。用户已认可最新 F1 运行截图的视觉接近度，并同意沿用它继续开发 F2。

## 本轮范围

- Floating 菜单启用“待办”；备忘录、待办、聊天、更多可用，专注与提醒快捷卡仍禁用。原有提醒功能不受影响。按用户后续澄清，保留备忘录与待办两个独立页面，将“记一下”改名为“备忘录”，不合并列表或数据。
- 待办复用当前小书页、纸纹、装订、字体、原生中文输入与阴影，没有更换角色或生成新素材。后续局部对照修正为 432 × 504 DIP，字体和布局直接共用 [实际参数](../assets/ui/floating/README.md)。
- 支持新增、编辑、确认删除、完成、恢复未完成、本地持久化和真实空态。
- 点正文选择/编辑，点行内圆形标记切换完成状态：未完成为空心圆，完成为绿色圆内白色勾选。选中后也可用底部按钮，或在列表按空格；长按空格只切换一次。
- 已完成项显示勾选与标题删除线，仍可编辑和恢复；不因完成操作重排列。行内勾选不切换正在编辑的记录，不自动保存或丢弃正文草稿。
- 暂无期限、重复任务、筛选面板、专注、提醒快捷卡或聊天驱动待办。

## 转换规则与失败边界

“存成待办”使用当前编辑器正文并保留源备忘录。按钮按原图只显示单行主文案，已移除“保留备忘录”附注；原生辅助名称仍包含保留源记录的说明。

1. 先检查待办服务可写及容量。如果待办文件损坏/不支持、服务禁写或容量已满，不隐式保存备忘录。
2. 若正文是新草稿或修改过的备忘录，先保存备忘录，获取真实持久化 ID。保存失败则停止，不创建待办。
3. 以该 ID 写入待办的 `sourceMemoId`，创建一条未完成待办；原备忘录仍保留。
4. 两份文件分别原子替换，**不是跨文件原子事务**。备忘录成功、待办失败时，明确提示两者状态；输入保留，并绑定已经保存的备忘录 ID，重试不再新增备忘录。
5. 同一来源 ID 已有关联待办时，不重复创建、不覆盖待办正文、不重置完成状态；备忘录的新修改仍是草稿。重启后防重复仍有效。
6. 转换后两份正文独立编辑，不自动同步。删除一侧不级联删除另一侧；显式删除关联待办后，可以重新转换。不同备忘录即使正文相同也允许各自生成待办。
7. 转换反馈留在备忘录页，从菜单“待办”查看结果，不自动切走或覆盖待办页草稿。

进程在两次提交之间中断时，已保存的备忘录仍在；重启后选择该记录重新转换即可继续。如果待办已经提交，来源 ID 阻止重复创建。没有持久化未保存草稿或后台自动重试队列。

## 草稿与窗口

`MemoWindow` 保留类名，作为共用纸页编辑器；`NotebookPageSource` 分别绑定独立的 MemoService / TodoService。宿主持有两个实例，各自保留选中 ID、输入、原始基线、IME 和滚动状态，避免复制两套草稿与中文输入逻辑。

- 关闭、Esc、切换两种纸页、聊天、更多、Desktop 模式都保留各自进程内草稿；未保存正文不写文件、不导出。
- 换记录/新建前沿用保存、放弃、取消；保存失败不丢输入。普通退出逐页确认两份脏草稿，取消或保存失败阻止退出；确认期间阻止菜单切换及重置。
- 工具可见时 Esc 优先收起，长按不落到宿主退出；IME 候选优先交给输入法。回车换行、复制粘贴、Tab、Ctrl+S 沿用既有路径。
- 两页可能共享线程默认 IME 上下文；只有正在编辑或自身正在组合输入的页面会主动完成组合，隐藏页不替另一页或聊天提交输入。
- 完成状态切换只保存状态，正文草稿仍待显式保存。按下圆形标记后取消捕获、移出后松开或 Esc 收起，不触发隐藏状态变更。
- 待办加入工具可见性、两处漫游抑制检查、置顶、工作区/DPI、模式切换及销毁。全部收起后沿原漫游调度恢复。
- 左键摸头、爱心、双击聊天、拖拽、角色多外观、行走、语音连续播放与字幕源码不变。
- 不承诺强制终止、崩溃、强制关机后恢复未保存草稿。

## 数据路径

- 备忘录：`%LOCALAPPDATA%\AIFriendsNext\data\memos.json`，原格式不变。
- 待办：`%LOCALAPPDATA%\AIFriendsNext\data\todos.json`。
- 待办临时文件：同目录 `todos.json.tmp`。
- UTF-8 JSON 根成员为 `version: 1` 和 `items`；每项含 `id`、`text`、`createdAtUtc`、`updatedAtUtc`、`completed`、`completedAtUtc`、`sourceMemoId`。
- GUID ID；普通新增项来源为空；恢复未完成时完成时间为空。2000 个 UTF-16 代码单元/条、1000 条、文件最大 16 MiB。
- 校验空白、控制字符、Unicode、重复 ID/来源、版本、字段类型及时间。只有缺失文件视为空列表；损坏/读取失败保留原文件并禁写，不影响另一存储模块。
- 所有待办修改先保存候选集合，成功后才替换内存状态；写入失败保留旧记录和输入。
- 导出包含正式 `todos.json`，不含草稿和临时文件；控制中心增加待办文件状态。清除对话或长期记忆不删除待办。
- 已确认重置先禁写、清空两份草稿与缓存，再删除各自正式/临时文件，退出不再保存或重建数据。
- 本轮没有访问或修改用户实际的备忘录/待办数据文件；这些是程序源码中的行为。

## 实际修改文件

新增 9 个源码文件：

- `apps/character-host/src/todo/TodoItem.h`
- `apps/character-host/src/todo/TodoService.h`、`TodoService.cpp`
- `apps/character-host/src/todo/TodoStore.h`、`TodoStore.cpp`
- `apps/character-host/src/todo/MemoTodoCopy.h`、`MemoTodoCopy.cpp`
- `apps/character-host/src/platform/windows/NotebookPageSource.h`、`NotebookPageSource.cpp`

修改 15 个已有源码/配置文件（含 F1 尚未提交的文件）：

- `apps/character-host/src/memo/MemoService.h`、`MemoService.cpp`：保存可选返回已持久化 ID；原保存调用与 JSON 不变。
- `apps/character-host/src/platform/windows/MemoWindow.h`、`MemoWindow.cpp`：共用绑定、转换、完成及独立草稿。
- `apps/character-host/src/platform/windows/FloatingToolVisuals.h`、`FloatingToolVisuals.cpp`：标题、完成状态、功能按钮。
- `apps/character-host/src/platform/windows/FloatingMenuWindow.h`、`FloatingMenuWindow.cpp`：启用待办。
- `apps/character-host/src/app/CharacterApplication.h`、`CharacterApplication.cpp`：协调及生命周期。
- `apps/character-host/src/platform/windows/LocalAppDataPaths.h`、`LocalAppDataPaths.cpp`：待办路径。
- `apps/character-host/src/data/UserDataManager.cpp`：导出/重置。
- `apps/character-host/src/controlcenter/ControlCenterManagement.cpp`：文件状态。
- `apps/character-host/CMakeLists.txt`：源文件注册。

新增本文，更新 `docs/F1_FLOATING_MEMOS.md` 与 `docs/PROJECT_STATUS_AND_ROADMAP.md`。纸页 PNG、素材裁剪与角色资源未改。

## 工作区与轻量源码自查

实际目录及唯一 worktree：`C:\Projects\Personal\AIFriendsNext`；分支 `main`；HEAD `afafa3397e58b4b2f88564b7a1743b90041bc2e1`，本地 `origin/main` 缓存一致。实时远端查询仍因 Schannel `SEC_E_NO_CREDENTIALS` 失败。已有 F1 修改保留，没有切分支、回退、stage、commit 或 push。

只读核对：接口/包含、CMake 注册、版本化数据校验、候选保存、转换 ID 和失败分支、窗口/IME/焦点、双草稿退出、重置顺序、销毁和漫游抑制。比对本轮开始前的定向源码快照及资源哈希，检查原保存行为与角色/纸页资源保留情况。差异检查覆盖新增源码的空白与冲突标记。

核对结果：角色窗口两个文件、备忘录模型及存储三个文件、纸页 PNG 的哈希保持原值。共用编辑器的 SaveDraft / ConfirmExit / DiscardForReset 方法正文，以及 MemoService 的 Initialize / Delete / StopAndClear 方法正文未改变；原保存接口仅增加可选持久化 ID 返回。新增本地头文件引用可解析，CMake 已注册 9 个新增源码文件，差异检查未报告空白或冲突标记问题。这些均为源码结论，没有运行时结论。

**未执行 build/run/test/benchmark/configure/publish/安装/GUI 自动化/模型下载/服务启停。** 源码实现完成不代表构建、功能或视觉验收完成。

## 用户人工验收

用户自行构建运行。权限、损坏文件、重置等操作只在已备份的隔离资料或 Windows 用户环境中执行，不破坏真实数据。

1. 右键菜单进入待办，检查纸页、文字和原左键交互；专注/提醒快捷卡仍禁用，聊天/更多入口正常。
2. 用中文 IME 新增多条含换行/长正文的待办；编辑、保存、取消删除、确认删除，连续保存不重复新增。独立新建相同正文允许两条。
3. 使用圆形标记、底部按钮、列表空格完成/恢复，确认空心圆与绿色勾选圆随状态切换；长按空格只切换一次。完成项可编辑；重启后正文和状态保留。
4. 保留正文草稿，勾选当前条及其他条，确认正文不自动保存/丢失、不切换目标；按下圆形标记后移出松开或 Esc 收起不修改状态。
5. 两页分别保留不同草稿，切换菜单、聊天、更多、模式，关闭再开，检查各自恢复；退出分别取消、放弃、保存，核对两份草稿。
6. 从新草稿及已有备忘录转换；原记录保留。连续点击、重新打开及重启后再次转换，关联待办只一条。
7. 独立编辑/完成关联待办，再转换不覆盖正文或状态；来源备忘录的新修改仍能作为草稿保存。删除一侧不删除另一侧；删除关联待办后可重新转换。
8. 隔离资料中模拟待办写入失败，检查列表/状态不变；若备忘录已保存而待办失败，修复后重试不会重复新增。损坏任一数据文件不会覆盖原文件或影响另一模块。
9. 检查导出仅含正式文件；确认重置后正式和临时文件移除，退出不回写。仅使用隔离测试资料。
10. 检查滚动、长输入、边缘、副屏、DPI、小工作区、漫游恢复以及角色、语音和字幕。

F2 到此停止，等待用户构建运行及验收，不进入专注或提醒快捷卡阶段。
