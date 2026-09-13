# 奶油针织二维 PNG 步行制作

状态：八方向 64 张候选 PNG 已生成并整理，未接入运行资源。40 张独立绘制原件，另有 24 张成对镜像导出；当前存在过渡和轮廓变化，不能标记为已验收的正式步行动画。

使用内置 imagegen 生成，以原奶油针织立绘固定形象，以现有侧面图辅助方向，并仅将已认可的人偶步态作为动作参考。原件保存到 originals，生成提示保存到 prompts。

最初的首帧 `originals/walk_right_01_v1.png` 带有绘制出来的棋盘格，作为废稿记录保留。之后改用绿底生成，经用户明确授权后以本地工具抠图并导出真实透明 PNG。

最终命名和透明输出见 [delivery/README_zh.md](delivery/README_zh.md)，连播位于 `delivery/review/`，PNG 位于 `delivery/cream_knit_v1/walk_8dir_v1/`。来源方向目录保留每帧原件和提示词，`frames/` 为抠图后、最终对齐前的中间结果。脚本位于项目 `scripts/` 下的 `prepare-generated-walk.py`、`package-generated-walk.py`、`review-generated-walk.py`、`validate-generated-walk.py`。
