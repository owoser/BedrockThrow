# 美术、动画与资源包规范

[项目首页](../README.md) · [验收用例](TESTING.md)

## 0.2.3 燃烧瓶工作流

- [燃烧瓶](../assets/blockbench/molotov/molotov.bbmodel) 的 `ignite` 负责点火，`burn_hold` 是两秒循环预览。预览玩家时同时播放对应视角的 `person_player_burn` 和 `person_item_burn`。预览使用采样关键帧，游戏用连续的 `q.life_time`，两个时钟均独立于蓄力进度。
- [打火机](../assets/blockbench/lighter/lighter.bbmodel) 单独保留源工程，运行时在主手附件内按左手轨迹配准。副手物品只在动作期间隐藏。飞行几何排除全部 `lighter_` 骨骼。两个视角分别核对翻盖方向、左掌贴合和布条接触。
- 瓶内布条 `rag_inside` 固定在 `bt_shell`，三段相接穿过瓶颈，末段进入液面。只有外部 `rag_tail` 受风影响。手持与飞行共用内段几何。Blockbench 中将 `glass_body` 的方块设为最后绘制（`in_front`），重新打开验证透明玻璃后面的布条和液面。实机由渲染控制器单独给玻璃指定透明材质。
- [生成器](../scripts/bottle.py) 管理材质、液面运动、火焰和两套手部轨迹。只给玻璃和烟分配透明混合，燃料与火焰使用透明度测试。液体底部固定，表层接收转向、加减速、俯仰与垂直速度变化。运动受限时测试正负极值和急停回正。
- 新增音效通过 `python -B scripts/build_effects.py` 合成。短音按翻盖、滚轮、火星、引燃、合盖触发。持续燃烧用间歇短音，打断后不再续播。重新导出动作使用 `python -B scripts/build_poses.py`，检查两个工程与运行包。

## 1. 参考素材与运行资源

以现有四张建模参考图统一轮廓、配色和材质。四张物品图标原图均为 2048 × 2048 RGBA PNG，保留原始分辨率。另制适合实际槽位显示的像素图，检查深浅背景、物品数量覆盖和小尺寸辨识度。M84 图标的线条密度与其他三张需要统一。

| 定义短名 | 本机建模参考 | 本机图标 | 首要辨识特征 |
| --- | --- | --- | --- |
| `m67_frag` | M64破片手榴弹.jpg | M67破片手榴弹.png | 阶梯球形、黄色标识、灰色机械件。参考图内文字为 M67 |
| `m18_smoke` | M18烟雾弹.jpg | M16烟雾弹.png | 纵向棱线、浅黄色带、罐形轮廓。图标按外形及配套参考暂归 M18 |
| `m84_flash` | M84闪光震撼弹.jpg | 闪光弹.png | 灰色分段外壳、环带孔位 |
| `molotov` | 燃烧瓶.jpg | 燃烧瓶.png | 琥珀色瓶身、布条、余烬和液面 |

维护者已确认四张参考图和四张图标可公开。清理元数据后的副本分别位于 `assets/references` 和 `assets/icons`。公开源工程只含原创道具，不含玩家皮肤。

### 四件道具的生成顺序

先备份手工编辑的工程。执行 `python -B scripts/build_poses.py` 会先导出 M67 姿势，再调用 `build_items.py` 重建 M18、M84、燃烧瓶的工程和共享动画轨道。后三件的持久修改要同步到生成器。修改粒子或耳鸣音源时单独执行 `python -B scripts/build_effects.py`，需要 Pillow、NumPy 与 imageio-ffmpeg。

运行小图统一为 64 × 64。M18、M84、燃烧瓶按透明度裁剪，缩小到最长边 56 像素，保留上下左右相接的最大主体。透明邻边取相邻实色的 RGB，避免缩放采样白底。拉环孔、细握片和布条要检查深浅背景与游戏快捷栏。新道具有独立装饰时先评估连通规则。执行 `python -B tests/check_items.py` 同时校验小图、配方和飞行模型。

