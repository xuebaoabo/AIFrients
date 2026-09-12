AIFrients 奶油针织表情候选 / ComfyUI 本地制作

sprites/：11 张 1024×1536 透明 PNG，文件名与当前表情键对应。
idle 为原始待机图；其余10张为新生成面部后局部合成的候选。
expression_preview.jpg：整套表情对比。
raw_edits/：10 张原始方形编辑图，尚未合成为立绘。
workflows/：可直接导入的 ComfyUI 工作流与 API 配方。
inputs/：三张工作流输入。拖入完整工作流后，在图像加载节点分别选择对应文件。
prompts/：本次表情提示词。
audit/ 与 validation_summary.json：像素与透明通道检查。

推荐打开 workflows/qwen_expression_sprite.workflow.json。
它会生成面部并贴回原立绘，保存完整透明PNG；修改正向提示词及最终保存前缀即可制作其他表情。
这些资源仅适用于包内当前奶油针织原立绘，其遮罩不适用于其他姿势或主题。

依赖本机已安装的 Qwen Image Edit 2511 INT8 ConvRot、Qwen2.5-VL FP8编码器、Qwen VAE、2511 Lightning 4steps LoRA。
本包不含模型。参数已配置为4steps / CFG1 / Euler / simple。

当前项目的完整使用说明和脚本：
C:\Projects\Personal\AIFriendsNext\docs\comfyui-cream-knit\README.md

本次候选供预览选择，尚未覆盖程序内原资源。所有生成在本机 ComfyUI 执行。

如果输入图片已复制但界面提示缺少输入：左上角菜单 → 编辑 → 刷新节点定义（R），随后重新打开工作流。
