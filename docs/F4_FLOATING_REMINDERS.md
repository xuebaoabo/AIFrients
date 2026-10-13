# F4 · Floating 提醒

> 2026-09-30：用户要求重新优化界面与操作逻辑，当前实现见 [备忘录、待办与提醒](FLOATING_PRODUCTIVITY.md)。下文保留此前阶段的历史验收记录。

> 当前状态 · 2026-09-15：用户已实机验收，**PASS / Frozen**。本轮 T0-A 仅在手动创建、改期、取消成功后记录事件，不把提醒自动送达计为有效互动；原业务、纸页及时间选择器冻结。事件旁路仍为源码完成、待用户验收，详见 [T0-A](T0_A_LOCAL_EVENTS_AND_SUPPORT.md)。下文验证记录属于此前 F4 阶段，本轮没有重新构建、运行或测试。

按用户提供的提醒原型实现原生窗口。右键小棉 →「提醒」打开。

> 2026-10-03：本次授权补齐当前互动/桌面提醒卡片的并发保存、延后和取消保护；冲突默认保留草稿，只有明确决定才弃稿重载或另存。历史 F4 PASS / Frozen 标记及纸页、时间选择器、调度合同保持原样。新卡片实现与合成数据回归记录见 [提醒卡片并发保护补全](FLOATING_PRODUCTIVITY.md#2026-10-03提醒卡片并发保护补全)，不作为用户实机验收。

## 画面与操作

- 432 × 504 DIP 纸页，与备忘录、待办保持同一尺寸。三行紧凑提醒卡片、铅笔输入框、五个快捷时间、HH:mm 输入、创建提醒 / 改期 / 取消提醒。
- 三页共用同一纸张缩放和窗口轮廓、标题/心形绘制、左右边距、卡片倾斜与底色、输入框和按钮表面。提醒内容保留紧凑字号，主按钮底沿与备忘录、待办对齐。
- 176 × 396 DIP 菜单，当前提醒入口显示薄荷绿底。
- 410 × 132 DIP 到时提示条：原型风格头像、铃铛、提醒标题、时间、关闭和「重要的事，别忘了呀～ ♡」。显示 15 秒，不抢输入焦点。
- 列表只显示真实待提醒事项，按到期时间排列；无记录时保留空白。长列表显示细滚动条。
- 提醒正文的首个逗号、分号或句号之前显示为标题，后续内容显示在第二行。原始正文完整保存。
- 10 分钟后 / 30 分钟后 / 1 小时后按点击创建或改期的时间计算。今天 / 明天使用本地日历日期与 HH:mm，过去的时间不会自动顺延。
- 时间下拉为 196 × 232 DIP 的米白圆角弹层，小时、分钟两列分别滚动，支持 00:00–23:59 任意分钟。浅绿色标记当前选择，点击「确定」或 Enter 写回时间；Esc 或点击外部放弃本次选择。输入框也可直接填写时间，F4 / Alt+下键打开弹层。
- 选中一条提醒后可改期或取消。创建始终新增提醒；改期保留原文与 ID。
- 操作反馈替换原型页脚，正常状态没有额外提示区。隐藏保留本次输入草稿。

## 数据与生命周期

复用 ConversationCoordinator 持有的 ReminderService 和现有提醒存储，直接操作无需模型调用。创建、改期、取消及送达均在保存成功后提交内存状态。读取失败时不覆盖存储；失败的操作保留输入。聊天引起的提醒变化会同步到此页。

Floating 模式使用新提示条，Desktop 模式保留已有投递路径。退出、重置及显示模式切换均处理提醒窗口；语音开关沿用现有设置。

关闭或移动提醒页时同步收起时间弹层。应用退出时先释放浮动页缓存的绘图资源，再关闭 COM，避免退出阶段访问已释放的图像服务。

## 素材

- 纸页：`assets/ui/floating/memo-paper-v2.png`。备忘录、待办、提醒使用完全相同的整体缩放、装订环轮廓和阴影映射。
- 头像：`assets/ui/floating/reminder-avatar-v1.png`。使用内置 **imagegen**，从本次用户原型右侧提示条提取并重建。最终为 1254 × 1254 RGB PNG，浅薄荷色底与提示条配合绘制。现有角色外观和其他页面头像不变。

头像初始提示词（输入为用户原型图）：

```text
Use case: background-extraction. Asset type: production transparent PNG avatar for a real native Windows reminder toast. Input image is the edit target and sole visual reference. Extract and faithfully reconstruct ONLY the tiny chibi girl's HEAD in the notification pill on the RIGHT of the supplied prototype (approximately x1170..1275, y440..532 in the 1672x941 image). Preserve that exact adorable sleepy smiling face with closed eyes, chestnut brown fluffy short wavy hair, small white flower hair clip on viewer-left, blush cheeks, and the little two-leaf green sprout above her head. Match the original head proportions and painterly warm anime illustration. Include only the head, sprout, and tiny bit of neck visible in the prototype, with the delicate white sticker outline. NO body, NO circular portrait frame, NO background, NO notification card, NO text, NO bell, NO other icons or objects. Output a tightly framed square PNG around 512x512 with genuinely transparent alpha background, subject fills about 92 percent width and height. This is an extraction of the existing exact head, not a redesigned character. Preserve the closed-eye smile and original gentle expression.
```

最终修正提示词（输入为上一轮头像；清除生成结果自带的棋盘格）：

```text
Use case: precise-object-edit. Change ONLY the background of this exact chibi avatar. Replace ALL gray checkerboard outside the white sticker outline, including every gap between the hair strands and above/around the sprout, with perfectly solid uniform pale mint RGB 249,252,242 (#F9FCF2). The background must be absolutely FLAT, no texture, no checkerboard, no gradient, no shadow. Do not attempt transparency. Keep EVERYTHING about the character identical: exact canvas and head size, exact closed-eye smile, brown hair, white flower, two green sprout leaves, tiny neck and white sticker border. No text, no circle, no other objects. Production UI avatar asset for compositing onto an identically colored pale mint surface.
```

## 验证

```powershell
cmake --build build --config Release --target AIFriendsCharacterHost AIFriendsFloatingReminderTests --parallel 4
& build/bin/Release/AIFriendsFloatingReminderTests.exe build/f4-reminder-qa
```

隔离测试覆盖本地创建、改期、取消、重新加载、过期时间、跨年、容量、存储写入失败、损坏文件、外部变更后的选择状态、中文输入法确认、时间弹层的键盘切换/确认/取消、分钟精度、日期保留、菜单入口及提示条超时。测试数据仅写入指定输出目录，每次使用独立的进程编号子目录。

同一测试通过真实窗口的 WM_PRINT 导出 96 DPI、144 DPI、单条提醒、时间弹层、短屏、菜单及提示条 PNG，同时导出备忘录/待办/提醒并排对照图并检查窗口尺寸和装订环轮廓一致。它不启动主程序，不读取用户提醒数据，也不截取桌面其他窗口。

> 2026-10-03：新增显式本地“查看今天提醒 / 查看明天提醒”分页入口，按电脑本地日历筛选，复用当前页编号的全文、取消及改期命令；读取不改存档、到期时间或调度。新模块说明与独立回归见 [按今天、明天查看提醒](FLOATING_PRODUCTIVITY.md#2026-10-03按今天明天查看提醒)。历史 F4 PASS / Frozen 保留，不新增用户实机 PASS。

> 2026-10-03：新增本地 `提醒更正 编号：新正文` 及 `提醒更正帮助`，沿最近有效页的真实记录编号只改正文，保留到期时间；刷新保留现有卡片的冲突草稿和旧基线。新说明与隔离完整回归见 [在聊天中更正提醒正文](FLOATING_PRODUCTIVITY.md#2026-10-03在聊天中更正提醒正文)。历史 F4 PASS / Frozen 及视觉、时间选择器、调度合同保留，不新增用户实机 PASS。
