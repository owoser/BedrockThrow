# 网络协议参考

协议实现依据 `src-common/protocol/` 头文件与当前 0.4.0 客户端/服务端握手实现；本节为面向扩展与排错的摘要。0.4.0 当前源码使用 gen=3 的 12 字节 `Hello`，同版本号的旧 gen=1（8 字节）与 gen=2（12 字节）包不能混搭，双端必须来自同一构建产物。本文说明当前源码合同，不代表已经通过隔离实机验收；验证状态以测试计划与记录为准。

## 消息总览

| 消息 | 方向 | 载荷要点 |
| --- | --- | --- |
| `Hello` | 双向 | gen=3、12 字节；Greeting/Ack/Confirm，每连接 `challenge`、每 join `requestId` 与绑定 `session` |
| `Settings` | S → C | session、revision、permissions、Reply、Rules、registryRevision、有界 Catalog |
| `Change` | C → S | session、revision、EditOp、Rules、itemId[128] |
| `Request` | C → S | 动作输入：session、action、held、slot、Begin/Arm/Release/Cancel |
| `ChargeHud` | S → C | 可选的蓄力分段与引信倒计时 |
| `BottlePose` | S → C | 投掷者、接收者会话、动作经过/锁定/持有、道具类型、准备/投出/取消状态 |
| `SoundEvent` | S → C | 会话、维度、声音枚举、位置、音量、音高 |
| `FireArea` | S → C | 会话、区域 ID、维度、原点、寿命、底面寿命和火光标志。36 字节头，每格 6 字节，移除时无格数据 |
| `Blast` | S → C | 可选 24 字节，包含会话、维度、爆心、地面/空中/水下类别及保留字节 |
| `SmokeSnapshot` | S → C | 体素烟团分块权威快照，80 字节头加最多 200×20 字节块（上限 4080 字节） |
| `SmokeDelta` | S → C | 56 字节头，尾部 `streamEpoch`；烟源移动、非源几何补丁或同刻折叠修订 |
| `SmokeEvent` | S → C | 72 字节头，尾部 `streamEpoch`；射线/球体事件格式；当前运行时只保留编解码与客户端应用路径 |
| `SmokeRemove` | S → C | 28 字节头，尾部 `streamEpoch`；移除单烟团或整维清空 |
| `SmokeRequest` | C → S | 请求单烟团快照或全集重同步 |
| `FlashSnapshot` | S → C | M84 三通道状态、耳鸣和清场，固定 120 字节 |
| `FlashQuery` | C → S | 客户端按会话查询当前闪光状态，固定 8 字节 |

