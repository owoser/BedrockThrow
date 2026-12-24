# 架构与构建

[项目首页](../README.md) · [网络协议](PROTOCOL.md) · [进度与决策](PROGRESS.md)

本文对应 **0.4.0 开发版**，以当前源码为准。规则、Throw Pack、权威烟雾、M84 三通道、生物感知和只读查询接口已进入仓库。客户端 `SmokeView`/`FlashView` 已通过 `Client.cpp` 与 Alt+B “画质与无障碍”页接线。首轮隔离暂存包在进入本地世界时触发 `TrajectoryMoveHook` 读取未绑定 `mLevel` 的崩溃，`bd72feb` 已为轨迹钩子增加零关卡保护，`4212e35`、`12711d1` 与 `66d0408` 加固客户端世界门禁和 View 过渡，仍需同源双端实机复测。实机状态以[进度记录](PROGRESS.md)和[测试记录](TESTING.md)为准。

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
          / Perception / Trajectory                / SmokeView / FlashView
                   │                                     ▲
   BottlePose / SoundEvent / FireArea / Smoke* / Flash* / Settings
```

当前源码职责：

| 路径 | 职责 |
| --- | --- |
| `src-common/config/Rules.h` | 138 个扁平规则字段、8 个页面、范围/步长与跨字段约束。旧 89 项顺序不变，新增 M18/M67/M84 和共享 `Perception` 字段 |
| `src-common/pack/Registry.h/.cpp` | `Catalog`、`Item`、`Info`、权威/视图快照、`BTR1` 二进制目录编解码、`Settings` 回写与 256 KiB 上限 |
| `src-common/protocol/` | `Hello`、`Input`、`Settings/Change`、`BottlePose`、`SoundEvent`、`FireArea`、`SmokeSnapshot/Delta/Event/Remove/Request`、`FlashSnapshot/Query` |
| `src-common/state/Smoke.h`、`SmokeReplica.h` | 0.4.0 体素烟雾算法、实际厚度 DDA、挖洞回填、权威容器与客户端修订副本 |
| `src-common/state/Flash.h`、`FlashRules.h`、`Perception.h` | M84 三通道公式、规则到配置映射、生物感知纯状态机 |
| `src-runtime/pack/Host.cpp` | 读取本地 `packs/`，调用 Python 编译器，维护隔离缓存、部署目标与资源回退 |
| `src-runtime/pack/Commands.cpp` | `/bt` 管理命令、权限检查、验证/重载/发放入口 |
| `src-runtime/Game.cpp` | 权威动作、持有状态、库存提交、飞行物理、触发与清场 |
| `src-runtime/Effects.cpp` | 逐物品规则结算、组合效果、伤害、火区与事件，并驱动 `smoke::tick`、`flash::tick`、`perception::tick/clear` |
| `src-runtime/Smoke.cpp`、`Flash.cpp`、`Perception.cpp` | 权威烟雾世界采样与同步、M84 状态/同步/查询、AI 感知 Hook 与过滤 |
| `src-runtime/Trajectory.cpp`、`compat/TaczProbe.*` | 仅扫描活跃烟雾维度的真实实体轨迹段，运行时探测 TaCZ `1.2.0-beta.3` 并降级 |
| `src-runtime/PerceptionApi.cpp`、`sdk/include/bedrock_throw_server_api.h` | 0.4.0 只读服务端查询函数表：烟雾线段、闪光状态、感知结果 |
| `src-runtime/Foley.cpp` | 权威端空间音效路由、距离衰减、每物品声音事件覆盖 |
| `src-runtime/Panel.cpp` | schema 7 规则保存、schema 1–6 备份迁移、全局与每物品编辑、预设导入导出、权威目录发布与同步 |
| `src-client/core/Client.cpp` | 输入采集、动作预测、视角/姿态插值、注册表视图消费、光束与移动光照，并接入 `SmokeView`、`FlashView`、`LocalPrefs` 的加载、每刻更新、停用和退出清理 |
| `src-client/core/Audio.cpp`、`FlashAudio.*`、`SmokeView.*`、`SmokeRender.*`、`FlashView.*` | 本机短音与按事件音频压制、烟雾副本与粒子采样/名牌遮挡、闪光帧层与耳鸣协调 |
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
- 注册表通过 `Settings` 发送有界编码快照；客户端在会话校验通过后调用 `pack::receive(data)` 原子替换视图，再交给 UI 更新。
- 每个动作在 `Begin`/`Arm` 时保存物品定义与有效规则快照。规则更改只影响后续动作，正在飞行或生效的对象保持开始时的规则。
- 客户端退出世界调用 `pack::clearView()`，避免下一个世界复用上一个存档的目录。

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

M18 烟雾由 `bt::smoke::World` 以 0.5 格默认边长维护，单团默认预算 4096 体素、每维最多 8 个烟源。固定模式在触发点扩散，跟随模式只更新唯一载体烟源，释放后的主体烟体留在释放位置并按寿命消散。地形密封、局部方块变化、线性有效浓度、实际厚度 DDA、射线/球体/盒体挖洞回填和重叠上限都在共享状态层完成。权威端按会话和维度发送分块快照、增量、交互、移除和请求重同步。M67 通过 `smoke::disperse` 驱散烟体。`aiCover` 仍控制该物品是否参与公共视线遮挡。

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

当前网络协议以 [PROTOCOL.md](PROTOCOL.md) 为准。`Hello` 检查实际连接和完整版本；动作请求只携带会话、动作号、槽位、按住时长与操作码。服务端不信任客户端提供的伤害、命中或效果结果。`Settings` 携带全局规则和最多 256 KiB 的注册表快照，`Change` 携带单个物品 ID 或全局编辑。`BottlePose`、`SoundEvent` 和 `FireArea` 是当前展示同步包，不改变权威物理。

客户端 `Client.cpp` 以本地动作时钟做表现插值，提交输入后等待权威结果。`SampleFlights` 追踪已注册飞行实体 ID，只为已知物品的飞行模型补间；`Audio.cpp` 从 `SoundEvent` 读取可选事件名，无法使用时回退到默认 `bedrock_throw.*` 音色。服务端 `Foley.cpp` 在声音映射查找时同时处理近距离爆炸与远距离音色。

`FireView.cpp` 消费 `FireArea` 快照并生成客户端火焰/光照，保持每 Tick 粒子和光照预算。`SmokeView.cpp`/`SmokeRender.cpp` 消费 `Smoke*` 副本，标准烟团按画质输出表面、内层和边缘粒子，`CustomParticle` 烟团交给包自定义粒子层，通用采样主动跳过它，避免重复叠加白烟。名牌遮挡按每团 `PvpHideName` 与 `occlusionMilli` 判断，M18 感知规则提供全局开关和默认阈值。当前只交付标准粒子和自定义粒子资源路径，不注入世界体素着色器或接管深度缓冲。`FlashView.cpp` 消费 `FlashSnapshot`，处理本机白屏或深色闪光、暗角、耳鸣与环境衰减。权威端在 `Server.cpp` 启用 `flash::installMessages`、`perception::enable` 和 `trajectory::enable`，并在世界步进后调用 `trajectory::tick`，退出与停服按逆序清理。

### 生物感知与只读查询

`bt::perception` 使用共享状态机维护视觉、听觉、近战接触、最后目击、恢复等待和特殊生物乘数，经 `Actor::canSee` Hook 接入原版可见性。`Effects.cpp` 的每刻调用将 `perception::configure(panel::current())`、`tick` 和 `clear` 纳入统一生命周期。`GetBedrockThrowServerApi` 提供版本化只读烟雾线段、闪光状态与感知查询，不开放写入型注册或管理能力。

## 5. 限制与安全边界

| 边界 | 当前值/规则 |
| --- | --- |
| 物品数量 | 64 |
| 规则字段 | 138 项；固定规则数组在 64 物品时占 70,656 字节，完整目录仍受 256 KiB 总上限约束 |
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
