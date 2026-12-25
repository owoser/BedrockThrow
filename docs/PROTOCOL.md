# 网络协议（0.4.0 开发版）

[项目首页](../README.md) · [架构](ARCHITECTURE.md) · [SDK](SDK.md)

> 本文记录 **当前 0.4.0 开发版源码中的实际网络包**。0.4.0 仍在集成阶段，双端必须使用同一构建产物；同一 `0.4.0` 版本号下的旧 gen=1（8 字节）与 gen=2（12 字节）包不能与当前 gen=3 包混搭。R6 隔离实机对应历史 gen=2 基线，当前 141 项规则、gen=3、Scope/可见性/流代际仍待统一双端构建与隔离实机复核；验证状态以 [测试计划](TESTING.md) 的记录为准。本文不把源码或离线检查写成实机通过。

## 1. 通道与版本

所有包使用 LeviLamina `PacketBase` 自定义通道，通道后缀为完整 `BT_VERSION`，例如 `bedrock_throw:settings/0.4.0`。`Hello` 的 `PacketVersion=1` 是 `PacketBase` 结构版本；应用层协议代际是字节 2 的 `ProtocolGeneration=3`，完整 `BT_VERSION` 仅出现在通道名中，不编码进 `Hello`。0.4.0 开发版旧构建（gen=1、8 字节 `Hello` 与 gen=2、12 字节 `Hello`）都与当前 gen=3（12 字节）共用 `/0.4.0` 通道名但不互通，不能混搭，双端必须来自同一构建产物。

| 包 | 方向 | 当前长度/上限 | 用途 |
| --- | --- | --- | --- |
| `Hello` | 双向（S → C Greeting/Confirm，C → S Ack） | 12 字节 | 连接挑战、每 join 请求号与绑定会话确认 |
| `Request`（输入） | C → S | 12 字节 | 发送动作号、会话、槽位、按住时长和操作 |
| `ChargeHud` | S → C | 12 字节 | 可选的蓄力分段和引信倒计时 |
| `Change` | C → S | 704 字节 | 请求刷新、应用、导入、导出或模板保存规则 |
| `Settings` | S → C | 588 字节固定前缀 + 最多 256 KiB 目录 | 广播全局规则、权限、修订号和编码后的注册表 |
| `BottlePose` | S → C | 160 字节 | 向附近观察者发送手持姿态/阶段与真实物品 ID |
| `SoundEvent` | S → C | 292 字节 | 空间音效位置、声道提示、音量和可选事件覆盖 |
| `Blast` | S → C | 24 字节 | 同维度 64 格内的单次爆炸表现 |
| `FireArea` | S → C | 36 字节头 + 最多 1536 字节 | 火区创建、更新、快照或移除，每格 6 字节 |
| `SmokeSnapshot` | S → C | 80 字节头 + 每块最多 200×20 字节（4080 字节） | 体素烟团分块权威快照 |
| `SmokeDelta` | S → C | 56 字节头 + 最多 64×20 字节（1336 字节） | 烟源移动、非源几何补丁或同刻折叠修订 |
| `SmokeEvent` | S → C | 72 字节 | 射线/球体事件格式，当前运行时不发流，只保留编解码与客户端应用路径 |
| `SmokeRemove` | S → C | 28 字节 | 移除单烟团或整维清空 |
| `SmokeRequest` | C → S | 24 字节 | 请求单烟团快照或全集重同步 |
| `FlashSnapshot` | S → C | 120 字节 | M84 三通道状态、耳鸣和清场 |
| `FlashQuery` | C → S | 8 字节 | 客户端按会话查询当前闪光状态 |

所有多字节整数和浮点数按本机小端打包，枚举使用固定宽度整型。接收端拒绝越界状态、读出失败、未知枚举和非有限浮点。`Settings` 目录最大 `256 KiB`，超限或校验失败不替换上一份有效目录。

## 2. Hello 握手

`Hello` 固定 12 字节，应用层协议代际为 `3`：

