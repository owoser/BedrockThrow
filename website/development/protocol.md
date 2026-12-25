# 协议与同步

BedrockThrow 使用 LeviLamina 自定义包通道，通道 ID 带 `bedrock_throw:` 前缀及 `/` + 完整版本后缀。不同版本不允许混用同一通道布局。0.4.0 开发版当前源码使用 `ProtocolGeneration=3`（12 字节 `Hello`）；版本号同为 `0.4.0` 的旧 gen=1（8 字节）与 gen=2（12 字节）包不能与当前 gen=3 包混搭，双端必须来自同一构建产物。本文依据当前源码整理，不代表已经完成实机验收；验证状态以仓库测试计划与记录为准。

## 包类型速览

| 通道 | 方向 | 核心内容 |
| --- | --- | --- |
| `hello/<version>` | 双向握手 | gen=3；S → C 为 Greeting/Confirm，C → S 为 Ack；每连接挑战、每 join 请求号与绑定会话确认 |
| `settings/<version>` | S → C | 会话、修订、权限、结果、全局规则、目录快照 |
| `change/<version>` | C → S | 会话、修订、操作、目标 `itemId`、规则草稿 |
| `action/<version>` | C → S | 会话、动作号、持有时长、槽位、Begin/Arm/Release/Cancel |
| `charge/<version>` | S → C | 蓄力分段与引信倒计时提示 |
| `bottle/<version>` | S → C | 手持动作/瓶口姿态与光源/动作同步 |
| `sound/<version>` | S → C | 序列化声音事件、听者会话过滤 |
| `fire/<version>` | S → C | 静态火区单元的增删改快照 |
| `blast/<version>` | S → C | 单次爆炸表现事件 |
| `smoke_snapshot/<version>` | S → C | 体素烟团分块权威快照，80 字节头 + 最多 200×20 字节块，尾部 `streamEpoch` |
| `smoke_delta/<version>` | S → C | 烟源移动、非源几何补丁或同刻折叠修订，56 字节头含 `streamEpoch` |
| `smoke_event/<version>` | S → C | 72 字节头含 `streamEpoch`；保留编解码与客户端应用路径，当前运行时不独立发流 |
| `smoke_remove/<version>` | S → C | 28 字节头含 `streamEpoch`；移除单烟团或整维清空 |
| `smoke_request/<version>` | C → S | 请求单烟团快照或全集重同步 |
| `flash_snapshot/<version>` | S → C | M84 三通道状态、耳鸣与清场 |
| `flash_query/<version>` | C → S | 客户端按会话查询当前闪光状态 |

更细的字段、长度与常量参考仓库 `docs/PROTOCOL.md`；实现异动时以当前 `src-common/protocol/` 头文件为准。

## 握手与会话

以下流程对本地内置服和独立服相同，不因本地连接跳过确认。

1. 客户端每次开始加入（`ClientStartJoinLevelEvent`）生成新的非零 `requestId`，重置确认窗口与当前视图，推进客户端 generation。取消加入、退出世界和重进都会清理旧待激活/活跃会话、来源和确认窗口，使旧会话不可用；有界的已退役 `source/serial` 记录阻止旧包复活。
2. 服务端在玩家加入时为连接分配非零挑战 `challenge`，发送 Greeting(`serial=challenge`, `requestId=0`)。内置服由 tick 为主机补注册；独立服为未完成 Ack 的连接保留 200 Tick 等待窗口。
3. 客户端只在当前 join 有 `requestId` 且收到 gen=3 Greeting 时，把挑战记录到有界确认窗口并立即回复 Ack(`requestId`, `serial=challenge`)；确认到达前每 500ms 重发当前窗口中的 Ack。
4. 服务端只接受已登记连接发来的 gen=3 Ack，要求 `requestId` 非零且 `serial` 等于该连接的挑战。首次有效 Ack 标记连接 ready，并由挑战号和请求号派生一个非零且不与其它 ready 连接重复的绑定会话号 `session`；Confirm 使用该**绑定会话号**填入 `serial`，并回传同一 `requestId`。重复 Ack 仅在至少 2 Tick 后重发 Confirm；不同请求号不能切换已绑定会话。
5. 客户端只接受当前 join 的 `requestId` 且当前确认窗口非空的 Confirm，并把**实际收到 Confirm 的网络来源**与 Confirm 中的绑定会话号记为待激活结果。Greeting 只用于回复 Ack，不绑定来源或会话。`localEqSource` 仅用于诊断，不参与放行，客户端也不比较本地网络标识与远端来源。
6. 只有已进入关卡（`ClientJoinLevelEvent`）且存在确认结果后，`session` 才变为活跃会话；确认早于进入关卡时在 `ClientJoinLevelEvent` 中激活，确认晚到时由客户端 tick 的 `promote` 激活。待激活期间不处理 `Settings`、姿态等活跃会话数据。
7. 独立服超过 200 Tick 未收到有效 Ack 会移除连接并断开；内置服不因该超时断开房主，但同样必须完成 gen=3 握手。
8. 握手或目录未完成时，客户端不显示 BedrockThrow 手持/飞行模型，也不取消左键，点击保持原版处理。只有活跃会话且选中可用投掷物时，才显示自定义模型、取消原版左键并发送动作；模型与左键按各自状态分离。