### M67 动画维护

1. 在 Blockbench 打开 `assets/blockbench/m67_frag/m67_frag.bbmodel`，使用内置基岩版玩家预览并加载同目录的 `player.animation.json`。第一人称同时播放 `first_person_player` 和 `first_person_item`。第三人称切换到对应的两条 `third_person_*` 动画。只切镜头会留下另一视角的握点。
2. 保留 `bt_grip` 的物品槽绑定。右侧握片向上弹起，拉环朝向玩家。改动左右朝向后复核旋转正负号。手臂和袖层使用玩家自己的几何与皮肤。M67 呼吸位移只施加到右臂，物品从父骨骼继承。
3. 导出手持几何和成对动画后，执行 `python scripts/build_poses.py`，再运行 `python tests/check_assets.py`。道具从所属玩家读取公开的 `bt_clock`，0.30–0.54 秒拔销，0.70–0.90 秒弹出握片，1.00–1.52 秒投出并恢复。普通松手会压缩播放握片段，已温雷则跳过重复播放。
4. 飞行几何复用弹体和贴图，移除手部绑定、拉环、销与握片。包内容改变时同时更新两个清单、模块、依赖和测试世界引用。仅重连同版本时复用缓存。

### 轻量模型和圆环

0.1.20 将中间六层拆成有空腔的外圈，保留顶部、底部和活动件。持握几何由 91 个方块、423 个面降至 73 个方块、341 个面。侧面台阶略宽，几何减量不代表已测得帧率收益。

圆环绕挂点的局部 Z 轴摆动。客户端按水平速度更新步态相位，横向加速度和转向产生冲量。每 Tick 分四步模拟，最大摆角 18°。准备动作 0.18–0.30 秒收回摆动，随后由销的关键帧接管。换槽和退出后清除状态。此运动不影响服务端物理。示意图使用实际代码输入恒速步行和停步序列离线渲染。

![步行和停步时的圆环](ring-swing.gif)

## 2. 文件约定

以下 `<id>` 均为短名，不含命名空间。几何标识使用 `geometry.bedrock_throw.<id>`。源工程使用相对贴图引用或内嵌贴图，不留个人绝对路径。

```text
assets/blockbench/<id>/<id>.bbmodel
assets/textures/<id>/
assets/icons/<id>.png
assets/audio/<id>/
resource_pack/
├── manifest.json
├── models/entity/bedrock_throw_<id>.geo.json
├── textures/entity/bedrock_throw/<id>_<variant>.png
├── textures/items/bedrock_throw/<id>.png
├── textures/item_texture.json
├── animations/bedrock_throw_<id>.animation.json
├── animation_controllers/
├── render_controllers/bedrock_throw.render_controllers.json
├── attachables/bedrock_throw_<id>.json
├── entity/bedrock_throw_<id>.entity.json
├── particles/
├── sounds/
└── texts/
behavior_pack/
├── manifest.json
├── items/
├── recipes/
└── entities/                 # 仅需要原生实体时
```

独立渲染元数据由客户端读取，建议放在 `config/render/<id>.json`。包括视图偏移、握持姿态、部件事件标记、自转轴和弹簧参数。资源包与行为包各用稳定 UUID，变更版本及依赖时一起检查。

## 3. 模型与骨骼

Bedrock Entity 格式，M67 几何版本 `1.16.0`，Per-Face UV。默认 64 × 64 RGBA，复杂材质可升至 128 × 128。细微色差、刻线和表面纹理优先画在贴图上。影响轮廓、负空间或独立运动的结构用真实几何表现。第一、第三人称与飞行实体共用道具几何。角色手臂和摄像机由第一人称表现层管理。

