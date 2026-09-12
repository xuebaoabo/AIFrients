# AI Friends 补图任务与逐图提示词

这是一份供你在 image2.5 中手动使用的图像编辑任务单，不会自动调用生成器，也不会修改现有程序或TTS。日期：2026-09-10。

首批目标：奶油针织具备自然眨眼、常用口型、左右走路循环和正面到左右侧面的转身；另外五套服装补齐当前程序的6种基础表情。

## 先看数量和边界

| 资源组 | 新生成数量 | 已有图怎么复用 |
| --- | ---: | --- |
| 奶油针织自然眨眼 | 2 | 原idle作为睁眼帧 |
| 奶油针织口型 | 10 | 原idle作为静息闭嘴帧；合计11种视觉状态 |
| 奶油针织左右走路 | 16 | 左右各8帧，不能仅水平翻转 |
| 奶油针织左右转身 | 12 | 正面idle复用；正面到左右90度，每方向6个中间/侧面姿态 |
| 其他五套基础表情 | 25 | 每套已有idle，新增5种表情 |
| **首批合计** | **65** | 不把已有图重复算作新图 |
| 可选：背面半周转身 | +11 | 与正面半周和idle合起来，共24个方向姿态，可组成360度转向 |

65张是本项目建议的一套制作规格，不是行业规定的最低帧数。这里只让奶油针织先拥有新动画；另外五套在首批仅补基础表情。若五套也各自拥有同样的眨眼/口型/左右步行/前半周转身，每套还需2+10+16+12=40张，共再加200张。背面半周每套另加11张。

“全部31个静态互动姿势”与“6种基础表情”不同：其他皮肤若还要欢迎、抱抱、拿书、捧杯等全部姿势，需要另外按各自服装制作。当前奶油主题有31个姿势槽，使用31个不同文件，其中happy同时是基础表情和闭眼姿势；基础6表情与姿势合计36个不同文件。五套已有各自idle，完全追平这部分是每套35张（含本清单的5表情），共175张。不能把这175张再与25张基础表情重复相加。

## 用哪张图

直接上传本包references中的PNG；它们与项目原图字节完全一致。不要上传扩展建议海报、效果拼图或经典外观的动画帧去生成新主题。

| 外观 | 目录ID | 上传的图1 | 要保留的细节 |
| --- | --- | --- | --- |
| 奶油针织 | `cream_knit_v1` | [R01_cream_knit_idle.png](references/R01_cream_knit_idle.png) | 奶油色针织裙、白袜、浅色蝴蝶结鞋，母图中的长棕发与棕色眼睛。 |
| 温暖冬装 | `winter_v1` | [R02_winter_idle.png](references/R02_winter_idle.png) | 保持冬装大衣、围巾、黑色袜裤、鞋靴、腰带与每个扣饰的准确形状。 |
| 软萌睡衣 | `pajamas_v1` | [R03_pajamas_idle.png](references/R03_pajamas_idle.png) | 保持粉色睡衣、兔子玩偶、双手抱玩偶的位置、鞋袜及全部花纹；不要删去玩偶。 |
| 学院时光 | `academy_v1` | [R04_academy_idle.png](references/R04_academy_idle.png) | 保持学院制服、蝴蝶结、格裙格纹、袜子、鞋与服装徽章，不能改成日常针织裙。 |
| 圣诞心意 | `christmas_v1` | [R05_christmas_idle.png](references/R05_christmas_idle.png) | 保持红白金圣诞礼服、头饰所在一侧、金边、蝴蝶结与鞋袜的准确设计。 |
| 未来偶像 | `future_v1` | [R06_future_idle.png](references/R06_future_idle.png) | 保持未来主题服装、蓝白配色、头饰所在一侧、袖口、裙摆、伸手姿势和原本头部倾角，不能改成别套脸部朝向。 |

原始文件均在 `assets/characters/xiaomian/character_pack_v03/<外观ID>/idle.png`。

