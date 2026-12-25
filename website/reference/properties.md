# 属性参考（真实数据）

本页的属性表在构建时自动解析 `src-common/config/Rules.h`，共 **141 项规则、8 个模块**。字段名称、默认值、范围、步长与源码保持一致，搜索框按显示名、JSON Key 与模块匹配。

表中列出框架初值。单个物品可以另设默认值，例如 `smokeFollow` 初值为 0（固定爆点），官方 M18 选择 1（跟随弹体）。`bounce` 和 `friction` 也随物品变化。见[物理和烟源示例](/reference/packs#弹跳与水阻)。

`smokeHeight` 的默认值为 5 格，半径 6 格与 4096 体素预算保持不变。烟雾以落点地形为底向上覆盖，烟顶随扩散和烟冠相位起伏。已有存档或包显式写入的 `3.5` 会保留为覆盖值，不随默认值更新改写；需要采用新高度时请在包内写 `5` 或在 Alt+B 重置该项。

`smokeActive` 默认 32。运行时按 `scopeId + dimension` 预留额度，取消或清场后归还。

`General` 页新增三个全局烟雾可见性开关：`smokeHidePlayers`（烟雾中隐藏玩家）、`smokeHideMobs`（烟雾中隐藏生物）、`smokeHideOutlines`（烟雾中隐藏轮廓），默认均为 `1`，只能由全局规则编辑，包不能覆盖。现有 `pvpHideName`（`Perception` 共享页、默认 `1`）继续控制烟外 PvP 名牌。隐藏只影响可见性与轮廓，不阻断穿烟攻击、伤害或弹道。

<PropertyTable />

## 模块归属

| 模块 | 用途 | 是否允许包覆盖 |
| --- | --- | --- |
| `General` | 全局启用、消耗、作用对象、世界保护、实例上限与烟雾可见性开关（`smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines`） | 禁止 |
| `M67` | `kind=frag` 的破片手榴弹属性 | 允许 |
| `M18` | `kind=smoke` 的烟雾弹属性 | 允许 |
| `M84` | `kind=flash` 的闪光震撼弹属性 | 允许 |
| `Molotov` | `kind=bottle` 的燃烧瓶属性 | 允许 |
| `Physics` | 可弹跳物品共用的反弹、摩擦和水阻 | 允许，首选写入 `physics` |
| `Perception` | 生物视觉/听觉权重、遮挡厚度、近战接触、记忆、恢复、类别缩放与 `pvpHideName` 烟外名牌开关（18 项） | 允许，所有 `kind` 共享 |
| `Debug` | 创造测试、轨迹/范围显示、测试保护、实际扣血提示 | 禁止 |

## 单位与步长约定

- 秒类规则在模拟边界按 20 Tick/秒换算；`step` 通常为 `.05` 或 `.1`，保证离散步进稳定。
- 距离、半径、强度、百分比与倍率各自在标题里标明单位；未标单位的权重以 `Rules.h` 关系约束为准。
- `curve` 是 0–2 的枚举：`0 线性`、`1 平方`、`2 固定`。
- `tint` 是 0–3 的枚举：`0 灰白`、`1 红色`、`2 绿色`、`3 紫色`。未指定烟色且 `smoke_particle` 为空时（例如普通 M18）可切换这些预设；配置 `effects.smoke.color` 或显式粒子后，`smoke_particle` 决定颜色，Alt+B 显示真实自定义/粒子色状态并锁定该预设行。
- `testShield` 只存在于当前连接快照，不写盘、不广播持久化。
- 纯本机画质、无障碍与展示选项保存在本机设置，不写入 `Rules` 或服务端公平规则。

## 跨字段约束

除单字段范围外，保存前还会检查：

- `minDamage <= maxDamage`。
- 开启近距离必杀时 `killRadius <= radius`。
- 烟雾 `grow + fade <= smokeLife`。
- `flashFullRadius <= flashRadius`，`flashConcussRadius <= flashRadius`。显式设置冲突的半径会导致校验失败。
- `back` 的步长为 1，支持 12、13 等任意整数百分比。
- 数值必须有限、在允许范围内并符合步长。六个 Physics 字段保留范围内的浮点值，0.01 仅是面板调整步长。

若输入框值无效，面板保留当前编辑状态并显示允许范围与步长；不会把非法值发送给服务器。
