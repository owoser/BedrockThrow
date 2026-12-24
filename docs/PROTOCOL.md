# 网络协议（0.4.0 开发版）

[项目首页](../README.md) · [架构](ARCHITECTURE.md) · [SDK](SDK.md)

> 本文记录 **当前 0.4.0 源码中的实际网络包**。0.4.0 仍在集成阶段，双端完整版本必须一致；握手、会话、在线同步和隔离实机验证状态以 [测试计划](TESTING.md) 的记录为准。本文不把尚未交付的多对局消息或写入型宿主接口写成已实现能力。

## 1. 通道与版本

所有包使用 LeviLamina `PacketBase` 自定义通道，通道后缀为完整 `BT_VERSION`，例如 `bedrock_throw:settings/0.4.0`。`Hello` 在应用层确认协议代际 `1` 和连接挑战，完整 `BT_VERSION` 仅出现在通道名中，不编码进 `Hello` 的字节 2。

| 包 | 方向 | 当前长度/上限 | 用途 |
| --- | --- | --- | --- |
| `Hello` | S → C，再 C → S | 8 字节 | 服务端发送每连接挑战序号，客户端确认协议代际 |
| `Request`（输入） | C → S | 12 字节 | 发送动作号、会话、槽位、按住时长和操作 |
| `ChargeHud` | S → C | 12 字节 | 可选的蓄力分段和引信倒计时 |
| `Change` | C → S | 692 字节 | 请求刷新、应用、导入、导出或模板保存规则 |
| `Settings` | S → C | 576 字节固定前缀 + 最多 256 KiB 目录 | 广播全局规则、权限、修订号和编码后的注册表 |
| `BottlePose` | S → C | 160 字节 | 向附近观察者发送手持姿态/阶段与真实物品 ID |
| `SoundEvent` | S → C | 292 字节 | 空间音效位置、声道提示、音量和可选事件覆盖 |
| `Blast` | S → C | 24 字节 | 同维度 64 格内的单次爆炸表现 |
| `FireArea` | S → C | 36 字节头 + 最多 1536 字节 | 火区创建、更新、快照或移除，每格 6 字节 |
| `SmokeSnapshot` | S → C | 72 字节头 + 每块最多 512×24 字节 | 体素烟团分块权威快照 |
| `SmokeDelta` | S → C | 48 字节头 + 最多 64×24 字节 | 烟源移动或非源几何补丁 |
| `SmokeEvent` | S → C | 72 字节 | 射线/球体事件格式，当前运行时保留解析但未独立发流 |
| `SmokeRemove` | S → C | 24 字节 | 移除单烟团或整维清空 |
| `SmokeRequest` | C → S | 24 字节 | 请求单烟团快照或全集重同步 |
| `FlashSnapshot` | S → C | 120 字节 | M84 三通道状态、耳鸣和清场 |
| `FlashQuery` | C → S | 8 字节 | 客户端按会话查询当前闪光状态 |

所有多字节整数和浮点数按本机小端打包，枚举使用固定宽度整型。接收端拒绝越界状态、读出失败、未知枚举和非有限浮点。`Settings` 目录最大 `256 KiB`，超限或校验失败不替换上一份有效目录。

## 2. Hello 握手

`Hello` 固定 8 字节：

| 字节 | 字段 |
| --- | --- |
| 0–1 | ASCII `BT` |
| 2 | 应用层协议代际，固定为 `1`，不代表完整模组版本 |
| 3 | 操作：`0` 服务端问候，`1` 客户端确认 |
| 4–7 | 32 位无符号挑战序号（小端） |

服务端在玩家加入时生成非零序号并在超时窗口内等待确认。客户端只接受字节 2 为 `1` 的问候，先将序号暂存为待激活会话并回传相同序号，字节 3 置为 `1`。只有收到 `ClientJoinLevelEvent` 且客户端 tick 确认进入关卡后，待激活会话才提升为当前 `session`。开始加入、取消加入或退出关卡都会清空待激活会话和当前会话。完整版本一致性由通道名中的 `BT_VERSION` 约束。服务端只在序号匹配且该连接尚未确认时建立会话；之后的 `Request`、`Settings` 与展示包都必须与会话/连接匹配。错误序号、过期连接和重复确认不改变状态。