| 字节 | 字段 |
| --- | --- |
| 0–1 | ASCII `BT` |
| 2 | `ProtocolGeneration=3`，不代表完整模组版本 |
| 3 | 操作：`0` Greeting，`1` Ack，`2` Confirm |
| 4–7 | `serial`，32 位无符号小端整数。Greeting 承载每连接挑战，Confirm 承载服务端绑定的最终会话 |
| 8–11 | `requestId`，32 位无符号小端整数。客户端每次加入生成的非零请求号；Greeting 为 `0` |

握手流程如下：

1. 客户端在每次 `ClientStartJoinLevelEvent` 生成新的非零 `requestId`，重置确认窗口与当前视图，并推进客户端 generation。重新进入、取消加入或退出都会使旧会话不再可用。
2. 服务端在玩家加入时分配非零连接挑战 `challenge`（内置服由 tick 为 `mIsHostingPlayer` 补注册），发送 Greeting(`serial=challenge`, `requestId=0`)；独立服为未完成确认的连接保留 200 Tick 等待窗口。
3. 客户端只在当前 join 有 `requestId` 且收到 gen=3 Greeting 时，把挑战记录到当前请求的有界确认窗口，并回复 Ack(`requestId`, `serial=challenge`)。在确认到达前，客户端每 500ms 重发当前窗口中的 Ack。
4. 服务端只接受来自已登记连接的 Ack，要求 gen=3、`requestId` 非零且 `serial` 等于该连接的挑战。首次有效 Ack 标记连接 ready，并以连接挑战和当前请求号派生一个非零且不与其它 ready 连接重复的会话号；Confirm 使用该**绑定会话号**填入 `serial`，并回传同一 `requestId`。同一连接重复 Ack 会按 2 Tick 间隔重发 Confirm；错误请求号或重复刷新不会切换已绑定会话。
5. 客户端只接受当前 join 的 `requestId` 且当前确认窗口非空的 Confirm，并把**实际收到 Confirm 的网络来源**与 Confirm 中的绑定会话号记为待激活结果。Greeting 只用于回复 Ack，不绑定来源或会话。`localNetworkForDebug` / `localEqSource` 只作诊断，不参与放行，客户端也不比较本地网络标识与远端来源。
6. 只有已进入关卡（`ClientJoinLevelEvent`）且存在有效确认结果后，`session` 才变为活跃会话；确认早于进入关卡时在 `ClientJoinLevelEvent` 中激活，确认晚到时由客户端 tick 通过 `promote` 激活。在此之前仍是 pending，不接收 Settings、姿态或动作等活跃会话数据。激活时会清空旧视图与目录同步状态，随后再接收或重拉目录。

每次新的开始加入、取消加入或退出世界都会清空活跃/待激活来源和会话，清空确认窗口，推进 generation；有界的已退役 source/serial 记录阻止旧包复活，同时允许同一来源在重新加入后使用新请求获取新会话。独立服超过 200 Tick 未完成 Ack 会移除连接并断开；内置服不因该超时断开房主，但同样必须完成 gen=3 握手。本地世界与独立服使用同一套 Greeting/Ack/Confirm 路径，不因本地连接跳过确认。0.4.0 开发版旧 gen=1（8 字节 `Hello`）与 gen=2（12 字节 `Hello`）包不能与当前 gen=3 包混搭，版本号同为 `0.4.0` 也不能替代同一构建校验。

## 3. 动作输入

`Request::data` 12 字节：

| 字节 | 字段 | 说明 |
| --- | --- | --- |
| 0–3 | `session` | 当前绑定会话 |
| 4–7 | `action` | 会话内递增动作号 |
| 8–9 | `held` | Begin 时选提示模式，其他操作为按住时长（毫秒，0–65535） |
| 10 | `slot` | 0–8 槽位 |
| 11 | `op` | `Begin=1`、`Arm=2`、`Release=3`、`Cancel=4` |

`Begin.held` 选择蓄力提示。0 沿用原版动作栏，1 关闭，2 请求透明背景。其余操作的时长语义不变。新双端通过可选通道 `bedrock_throw:charge/0.4.0` 发送 12 字节的 `ChargeHud`，依次为 `session:u32`、`action:u32`、`filled:u16`（0–16）和 `fuseTicksLeft:u16`（0 隐藏计时）。首次达到阈值后每两刻更新，客户端只绘制本次动作的分段和剩余秒数。松键、取消、退出或超过 350 毫秒未更新时隐藏。力度和引信仍由权威端计算。旧服可能仍显示原版黑底，请同步更新两端。

