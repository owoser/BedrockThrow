# 协议与同步

BedrockThrow 使用 LeviLamina 自定义包通道，通道 ID 带 `bedrock_throw:` 前缀及 `/` + 完整版本后缀。不同版本不允许混用同一通道布局。

## 包类型速览

| 通道 | 方向 | 核心内容 |
| --- | --- | --- |
| `hello/<version>` | 双向握手 | 模组标识、协议号、方向、会话序号 |
| `settings/<version>` | S → C | 会话、修订、权限、结果、全局规则、目录快照 |
| `change/<version>` | C → S | 会话、修订、操作、目标 `itemId`、规则草稿 |
| `action/<version>` | C → S | 会话、动作号、持有时长、槽位、Begin/Arm/Release/Cancel |
| `bottle/<version>` | S → C | 手持动作/瓶口姿态与光源/动作同步 |
| `sound/<version>` | S → C | 序列化声音事件、听者会话过滤 |
| `fire/<version>` | S → C | 静态火区单元的增删改快照 |
| `pose` / `spawn` / `state` | 运行协议 | 投掷与飞行实体的动作/实例同步 |

更细的逻辑消息与预留设计参考仓库 `docs/PROTOCOL.md`；实现异动时以当前 `src-common/protocol/` 头文件为准。

## 握手与会话

1. 客户端连接后等待有效握手应答；服务端只接受匹配协议号与完整版本的客户端。
2. 握手确认后分配或确认本次连接 `session_id`。重连、切维度或范围重置会使旧会话/旧范围快照失效。
3. 独立服超过 200 Tick 未收到有效应答可断开；内置服保持房主连接。
4. 所有需要玩家归属的操作都必须核验 `session`，不能只信任包里的动作号或实体 ID。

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

- `catalog` 只在非零时覆盖客户端视图；合法校验先检查 magic、长度、包/物品/警告/字段数量、浮点有限性与 JSON 大小。
- 客户端在 Settings 的会话校验通过后再调用 `pack::receive(data)`，然后交给 Overlay。
- `registryRevision` 单调递增；旧目录修订应被忽略。
- 初始/重置时双方使用相同字段顺序的 `Rules`；不同前端版本不能混装。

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

## 调试协议问题

1. 确认两端版本与 `PacketVersion` 同时更新。
2. 确认 `CustomPacketId` 后缀包含完整版本，避免旧包落到新处理器。
3. 检查会话号是否来自当前握手，而非硬编码/旧连接。
4. 对比服务端 `Panel::sync` 发出的 `revision` 与客户端本地版本。
5. 观察错误是否发生在“连接建立前”“世界中”“换维度/重连后”还是“清场中”，四类路径处理不同。

## 0.3.1 变更

两端通道后缀一同升级。原规则顺序保留，末尾追加 6 项物理、4 项烟雾、4 项底面火设置。`FireArea` 在操作码后附加两个 16 位字段 `ceilingTicks` 和 `ceilingLight`。`Blast` 是独立的可选下行事件。核对[消息长度和方向](/reference/protocol)后再调整字段。

## 0.4.0 数据层变更

0.4.0 将 `Rules` 从 89 个浮点数扩展到 138 个，旧 89 项顺序保持不变，新增字段全部追加。`Change::Data` 随规则数组增长到 692 字节。`Settings` 线上固定前缀为 576 字节，即 16 字节标量、552 字节规则、4 字节 `registryRevision` 和 4 字节目录长度，随后才追加目录，不能用 `sizeof(Settings::Data)` 作为线上头长。所有通道继续使用完整版本后缀，当前为 `/0.4.0`。

Schema 7 的配置与规则迁移仍由权威端校验。旧 `blind`、`ringing` 在缺少新曲线字段时映射到 0.4.0 时序，`back` 默认改为 12%、步长 1。Schema 7 对显式半径冲突执行严格拒绝。

体素烟雾、三通道闪光、生物感知和内部 TaCZ 适配的专用同步包仍在集成验证，不计入当前已交付消息表。相关接口与验证状态以共同规范和测试记录为准。

`SmokeDelta` 的 `op=Source(0)` 表示跟随源坐标变化，`sourceChanged=1`，可带 0 至 64 格补丁。`op=Terrain(1)` 当前承载所有非源几何补丁，包括地形变化、弹道挖洞和 M67 驱散，`sourceChanged=0` 且至少带 1 格。`SmokeEvent` 类型与客户端解析保留，但 0.4.0 权威运行时尚未独立发流，补丁超过 64 格时改发完整快照。

`SnapshotHeader.flags` 当前使用 `FollowSource=0x01`、`TintMask=0x06`、`PvpHideName=0x08` 和 `CustomParticle=0x10`。`CustomParticle=1` 时客户端通用分层采样跳过该烟团，由包粒子接管表现，避免叠加白烟，权威体素仍参与遮挡和感知。