自然眨眼与口型均以同一张idle原图作母版。现有happy、eyes_half与speaking整图没有通过非编辑区域一致性验收，不用它们互相续画成序列。其他服装也不能用奶油主题的脸部图覆盖：睡衣抱着兔子，未来主题伸手且头有倾角，都必须保留自身几何。

## 怎么操作

1. 从“奶油针织的半闭眼、闭眼、mouth_e”这3张试产开始，先确认编辑范围之外没有漂移，再批量做其他任务。
2. 每次打开一个TXT文件，按文件头上传参考图，然后复制“可直接复制的提示词”下面的完整内容。一次只生成一个独立人物PNG。
3. 眼睛/嘴巴优先使用局部编辑；若工具支持蒙版，只框住对应五官。提示词要求区域外不变，但不能保证生成器做到，仍需回收后比对。
4. 所有眼嘴帧始终回到同一原始idle进行编辑，避免上一帧不断累积变化。动作帧则同时参考原始母版和已验收的关键帧；邻帧仅用于姿态连续性，不能取代身份母版。
5. 按任务单命名下载后的文件，放到 `outputs/<外观ID>/<组别>/`。不要覆盖项目现有assets。保留导出的原始PNG，不要先转成JPEG、截图或拼成一张海报。
6. 目标尺寸是1024×1536。若生成器不支持精确尺寸或真实透明导出，保留原始输出并记录实际情况；不要强行拉伸人物或把棋盘格当透明底交付。

提示词按普通图生图/局部编辑写法整理，没有假设image2.5一定支持某个专属参数、蒙版、固定种子或指定批量数量。

## 通用要求

以下内容已完整写入每个TXT，不必自行拼接。

```text
请以我上传的指定母图进行图像编辑，制作 AI Friends 桌面角色的单张生产素材。
目标画布为1024×1536像素，竖版，PNG，真实RGBA透明背景，单张图只出现一个完整人物。
人物从头顶到鞋底完整保留，保持同一角色、同一画风、脸型、棕色眼睛、发色、线稿粗细、材质、光照和服装细节。
保持画布边界、镜头距离与人物比例；禁止自动裁切、重新居中、缩放人物或改变焦距。
不要生成拼图、分镜、九宫格、精灵图集、文字、数字、水印、边框、地面、投影、棋盘格背景或新增外发光。
任务中提到的文件名、角度、序号只用于说明，不得画进图片。
请只输出这一次任务指定的单张图。
```

眼嘴帧额外要求：

```text
这是局部编辑任务。保持原图的头部角度、脸部轮廓、鼻子、发丝、耳朵、颈部、身体、衣服、手势、道具与鞋底位置不变。
只修改本任务指定的眼部/嘴部/表情区域；区域之外沿用母图原像素，不重新绘制全身，不改动透明通道。
如果编辑工具支持蒙版，编辑范围仅限指定五官及必要的极小邻域。
```

## 1. 自然眨眼：只补2张

上传图1：R01_cream_knit_idle.png。

| 文件 | 要生成的变化 |
| --- | --- |
| `idle_blink_half.png` | 上眼睑下落到眼裂约一半；瞳孔受遮挡，眉毛和嘴巴不变 |
| `idle_blink_closed.png` | 自然闭眼，放松的眼睑线，不是开心笑眼，不提脸颊 |

睁眼直接复用原idle。未来播放顺序为：idle → half → closed → half → idle。建议先用约30/60/30毫秒的闭合过渡做起点，再调节视觉节奏；无需为重新睁眼再画一套反向帧。这里不是固定生理标准。

以上只覆盖idle姿态的眨眼，不意味着现有31个不同姿势都能使用这两张整图眨眼。若希望任意姿势同时眨眼和说话，后续需要局部合成/分层支持。

## 2. 口型：10张新图，静息帧复用idle

图1始终使用R01_cream_knit_idle.png；只改嘴唇和口腔，不改眉眼、脸型、下巴与身体。

