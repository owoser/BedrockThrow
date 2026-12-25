# 架构与构建

[项目首页](../README.md) · [网络协议](PROTOCOL.md) · [进度与决策](PROGRESS.md)

本文对应 **0.4.0 开发版**，以当前源码为准。规则、Throw Pack、权威烟雾、M84 三通道、生物感知、只读查询接口、对局作用域（Scope）、逐观察者烟雾可见性/轮廓与内联 TaCZ 适配边界已进入当前工作树。离线单测、编译和纯算法采样不等同于双端实机通过；R6 隔离实机记录属于 `92a3a70` 的历史 138 项规则/gen2 基线；当前 141 项规则/gen3、Scope、可见性与流代际已通过 Windows x64 release 双端编译与链接（已生成仓库内候选包 `build/scope-integration/candidate`，未写正式 Artifacts），仍待隔离实机复核，分项状态见[进度记录](PROGRESS.md)和[测试记录](TESTING.md)。

## 1. 模块依赖

两端都编译 `src-common/`、`src-runtime/` 和 `src-server/core/Server.cpp`；只有客户端编译 `src-client/`。共享协议、规则、动作与注册表不依赖客户端代码。客户端在本地世界启动内置服务端，在独立服中只提交输入并读取权威结果。

```text
packs/<id>/ ──tools/btpack──► behavior_pack + resource_pack + registry.json
                                      │
                   ┌──────────────────┴──────────────────┐
                   ▼                                     ▼
            Server / host::prepare                Client / host::prepare
                   │                                     │
          pack::authority()                     Settings + pack::receive()
                   │                                     │
 Game / Effects / Panel / Smoke / Flash      Client / Audio / FireView / UI
 / Scope / Visibility / Perception / Trajectory / SmokeView / FlashView
                   │                                     ▲
   BottlePose / SoundEvent / FireArea / Smoke* / Flash* / Settings
```

当前源码职责：