```text
bt_grip
└── bt_shell
    ├── fuse_assembly            # 有保险的三类
    │   ├── spoon
    │   ├── safety_pin
    │   │   └── pull_ring
    │   └── cap                  # 按模型需要
    ├── rag_inside               # 瓶内布条，独立于外部摆动
    ├── rag_base                 # 燃烧瓶
    │   └── rag_tip
    ├── liquid                   # 燃烧瓶
    └── emissive_part            # 可选
```

只保留对应模型需要的分支。布条两级枢轴分别位于瓶口和折弯处，液体枢轴在液面中心。挂点按用途选择 `fx_smoke`、`fx_spark`、`fx_flame`。保留 `_e`、`_mer` 贴图命名空间，启用前验证对应材质能力。

## 4. 动画契约

动画完整名为 `animation.bedrock_throw.<id>.<clip>`。`idle`、`equip`、`charging`、`throw_release`、`air_spin`、`rest_ground` 为通用片段。有销类另有 `pull_pin`、`cook_hold`，燃烧瓶使用 `ignite`。初稿的 `hold` 示例并入 `idle` 或 `charging` 的姿态层，不再引入同义状态。

| 时刻 | 手持表现 | 世界表现 |
| --- | --- | --- |
| 开始准备 | 预测起手，手部与道具共享标记 | 其他玩家按动作同步播放 |
| 过早松键 | 保留完整前摇，无蓄力 UI | 不提前出现飞行模型 |
| R 获确认 | 机械部件状态改变，保持手持姿态与蓄力 | 按同一动作号更新第三人称 |
| 脱手 | 隐藏手持道具，播放恢复动画 | 按实例匹配飞行模型，切换帧只绘制一次 |
| 取消、拒绝、清场 | 清除动作层和循环音频 | 清除对应代次的模型与粒子 |

原生 attachable 与自定义视图模型按视角互斥。自定义管线成功接管后才抑制对应原生绘制。失败时在同一帧恢复可用路径。原生路径使用 Molang 步态与呼吸，三角函数以角度输入。自定义路径增加转头惯性、布条延迟、液面重力补偿和视图空间火星。俯仰、急转及切换视角时验证透明排序和粒子拖影。

建议初始试调范围沿用初稿。步频 6–8，步态位移幅度约 0.35 / 0.25 模型单位，弹簧刚度 140–180，阻尼 14–20，液面补偿 0.45–0.65，布条延迟 60–100 ms。依据帧率稳定性和实机观感修订。原生玻璃如出现遮挡闪烁，先减少透明层，再评估不透明高光回退。

## 5. 单件交付

M67 先做灰模正侧背和斜视检查，再确定体块、UV、色板和机械动画。记录组件、可见面、贴图尺寸、动画轨道与透明层。对照正常握持、准备结束、温雷、脱手和静止帧。将实际导出文件重新导入并检查骨骼、UV、资源引用和动画标记。编辑器预览、导出复验、游戏内双视角验收分开记录。

同一时间由一名编辑者操作活动工程。建模前确认工程身份，另存候选文件，不覆盖未保存工程。项目级辅助工具可用于检查几何和图像，但 Java 物品规则不作为 Bedrock 验收依据。

## 双手动作、取消与声音验收