## Settings::Data

0.3.0 为目录同步扩展：

```cpp
struct Data {
    uint32_t session = 0, revision = 0, permissions = 0;
    Reply result = Reply::State;
    Rules rules;
    uint32_t registryRevision = 0;
    std::vector<char> catalog; // 有界二进制编码，上限 MaxCatalogBytes
};
```

- 客户端只在活跃会话且实际来源匹配时调用 `pack::receive(data)`；待激活会话的 Settings 被拒绝（日志常见 `pending_session_not_active`），不会写入目录。
- `pack::receive` 返回 `Published`、`Stale`、`Invalid` 或 `Incomplete`。只有 `Published` 才原子更新 `pack::view()`、规则、权限与面板；同会话较低 `registryRevision` 为 `Stale`，不覆盖当前视图，同修订可用于菜单回执；`Invalid`/`Incomplete` 保留上一份有效视图。
- 新会话激活时会先清空旧视图与目录同步状态，因此新会话即使 `registryRevision` 较低也可重新建立，不沿用上一会话目录。
- 若首份 Settings 早于会话激活或缺失目录，客户端在激活后通过 `Change(op=Refresh)` 自动补拉：约 500ms 后首次尝试，之后约每 2s 一次，最多 8 次，成功 `Published` 后停止。
- 初始/重置时双方使用相同字段顺序的 `Rules`（当前 141 项、564 字节）；`Settings` 线上固定前缀为 588 字节，`Change::Data` 为 704 字节。不同前端版本或协议构建不能混装。
- `Rules` 末尾包含 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines` 三个 `General` 全局开关，默认均为 1；`smokeActive` 默认 32，显式旧值保留。每次 `Settings`/`Change` 都携带完整规则数组，因此新增字段属于不兼容协议变更，由 gen=3 隔离旧构建。

## Change::Data 与编辑

0.3.0 在 `Change::Data` 末尾增加：

```cpp
char itemId[128]{};
```

- 空串：全局规则编辑/预设操作。
- 非空：只编辑该 `itemId` 对应的投掷物。
- `EditOp` 包括 `Refresh`、`Apply`、`Import`、`Export`、`Template`。
- 服务端必须重新检查：权限（`CanWrite`/本地/创造）、版本修订、字段范围与关系、物品是否存在、包是否允许覆盖该字段。
- `Reply`：`State`、`Applied`、`Conflict`、`Denied`、`Invalid`、`Failed`、`Exported`、`TemplateSaved`。客户端根据回执清理草稿、提示冲突或保留本地修改。

## 目录快照内容

`registry.json` 的公开 JSON 结构：

```json
{
  "format_version": 1,
  "packs": [
    {
      "id": "default",
      "name": "官方默认包",
      "version": "1.0.0",
      "authors": ["..."],
      "description": "...",
      "dependencies": {}
    }
  ],
  "items": [
    {
      "id": "bedrock_throw:m67_frag",
      "pack": "default",
      "name": "M67 破片手榴弹",
      "kind": "frag",
      "flight": "bedrock_throw:m67_flight",
      "rules": {},
      "defaults": {},
      "menu": { "visible": true, "order": 10, "fields": [] }
    }
  ],
  "warnings": []
}
```

运行时 `Catalog` 不保存无关本地绝对路径；`physics`、`effects`、`sounds` 按合同保留在条目中供扩展与诊断使用。

## 动作与冲突规则

- 输入包必须包含会话、动作号和序号；重复/过期包按冷却和状态丢弃。
- 客户端预测不是授权。服务端确认前，库存不扣、伤害不结算、引信不生效。
- 已进入提交或已启动引信的动作不能由普通 Cancel 撤回；只能按规则脱手或等待结束。
- 发送/接收都在游戏线程串行读取，网络线程只做有界解码并提交队列，避免跨线程引用游戏对象。
- 协议记录中不得出现任意伤害倍率、客户端选择的归属或超出配置范围的值。

## 握手失败排查与恢复

可在测试进程启动环境中设置 `BT_SMOKE_DEBUG=1`，并同时对照客户端 `BT input debug` 与服务端 `BT protocol` 日志。

1. **构建与握手日志**：客户端进入当前服务器后应先看到 `lifecycle kind=begin ... request=<非零>` 和 `BT protocol gen=3 server greeting 0.4.0`，随后 `greeting offer result=acked serial=<challenge> request=<同 join 请求>`；服务端应看到 `BT protocol gen=3 client acknowledged 0.4.0`。没有这些 gen=3 日志时，先核对两端是否为同一 0.4.0 构建，不能混用旧 gen=1 或 gen=2 包。
2. **Confirm 与激活**：客户端应出现 `greeting confirmation result=staged`（重复 Confirm 可为 `duplicate`；若当前来源更新了同一连接会话可能为 `renewed`），并随后出现非零 `promotion result=<session>`。`wrong_request`、`stale_request`、`wrong_source`、`retired`、`superseded` 不建立当前会话；不要复用旧会话或手动注入字段。
3. **目录同步**：激活后应有 `BT input debug settings result=true reason=published ... viewItems>0`。若日志先出现 `reason=pending_session_not_active`，这是等待激活时被拒绝的早到 Settings；激活后自动 `Change(op=Refresh)` 重试，可通过 `BT input debug resync` 核对次数。持续失败时检查 `stale_revision`、`invalid_catalog`、`incomplete_catalog`、`invalid_rules` 与宿主端包编译/资源。
4. **失败时的可见状态**：没有活跃会话或可用目录时，不显示自定义手持/飞行模型，左键保持原版，不触发模组投掷。日志显示 `session` 非零且 `viewItems>0` 而模型与左键仍相反时，才是需要记录 `BT input debug click result=... session=... viewItems=... holding=...` 继续排查的缺陷。
5. **恢复流程**：本地世界退出后重新进入，或独立服断开后重新连接，都会创建新的 `requestId` 并清理旧视图；独立服若已因 200 Tick Ack 超时断开，先把两端更新为同一构建再连接。

以上是源码与离线核对路径，不代表隔离实机已通过。

## 0.3.1 变更

两端通道后缀一同升级。原规则顺序保留，末尾追加 6 项物理、4 项烟雾、4 项底面火设置。`FireArea` 在操作码后附加两个 16 位字段 `ceilingTicks` 和 `ceilingLight`。`Blast` 是独立的可选下行事件。核对[消息长度和方向](/reference/protocol)后再调整字段。

## 0.4.0 数据层变更

0.4.0 将 `Rules` 从 89 个浮点数扩展到当前 141 个，旧 89 项顺序保持不变，新增字段全部追加。`Change::Data` 随规则数组增长到 704 字节。`Settings` 线上固定前缀为 588 字节，即 16 字节标量、564 字节规则、4 字节 `registryRevision` 和 4 字节目录长度，随后才追加目录，不能用 `sizeof(Settings::Data)` 作为线上头长。所有通道继续使用完整版本后缀，当前为 `/0.4.0` 且应用层代际为 gen=3。

Schema 7 的配置与规则迁移仍由权威端校验。旧 `blind`、`ringing` 在缺少新曲线字段时映射到 0.4.0 时序，`back` 默认改为 12%、步长 1。Schema 7 对显式半径冲突执行严格拒绝。

体素烟雾、三通道闪光、生物感知和内部 TaCZ 适配的专用同步包已定义在当前源码并列入上方消息表，支持能力与隔离实机验收状态以仓库测试计划、记录和共同规范为准；本文不宣称实机通过。

`SmokeDelta` 的 `op=Source(0)` 表示跟随源坐标变化，`sourceChanged=1`，可带 0 至 64 格补丁。`op=Terrain(1)` 当前承载所有非源几何补丁，包括地形变化、弹道挖洞和 M67 驱散，`sourceChanged=0` 且至少带 1 格。`SmokeEvent` 类型与客户端解析保留，但 0.4.0 权威运行时尚未独立发流，补丁超过 64 格时改发完整快照。

`SnapshotHeader.flags` 当前使用 `FollowSource=0x01`、`TintMask=0x06`、`PvpHideName=0x08` 和 `CustomParticle=0x10`。`CustomParticle=1` 时客户端通用分层采样跳过该烟团，由包粒子接管表现，避免叠加白烟，权威体素仍参与遮挡和感知。

四个下行烟雾头（Snapshot 80 字节、Delta 56 字节、Event 72 字节、Remove 28 字节）尾部均扩展 `uint32_t streamEpoch`。服务端按会话内维度或作用域换房递增代际，客户端 `StreamEpochGate` 拒绝低代际包，遇到高代际先清空烟雾副本与名牌目标再应用新流。Snapshot 单包上限为 80 + 200 × 20 = 4080 字节。

对局作用域由权威端 `bt::scope` 分配并通过 `GetBedrockThrowScopeApi` v1 查询，不在 `Input`/`Settings` 中让客户端自选：作用域 0 是默认世界，非零代次进程内唯一且销毁后不复用；烟雾、火区、闪光、弹道、粒子、声音与投掷上限按作用域隔离，跨作用域目标不可见且轮廓不可见。客户端渲染没有额外网络包，仍使用当前会话/维度/作用域管理的烟雾副本；每个标准烟团的核心样本独立于画质，超过 56 格细节采样范围仍保留基础烟。