0.4.0 数据层的 `Rules` 共 141 个浮点数（564 字节），`Settings` 的线上固定前缀为 588 字节，依次为 16 字节标量、564 字节规则、4 字节 `registryRevision` 和 4 字节目录长度，之后才追加有界目录。`sizeof(Settings::Data)` 含 `std::vector` 宿主布局，不是线上头长。`Change::Data` 为 704 字节定长结构。旧 89 项顺序保持不变，新增规则追加在末尾；末尾包含 `General` 全局开关 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines`（默认 1）。飞行载体由游戏同步，跟随烟源由权威端按载体更新。爆炸表现只下发一次，逐帧绘制由客户端完成。

> 0.4.0 的体素烟雾、三通道闪光、生物感知专用通道、Scope 分房与 `streamEpoch` 已进入当前源码与上表；Scope/可见性/烟雾换房为当前工作树新增，统一双端构建与隔离实机验收状态见仓库测试记录与共同规范，本节不把源码定义写成实机通过结论。

## 烟雾流代际与作用域

`SmokeSnapshot`、`SmokeDelta`、`SmokeEvent` 与 `SmokeRemove` 四个下行头尾部均携带 `uint32_t streamEpoch`。服务端在玩家同一会话内切换维度或对局作用域时递增代际（换会话从 1 开始，回绕跳过 0）；客户端 `StreamEpochGate` 丢弃低于当前代的迟到包，遇到更高代先清空烟雾副本和名牌目标再应用新流。作用域本身由权威端 `bt::scope` 维护（默认世界为 0，非零代次进程内唯一且销毁后不复用），不属于客户端可选网络字段；跨作用域的目标对观察者隐藏且轮廓不可见。客户端烟雾渲染在每个可见活跃烟团上保留独立于细节预算的确定性远距核心样本（每团 12–48 个，随占据体素规模缩放，避开眼前 1.45 格，近眼细节每刻至多 2 个），所有画质共享 56 格细节采样距离。

## 蓄力提示

`Begin.held` 选择蓄力提示。0 沿用原版动作栏，1 关闭，2 请求透明背景。其余操作的时长语义不变。新双端通过可选通道 `bedrock_throw:charge/0.4.0` 发送 12 字节的 `ChargeHud`，依次为 `session:u32`、`action:u32`、`filled:u16`（0–16）和 `fuseTicksLeft:u16`（0 隐藏计时）。首次达到阈值后每两刻更新，客户端只绘制本次动作的分段和剩余秒数。松键、取消、退出或超过 350 毫秒未更新时隐藏。力度和引信仍由权威端计算。旧服可能仍显示原版黑底，请同步更新两端。

## 打包与长度

- 固定包必须 `static_assert(std::is_trivially_copyable_v<Data>)`；字段顺序是协议。
- `Settings::Data` 的目录为动态长度，限制 `MaxCatalogBytes = 256 * 1024`；解析时拒绝超限、尾随字节与非法魔数。
- `FireArea` 等数组使用固定容量与显式计数，不能信任长度字段。
- 浮点需有限性检查；枚举需范围检查；ID 需长度与字符边界检查。
- 通道名带 `/BT_VERSION`，更新版本后旧包不会误入新处理器；版本号相同但 `ProtocolGeneration` 不同的 0.4.0 开发构建仍不兼容，不能混搭。

## 握手与兼容

当前 0.4.0 源码的 `Hello` 为 12 字节：`0–1` 为 `BT`，`2` 为 `ProtocolGeneration=3`，`3` 为操作码（`Greeting=0`、`Ack=1`、`Confirm=2`），`4–7` 为 `serial`，`8–11` 为 `requestId`，均为小端。`PacketVersion=1` 是 `PacketBase` 结构版本，不能替代应用层 gen=3；旧 0.4.0 gen=1（8 字节）与 gen=2（12 字节）包不能与当前构建混搭。

1. 客户端在每次 `ClientStartJoinLevelEvent` 生成非零 `requestId` 并推进 generation；取消加入、退出世界或重进会清理旧状态，有界的已退役 `source/serial` 记录阻止旧包复活。
2. 服务端为加入的连接分配非零 `challenge`，发送 Greeting(`serial=challenge`, `requestId=0`)。客户端只在当前 join 有请求且收到 gen=3 Greeting 时回 Ack(`requestId`, `serial=challenge`)，确认前每 500ms 重试；Greeting 不绑定来源或会话。
3. 服务端校验 Ack 来自已登记连接、请求号非零且 `serial` 等于该连接挑战。首次有效 Ack 派生不与其它 ready 连接冲突的非零绑定会话号，Confirm 的 `serial` 是该绑定会话号（不是 `challenge`），并回传同一 `requestId`；重复 Ack 按 2 Tick 间隔重发 Confirm，不切换已绑定会话。
4. 客户端只接受当前 join 请求且确认窗口非空的 Confirm，绑定**实际收到 Confirm 的网络来源**与绑定会话。`localEqSource` 仅作诊断，不参与放行。只有 `ClientJoinLevelEvent` 进入关卡且确认存在后，会话才激活（早到确认在进入关卡时激活，晚到确认由 tick `promote`）；待激活结果不接收活跃会话包。
5. 独立服超过 200 Tick 未完成 Ack 会移除连接并断开；内置服不因该超时断开房主，但仍要求完成 gen=3 握手。本地世界与独立服走同一条 Greeting/Ack/Confirm 路径。
6. 握手或目录未完成时，客户端隐藏 BedrockThrow 手持/飞行模型且不取消左键，点击保持原版；只有活跃会话且选中可用投掷物时才显示模型、取消原版左键并发送 `Request`。模型与左键状态必须分离。
7. 目录修订 `registryRevision` 在同一会话递增；同会话较低修订为 `Stale`，不覆盖当前视图。重连、退出或切换会话后旧会话/旧视图不得复用，新会话激活时先清空旧视图。

## 设置提交状态机

```text
客户端草稿 ──Apply/Import/Export/Template──► 服务端 Panel
     ▲                                           │
     │ ◄── State/Applied/Conflict/Denied ────────┘
     │     Invalid/Failed/Exported/TemplateSaved
     └─ 冲突：保留草稿并提示重新加载