| 文件 | 外观分组 | 本次具体变化 |
| --- | --- | --- |
| `mouth_mbp.png` | 双唇闭合 | 双唇轻轻抿合，唇线比静息微笑更平直，体现短暂闭唇发音。不要嘟嘴，不鼓腮。 |
| `mouth_aa.png` | 较大开口 | 嘴巴呈自然的较大竖向开口，嘴角放松，露出少量口腔暗部和舌面，体现“啊”的视觉形态。只改口部，不拉长下巴，不变成惊讶表情。 |
| `mouth_e.png` | 中等非圆开口 | 嘴巴中等偏小张开，嘴角自然放松，不明显咧宽，也不撮圆；体现放松的非圆元音口部形态。 |
| `mouth_i.png` | 横向窄开口 | 嘴角轻微向两侧展开，口部较扁而窄，双唇间保留细小开口，可少量露齿。体现“一”的口部形态，不改变眼睛或画成大笑。 |
| `mouth_o.png` | 较大圆口 | 双唇自然圆拢，中央为中等大小圆形或椭圆形开口，体现“喔”的视觉形态；不能让整张脸变惊讶。 |
| `mouth_u.png` | 小圆撮口 | 嘴唇轻轻前拢成小圆口，开口明显小于mouth_o，体现“乌/ü”可共用的小圆口外观。不要夸张亲吻姿势，不画唇印或爱心。 |
| `mouth_fv.png` | 齿唇接触 | 上门牙轻触下唇内缘，嘴部轻微张开，表现齿唇音的视觉形态。牙齿和嘴唇保持原有二次元简洁画风，不增加写实牙齿细节。 |
| `mouth_sz.png` | 窄齿缝 | 上下牙列接近但不紧咬，嘴唇轻分形成较扁的窄缝，少量露齿，体现z/c/s类可共用的口部外观。不要露出大量牙龈。 |
| `mouth_sh.png` | 轻撮窄口 | 嘴唇轻微前拢，开口窄小，牙齿接近，体现zh/ch/sh类可共用的口部外观。与小圆元音区别在于口部更窄、齿间更近。 |
| `mouth_l.png` | 舌尖音 | 嘴巴小幅张开，舌尖轻触上门牙后方，仅隐约可见，不把舌头伸出口腔，不做吐舌卖萌。 |

这是为本角色建议的美术口型组，文件名不是现有TTS或生成器自带的viseme编号；字母/汉语拼音仅帮助描述形状，不表示音素与图片一一对应。