| 路径 | 职责 |
| --- | --- |
| `src-common/config/Rules.h` | 141 个扁平规则字段、8 个页面、范围/步长与跨字段约束。旧 89 项顺序不变；新增 M18/M67/M84、共享 `Perception` 字段以及 `General` 全局开关 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines` |
| `src-common/pack/Registry.h/.cpp` | `Catalog`、`Item`、`Info`、权威/视图快照、`BTR1` 二进制目录编解码、`Settings` 回写与 256 KiB 上限 |
| `src-common/protocol/` | `Hello`（gen=3）、`Input`、`Settings/Change`、`BottlePose`、`SoundEvent`、`FireArea`、`SmokeSnapshot/Delta/Event/Remove/Request`（四个下行头尾部带 `streamEpoch`）、`FlashSnapshot/Query` |
| `src-common/state/Smoke.h`、`SmokeReplica.h` | 0.4.0 体素烟雾算法、实际厚度 DDA、挖洞回填、权威容器与客户端修订副本 |
| `src-common/state/Flash.h`、`FlashRules.h`、`Perception.h` | M84 三通道公式、规则到配置映射、生物感知纯状态机 |
| `src-runtime/pack/Host.cpp` | 读取本地 `packs/`，调用 Python 编译器，维护隔离缓存、部署目标与资源回退 |
| `src-runtime/pack/Commands.cpp` | `/bt` 管理命令、权限检查、验证/重载/发放入口 |
| `src-runtime/Game.cpp` | 权威动作、持有状态、库存提交、飞行物理、触发与清场 |
| `src-runtime/Effects.cpp` | 逐物品规则结算、组合效果、伤害、火区与事件；粒子/声音/火区/驱散按作用域隔离，并驱动 `smoke::tick`、`flash::tick`、`perception::tick/clear` |
| `src-runtime/Smoke.cpp`、`Flash.cpp`、`Perception.cpp` | 按 `scopeId` 分房的权威烟雾世界采样与同步、M84 状态/同步/查询、AI 感知 Hook 与过滤 |
| `src-runtime/Scope.h/.cpp`、`sdk/include/bedrock_throw_scope_api.h` | 对局作用域生命周期、角色绑定、分范围统计与版本化 C ABI：`create`/`destroy`、`bindPlayer`/`bindMob`/`spectate`、`unbind`、`query_smoke_line`、`query_hidden`/`query_outline`、`query_scope_stats` |
| `src-runtime/visibility/` | 逐观察者烟雾遮挡、实体隐藏/恢复与轮廓隐藏；`Visibility.h` 生命周期与 `Occlusion.h`/`VisibilityState.h` 判定，`Packets.cpp` 过滤出站包 |
| `src-runtime/Trajectory.cpp`、`compat/TaczProbe.*` | 内联在现有模组目标内，仅扫描活跃烟雾维度的真实实体轨迹段，精确探测 TaCZ `1.2.0-beta.3` 并按能力报告降级，不链接 TaCZ 库 |
| `src-runtime/PerceptionApi.cpp`、`sdk/include/bedrock_throw_server_api.h` | 0.4.0 只读服务端查询函数表：烟雾线段、闪光状态、感知结果 |
| `src-runtime/Foley.cpp` | 权威端空间音效路由、距离衰减、每物品声音事件覆盖 |
| `src-runtime/Panel.cpp` | schema 7 规则保存、schema 1–6 备份迁移、全局与每物品编辑、预设导入导出、权威目录发布与同步 |
| `src-client/core/Client.cpp` | 输入采集、动作预测、视角/姿态插值、注册表视图消费、光束与移动光照，并接入 `SmokeView`、`FlashView`、`LocalPrefs` 的加载、每刻更新、停用和退出清理 |
| `src-client/core/Audio.cpp`、`FlashAudio.*`、`SmokeView.*`、`SmokeRender.*`、`FlashView.*` | 本机短音与按事件音频压制、按会话/维度/作用域和 `streamEpoch` 管理烟雾副本、远距核心样本与细节采样/名牌遮挡、闪光帧层与耳鸣协调 |
| `src-client/core/LocalPrefs.h` | `controls.txt` 的本机画质、烟雾粒子回退、深色闪光、关闭屏幕震颤和关闭耳鸣位 |
| `src-client/ui/` | Alt+B 原生绘制面板、动态菜单字段、图标解析与包状态展示 |
| `tools/btpack/` | 标准库 Python 编译器：发现、继承、补丁、规范化、资源生成、ZIP 与校验 |

## 2. 注册表与生命周期

### 编译与加载

`tools/btpack compile` 从 `packs/`、基础 BP/RP 模板和 `config/packs.json` 解析包。默认包命名空间固定为 `bedrock_throw`；其他包的物品和飞行 ID 必须使用自身命名空间。规范输出包含 `registry.json`、`behavior_pack/` 和 `resource_pack/`。

- 官方四件保留历史飞行 ID：`bedrock_throw:m67_flight`、`bedrock_throw:m18_flight`、`bedrock_throw:m84_flight`、`bedrock_throw:molotov_flight`。
- 自定义物品默认生成 `<namespace>:<key>_flight`，并拒绝与父物品复用同一飞行 ID。
- 全局与 Debug 规则不能被包定义或补丁改写；每件物品允许设置其 `kind` 对应页与共享 `Perception` 页，不得填写其他物品页。
- 菜单字段路径在编译时规范为规则 Key，运行时以有效 `Rules` 为准；粒子颜色、独立粒子 ID、声音事件和状态效果等不属于规则页的参数保留在效果配置中。

`host::prepare()` 在客户端或独立服启动时确保编译结果并部署到目标目录；`host::validate()` 只编译到隔离的 `cache/preview`，不替换 `cache/compiled`，不改活动世界。`host::sameResources()` 比较预览与当前编译结果的 BP/RP 树，用来判定是否能够进行规则热重载。

### 双快照

权威端读取 `pack::authority()`，客户端的物品页与动作读取 `pack::view()`，本机包管理页始终使用本机内置服的 `pack::authority()` 与本机启停记录。两者都返回 `std::shared_ptr<Catalog const>`，未加载时返回非空的空目录。

- 服务端启动或客户端内置服通过 `pack::activate()`/`pack::prepare()` 获得权威目录，并保留最近一次完整有效结果。
- 注册表通过 `Settings` 发送有界编码快照；客户端只在活跃会话与实际来源校验通过后调用 `pack::receive(data)`。返回 `Published`、`Stale`、`Invalid` 或 `Incomplete`，只有 `Published` 才原子替换 `view` 并更新规则、权限与面板；同会话较低 `registryRevision` 不覆盖当前视图，新会话激活时先清空旧视图。
- `Settings` 早于会话激活到达时不写入目录；会话激活后客户端通过 `Change Refresh` 自动重试拉取（约 500ms 起、约 2s 间隔、最多 8 次）。
- 每个动作在 `Begin`/`Arm` 时保存物品定义与有效规则快照。规则更改只影响后续动作，正在飞行或生效的对象保持开始时的规则。
- 客户端退出世界和切换会话时清空视图与临时目录同步状态，避免下一个世界复用上一个存档的目录。

### 握手与会话

`Hello` 当前固定 12 字节，字节 2 为 `ProtocolGeneration=3`，操作码为 Greeting(`0`)、Ack(`1`)、Confirm(`2`)，`serial` 与 `requestId` 各为 32 位小端。`PacketVersion=1` 是 `PacketBase` 结构版本，不能替代应用层代际。0.4.0 开发版旧 gen=1（8 字节）与 gen=2（12 字节）包都和当前 gen=3 包共用 `/0.4.0` 通道名但不能混搭，双端必须来自同一构建。

- 客户端在每次开始加入时生成非零 `requestId` 并推进 generation。服务端为每个连接分配非零挑战号并发送 Greeting；客户端用 Ack 回传挑战号和当前请求号，等待期间每 500ms 重试。
- 服务端首次收到同来源、同挑战和有效请求号的 Ack 后建立 ready 连接，并由挑战号与请求号派生一个不与其它 ready 连接重复的绑定会话号。Confirm 的 `serial` 是该绑定会话号，不是挑战号；重新发送 Confirm 不会更换已绑定会话。
- 客户端只接受当前 join 且确认窗口非空的 Confirm，并把实际收到 Confirm 的网络来源与该会话号记为待激活结果。Greeting 不绑定来源；`localEqSource` 仅用于诊断，不参与放行。会话必须等 `ClientJoinLevelEvent` 进入关卡且存在确认结果后才生效（早到确认在进入关卡时激活，晚到确认由 tick 提升）；本地内置服与独立服走同一路径。独立服未在 200 Tick 内完成 Ack 会移除连接并断开，内置服不因该超时断开房主。
- 取消加入、退出和重进会清空待激活/活跃会话、来源、确认窗口和视图，并推进 generation；退役的 source/serial 记录防止旧包复活。新 join 必须重新完成 Greeting/Ack/Confirm 与目录同步。
- 握手或目录未完成时，客户端不显示 BedrockThrow 手持/飞行模型，也不取消左键，点击保持原版处理；只有活跃会话且选中可用投掷物时才渲染自定义模型、取消原版左键并发送动作。模型与左键按各自状态分离。

### 规则编辑与热更新

`Panel` 把全局字段和每物品字段合并为有效规则，落盘后发布新的权威目录并广播 `Settings`。每件物品使用自身 `defaults` 与规则页覆盖，通用和 Debug 字段来自全局规则。配置保存使用 schema 7，可迁移旧 schema 1–6 并在写入前备份旧文件。旧 `back` 保存值保留，旧 `blind`/`ringing` 在缺少新曲线字段时按旧总时长迁移；旧小 `flashRadius` 先协调新半径默认值再校验，schema 7 的显式冲突值直接拒绝。

`/bt packs reload` 的安全顺序固定为：

```text
host::validate()
  && host::sameResources()
  && panel::reload()
  → 成功后向在线兼容会话重新发送 Settings