```

- 单个物品提交把 ID 放进 `itemId[128]`；空串表示全局。
- 服务端在扣物/伤害之前仍要再次读取当前规则，不能使用旧动作请求中的客户端倍率。
- `testShield` 属于连接内测试状态，不持久化到世界，不向其他玩家传播。

## 客户端同步入口

客户端只在活跃会话且来源匹配时处理 `Settings`，待激活会话的包被拒绝，不写入目录。顺序如下（示意，以 `src-client/core/Client.cpp` 为准）：

```cpp
void handle(Settings::Data const& data, NetworkIdentifier const& source) {
    if (data.rules.error()) return;
    // activeOnly=true：只有活跃会话且实际来源匹配才执行回调
    lifecycle.applyPacket(data.session, source, [&] {
        if (viewSession != data.session) clearActiveView();
        auto status = pack::receive(data);
        if (status != pack::ReceiveStatus::Published) return;
        // 更新 rules、permissions、overlay、viewSession 与 catalogSync
    }, nullptr, true);
}
```

- `pack::receive` 返回 `Published`、`Stale`、`Invalid` 或 `Incomplete`；只有 `Published` 才更新规则、权限、面板与视图。同会话 `Stale`/`Invalid`/`Incomplete` 保留上一份有效视图；同修订可用于菜单回执。
- 新会话激活时先清空旧视图与目录同步状态；不同会话即使 `registryRevision` 较低也可重新发布。
- Settings 早于激活到达或被拒绝时，激活后通过 `Change(op=Refresh)` 自动补拉：约 500ms 首次、之后约每 2s、最多 8 次，成功发布后停止。`overlay::receive` 遇到修订冲突时仍不覆盖用户草稿。

## 握手失败排查与恢复

测试进程可设置环境变量 `BT_SMOKE_DEBUG=1` 输出客户端 `BT input debug` 日志，同时对照服务端 `BT protocol` 日志。

1. 确认客户端出现 `BT protocol gen=3 server greeting 0.4.0`、`lifecycle kind=begin ... request=<非零>` 与 `greeting offer result=acked serial=<challenge> request=<同请求>`；服务端出现 `BT protocol gen=3 client acknowledged 0.4.0`。若没有，先核对双端是否为同一 0.4.0 构建，旧 gen=1 或 gen=2 构建不能混搭。
2. 客户端应出现 `greeting confirmation result=staged`（重复包可为 `duplicate`，同名来源会话更新可为 `renewed`）和非零 `promotion result=<session>`。`wrong_request`、`stale_request`、`wrong_source`、`retired`、`superseded` 不建立当前会话。
3. 激活后应有 `BT input debug settings result=true reason=published ... viewItems>0`。`reason=pending_session_not_active` 是早到包被拒，激活后会自动 `resync`；持续为空时检查 `stale_revision`、`invalid_catalog`、`incomplete_catalog`、`invalid_rules` 与宿主包。
4. 恢复时不要伪造会话或注入字段。本地世界退出后重进、独立服断开后重连都会创建新的 `requestId` 并清理旧视图；独立服若已因 200 Tick Ack 超时断开，先更新双端为同一构建再连接。
5. 无活跃会话或可用目录时，不显示 BedrockThrow 手持/飞行模型且左键保持原版是预期失败隔离；若日志已有非零 `session` 和 `viewItems>0` 却仍模型/左键相反，附 `BT input debug click result=... session=... viewItems=... holding=...` 与完整握手链作为缺陷证据。

以上描述当前源码协议与离线核对路径，不代表隔离实机已经通过。

## 安全与资源边界

- 网络输入不直接指定伤害倍率、归属玩家或服务器范围。
- 目录同步保留 64 物品、256 字段、128 声音、256 KiB 等上限。
- 日志与异常路径不得泄露本机路径或秘密；包数据必须是不含本机信息的公共内容。
- 结束会话/退出世界时清空视图与缓存，防止跨会话复用借用指针。