**原来的TTS继续负责声音，不需要因为补嘴型而更换。精确同步还需要实际播放音频的时间轴、音素/视素对齐与播放时钟接入。只补图，或按音量随机轮播嘴巴，都不能直接称为精确口型。** 口型状态通常对应一组声音，并以时间偏移与声音同步；这一概念可参见[Microsoft的viseme与Audio offset说明](https://learn.microsoft.com/en-us/azure/ai-services/speech-service/how-to-speech-synthesis-viseme)。这里引用概念，不是建议改用Azure。

## 3. 先做转身关键图，再做步行

角度约定：0度面向观察者，90度鼻尖朝画面右侧，180度背向观察者，270度鼻尖朝画面左侧。编号表达人物身体的朝向，不是旋转整个PNG。

右转依次生成：`turn_yaw_015/030/045/060/075/090.png`。

左转依次生成：`turn_yaw_345/330/315/300/285/270.png`。

每组图1均为R01母版；图2为该方向上一张已验收图（第一张仅使用母版）。头、肩、骨盆和脚均真实转向，服饰遮挡随之变化。手从母图腹前交握逐渐放松，侧面时自然垂在身体两侧，便于衔接步行。

12张覆盖左右侧面之间经正面的朝向变化；回正面时可反向使用同组图，不另生成重复文件。

若希望背向观察者或完整360度转身，制作顺序为：先`180`，再`105/120/135/150/165/195/210/225/240/255`，共11张。背部是新设计区域，必须沿用已确定的裙子和长发结构；先验收180度背面设计，再制作周围角度时同时参考它，避免每张凭空生成不同背部。可选组TXT已包含在本包中。

转身是新的动画能力，需要后续代码接入；不能只改当前Walk帧名来冒充。若要更流畅可在验收后插入中间帧，但现在先把关键帧做稳定。

## 4. 左右走路：各8张

右向命名：`walk_right_01.png` 到 `walk_right_08.png`。图1用R01母版，图2用已验收的turn_yaw_090。先确定01，再做02—08时始终带上01以固定步幅与侧面外观。

左向命名：`walk_left_01.png` 到 `walk_left_08.png`。同理，侧面参考换成turn_yaw_270。不能把右向素材水平翻转来替代。

| 帧 | 步态阶段 | 具体动作 |
| --- | --- | --- |
| 01 | 接触 | 角色自身左脚在前、脚跟刚接触地面；右脚在后、前脚掌仍接地。两腿形成舒适而不夸张的步幅，身体高度居中。右臂略前、左臂略后，与腿反向。 |
| 02 | 下压 | 左脚承重，左膝轻微弯曲，左脚掌逐渐落稳；右脚脚跟抬起准备离地。身体较接触帧下降约4至6像素，手臂沿上一帧方向自然过渡。 |
| 03 | 经过 | 左腿支撑，右腿屈膝向前摆动经过身体中线；右脚离地，不能穿过支撑腿。身体回到中间高度，双臂经过接近中立的位置。 |
| 04 | 抬起 | 左脚脚跟抬起、前脚掌支撑，右腿继续向前摆准备接触；身体较中间高度上升约4至6像素，手臂即将转到另一半周期。 |
| 05 | 另一脚接触 | 角色自身右脚在前、脚跟刚接触地面；左脚在后、前脚掌接地。相对于01交换支撑侧；保持相同脸、服装和朝向，不能镜像整个人物。左臂略前、右臂略后。 |
| 06 | 另一侧下压 | 右脚承重、右膝轻弯，左脚后跟抬起准备离地；身体下降约4至6像素，连续承接05帧。 |
| 07 | 另一侧经过 | 右腿支撑，左腿屈膝向前摆过身体中线；左脚离地，双臂自然经过中立位置，身体回到中间高度。 |
| 08 | 另一侧抬起 | 右脚前脚掌支撑，左腿向前摆动准备回到01的左脚接触；身体上升约4至6像素。确保下一帧能自然接回01，头发、衣摆和手臂相位也必须接回，不要复制01。 |

左右腿均指角色自身的解剖侧。人物必须原地走，真正的屏幕位移由程序负责；支撑脚落在同一地面线，摆动脚可离地。检查01→…→08→01的循环，尤其是08接回01时的头发、衣摆和抬脚方向。首版可从每帧约100毫秒开始预览，再将移动速度与步长一同调节，避免脚底打滑。

这16张是步行循环，不包含独立的坐下、起身、跑步和精细起步/刹停动作。若还需要起停，验收循环后每方向再补2张起步、2张停止作为扩展。

## 5. 五套服装：每套5张基础表情

以下5个文件，在winter_v1、pajamas_v1、academy_v1、christmas_v1、future_v1中各做一份，共25张。图1始终使用该服装自己的母版。

| 文件 | 表情 | 变化说明 |
| --- | --- | --- |
| `smile.png` | 微笑 | 嘴角轻轻上扬，睁眼柔和，眉毛放松，保持克制自然的微笑。 |
| `happy.png` | 开心 | 表现明确的开心，双眼弯成笑眼，嘴巴小幅开心张开，脸颊轻轻提起。不要大笑到改变脸型；这是开心表情，不是自然眨眼闭眼帧。 |
| `shy.png` | 害羞 | 嘴巴轻轻闭合微笑，目光略微收敛，脸颊增加轻淡红晕，眉毛柔和。头和身体不移动，不抬手挡脸，不增加爱心符号。 |
| `thinking.png` | 思考 | 眉毛轻轻收拢，瞳孔稍微偏向上方，嘴巴轻合形成思考表情。保持原头部角度和原手势，不改成托腮，不画问号或灯泡。 |
| `surprised.png` | 惊讶 | 眼睛略微睁大，眉毛轻抬，嘴巴形成小幅O形，表现温和惊讶。保持原本脸型，不夸张张大嘴，不加汗滴、感叹号或其他图标。 |

这会补齐当前运行时的idle/smile/happy/shy/thinking/surprised六表情。它不含所有互动手势，也不会自动使新衣服拥有嘴形动画。后续若补最小场景姿势，每套可再做welcome/listening/speaking/waiting/sleep/wake/remind，共7张；这些属于另一个批次，别与当前25张混算。

## 回收时怎么验收

- 确认文件是真正PNG且含透明像素；透明区域换到黑、白背景上均没有棋盘格、实色矩形或明显光圈。
- 同一母版的眼嘴帧叠在一起，脸型、鼻尖、头发、衣服、鞋与非编辑区域应保持一致；明显全身重画的图只当参考稿，不能直接当连续帧。
- 不同服装保留对应的玩偶、格纹、围巾、头饰方向和鞋；全身不能裁脚、增减手指或改变身份。
- 行走脚底不要飘，转身要有真实侧面与遮挡，不能只偏头；所有动作保持同一画布与比例。
- 如果首批3张已漂移，先调整编辑方式或蒙版，不继续批量做65张。提示词不能保证像素锁定；后续仍可能需要局部修补和配准。
- 把outputs目录和采用的母图一起打包返回，附上“哪些是原始导出、是否改过尺寸/背景”的简短说明即可。这里只准备生产规范，尚未把新眨眼、转身或口型功能标记为已实现。

## 全部逐图提示词索引

prompts目录里有65份首批任务和11份可选背面任务。每份都已填好服装、文件名、参考图和当前帧，不需要自行替换模板变量。

| 批次 | 建议输出文件 | 点击打开完整提示词 |
| --- | --- | --- |
| 首批 | `outputs/cream_knit_v1/blink/idle_blink_half.png` | [自然眨眼：半闭眼](prompts/cream_knit_v1/blink/idle_blink_half.txt) |
| 首批 | `outputs/cream_knit_v1/blink/idle_blink_closed.png` | [自然眨眼：完全闭眼](prompts/cream_knit_v1/blink/idle_blink_closed.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_mbp.png` | [口型：双唇闭合](prompts/cream_knit_v1/mouth/mouth_mbp.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_aa.png` | [口型：较大开口](prompts/cream_knit_v1/mouth/mouth_aa.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_e.png` | [口型：中等非圆开口](prompts/cream_knit_v1/mouth/mouth_e.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_i.png` | [口型：横向窄开口](prompts/cream_knit_v1/mouth/mouth_i.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_o.png` | [口型：较大圆口](prompts/cream_knit_v1/mouth/mouth_o.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_u.png` | [口型：小圆撮口](prompts/cream_knit_v1/mouth/mouth_u.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_fv.png` | [口型：齿唇接触](prompts/cream_knit_v1/mouth/mouth_fv.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_sz.png` | [口型：窄齿缝](prompts/cream_knit_v1/mouth/mouth_sz.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_sh.png` | [口型：轻撮窄口](prompts/cream_knit_v1/mouth/mouth_sh.txt) |
| 首批 | `outputs/cream_knit_v1/mouth/mouth_l.png` | [口型：舌尖音](prompts/cream_knit_v1/mouth/mouth_l.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_015.png` | [转身：全周角度15度](prompts/cream_knit_v1/turn/turn_yaw_015.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_030.png` | [转身：全周角度30度](prompts/cream_knit_v1/turn/turn_yaw_030.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_045.png` | [转身：全周角度45度](prompts/cream_knit_v1/turn/turn_yaw_045.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_060.png` | [转身：全周角度60度](prompts/cream_knit_v1/turn/turn_yaw_060.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_075.png` | [转身：全周角度75度](prompts/cream_knit_v1/turn/turn_yaw_075.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_090.png` | [转身：全周角度90度](prompts/cream_knit_v1/turn/turn_yaw_090.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_345.png` | [转身：全周角度345度](prompts/cream_knit_v1/turn/turn_yaw_345.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_330.png` | [转身：全周角度330度](prompts/cream_knit_v1/turn/turn_yaw_330.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_315.png` | [转身：全周角度315度](prompts/cream_knit_v1/turn/turn_yaw_315.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_300.png` | [转身：全周角度300度](prompts/cream_knit_v1/turn/turn_yaw_300.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_285.png` | [转身：全周角度285度](prompts/cream_knit_v1/turn/turn_yaw_285.txt) |
| 首批 | `outputs/cream_knit_v1/turn/turn_yaw_270.png` | [转身：全周角度270度](prompts/cream_knit_v1/turn/turn_yaw_270.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_01.png` | [向右原地走路：第1帧/接触](prompts/cream_knit_v1/walk/walk_right_01.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_02.png` | [向右原地走路：第2帧/下压](prompts/cream_knit_v1/walk/walk_right_02.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_03.png` | [向右原地走路：第3帧/经过](prompts/cream_knit_v1/walk/walk_right_03.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_04.png` | [向右原地走路：第4帧/抬起](prompts/cream_knit_v1/walk/walk_right_04.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_05.png` | [向右原地走路：第5帧/另一脚接触](prompts/cream_knit_v1/walk/walk_right_05.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_06.png` | [向右原地走路：第6帧/另一侧下压](prompts/cream_knit_v1/walk/walk_right_06.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_07.png` | [向右原地走路：第7帧/另一侧经过](prompts/cream_knit_v1/walk/walk_right_07.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_right_08.png` | [向右原地走路：第8帧/另一侧抬起](prompts/cream_knit_v1/walk/walk_right_08.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_01.png` | [向左原地走路：第1帧/接触](prompts/cream_knit_v1/walk/walk_left_01.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_02.png` | [向左原地走路：第2帧/下压](prompts/cream_knit_v1/walk/walk_left_02.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_03.png` | [向左原地走路：第3帧/经过](prompts/cream_knit_v1/walk/walk_left_03.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_04.png` | [向左原地走路：第4帧/抬起](prompts/cream_knit_v1/walk/walk_left_04.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_05.png` | [向左原地走路：第5帧/另一脚接触](prompts/cream_knit_v1/walk/walk_left_05.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_06.png` | [向左原地走路：第6帧/另一侧下压](prompts/cream_knit_v1/walk/walk_left_06.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_07.png` | [向左原地走路：第7帧/另一侧经过](prompts/cream_knit_v1/walk/walk_left_07.txt) |
| 首批 | `outputs/cream_knit_v1/walk/walk_left_08.png` | [向左原地走路：第8帧/另一侧抬起](prompts/cream_knit_v1/walk/walk_left_08.txt) |
| 首批 | `outputs/winter_v1/expressions/smile.png` | [温暖冬装：微笑](prompts/winter_v1/expressions/smile.txt) |
| 首批 | `outputs/winter_v1/expressions/happy.png` | [温暖冬装：开心](prompts/winter_v1/expressions/happy.txt) |
| 首批 | `outputs/winter_v1/expressions/shy.png` | [温暖冬装：害羞](prompts/winter_v1/expressions/shy.txt) |
| 首批 | `outputs/winter_v1/expressions/thinking.png` | [温暖冬装：思考](prompts/winter_v1/expressions/thinking.txt) |
| 首批 | `outputs/winter_v1/expressions/surprised.png` | [温暖冬装：惊讶](prompts/winter_v1/expressions/surprised.txt) |
| 首批 | `outputs/pajamas_v1/expressions/smile.png` | [软萌睡衣：微笑](prompts/pajamas_v1/expressions/smile.txt) |
| 首批 | `outputs/pajamas_v1/expressions/happy.png` | [软萌睡衣：开心](prompts/pajamas_v1/expressions/happy.txt) |
| 首批 | `outputs/pajamas_v1/expressions/shy.png` | [软萌睡衣：害羞](prompts/pajamas_v1/expressions/shy.txt) |
| 首批 | `outputs/pajamas_v1/expressions/thinking.png` | [软萌睡衣：思考](prompts/pajamas_v1/expressions/thinking.txt) |
| 首批 | `outputs/pajamas_v1/expressions/surprised.png` | [软萌睡衣：惊讶](prompts/pajamas_v1/expressions/surprised.txt) |
| 首批 | `outputs/academy_v1/expressions/smile.png` | [学院时光：微笑](prompts/academy_v1/expressions/smile.txt) |
| 首批 | `outputs/academy_v1/expressions/happy.png` | [学院时光：开心](prompts/academy_v1/expressions/happy.txt) |
| 首批 | `outputs/academy_v1/expressions/shy.png` | [学院时光：害羞](prompts/academy_v1/expressions/shy.txt) |
| 首批 | `outputs/academy_v1/expressions/thinking.png` | [学院时光：思考](prompts/academy_v1/expressions/thinking.txt) |
| 首批 | `outputs/academy_v1/expressions/surprised.png` | [学院时光：惊讶](prompts/academy_v1/expressions/surprised.txt) |
| 首批 | `outputs/christmas_v1/expressions/smile.png` | [圣诞心意：微笑](prompts/christmas_v1/expressions/smile.txt) |
| 首批 | `outputs/christmas_v1/expressions/happy.png` | [圣诞心意：开心](prompts/christmas_v1/expressions/happy.txt) |
| 首批 | `outputs/christmas_v1/expressions/shy.png` | [圣诞心意：害羞](prompts/christmas_v1/expressions/shy.txt) |
| 首批 | `outputs/christmas_v1/expressions/thinking.png` | [圣诞心意：思考](prompts/christmas_v1/expressions/thinking.txt) |
| 首批 | `outputs/christmas_v1/expressions/surprised.png` | [圣诞心意：惊讶](prompts/christmas_v1/expressions/surprised.txt) |
| 首批 | `outputs/future_v1/expressions/smile.png` | [未来偶像：微笑](prompts/future_v1/expressions/smile.txt) |
| 首批 | `outputs/future_v1/expressions/happy.png` | [未来偶像：开心](prompts/future_v1/expressions/happy.txt) |
| 首批 | `outputs/future_v1/expressions/shy.png` | [未来偶像：害羞](prompts/future_v1/expressions/shy.txt) |
| 首批 | `outputs/future_v1/expressions/thinking.png` | [未来偶像：思考](prompts/future_v1/expressions/thinking.txt) |
| 首批 | `outputs/future_v1/expressions/surprised.png` | [未来偶像：惊讶](prompts/future_v1/expressions/surprised.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_180.png` | [转身：全周角度180度](prompts/cream_knit_v1/turn/turn_yaw_180.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_105.png` | [转身：全周角度105度](prompts/cream_knit_v1/turn/turn_yaw_105.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_120.png` | [转身：全周角度120度](prompts/cream_knit_v1/turn/turn_yaw_120.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_135.png` | [转身：全周角度135度](prompts/cream_knit_v1/turn/turn_yaw_135.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_150.png` | [转身：全周角度150度](prompts/cream_knit_v1/turn/turn_yaw_150.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_165.png` | [转身：全周角度165度](prompts/cream_knit_v1/turn/turn_yaw_165.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_195.png` | [转身：全周角度195度](prompts/cream_knit_v1/turn/turn_yaw_195.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_210.png` | [转身：全周角度210度](prompts/cream_knit_v1/turn/turn_yaw_210.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_225.png` | [转身：全周角度225度](prompts/cream_knit_v1/turn/turn_yaw_225.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_240.png` | [转身：全周角度240度](prompts/cream_knit_v1/turn/turn_yaw_240.txt) |
| 可选 | `outputs/cream_knit_v1/turn/turn_yaw_255.png` | [转身：全周角度255度](prompts/cream_knit_v1/turn/turn_yaw_255.txt) |