服务端只接收匹配会话、有效槽位的请求，新动作号须递增，后续操作匹配当前动作号。请求进入有界队列后由游戏线程处理。`Begin` 绑定真实物品/飞行定义和规则快照；`Arm` 只对允许温雷的定时物品生效；`Release` 锁定客户端报告力度；`Cancel` 只撤销尚未释放的动作。输入队列满时请求被丢弃，客户端仍以服务端权威结果为准。

## 4. 设置与注册表同步

### Settings

`Settings::Data` 的线上布局为：

```text
session            u32
revision           u32
permissions        u32
result             u32
rules              float[141]      // 564 字节
registryRevision   u32
catalogSize        u32             // <= 262144
catalog            u8[catalogSize]
```

`rules` 是 141 个规则浮点值（564 字节），旧 89 项顺序不变，新增 52 项追加在末尾；其中末尾 3 项为 `General` 全局开关 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines`（默认 1）。`Settings` 固定前缀共 588 字节，`Change::Data` 为 704 字节。`permissions` 使用 `CanWrite=1`、`Local=2`、`Creative=4`。`result` 是 `State`、`Applied`、`Conflict`、`Denied`、`Invalid`、`Failed`、`Exported`、`TemplateSaved`。`catalog` 是以 `BTR1` 魔数开头的有界二进制目录，包含包信息、物品真实 ID/飞行 ID/名称、规则、默认值、物理 JSON、效果 JSON、声音映射和菜单字段。目录只编码规范字段，不允许绝对路径、密钥或未解析定义。

客户端仅处理活跃 `session` 且实际来源与当前已绑定来源一致的 `Settings`。处理结果由 `pack::receive` 返回：`Published` 表示目录有效并已提交；`Stale` 表示同一会话的较低 `registryRevision`，不覆盖当前视图（同修订可接受用于菜单回执）；`Invalid` 表示目录为空、解码/校验失败或规则非法；`Incomplete` 表示目录没有可用物品。只有 `Published` 才更新本机 `pack::view()`、规则、权限与面板；同会话失败保留上一份有效视图。新会话激活时会先清空旧视图，因此不同会话即使 `registryRevision` 较低也可以重新建立，不会沿用上一会话目录。`Settings` 不改变客户端权威规则，独立服中它只告知客户端当前服务端状态。

### Change

`Change` 用于 `Alt+B` 编辑与预设操作。`itemId[128]` 为空串时编辑全局规则；否则为某个已加载物品的真实 ID（null 结尾，最多 127 字节）。`Apply` 写入当前连接可编辑的世界/服务器规则；`Import` 从预设读取；`Export`/`Template` 写出预设副本。服务端检查会话、修订号、管理员权限、`disable-remote-edit`、字段页与范围；冲突返回 `Conflict`，权限不足返回 `Denied`，规则或迁移失败返回 `Invalid`/`Failed`。全局和 Debug 规则不可由包定义修改，测试保护只影响当前连接。

## 5. BottlePose 展示同步

`BottlePose` 固定 160 字节，向附近兼容客户端同步持有者的动作表现：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `owner` | i64 | 持有者实体唯一 ID，必须非零 |
| `session` | u32 | 接收者/发送者当前会话 |
| `age` | u32 | 动作开始后的毫秒数，≤30000 |
| `held` | u32 | 锁定按住时长，≤65535 |
| `armed` | u32 | 温雷开始后的毫秒数，≤30000 |
| `phase` | u32 | `Preparing=0`、`Throw=1`、`Cancel=2` |
| `item` | char[128] | 真实物品 ID，完整范围内可打印 ASCII 且 null 结尾 |

客户端按数据库视图中的真实物品定义确认 `item` 是否可用后再播放第三方姿态、光照和回插动作。`owner` 不是当前观察者物品时不会移除本地权威动作；退出世界、切换维度或注册表变化后旧姿态失效。该包只同步表现，不授权客户端生成伤害、库存扣减或引信。

## 6. SoundEvent 空间音效

`SoundEvent` 固定 292 字节：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `session` | u32 | 已确认会话 |
| `dimension` | i32 | 发送端维度 |
| `cue` | u32 | 0 至 `Cue::Count-1` 的音频类别提示 |
| `x,y,z` | float ×3 | 有限世界坐标 |
| `gain` | float | `0 < gain ≤ 4` |
| `pitch` | float | `0.1 ≤ pitch ≤ 4` |
| `sound` | char[257] | 可选自定义事件名；空串使用默认 `bedrock_throw.<bank>` |

服务端 `Foley` 在发送前按听者维度与距离衰减体积，M67 在 12 格后切换 `Distant`。客户端队列按会话、维度过滤并按本机音量/材质设置播放；事件名覆盖只改变资源键，不改变归属或距离。停止耳鸣使用 `StopSound`，事件名来自同次同步的覆盖值。

## 7. FireArea 同步

`FireArea` 头 36 字节，后接 `count` 个 6 字节火格：

```text
session u32, id u32, dimension i32,
x i32, y i32, z i32,
age u16, life u16, count u16,
op u16 (Create/Update/Snapshot/Remove)
ceilingTicks u16, ceilingLight u16
```

`count=0` 的 `Remove` 不在后面附带格数据；`count` 不超过 256。格坐标相对命中方格，限制在 `x/z ±8`、`y -16..6`、face 0..6、height 0..15、delay 0..20，且整包支持 `life <= 900`（45 秒）。服务端仅在目标 64 格内且区块已加载时发送，客户端按完整快照替换对应火区；无效格、越界坐标或过期代次被丢弃。客户端火区渲染与光照是本地表现，不改变服务端区域伤害。

## 8. 一致性边界与兼容性

- `Hello` gen=3 通过每 join 的 `requestId` 与服务端 Confirm 绑定实际来源和会话；旧 0.4.0 gen=1（8 字节）与 gen=2（12 字节）包不能混搭。动作号必须在会话内单调，重复、过期、跨会话包不得复活已结束动作或实体。
- `Settings` 的目录替换是原子的，旧的 `view()` 在解码和校验完成前继续可用；同会话无效或陈旧目录保留上一份有效视图，新会话激活时清空旧视图。
- 未取得活跃会话或没有可用目录定义时，客户端不显示 BedrockThrow 手持/飞行模型，也不取消左键，点击交给原版；只有活跃会话且选中真实投掷物时，才显示模型、取消原版左键并发送 `Request`。模型与左键必须按各自状态分离，不得互相伪装。
- 投掷物的库存扣减、碰撞、伤害、引信和持续效果全部由权威端执行；`BottlePose`、`SoundEvent`、`FireArea` 只提供展示数据。
- 0.3.1 在原 75 个规则后追加 14 项，火区头增加两项。0.4.0 在旧 89 项之后追加 52 项规则，共 141 项。`Settings` 的线上固定前缀为 588 字节，依次为 16 字节标量、564 字节规则、4 字节目录修订和 4 字节目录长度，之后才追加有界目录。`sizeof(Settings::Data)` 含 `std::vector` 宿主布局，不是线上头长。`Change::Data` 为 704 字节定长结构。每版通道后缀随 `BT_VERSION` 变化，双端和客户端必须同版。
- 烟雾、闪光、作用域与可见性由权威端维护状态并发送快照/修订，客户端只算表现或读取只读查询。`GetBedrockThrowServerApi` 提供只读烟雾线段、闪光状态和感知查询；`GetBedrockThrowScopeApi` v1 提供作用域生命周期、角色绑定、分范围统计、烟雾线段与隐藏/轮廓查询。作用域隔离是服务端权威分房：不通过 `Input`/`Settings` 传输作用域编号供客户端自选；投掷物、火区、闪光、弹道、粒子与声音按冻结的作用域分配，跨作用域目标在查询与出站过滤中不可见，观众绑定仅接收表现且不能投掷。
- 逻辑房间同步已通过服务端分房与 `streamEpoch` 实现；投掷实体逐帧同步、完整宿主托管、写入型 SDK 与第三方 DLL 热卸载仍属后续版本，当前源码不把这些规划当作已实现入口。相关演化以 [PROGRESS.md](PROGRESS.md) 和后续协议版本为准。

## 9. 爆炸与底面火

`bedrock_throw:blast/0.4.0` 是可选下行通道。依次传输会话 `u32`、维度 `i32`、三个 `f32` 坐标、环境 `u8`（0 地面、1 空中、2 水下）和三个置零的保留字节。无需发送逐帧数据。客户端只接收当前会话和维度的合法事件，按距离与本机偏好分层绘制。每刻最多 96 次发射，活动事件上限 64，等待队列上限 256。

`FireArea` 的 `face=0` 为方块底面。到达各格延迟后持续 `ceilingTicks` 刻，整个区域寿命优先。`ceilingLight` 取 0 或 1，客户端还要遵循本机光照开关。移除包的格数为零。

## 10. Smoke 同步（0.4.0）

烟雾包全部可选且不带独立模组依赖。当前运行时由服务端发送 `SmokeSnapshot`、`SmokeDelta` 和 `SmokeRemove`，客户端发送 `SmokeRequest`。`SmokeEvent` 的编解码与客户端应用路径已保留，但服务端尚未独立发流，挖洞、穿行扰动和 M67 驱散结果并入 `SmokeDelta op=Terrain` 或完整快照。四个下行头（Snapshot、Delta、Event、Remove）尾部均扩展 `uint32_t streamEpoch`：服务端在同一会话内按玩家维度或对局作用域换房递增（换会话从 1 起，回绕跳过 0），客户端 `StreamEpochGate` 丢弃低于当前的旧代际包，遇到更高代际先清空副本和名牌目标再应用新流；`streamEpoch=0` 仅保留给旧测试夹具，当前服务端始终发送 ≥1。

- `SmokeSnapshot` 头 80 字节，每格固定 20 字节。权威细胞以 29 位有符号世界格坐标、四组 11 位计时、8 位浓度、2 位标志和 8 位回填端点压缩编码，保留完整权威状态。单块最多 200 格，整包最大 80 + 200 × 20 = 4080 字节；单团最多 4096 格，需要最多 21 块，协议上限为 32 块。`occlusionMilli` 取值 250–8000，`flags` 使用固定位定义。接收端按修订号和 chunk 元数据暂存，集齐全部块后才替换副本，缺块、重复块、未知标志位或元数据不一致按非法或缺口处理。
- `SmokeDelta` 头 56 字节（尾部 `streamEpoch` 复用原填充），最多 64 格，每格同样使用 20 字节权威编码。`baseRevision` 指出来源权威修订，客户端必须从当前修订连续应用，非法基础修订返回缺口。`op=Source(0)` 表示跟随源坐标变化，`sourceChanged=1`，可带 0 至 64 格补丁。`op=Terrain(1)` 表示所有非源几何补丁，`sourceChanged=0` 且至少携带 1 格。同一刻同一烟团的多次增删、移动和挖洞折叠为一个最终修订，补丁按体素取最后一次状态，`baseRevision` 保留刻初修订；补丁超过 64 格时改发完整快照。当前运行时把地形变化、弹道挖洞、M67 驱散和玩家或生物穿行扰动统一编码为 `op=Terrain`。
- `SmokeEvent` 头 72 字节（尾部 `streamEpoch` 复用原填充），携带 `sourceKey`、`segmentKey`、起止点、半径、保持刻数和回填刻数，`Ray` 与 `Sphere` 使用同一校验边界。当前编码器和客户端解析保留该包，0.4.0 权威运行时尚未启用独立事件发流，已接受的挖洞或驱散通过 `SmokeDelta op=Terrain` 或完整快照下发。
- `SmokeRemove` 头 28 字节（尾部扩展 `streamEpoch`）；`volumeId=0` 且 `reason=Resync` 表示整维清空。`SmokeRequest` 头 24 字节。单烟团请求的 `knownRevision` 与服务端当前修订相同则无需回包；若服务端保留的最近增量可连续补齐，按请求顺序发送增量，否则发送完整快照。`RequestAll` 的 `knownRevision=0` 执行整维清空后全量快照；非零时逐个烟团尝试增量补齐，不能补齐的烟团发送快照。
- 客户端只在当前 `session`、`dimension`、作用域对应的流代际内接受包；低代际包丢弃，高代际先重置副本，同一代际内修订号必须单调递增。缺口/非法包按烟团 12 刻、全集 20 刻节流请求重同步，溢出队列直接请求 `RequestAll`；迟到包不能拼接半张烟体。客户端未完成快照上限为 32，单片静默 60 刻超时；重发下限最多 64 项、300 刻后回收；已移除 ID 以压缩区间记录，区间数量上限 256，超过后推进低水位且不阻断仍活跃的低号烟团。入站队列容量为 1024 包，可覆盖 32 个烟团各 32 块的突发，也覆盖默认 8 烟团 × 32 块的预算检查。
- 增量可以晚于或早于客户端本地步进到达。服务端在增量中给出权威年龄，客户端对未补丁体素按年龄差统一补步，对延迟到达的补丁先恢复补丁时刻再推进到本地当前年龄，保证真实厚度、名牌和画面使用同一权威细胞状态。
- 步行与生物穿行扰动按烟团逐刻累计，每个烟团每刻最多写入 24 格，多个实体同刻扫过同一烟团时共享这 24 格额度，整刻全局最多 64 格。权威端合并同刻已有补丁时只消费剩余补丁槽，已存在于同刻补丁中的体素可更新字段而不增加格数，因此走路不会把原本不超过 64 格的增量推成完整快照。单团 24 格增量线上载荷为 `56 + 24 × 20 = 536` 字节，64 格上限为 `1,336` 字节，8 团分摊 64 格时含 8 个增量头为 `1,728` 字节。以上为单个观察者的包体，有 N 个同维度观察者时乘以 N，20 TPS 连续步行对应单团约 `10.5 KiB/s`，全局上限约 `33.8 KiB/s`。

`SnapshotHeader.flags` 为 `u8`，当前有效位如下。未列出的位视为非法，接收端拒绝整包。

| 位/掩码 | 名称 | 语义 |
| --- | --- | --- |
| `0x01` | `FollowSource` | 烟源跟随载体实体，坐标随权威修订更新 |
| `0x06` | `TintMask` | 右移 1 位得到四色索引，0 白、1 红、2 绿、3 紫 |
| `0x08` | `PvpHideName` | 该烟团参与玩家名牌遮挡 |
| `0x10` | `CustomParticle` | 该烟团由包自定义粒子接管表现 |

`PvpHideName` 与 `occlusionMilli` 都是逐烟团字段。`PvpHideName=0` 的烟团不遮挡名牌，也不能把另一个烟团的开关套到它上面。

标准烟团不通过网络逐粒下发。每个可见活跃烟团还会生成独立于画质预算的确定性核心样本作为远距基础烟（不随 56 格细节采样距离或画质裁掉，避开眼前 1.45 格，近眼细节每刻至多 2 个）。客户端按权威副本与本机画质在本地采样七种形态，`smoke_cloud` 为主体、`smoke_root` 为近地根部、`smoke_edge` 为烟冠与外缘、`smoke_inner` 为内部烟芯、`smoke_wisp` 为内部卷丝、`smoke_thin` 为薄烟与完全回填、`smoke_vortex` 为洞口与局部回填。每种形态有白、红、绿、紫四色，共 28 个内置粒子 ID，对应 `bedrock_throw:smoke_<family>_<color>`。

`CustomParticle=1` 时，标准客户端采样会跳过该烟团，避免在自定义烟云上再叠一层内置形态。权威端在烟团存活期间每 6 Tick 按有效密度不低于 24 的权威体素选取至多 28 个位置触发包声明的粒子效果，跟随时若启用喷口组件，喷口也改用该自定义粒子。该调用是世界粒子效果，不新增烟雾网络包。烟团的权威体素仍完整参与实际厚度、挖洞回填、弹道拦截和生物感知。自定义粒子资源缺失时只缺少视觉层，不会改变服务端遮挡，也不会回退成整团内置白烟。

教学包 `test:blue_smoke` 由 `effects.smoke.color` 生成并回写 `smoke_particle=test:blue_smoke_smoke`，编译后的固定爆点规则为 `smokeFollow=0`、`pvpHideName=1`、`tint=0`。它的自定义粒子继承 `textures/particle/bt_smoke_volume` 纹理，生成的粒子定义带 8 个瞬时粒子和 0.46 秒寿命。它的权威快照标志应为 `0x18`，即 `PvpHideName(0x08) | CustomParticle(0x10)`，不包含 `FollowSource(0x01)`。

## 11. Flash 三通道同步（0.4.0）

`FlashSnapshot` 的 `Data` 固定 120 字节，包含 `serverTick:u64`、`session:u32`、`revision:u32`、`dimension:i32`、`flags:u32`、`tinnitusGain:f32`、三个 8 字节通道和 64 字节可选耳鸣事件。每通道为 `intensity:f32`、`holdMs:u16`、`recoverMs:u16`，三通道顺序固定为视觉、听觉、震荡。`flags` 仅允许 `ClearSnapshot=1`，清场包要求三通道全零、耳鸣增益为零且无自定义事件。

`FlashQuery` 的 `Data` 固定 8 字节，包含 `session:u32` 与已知 `revision:u32`。服务端校验当前玩家会话与维度后返回最新快照，或在状态不存在时返回 Clear。客户端使用本地单调时钟折算剩余时间，按会话/维度过滤并只接受严格递增修订号；旧包、重放包、跨会话包和死亡/重生/换维度前的状态全部丢弃。

## 12. 握手诊断与恢复

握手诊断可在测试进程启动环境中设置 `BT_SMOKE_DEBUG=1`，结合客户端 `BT input debug` 与服务端 `BT protocol` 日志判断。

1. **确认构建与通道**：两端必须使用同一 0.4.0 构建产物。若客户端没有 `BT protocol gen=3 server greeting 0.4.0`，或服务端没有 `BT protocol gen=3 client acknowledged 0.4.0`，先检查是否混用了旧 gen=1（8 字节）或 gen=2（12 字节）包、是否加载了正确 DLL，以及通道后缀是否为 `bedrock_throw:hello/0.4.0`。
2. **检查每 join 请求**：客户端 `lifecycle kind=begin` 应带非零 `request`；`greeting offer result=acked` 应带相同的 `request` 与收到的挑战号。若出现 `no_request`、`stale_request`、`wrong_request`，通常是旧包或已离开的 join 迟到，退出当前世界并重新进入以创建新的 `requestId`。
3. **检查 Confirm 与来源**：`greeting confirmation result=staged`（或重复包的 `duplicate`）应来自与实际 Ack 对应的连接；`wrong_source`、`retired`、`superseded` 不会改变当前来源，不应手动复用旧会话。之后客户端应在 tick 中看到非零 `promotion result=<session>` 和 `phase=in_level`。
4. **检查目录同步**：`promotion` 后应有 `BT input debug settings result=true reason=published` 并伴随 `viewItems>0`。若最早一份 Settings 早于会话激活，日志会显示 `pending_session_not_active`，客户端在激活后通过 `Change(op=Refresh)` 自动补拉（约 500ms 起、约 2s 间隔、最多 8 次）；日志中的 `BT input debug resync` 可核对尝试次数。持续空目录时检查 `stale_revision`、`invalid_catalog`、`incomplete_catalog` 与宿主端包编译/资源缓存。
5. **恢复**：协议失败时不伪造会话或手动注入字段。退出世界后重新进入（本地世界）或断开后重新连接（独立服）会生成新的请求号并清理旧视图；若独立服已因 200 Tick 超时断开，更新双端为同一构建后再连接。纯包加载或模型配置错误按各自日志排查，不以空目录继续投掷。
6. **失败时的可见边界**：在没有活跃会话或没有可用目录时，客户端不显示 BedrockThrow 模型，左键不会被本模组取消，保持原版交互；在活跃会话且选中真实投掷物后，模型显示与左键取消才同时启用。若日志显示 `session`/`viewItems` 正常而模型与左键仍相反，应记录 `BT input debug click` 的 `result`、`session`、`viewItems`、`holding` 与握手链作为缺陷证据。

以上内容描述当前源码协议与离线可核对行为，不代表隔离实机已经通过。