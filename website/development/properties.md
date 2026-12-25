# 属性与自动控件

BedrockThrow 只有一份规则字段源：`src-common/config/Rules.h`。UI、配置读写、同步和编译校验都从它取字段顺序、显示名、默认值、上下界与步长。

## 字段宏

每条字段定义大致形如：

```cpp
X(smokeRadius, M18, "烟雾半径（格）", 6, 1, 12, .5)
```

含义依次为：

| 位置 | 示例 | 说明 |
| --- | --- | --- |
| Key | `smokeRadius` | 代码与 JSON 规范键名 |
| Page / Module | `M18` | 归属模块或全局/调试页 |
| Title | `烟雾半径（格）` | 默认显示名称 |
| Initial | `6` | 默认值，也是无覆写时的重置值 |
| Min / Max | `1` / `12` | 允许范围 |
| Step | `.5` | 离散步长；`0–1 / 1` 自动识别为开关 |

`Rules::error()` 还负责跨字段约束，包括最小/最大伤害、必杀半径、烟雾扩散与消散总时长，以及 `flashFullRadius`、`flashConcussRadius` 不得大于 `flashRadius`。所有默认值与上下界都必须对齐各自的 `step`。

## kind 到模块

| `kind` | 属性模块 |
| --- | --- |
| `frag` | `M67` |
| `smoke` | `M18` |
| `flash` | `M84` |
| `bottle` | `Molotov` |
| 全部 `kind` | 共享 `Perception` 页，可同时出现在物品菜单中 |

通用规则、创造测试与 Debug 不显示在单个投掷物页，包也不能覆盖。当前 `General` 页包含 12 项既有全局项与 3 项烟雾可见性全局开关：`smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines`（默认 1），可在 Alt+B 通用设置调整，分别控制烟中玩家/生物实体与轮廓隐藏；现有 `pvpHideName` 留在共享 `Perception` 页控制烟外 PvP 名牌。`smokeActive` 默认 32、标签为“每作用域活跃烟团上限”，旧存档或旧包显式写入的 8 原样保留。M18 的历史 `selfSmoke` / `creativeSmoke` 仍保留在协议字段顺序中以兼容旧存档。纯本机画质、无障碍与展示参数由本机 UI 管理，不进入权威 `Rules`。

## menu.fields 与自动合并

`pack::MenuField` 提供：

```cpp
struct MenuField {
    std::string key;      // 规范化后的规则 Key
    std::string label;    // 覆盖显示名称
    std::string control;  // toggle / slider / number / select / color 等
    float min = 0, max = 0, step = 0;
};
```

UI 的 `editorFields(item)` 策略：

1. 先把 `item.fields` 声明的字段按声明顺序加入，使用作者的 label、control、range。
2. 再把该 `kind` 所属模块的其余适用字段补齐，确保每个模块属性都可编辑；`General`/`Debug` 只进入全局/调试页，不进入单物品页。
3. 过滤全局/Debug 字段和明确隐藏的 legacy 字段；不合法或重复 Key 在编译阶段先报错。
4. 控件类型由声明与实际范围推导：布尔形状 → 开关；离散小范围/curve/tint → 枚举；`number/input` → 数字输入；其余 → 滑条 + 数字输入。
5. 数字输入解析后校验有限性、范围和步长；兼容 `Ctrl+V` 粘贴数值与中英文搜索。
6. 未填写 `effects.smoke.color` 且未指定 `smoke_particle` 时，编译器将 `smoke_particle` 留空，M18 的 `tint` 行可在灰白、红、绿、紫之间切换。若包提供了 `effects.smoke.color`，资源编译器会生成彩色粒子并写回 `smoke_particle`；若显式指定已有粒子则直接使用该粒子。只要 `smoke_particle` 非空，运行时就不再读取预设烟色，面板显示“自定义色 #RRGGBB”与色块或“粒子定义色”，并锁定点击、右键重置和整项重置对该字段的修改。

## 新增或修改属性

不要只在 UI 加一列。按顺序做：

1. 在 `Rules.h` 的 `BT_FIELDS` 添加字段并分配模块。
2. 更新 `Rules::error()` 的关系约束（如需）。
3. 同步服务端/客户端读取该 Key 的逻辑与存档迁移。
4. 更新 `tools/btpack` 的规范化规则和允许豁免。
5. 更新测试与文档；`website/scripts/generate-data.mjs` 会自动把新字段写入本页表格。

## 真实属性查询

下面的表格在构建时直接读取当前仓库 `Rules.h`，不是手写副本。可以按名称、Key、模块或控件过滤：

<PropertyTable />