```

`validate()` 只写 `cache/preview`。`sameResources()` 为假时拒绝热重载，因为资源或物品结构变化不能通过当前运行中的目录热替换；这包括模型、贴图、声音、粒子及注册物品集合变化。`panel::reload()` 读取预览注册表，检查结构兼容性，迁移/清理规则状态并重新发布有效规则。失败路径保留当前权威规则和目录。

## 3. 运行时数据流

### 动作与飞行

`game::input()` 只接受与当前连接会话、动作号、槽位匹配的输入。`Begin` 校验真实物品 ID、玩家状态、权限页和容量，保存 `pack::Item` 与有效 `Rules`。`Arm` 只在 `trigger=timer` 且规则允许温雷时启动；`Release` 锁定力度并等待前摇；`Cancel` 只撤销尚未启动引信的动作。已经启动引信的道具在脱手/清场时保留已消耗状态与截止 Tick。

`Flight` 使用物品定义中的 `flight`，每 Tick 进行扫掠碰撞。默认物理参数由规则/定义归一化：

| 参数 | 默认或含义 |
| --- | --- |
| `gravity` | 每 Tick 向下加速度，默认 `0.045` |
| `drag` | 每 Tick 速度保留率 `1 - drag`，默认 `0` |
| `bounce` | 法向反弹，M67、M18、M84 分别为 0.24、0.12、0.18 |
| `friction` | 切向速度损失，M67、M18、M84 分别为 0.38、0.48、0.42 |
| `speed` | 与动作蓄力速度相乘的发射倍率，默认 `1` |

物理步进由 `FlightPhysics.h` 和 `Game.cpp` 执行。每刻最多处理五段碰撞，沿路径比较首个水格与实体方块碰撞的先后。入水限速，水下碰底改用 `waterBounce`。材质影响可调，每次有效反弹后降低后续回弹，法向速度上限为每刻 6 格。静止时复查支撑。燃烧瓶保持碰撞破碎和遇水熄灭。

M18 烟雾由 `bt::smoke::World` 以默认 0.5 格边长、6 格半径、5 格高度、单团 4096 体素预算和 **每作用域 32 个活跃烟团上限**维护；`smokeActive` 的默认值为 32，旧包或存档显式写入的 8 同样保留。烟雾世界按 `bt::scope::Id` 分房（同作用域内再按维度），固定模式在触发点扩散，跟随模式只更新唯一载体烟源，旧位置作为 `Detached` 尾巴衰减，释放后的主体烟体留在释放位置并按寿命消散。投掷开始前按 `scopeId + dimension` 预留烟团额度，取消/清场归还，多个并发投掷不能突破上限。`rule::limit` 按作用域计数，服务端另有全局安全上限 192，避免多个房间耗尽整个关卡。

- 地形密封、局部方块变化、线性有效浓度、实际厚度 DDA、射线/球体/盒体挖洞回填、M67 驱散和重叠上限都在共享状态层完成。
- 玩家与活体生物穿行按前后 AABB 中心和逐团 `smokeWalkRadius` 做扫掠盒判定，按 `smokeWalkStrength` 相对原始目标浓度降浓并在 `smokeWalkRefill` 内回填。扰动按烟团逐刻累计，单团每刻最多 24 格，所有烟团合计最多 64 格，多个实体同刻作用于同一烟团时共享 24 格额度，交错命中保留更深或更久的孔洞。
- 服务端实际发送 `SmokeSnapshot`、`SmokeDelta` 和 `SmokeRemove`，客户端发送 `SmokeRequest`。`SmokeEvent` 目前只保留编解码和客户端应用路径，服务端不发独立事件包，挖洞、穿行扰动和 M67 驱散结果统一并入 `SmokeDelta op=Terrain` 或完整快照。
- 四种下行烟雾头（`SnapshotHeader` 80 字节、`DeltaHeader` 56 字节、`EventHeader` 72 字节、`RemoveHeader` 28 字节）尾部都带 `uint32_t streamEpoch`。服务端按会话内玩家维度或 `scopeId` 变化递增代际（换会话从 1 重新开始，递增回绕 0 时取 1）；客户端 `StreamEpochGate` 丢弃旧代际包，遇到更高代际先清空副本与名牌目标再应用新流，防止同会话换房后的上一房间迟到包复活。
- `aiCover` 是逐物品规则，决定该烟团是否进入 AI 有效烟雾并集与可见性实体隐藏判定。`aiCover=false` 的烟团仍保留视觉表现、M84 视觉衰减和弹道挖洞，但不进入 AI 遮挡判定和实体隐藏。
- 特效、飞行粒子/声音、火区、闪光、弹道、烟雾唤醒和投掷物数量都按作用域隔离；投掷物在开始时冻结 `effects::Payload.scopeId`，弹道在首次观察时冻结投掷者作用域，作用域销毁后不转移回默认世界。

### 触发与组合效果

触发模式来自物品定义并允许 `timer`、`impact`、`rest`。到期时的定时器路径作为兜底存在；`trigger=impact` 在首次碰撞结算，`trigger=rest` 在稳定落定后结算。旧 M18 的 `early` 行为保留在有效规则中。

`effects::trigger()` 根据规范化 `effects` 对象逐项执行组合组件：

- `damage`：M67 规则页的距离衰减、掩体、护甲和必杀；燃烧瓶默认走独立的 1.6 格 `impact` 撞击路径，不继承 M67 必杀/衰减。
- `explosion`：仅在规则允许且权威规则打开破坏时才调用原版爆炸组件负责方块。
- `knockback`：M67 使用 `push` 冲量；燃烧瓶 `bottlePush` 保留原有原生撞击击退路径。
- `smoke`：调用 `bt::smoke::trigger` 建立权威体素烟体，支持固定/跟随载体、喷口/残留表现与真实厚度遮挡查询。
- `flash`/`tinnitus`/`concuss`：由 `bt::flash` 按 M84 字段独立结算视觉、听觉、震荡三通道，沿玻璃与烟雾遮挡系数计算；服务端维护有上限的状态并通过 `FlashSnapshot` 同步。
- `fire_area`：使用 `Fire.h` 的有限火格模型，包规则不能越过全局火焰/方块权限。
- `status_effect`：解析规范化效果 ID、持续时间、倍率与可见性，在目标上应用原版 `MobEffectInstance`。
- `particle`/`sound`/`light`：支持触发粒子/声音、状态粒子轨迹、事件覆盖与光照覆盖；独立粒子/声音名称不参与 Alt+B 规则覆盖。
- `knockback`、`damage` 等规则页字段在 Alt+B 修改后只读新的有效 `Rules`，不再直接读取过期的效果对象数值。

## 4. 网络与表现边界

当前网络协议以 [PROTOCOL.md](PROTOCOL.md) 为准。`Hello` gen=3 通过 Greeting/Ack/Confirm 绑定每 join 请求、服务端挑战、实际 Confirm 来源和绑定会话号，旧 gen=1（8 字节）与 gen=2（12 字节）的 0.4.0 包不能混搭；本地世界与独立服走同一确认路径。动作请求只携带会话、动作号、槽位、按住时长与操作码。服务端不信任客户端提供的伤害、命中或效果结果。`Settings` 携带全局规则和最多 256 KiB 的注册表快照，只有活跃会话且目录 `Published` 时才更新客户端视图；`Change` 携带单个物品 ID 或全局编辑。`BottlePose`、`SoundEvent` 和 `FireArea` 是当前展示同步包，不改变权威物理。141 项规则使 `Rules` 为 564 字节、`Settings` 固定前缀为 588 字节、`Change::Data` 为 704 字节；旧 89 项顺序保持不变，新增字段全部追加在末尾。

客户端 `Client.cpp` 以本地动作时钟做表现插值，提交输入后等待权威结果。`SampleFlights` 追踪已注册飞行实体 ID，只为已知物品的飞行模型补间；`Audio.cpp` 从 `SoundEvent` 读取可选事件名，无法使用时回退到默认 `bedrock_throw.*` 音色。服务端 `Foley.cpp` 在声音映射查找时同时处理近距离爆炸与远距离音色。

`FireView.cpp` 消费 `FireArea` 快照并生成客户端火焰/光照，保持每 Tick 粒子和光照预算。`SmokeView.cpp`/`SmokeRender.cpp` 消费 `Smoke*` 副本，当前只交付粒子表现路径，不注入世界体素着色器或接管深度缓冲。

- 标准烟团在客户端按权威体素采样，输出七种形态和四色。`smoke_cloud` 为主体、`smoke_root` 为近地根部、`smoke_edge` 为烟冠与外缘、`smoke_inner` 为内部烟芯、`smoke_wisp` 为内部卷丝、`smoke_thin` 为薄烟与完全回填、`smoke_vortex` 为洞口与局部回填。白、红、绿、紫四种 tint 共对应 28 个 `bedrock_throw:smoke_<family>_<color>` 粒子 ID。
- `scripts/smoke_art.py` 确定性生成 4 张 32×32 RGBA 贴图（`bt_smoke_volume`、`bt_smoke_crown`、`bt_smoke_wisp`、`bt_smoke_vortex`）和上述 28 个粒子定义。旧单段 `smoke_<color>` 文件仅作兼容资源保留，不参与当前七形态标准采样。
- 低、中、高画质的细节层每刻预算分别为 64、112、144 次；所有画质共享同一 **56 格**可见距离，画质只改变细节层密度。“烟雾粒子回退”只把细节预算固定为 64，当前 `status().fallback` 恒为 `true`，Alt+B 显示“标准粒子模式”。采样候选只来自现有有效体素，锚点留在所属体素内，洞口、消散和缺失邻居不产生锚点。
- **远距基础烟**：每个可见的活跃烟团都会生成确定性的核心样本作为远距基础烟（每团 12–48 个，随占据体素规模缩放），不占用细节层预算、不随画质或视距降级而消失；核心样本避开眼前 `1.45` 格半径，眼内细节样本每刻最多 2 个，避免进入浓烟时叠成不透明灰幕。
- `CustomParticle` 烟团由权威端每 6 Tick 在有效密度不低于 24 的权威体素上触发包声明粒子，至多 28 个位置，跟随时若启用喷口组件，喷口也改用该自定义粒子。客户端标准采样跳过该烟团，避免重复叠加。自定义粒子资源缺失时只缺少视觉层，不回退成内置白烟，服务端厚度与遮挡不受影响。
- 名牌遮挡按每团 `PvpHideName` 与 `occlusionMilli` 判断。客户端默认隐藏开关与阈值从权威目录中 M18 的 `pvpHideName` 与 `perceptionThickness` 读取，不提供客户端透视开关。
- 逐观察者实体/轮廓隐藏由权威端 `visibility::tick` 决定，客户端没有透视开关：同一作用域、维度与相同烟团 AABB 内，目标 AABB 的八角加中心共 9 个采样点全部被 `aiCover=true` 的有效烟团遮挡并连续确认 2 刻后才隐藏；任一点可见立即恢复。`smokeHidePlayers` 控制玩家目标、`smokeHideMobs` 控制生物目标、`smokeHideOutlines` 独立控制轮廓；跨作用域目标对观察者始终隐藏且轮廓不可见。实体隐藏通过过滤/恢复出站生成、移动、装备、粒子与声音包实现；隐藏只影响可见性，不阻断穿烟攻击、伤害或弹道判定。

`FlashView.cpp` 消费 `FlashSnapshot`，处理本机白屏或深色闪光、暗角、耳鸣与环境衰减。权威端在 `Server.cpp` 启用 `flash::installMessages`、`perception::enable` 和 `trajectory::enable`，并在世界步进后调用 `trajectory::tick`，退出与停服按逆序清理。

### 生物感知与只读查询

`bt::perception` 使用共享状态机维护视觉、听觉、近战接触、最后目击、恢复等待和特殊生物乘数，经 `Actor::canSee` 与 `Mob::$setTarget` 两个 Hook 接入原版可见性和目标选择。`Server.cpp` 在启用服务端时要求 `perception::enable()` 成功，任一 Hook 不可用就记录 `canSee`、`setTarget` 可用性并回滚本次效果与闪光协议安装。感知模块没有单独的全局规则开关，`aiCover=false` 只让具体烟团退出 AI 遮挡计算，不能关闭整个感知模块。

`Effects.cpp` 每刻当前只调用 `perception::tick`，清场调用 `perception::clear`。`perception::configure(Rules)` 接口存在，但当前运行时没有调用点，基础策略保持共享默认 Policy，逐烟团规则通过命中烟团的 `Volume.rules` 参与策略选择，这是仍需接入的已知边界。AI 遮挡使用 `segmentInfluence` 中各 `aiCover=true` 烟团计算的 `coverThickness` 并集及其有效单团厚度和，装饰烟不进入重叠因子的分子或分母，并只在观察者与目标所属作用域一致时参与。M84 视觉衰减继续读取全部烟雾并集。`GetBedrockThrowServerApi` 提供版本化只读烟雾线段、闪光状态与感知查询，`GetBedrockThrowScopeApi` 提供作用域、绑定、分范围统计、烟雾线段与隐藏/轮廓查询；`query_perception` 与 `query_perception_snapshot` 在感知未启用时返回 `BT_UNAVAILABLE`，均不开放写入型注册或管理能力。

### 作用域与逐观察者可见性

- `bt::scope::Id` 为 64 位整数。`0` 是默认世界且始终存活；`create()` 返回进程生命周期内唯一的非零代次，`destroy()` 清除该作用域及其全部绑定且编号永不复用，`clear()` 在世界停用/清场时清空全部作用域与绑定。`actorId` 是真实的有符号 `ActorUniqueID.rawID`，`0` 与 `-1` 视为无效；未绑定 actor 的 `of()` 返回 `0`。
- `bindPlayer`、`bindMob`、`spectate` 要求目标作用域存活且该 actor 尚未绑定其它作用域；`spectate` 是只接收表现、不可投掷也不能作为隐藏目标的观察者角色。`unbind`/`forget(actorId)` 在断线、实体移除和作用域销毁路径清理绑定；服务器停用时同时清除 Scope 与 Visibility 状态。
- `bt::visibility` 在每个服务端 Level Tick 运行 `tick(level)`：`enable()` 安装出站包 Hook，`disable()` 恢复并释放；`clear()` 与 `forget(actorId)` 清理配对并在可用时发送恢复包。`hidden(viewer, target)` 与 `outlineHidden(viewer, target)` 是只读查询，SDK 的 `query_hidden`/`query_outline` 在跨作用域时直接返回隐藏且轮廓不可见。
- 实体隐藏与轮廓隐藏相互独立：观察者与目标必须在同一作用域、同一维度；目标须存活、非观众且为玩家或生物。目标 AABB 的 8 个角与中心点全部被 `aiCover=true` 的有效烟团遮挡才计为完全遮挡，阈值取每个烟团的 `occlusionMilli` 并按并集重叠比例封顶；连续 2 个权威刻确认后才隐藏，任一点重新可见立即恢复，观察者或目标大幅位移（>4 格）会使配对失效并重新确认。`smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines` 分别控制玩家实体、生物实体与轮廓；现有 `pvpHideName` 继续控制 PvP 名牌。隐藏只影响表现与可见性，不阻断穿烟攻击、伤害或碰撞。

### 内联 TaCZ 适配边界

- 适配代码直接编入现有 BedrockThrow 模组目标，不引入 TaCZ 头文件、静态库、独立桥接模组、额外清单或发行包，核心烟雾逻辑不出现 TaCZ 类型。
- `compat/TaczProbe` 只读取 LeviLamina 模组注册表与 `lip.toml` 根表，精确匹配官方仓库 `github.com/MRUIAW/TACZ-Bedrock` 与 `1.2.0-beta.3` 版本契约，并要求只有一个启用候选。未安装、禁用、多候选、版本不符或版本缺失时不启用 `tacz:bullet` 专用分支，保留通用实体投射物扫描和降级报告。
- `Trajectory.cpp` 只观察 `Actor::moveTo`、`Actor::$remove`、`ProjectileComponent::onHit` 这些实际存在的 Hook，并以每 2 Tick、单次最多 2048 个实体的轮转扫描补充实体位置。纯命中扫描、不创建实体、或绕过这些入口并在两次观测之间完整生灭的弹丸没有可恢复的真实段，`capabilities()` 如实报告缺失能力，不构造准星射线替代。
- `capabilities().carved` 只统计已提交给烟雾挖洞接口的轨迹段数，不能当作实际改动体素格数。实际写入格数由烟雾运行时调试统计记录。Beta4 仅保留未来边界，不写猜测符号或空实现。
- 当前可承诺的只是离线验证的探测、通用扫描、去重和降级契约。TaCZ Beta3 的真实霰弹逐颗、同刻生灭、音频统一压制、卸载重载及客户端表现仍需按[进度记录](PROGRESS.md)和[测试记录](TESTING.md)隔离复核，未通过前不得写成已支持的实机结论。

## 5. 限制与安全边界

| 边界 | 当前值/规则 |
| --- | --- |
| 物品数量 | 64 |
| 规则字段 | 141 项；固定规则数组在 64 物品时占 72,192 字节，完整目录仍受 256 KiB 总上限约束 |
| 作用域与烟雾 | 默认世界作用域 0；非零作用域进程内不复用，单作用域每维度活跃烟团上限 32；单房间投掷上限按 `limit`，服务端全局安全上限 192 |
| 包/目录数量 | 包 64，运行时编码目录最大 256 KiB |
| 每物品菜单字段 | 256 |
| 每物品声音映射 | 128 |
| 字符串 | 物品/飞行 ID 最多 127 字节，显示名 128，声音事件最多 256 |
| 输入队列 | 每连接有界，超出丢弃并保留动作号 |
| 效果/粒子 | 每 Tick 有界生成，烟区与火格有容量上限 |
| 资源/路径 | 编译器拒绝路径穿越、符号链接和未声明依赖；运行时不访问任意外部路径 |
| 权限 | 修改类命令和面板写入都要求管理员/本机房主，且服从 `disable-remote-edit` |
| 清场 | 退出、断线、服务器停止按会话/维度/范围失效，清空队列、飞行模型和持续效果 |

运行数据绝不保存玩家、区域或外部 DLL 栈对象指针。跨线程只传 ID、值类型与不可变快照；清场先使范围失效，再释放对象和通知客户端。

## 6. 构建与文档站

- 根构建入口：`scripts/build.ps1`（xmake、clang-cl、双端目标与归档校验）。0.4.0 开发版以 `version.lua` 和主构建记录为准。
- Throw Pack 编译器：`python -B -m tools.btpack <compile|build|validate|inspect|create>`，仅依赖 Python 标准库。
- 文档站：`website/` 下的 VitePress 工程，命令为 `npm ci`、`npm run dev`、`npm run build`、`npm run check`。站点构建只验证文档与数据页，不等同于游戏模组构建。
- 机器可读参考由 `website/scripts/generate-data.mjs` 从 `src-common/config/Rules.h` 和版本文件生成；不要手改生成文件来掩盖源码差异。

内置服在每个世界的服务端命令注册事件中重新绑定 `/bt`，独立服在启用时注册。修改包目录或资源后须重启对应进程。已验证场景见[验收记录](TESTING.md)。