1. 在独立的基岩玩家预览中分别配对 `first_person_player` 与 `first_person_item`、`third_person_player` 与 `third_person_item`。在拔销接触、0.65 秒准备末帧、1.12 秒开手和 1.52 秒复位检查两臂。握点只随原生手臂移动。移动、转头、俯仰、蹲下和液体摆动仍需进游戏复查。
2. 快投、半蓄、满蓄及按 R 后分别验证。显示时钟与权威时钟分开。半途取消与点火前合盖为 450 毫秒，完整回插为 600 毫秒，吹灭为 700 毫秒。正式释放后留出 300 毫秒挥臂和 220 毫秒收势，连续点击和换槽都不能跳过这 520 毫秒。燃烧瓶合盖时禁止补点火，吹灭时检查火舌偏转、缩小和余烟。飞行体剥离打火机和余烟。已启动引信必须保留剩余时间和归属。
3. 先备份再测本地和独立世界。检查数字键、滚轮、连续切换、背包、面板和退出世界。蓄力切换到不同物品后应立即中止旧动作。回插时再次操作可打断收尾。
4. 新增事件时同步音库、生成器、许可和测试。私有细节按惯性限频，权威事件按距离和会话分发。检查录音的解码峰值、变体、静止静音、持续音收尾和开关。引擎句柄、原始试听和多人实听分别记录。
5. 对 M84、M18 这类分层弹体逐层比较相邻切片的覆盖范围。中间最宽的一片在前后两侧都会露出肩部，必须保留 north 和 south 两面。单侧完全覆盖才允许剔除该面。对照拉环侧和背侧的斜视图，运行 `tests/check_items.py` 同时检查手持和飞行几何。
6. 燃烧瓶使用对应视角的 `*_player_burn` 和 `*_item_burn` 成对循环。检查 0.25 和 0.75 秒的相反倾角、玻璃边缘和瓶内布条。液面与波峰在显示层放大 1.2 倍，倾角上限 8.4°，布条与声音保留原始物理输入。暗处观察打火机 10 级、瓶口及飞行 15 级、吹灭回收、落地交给火区的全过程。火焰和火星走独立的 `Material.light`，仅在运行贴图编码自发光，透明背景写为全零 RGBA。编辑用贴图保留普通不透明色。夜间分别检查火苗轮廓、玻璃、布条和地面受光。

## 6. Throw Pack 模型与资源工作流

0.3.0 起，自定义投掷物外观通过 Throw Pack 分发。本节与项目级建模技能保持同步，公开作者按同一流程操作。

### 6.1 身份与继承

- 先读 `pack.json` 与 `data/<namespace>/throwables/<key>.json`，确认包 ID、命名空间、`kind`、触发方式、继承目标和是否已有同名资源。
- 官方四件保留 `bedrock_throw` 命名空间和历史飞行 ID；其他包使用自己的包 ID。自定义定义不得沿用父 `id` 或父 `flight`，应由编译器生成独立飞行 ID（通常为 `<id>_flight`）。
- 在 `assets/<namespace>/display/<key>.json` 中通过 `extends` 继承对应 `kind` 的基础显示描述，只覆写实际变化的 `icon`、`model.held` / `model.flight`、`texture`、`animation.profile` 或声音映射。不要复制整套基础模板制造多个维护源。
- 模型和动画不定义权威伤害、引信时长或权限判断。需要可调属性时，应在 `src-common/config/Rules.h` 及规范化工具中新增规范字段，由面板自动生成控件。

### 6.2 结构与材质

- 使用独立骨骼。手持握点绑定到 `bt_grip` / 主手附件父级；第一人称和第三人称分别配对玩家与物品动画。
- 按结构选择销、拉环、握片、容器外壳、液体、内部/外部布条和发光件。透明玻璃与不透明液体分材质；需要透视内部时检查工程绘制顺序（如将 `glass_body` 设置为 `in_front`），不要只在临时预览中调整网格顺序。
- 持续效果使用独立时钟：循环 `burn_hold`、火舌、火星与余烟不得随静置的蓄满动画冻结；吹灭、取消或切槽后停止并清理。
- 飞行几何移除手部绑定、销、拉环、握片、打火机和纯手持部件。分层弹体逐层检查相邻切片的覆盖关系，只移除真正被完全遮挡的面。

### 6.3 资源落点

