# 网络协议参考

协议实现依据 `src-common/protocol/` 头文件；本节为面向扩展与排错的摘要。任何字段布局变化都必须让两端完整版本和 `PacketVersion` 保持一致。

## 消息总览

| 消息 | 方向 | 载荷要点 |
| --- | --- | --- |
| `Hello` | 双向 | 标识、协议号、方向、会话序号；8 字节基线 |
| `Settings` | S → C | session、revision、permissions、Reply、Rules、registryRevision、有界 Catalog |
| `Change` | C → S | session、revision、EditOp、Rules、itemId[128] |
| `BottlePose` | S → C | 投掷者、接收者会话、动作经过/锁定/持有、道具类型、准备/投出/取消状态 |
| `SoundEvent` | S → C | 会话、维度、声音枚举、位置、音量、音高 |
| `FireArea` | S → C | 会话、区域 ID、维度、原点、寿命、底面寿命和火光标志。36 字节头，每格 6 字节，移除时无格数据 |
| `Blast` | S → C | 可选 24 字节，包含会话、维度、爆心、地面/空中/水下类别及保留字节 |
| `Request` | C → S | 动作输入：session、action、held、slot、Begin/Arm/Release/Cancel |
| `ChargeHud` | S → C | 可选的蓄力分段与引信倒计时 |

0.4.0 数据层的 `Rules` 共 138 个浮点数，`Settings` 的线上固定前缀为 576 字节，依次为 16 字节标量、552 字节规则、4 字节 `registryRevision` 和 4 字节目录长度，之后才追加有界目录。`sizeof(Settings::Data)` 含 `std::vector` 宿主布局，不是线上头长。`Change::Data` 为 692 字节定长结构。旧 89 项顺序保持不变，新增规则追加在末尾。飞行载体由游戏同步，跟随烟源由权威端按载体更新。爆炸表现只下发一次，逐帧绘制由客户端完成。

> 0.4.0 的体素烟雾、三通道闪光和生物感知专用通道仍在开发与验证中，本页当前消息表不把它们计作已交付包。数据层字段已进入 `Rules` 同步，相关运行时能力需等集成验收后再补充。

## 蓄力提示

`Begin.held` 选择蓄力提示。0 沿用原版动作栏，1 关闭，2 请求透明背景。其余操作的时长语义不变。新双端通过可选通道 `bedrock_throw:charge/0.4.0` 发送 12 字节的 `ChargeHud`，依次为 `session:u32`、`action:u32`、`filled:u16`（0–16）和 `fuseTicksLeft:u16`（0 隐藏计时）。首次达到阈值后每两刻更新，客户端只绘制本次动作的分段和剩余秒数。松键、取消、退出或超过 350 毫秒未更新时隐藏。力度和引信仍由权威端计算。旧服可能仍显示原版黑底，请同步更新两端。

## 打包与长度

- 固定包必须 `static_assert(std::is_trivially_copyable_v<Data>)`；字段顺序是协议。
- `Settings::Data` 的目录为动态长度，限制 `MaxCatalogBytes = 256 * 1024`；解析时拒绝超限、尾随字节与非法魔数。
- `FireArea` 等数组使用固定容量与显式计数，不能信任长度字段。
- 浮点需有限性检查；枚举需范围检查；ID 需长度与字符边界检查。
- 通道名带 `/BT_VERSION`，更新版本后旧包不会误入新处理器。

## 握手与兼容

1. 客户端/服务端完整版本匹配，协议号匹配。
2. 失效、超时或拒绝状态停止进入玩法，不参与物品注册和动作处理。
3. 握手成功后按连接分配或确认会话；重连、清场、切维度失效旧的会话/范围缓存。
4. 目录修订 `registryRevision` 递增；旧目录回包忽略。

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

客户端 Settings 处理器建议顺序：

```cpp
void handle(Settings const& packet) {
    if (!packet.valid()) return;
    pack::receive(packet.data);   // 先更新注册表视图
    overlay::receive(packet.data); // 再驱动 UI 状态机
}
```

`pack::receive` 只在整个 `Settings::Data` 校验通过后生效；`overlay::receive` 遇到修订冲突时不覆盖用户草稿。

## 安全与资源边界

- 网络输入不直接指定伤害倍率、归属玩家或服务器范围。
- 目录同步保留 64 物品、256 字段、128 声音、256 KiB 等上限。
- 日志与异常路径不得泄露本机路径或秘密；包数据必须是不含本机信息的公共内容。
- 结束会话/退出世界时清空视图与缓存，防止跨会话复用借用指针。