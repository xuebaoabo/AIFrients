# 三维步行试验：使用与回滚

> 2026-09-12：用户决定回到原角色的二维 PNG 帧方案，启动外观恢复为奶油针织。三维制作停止；此页保留历史试验与回滚说明，三维人偶仅作为手动可选的试验外观。当前进展见 [表情与八方向行走](CHARACTER_WALK_8DIR.md)。

当前已把三维渲染的 PNG 接入为独立外观 **「三维步行试验」**。运行时继续使用现有 PNG 渲染器，不需要启动 Godot 或 ComfyUI。这个外观是 Quaternius 演示人偶，尚不是奶油针织角色的三维模型。

## 回滚点

- 接入前版本：`46d70259777f03f5f7ee0737eed4689b15de09bd`。
- `main` 已保存该快照，包含接入前的 1446 个文件；主程序及 WPF 控制中心构建通过。
- 三维接入在独立分支 `codex/3d-walk-integration` 完成。
- 这些提交在本地，未执行远程推送。

## 体验步骤

1. 退出旧版主程序和控制中心，启动本次编译的程序。
2. 打开控制中心 → **角色与外观** → **角色外观**，选择 **三维步行试验**。
3. 页面将显示八方向原地步态按钮和 **停止步态预览**。原地预览只检查动作，不移动窗口。
4. 停止预览后，在悬浮桌宠模式保持空闲，程序会自动选择方向散步。聊天、语音播放、交互和拖动会按现有规则中断散步；桌面场景模式不移动整个角色窗口。
5. 选择 **奶油针织** 即可回到已有表情。需要重启后保留所选外观时，点击保存。

人偶没有新增表情美术，11 个表情状态均显示其自己的待机图，不会突然切回奶油针织图片。已有奶油针织表情和 TTS 配置保持原样。

## 编译与启动

在 PowerShell 执行：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'

python .\build\run-clean-env.py --msvc `
  'C:\Program Files\CMake\bin\cmake.exe' `
  --build 'C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation' `
  --target AIFriendsCharacterHost --parallel 4
if ($LASTEXITCODE -ne 0) { throw '主程序编译失败' }

python .\build\wpf-offline-build.py
if ($LASTEXITCODE -ne 0) { throw '控制中心编译失败' }

Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation\bin\Debug'
.\AIFriendsCharacterHost.exe
```

本次已完成编译。只启动时执行最后两行即可。资源已经同步到该构建目录旁的 `assets`。

## 回到接入前版本

先在控制中心选回 **奶油针织** 并保存，然后退出主程序与控制中心。在 PowerShell 执行：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'
git switch main
```

接着执行上面的编译与启动命令，重新生成接入前版本的可执行文件。以后要恢复三维试验，切换回试验分支后重新编译：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'
git switch codex/3d-walk-integration
```

GitHub Desktop 中也可以通过 **Current branch** 在 `main` 与 `codex/3d-walk-integration` 之间切换。无需删除文件或执行强制重置。

## 接入内容与限制

- 运行资源：`assets/characters/xiaomian/walk_3d_trial_v1/`，1 张待机图、64 张走路图，均为 1024×1536 直通 RGBA。
- 八方向每组 8 帧，使用 166/167 毫秒量化原动画，总周期 1333 毫秒。试验外观保留素材时序，通用漫游帧时长和速度参数对它不生效，也不会覆盖那些参数。
- 步幅为源图约 935.925739 像素/周期。实际移动速度按渲染缩放与周期计算，DPI 改变时同比缩放。
- 当前源相机是水平正交视角，左右行走可按投影步幅匹配；上下和斜向属于屏幕方向试验，尚不等于真实地面上的无滑步投影。
- 所有帧、许可、来源哈希和制作参数记录在资源目录的 `manifest.json` 与 `License.txt` 中。导入脚本为 `scripts/import-3d-walk-trial.py`；重新导入会核对渲染哈希，并拒绝覆盖已被修改的运行图片。

## 验证

- 主程序构建通过；WPF 构建 0 警告、0 错误。
- 动画与资源定义：1111 项检查通过；八方向移动：1773 项检查通过。
- `--3d-walk-only` 使用真实 PNG 进行 WIC/Direct2D 加载：64 个动画帧、90 次渲染、417 项断言通过；覆盖缺失中间帧、重载恢复、缩放与切回奶油针织。
- 设置持久化检查通过，覆盖外观往返切换时保留 TTS 与旧漫游偏好；表情展示、表情推断、语音包络回归检查通过。
- 使用新构建的 WPF 页面完成 13 项离屏界面检查，无绑定错误；覆盖八方向按钮、停止按钮、外观切换和漫游参数保留。该检查使用依据原生元数据制作的快照，没有连接实际主程序 IPC。

上述验证说明接入与资源加载可用，最终步态观感仍需在实际桌宠中体验。没有在这轮重新生成奶油针织模型。