- 资源仅放入 `assets/<namespace>/{display,models,textures,animations,sounds,particles,lang}/` 及对应数据目录。所有资源 ID 使用本包命名空间，不覆盖其他包的私有文件。
- `display` 声明解析后的 `icon`、`model`、`texture`、`animation.profile` 与声音映射。图标路径遵循资源编译器约定并省略扩展名；声音和粒子引用最终以编译回写的 `sounds` / `smoke_particle` 为准。
- 自定义烟色由 `effects.smoke.color` 等字段描述，资源编译器生成粒子并回写 `item.smoke_particle`；不要手写本机绝对路径或伪内部引用。
- 检查透明边缘、深浅背景、快捷栏小图、UV 重叠、空腔与重复面。公开资源不得包含用户皮肤、私有参考图、账号数据或测试密钥。
- 源码工程中保留原创 `.bbmodel` 与贴图；修改前备份，不覆盖正在编辑或用户已手工调整的工程文件。

### 6.4 属性与菜单衔接

- `menu.fields` 使用当前 `kind` 模块的规范 Rule Key。通用全局、Debug 与连接级测试保护字段禁止包篡改。
- Alt+B 由注册表生成物品页：物品 ID、显示名称、顺序和字段来自编译后的 `Catalog`，图标从资源包解析。SDK 菜单项继续显示在独立分组，不改变 v1 ABI。
- 模型作者不得绕过 `pack::view()` 直接改客户端配置；客户端只读当前同步快照。

### 6.5 构建与验收

```powershell
python -m tools.btpack validate --root <MOD_ROOT> --json
python -m tools.btpack compile --root <MOD_ROOT> --output <OUTPUT_DIR> --json
```

1. 检查 `registry.json` 中目标项的 `id`、`pack`、`flight`、`rules`、`display`、`sounds`、`smoke_particle` 与 `menu.fields`，确认不含本机路径、密钥或测试人员数据。
2. 检查输出 `behavior_pack/` 与 `resource_pack/` 中模型、贴图、动画、粒子和声音完整，ZIP 不包含越界条目。
3. 运行仓库资源与壳层检查（如 `tests/check_assets.py`、`tests/check_items.py`、`tests/check_shell.py`）。
4. 在隔离世界和独立服验收：Alt+B 图标与物品页、手持/飞行切换、第一/第三人称、透明排序、温雷/取消、自定义烟色/声音/粒子及资源缺失回退。
5. 编译失败保留上次完整输出仅用于排错；不得把失败输出当新版本部署。区分离线校验、隔离实机验证与生产发布。

## 0.3.1 飞行与环境表现

- M18 的飞行模型要能贯穿放烟和残留期。行为实体的兜底清理时长为 100 秒，日常寿命由权威逻辑管理。跟随模式分别检查移动喷口、原地衰减的烟团与空罐回收。固定模式应在启烟时移除弹体。
- 重建资源时用 `scripts/build_effects.py` 统一生成图集和粒子。底面火膜按水平面铺开，火舌向下，逐格错开节奏。只在权威火格允许时表现滴落。验收时从顶面下方、侧面和边缘检查遮挡、相邻火膜及熄灭后的灯位回收。
- M67 地爆与空爆分别检查冲击环方向。水下在原处冒泡，仅在上方可达的敞开水面喷溅。自定义粒子与默认爆心不得叠画。近、中、远距离和各档特效质量分别检查。

## 7. 烟雾与火焰：生成、分组验证与实机证据

### 先确定方向与证据分组

先记录视角、附着面、需要保留的可见空隙和动作方向。已有确认的样图就沿用。用图片模型试稿时，记录实际使用的模型、生成入口、提示词、输出文件、解码尺寸和透明通道范围。把未公开原图存到仓库外。构建只读取仓库资源，无需制图服务或账户。

| 证据组 | 包含内容 | 能证明 | 不能替代 |
| --- | --- | --- | --- |
| 离线资源与逻辑图 | 生成器输出的透明贴图、帧条带、临时接触表、Blockbench 预览和单测图像 | 轮廓、透明边、UV、帧相位、确定性重建、采样锚点与预算约束 | 游戏内透明排序、光影、材质、实际帧率和多人网络表现 |
| 隔离实机图 | 同一检出双端在隔离本地世界或独立服中的截图，记录提交、画质、机位、曝光与光影 | 特定版本和场景下的实际观感 | 未覆盖的版本、画质、光影、网络与性能场景 |