## 3. 动作输入

`Request::data` 12 字节：

| 字节 | 字段 | 说明 |
| --- | --- | --- |
| 0–3 | `session` | 当前挑战会话 |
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
rules              float[138]      // 552 字节
registryRevision   u32
catalogSize        u32             // <= 262144
catalog            u8[catalogSize]
```

`rules` 是 138 个规则浮点值（552 字节），旧 89 项顺序不变，新增 49 项追加在末尾。`permissions` 使用 `CanWrite=1`、`Local=2`、`Creative=4`。`result` 是 `State`、`Applied`、`Conflict`、`Denied`、`Invalid`、`Failed`、`Exported`、`TemplateSaved`。`catalog` 是以 `BTR1` 魔数开头的有界二进制目录，包含包信息、物品真实 ID/飞行 ID/名称、规则、默认值、物理 JSON、效果 JSON、声音映射和菜单字段。目录只编码规范字段，不允许绝对路径、密钥或未解析定义。

客户端仅在 `session` 与当前会话一致、`rules.error()` 为空且目录解码/校验通过时更新本机 `pack::view()`；旧 `registryRevision` 不覆盖更新版本。随后才更新面板显示。`Settings` 不改变客户端权威规则，独立服中它只告知客户端当前服务端状态。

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

- `Hello` 的序列号承载连接会话，动作号必须在会话内单调；重复、过期、跨会话包不得复活已结束动作或实体。
- `Settings` 的目录替换是原子的，旧的 `view()` 在解码和校验完成前继续可用；解码失败保留上一份目录。
- 投掷物的库存扣减、碰撞、伤害、引信和持续效果全部由权威端执行；`BottlePose`、`SoundEvent`、`FireArea` 只提供展示数据。
- 0.3.1 在原 75 个规则后追加 14 项，火区头增加两项。0.4.0 在旧 89 项之后追加 49 项规则，共 138 项。`Settings` 的线上固定前缀为 576 字节，依次为 16 字节标量、552 字节规则、4 字节目录修订和 4 字节目录长度，之后才追加有界目录。`sizeof(Settings::Data)` 含 `std::vector` 宿主布局，不是线上头长。`Change::Data` 为 692 字节定长结构。每版通道后缀随 `BT_VERSION` 变化，双端和客户端必须同版。
- 烟雾与闪光由权威端维护状态并发送快照/修订，客户端只算表现或读取只读查询。`GetBedrockThrowServerApi` 当前提供只读烟雾线段、闪光状态和感知查询，不提供通用注册、宿主托管或写入型接口。
- 多对局范围代次、投掷实体逐帧同步和完整宿主 SDK 仍在规划中；当前源码没有把这些规划包名当作已实现入口。相关演化以 [PROGRESS.md](PROGRESS.md) 和后续协议版本为准。

## 9. 爆炸与底面火

`bedrock_throw:blast/0.4.0` 是可选下行通道。依次传输会话 `u32`、维度 `i32`、三个 `f32` 坐标、环境 `u8`（0 地面、1 空中、2 水下）和三个置零的保留字节。无需发送逐帧数据。客户端只接收当前会话和维度的合法事件，按距离与本机偏好分层绘制。每刻最多 96 次发射，活动事件上限 64，等待队列上限 256。

`FireArea` 的 `face=0` 为方块底面。到达各格延迟后持续 `ceilingTicks` 刻，整个区域寿命优先。`ceilingLight` 取 0 或 1，客户端还要遵循本机光照开关。移除包的格数为零。

## 10. Smoke 同步（0.4.0）

烟雾包全部可选且不带独立模组依赖。`SmokeSnapshot`、`SmokeDelta`、`SmokeEvent`、`SmokeRemove` 由服务端发送给客户端，`SmokeRequest` 由客户端发回服务端。

- `SmokeSnapshot` 头 72 字节，每格 24 字节。单团最多 4096 格，使用 512 格分块，最多 8 块；`occlusionMilli` 取值 250–8000，`flags` 使用固定位定义。接收端按修订号和 chunk 元数据暂存，集齐全部块后才替换副本，缺块、重复块、未知标志位或元数据不一致按非法或缺口处理。
- `SmokeDelta` 头 48 字节，最多 64 格。`op=Source(0)` 表示跟随源坐标变化，`sourceChanged=1`，可带 0 至 64 格补丁。`op=Terrain(1)` 表示所有非源几何补丁，`sourceChanged=0` 且至少携带 1 格。当前权威运行时把地形变化、弹道挖洞和 M67 驱散统一编码为 `op=Terrain`。补丁超过 64 格时改发完整快照。
- `SmokeEvent` 头 72 字节，携带 `sourceKey`、`segmentKey`、起止点、半径、保持刻数和回填刻数，`Ray` 与 `Sphere` 使用同一校验边界。当前编码器和客户端解析保留该包，0.4.0 权威运行时尚未启用独立事件发流，已接受的挖洞或驱散通过 `SmokeDelta op=Terrain` 或完整快照下发。
- `SmokeRemove` 头 24 字节；`volumeId=0` 且 `reason=Resync` 表示整维清空。`SmokeRequest` 头 24 字节，只有匹配会话、维度和已加载烟团时才由服务端补发快照或集合清空。
- 客户端只在当前 `session`、`dimension` 内接受包，修订号必须是单调递增。缺口/非法包按烟团 12 刻、全集 20 刻节流请求重同步，溢出队列直接请求 `RequestAll`；迟到包不能拼接半张烟体。

`SnapshotHeader.flags` 为 `u8`，当前有效位如下。未列出的位视为非法，接收端拒绝整包。

| 位/掩码 | 名称 | 语义 |
| --- | --- | --- |
| `0x01` | `FollowSource` | 烟源跟随载体实体，坐标随权威修订更新 |
| `0x06` | `TintMask` | 右移 1 位得到 0–3 的四色索引 |
| `0x08` | `PvpHideName` | 该烟团参与玩家名牌遮挡 |
| `0x10` | `CustomParticle` | 该烟团由包自定义粒子接管表现 |

`PvpHideName` 与 `occlusionMilli` 都是逐烟团字段。`PvpHideName=0` 的烟团不遮挡名牌，也不能把另一个烟团的开关套到它上面。`CustomParticle=1` 时，权威端在烟团存活期间每 6 Tick 发送包声明的粒子名，客户端通用分层采样跳过该烟团，避免在自定义火焰或烟云上再叠一层通用白烟。该烟团的权威体素仍完整参与实际厚度、挖洞回填、弹道拦截和生物感知。自定义粒子资源缺失时只缺少视觉层，不会改变服务端遮挡，也不会回退成整团通用白烟。

教学包 `test:blue_smoke` 由 `effects.smoke.color` 生成并回写 `smoke_particle=test:blue_smoke_smoke`，编译后的固定爆点规则为 `smokeFollow=0`、`pvpHideName=1`、`tint=0`。它的权威快照标志应为 `0x18`，即 `PvpHideName(0x08) | CustomParticle(0x10)`，不包含 `FollowSource(0x01)`。

## 11. Flash 三通道同步（0.4.0）

`FlashSnapshot` 的 `Data` 固定 120 字节，包含 `serverTick:u64`、`session:u32`、`revision:u32`、`dimension:i32`、`flags:u32`、`tinnitusGain:f32`、三个 8 字节通道和 64 字节可选耳鸣事件。每通道为 `intensity:f32`、`holdMs:u16`、`recoverMs:u16`，三通道顺序固定为视觉、听觉、震荡。`flags` 仅允许 `ClearSnapshot=1`，清场包要求三通道全零、耳鸣增益为零且无自定义事件。

`FlashQuery` 的 `Data` 固定 8 字节，包含 `session:u32` 与已知 `revision:u32`。服务端校验当前玩家会话与维度后返回最新快照，或在状态不存在时返回 Clear。客户端使用本地单调时钟折算剩余时间，按会话/维度过滤并只接受严格递增修订号；旧包、重放包、跨会话包和死亡/重生/换维度前的状态全部丢弃。