概念图只用于确定色板和轮廓，离线图不能标成实机图。仓库当前公开保留的 `fire-ribbon.png` 属于隔离实机图，只对应那一轮燃烧瓶顶面火膜、滴液和地面火带，不能当作最新烟雾外观或 Arke/Photon 组合的验收结论。R6 已记录标准烟雾、受控穿行局部降浓与枪箭短时洞口/回填的隔离实机图，按分组证据见[验收记录](TESTING.md)；四色、自定义蓝烟粒子、不同光影/画质和多观察者组合仍未完成同组复验，不能把单组图写成全面通过。

### 标准烟雾：七种形态与四色

`src-client/core/SmokeRender.cpp` 与 `SmokeView.cpp` 只从权威副本中的现有有效体素采样，锚点限制在所属体素内，洞口、消散和缺失邻居不产生锚点。每种形态再按白、红、绿、紫四色映射，共 28 个 `bedrock_throw:smoke_<family>_<color>` 粒子 ID。

| Form | 粒子族 | 贴图 | 用途 |
| --- | --- | --- | --- |
| `Body` | `smoke_cloud` | `bt_smoke_volume.png` | 主体表面烟团 |
| `Root` | `smoke_root` | `bt_smoke_volume.png` | 近地根部，唯一开启地面碰撞的形态族 |
| `Crown` | `smoke_edge` | `bt_smoke_crown.png` | 顶部多叶烟冠与外缘 |
| `Core` | `smoke_inner` | `bt_smoke_volume.png` | 内部烟芯视差 |
| `Wisp` | `smoke_wisp` | `bt_smoke_wisp.png` | 内部细卷丝 |
| `Thin` | `smoke_thin` | `bt_smoke_volume.png` | 低密度、消散与完全孔洞回填 |
| `Vortex` | `smoke_vortex` | `bt_smoke_vortex.png` | 洞口边缘与局部浓度回填 |

`scripts/smoke_art.py` 确定性生成 4 张 32×32 RGBA 贴图和 28 个 `particles_blend` 定义，共 32 个文件。当前 0.4.0 标准采样不引用单段旧 ID `smoke_white/red/green/purple`，这些文件只作兼容资源保留，制作新资源时不要照搬。

客户端低、中、高画质的细节层每刻采样预算分别为 64、112、144 次，所有画质共享同一 56 格细节采样距离，画质只改变细节密度。每个可见活跃烟团另有独立于细节预算的确定性核心样本作为远距基础烟（每团 12–48 个、随占据体素规模缩放，避开眼前 1.45 格，近眼细节每刻至多 2 个），确保远处烟团不会因画质或预算消失，也不会在进入浓烟时叠成全屏灰幕。Alt+B 的“烟雾粒子回退”只把细节采样预算固定为 64，当前 `status().fallback` 恒为 `true`，界面显示标准粒子模式，不改变权威烟体、遮挡和弹道结果。当前没有世界体素着色器或深度缓冲接管。

逐观察者实体/轮廓隐藏由服务端 `visibility` 根据烟雾全遮挡与 `smokeHidePlayers`/`smokeHideMobs`/`smokeHideOutlines` 控制，客户端没有本机透视或改写遮挡的开关；现有 `pvpHideName` 继续作用于烟外 PvP 名牌。穿烟攻击与弹道保持允许，隐藏不改变伤害。

### 自定义粒子与蓝烟路径

资源编译器按以下优先级解析烟雾外观。

1. `effects.smoke.particle` 指定已有粒子 ID。
2. `display.smoke_particle` 指定已有粒子 ID。
3. `effects.smoke.color` 自动生成 `<namespace>:<key>_smoke` 粒子并回写 `item.smoke_particle`。
4. 三者都为空时保留空 `smoke_particle`，由客户端使用内置七形态四色，Alt+B 的烟色行可选择预设色。

仓库示例 `examples/packs/test` 的 `test:blue_smoke` 使用第 3 条路径。它写 `effects.smoke.color=#438AFF`，不手写粒子文件，编译后得到 `smoke_particle=test:blue_smoke_smoke`。生成的粒子使用 `textures/particle/bt_smoke_volume`，一次发射 8 个粒子，寿命 0.46 秒，使用 `particles_blend` 和渐隐透明度。运行时的 `CustomParticle=1` 会让客户端跳过该烟团的标准七形态采样，权威端每 6 Tick 在有效密度不低于 24 的权威体素上触发该自定义粒子，至多 28 个位置，跟随时且启用喷口组件时也改用该自定义粒子。自定义资源缺失时只缺少对应视觉，不会叠加内置白烟，也不会改变服务端厚度、遮挡或伤害。

### 场景火焰粒子

沿用官方燃烧瓶的 `effects.fire_area` 即可使用新火焰，旧包无需新增字段。通过火区参数调整范围和时间。修改手持瓶口的发光贴图不会改变场景火带。目标是橙红火根交融、亮黄焰心高低交替，地面向上卷，顶面贴住石板并偶尔下垂，墙面向下分流。

![隔离实机图，同一视角下的顶面火膜、滴液和地面火带](fire-ribbon.png)

在源码仓库根目录用带 Pillow 的 Python 运行下列命令。烟雾与火焰两组生成器相互独立，重建前先确认只改目标资源。

```powershell
python -B scripts/smoke_art.py
python -B tests/test_smoke_art.py
clang++ -O2 -std=c++20 -Isrc-common -Isrc-client/core tests/unit/smokeview.cpp src-client/core/SmokeRender.cpp -o build/smokeview.exe
./build/smokeview.exe

python -B scripts/fire_art.py
python -B scripts/ceiling_art.py
python -B tests/test_fire_art.py
New-Item -ItemType Directory -Force build | Out-Null
clang++ -std=c++20 -Isrc-common tests/unit/fire_surface.cpp -o build/fire_surface.exe
./build/fire_surface.exe
```

- `tests/test_smoke_art.py` 检查 32 个烟雾资源逐字节重建、28 个 ID、四色差异、短寿命渐隐、非根形态不启用地面碰撞、32×32 RGBA 透明边与涡流无亮环。`smokeview.cpp` 检查采样锚点、三档预算、低密度、洞口回填、蓝烟自定义粒子跳过标准路径及权威厚度保留。两者都是离线验证。
- 每张火焰图集横排 16 帧，每帧 32×32。地面和顶面使用 XZ，墙面按法线选 YZ 或 XY，火膜半宽与半高固定为半格。漂移只给立体火舌和滴液，透明边使用全零 RGBA。
- `FireSurface.h` 按同一火区快照预计算邻接。`FireView.cpp` 每次发射再检查点燃延迟、有效期和可见性。等高同面的两格在边中点衔接，完整四格再覆盖公共角，缺角不补对角线。只有下方平地也已点燃且背后是实墙时才把墙火接到墙脚，滴液不连接地面和顶面。
- 每 10 刻错开发射，火膜寿命 0.65 秒。每刻最多发出 112 次火区效果，优先覆盖火根，再补接缝，最后画火舌与零星细节。启用距离降级时超过 16 格和 32 格分别限制到中、低档。发射上限不代表实际帧率，增加重叠量后仍需单独检查帧耗时。
- 隔离实机复查使用同一次检出的客户端、独立服与编译器。固定场景分别拍地面、墙脚和石板下方，另查断层、缺角、滴落、熄灭与光照回收。记录实际画质、光影、未测范围并恢复原部署。仅换特效时保持权威火格、伤害、持续时间、光照与协议不变。
