# Throw Pack 入门

Throw Pack 是 0.4.0 的内容扩展格式：一个目录或安全展开的 ZIP，根下是 `pack.json`、`data/`、`assets/` 与可选的 `patches/`。它既描述玩法规则，也描述资源和菜单展示。

## 目录结构

```text
packs/test/
├─ pack.json
├─ data/
│  └─ test/
│     └─ throwables/
│        └─ blue_smoke.json
├─ assets/
│  └─ test/
│     ├─ display/blue_smoke.json
│     ├─ models/
│     ├─ textures/
│     ├─ sounds/
│     ├─ animations/
│     ├─ lang/
│     └─ particles/
└─ patches/                 # 可选，覆盖目标定义
   └─ tweak.json
```

## pack.json

```json
{
  "format_version": 1,
  "id": "test",
  "name": "测试包",
  "version": "1.0.0",
  "authors": ["示例作者"],
  "description": "示例内容包",
  "type": "content",
  "requires": { "bedrock_throw": ">=0.4.0 <0.5.0" },
  "dependencies": { "default": "^1.1.0" }
}
```

- `id` 使用小写命名空间风格，如 `test`、`team_pack`；规范要求 `^[a-z][a-z0-9_]{0,31}$`。
- 官方 `default` 包使用 `bedrock_throw` 命名空间；其他包使用自己的 `id`。
- `type` 为 `content`、`patch` 或 `resource`。
- `requires` 声明宿主版本区间；`dependencies` 声明其他包。

## 一个最小物品

```json
{
  "id": "test:blue_smoke",
  "extends": "bedrock_throw:m18_smoke",
  "name": "蓝色烟雾弹",
  "kind": "smoke",
  "rules": {
    "smokeRadius": 6,
    "smokeLife": 18,
    "smokeVoxelSize": 0.5,
    "smokeHeight": 5,
    "smokeVoxels": 4096,
    "smokeActive": 8
  },
  "trigger": "impact",
  "effects": {
    "smoke": {
      "radius": 6,
      "duration": 18,
      "color": "#438AFF"
    }
  },
  "display": "test:blue_smoke",
  "menu": {
    "visible": true,
    "order": 10,
    "fields": [
      {
        "path": "effects.smoke.radius",
        "label": "半径",
        "control": "slider",
        "min": 1,
        "max": 12,
        "step": 0.5
      }
    ]
  }
}
```

继承定义只强制 `id` 与 `extends`。编译器会补齐名称、类型、规则默认值、飞行 ID、资源与菜单字段，禁止继承父 `id` 或父 `flight`。

`smokeHeight` 的默认值为 5 格，半径 6 格与 4096 体素预算保持不变。继承时省略该字段会采用 5 格，显式写入 `3.5` 的旧包或存档会保留自己的覆盖。烟雾以落点地面为底向上覆盖，烟顶随扩散和烟冠相位起伏。

`smokeActive` 的默认值当前为 **32（每作用域活跃烟团上限）**。上面的示例特意显式写了 `8`，用于保留与 `examples/packs/test` 一致的旧显式值；新包省略该项会得到 32，而已有存档、预设或包显式写入的 `8` 会原样保留。

### 烟色与预设

- `effects.smoke.color` **省略且未指定粒子**：编译器将 `smoke_particle` 留空，运行时按 `tint` 选择灰白/红/绿/紫，Alt+B 的烟色行可正常切换。
- 写上 `effects.smoke.color`：编译器生成 `<包命名空间>:<物品键>_smoke` 粒子并回写 `smoke_particle`，Alt+B 显示“自定义色 #RRGGBB”及色块，锁定 `tint` 预设。
- 在 `effects.smoke.particle` 或 `display.smoke_particle` 指定已有粒子：运行时直接使用该粒子，烟色行同样锁定并显示粒子定义状态。

因此复制上面的物品 JSON 时，删掉 `"color": "#438AFF"` 就能保留 M18 的预设切换；保留它则得到固定钴蓝烟色。

## kind 与模块字段

| `kind` | 基础规则页 | 典型触发 |
| --- | --- | --- |
| `frag` | M67 破片手榴弹 | `timer` |
| `smoke` | M18 烟雾弹 | `timer` / `impact` / `rest` |
| `flash` | M84 闪光震撼弹 | `timer` |
| `bottle` | 燃烧瓶 | `impact` |

0.4.0 的规范规则共 141 项。旧 89 项保持原顺序，新增字段涵盖 M18 体素尺寸、有效高度、体素预算、活跃烟团（默认 32，`smokeActive` 标题改为每作用域上限）、射线挖洞和穿行动作，M67 烟雾驱散，M84 满效与震荡半径、保持恢复时间、玻璃透射、烟雾衰减，18 项通用 `Perception` 感知参数（含 `pvpHideName`），以及 3 项 `General` 全局烟雾可见性开关 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines`（默认 1）。

`Perception` 是允许所有 `kind` 使用的共享物品页，其余模块仍按物品类别约束。编译器规范化后，`menu.fields[].key` 使用 `Rules.h` 中的规范 Key。包不能修改 `General` 全局规则（包含上述 3 项可见性开关）或 Debug 规则，也不能沿用父飞行实体 ID。实体/轮廓隐藏由权威端控制，现有 `pvpHideName` 继续控制烟外 PvP 名牌；隐藏不阻断穿烟攻击。

旧包若只写 `blind` 或 `ringing`，编译器会保留原字段并按旧总时长派生 0.4.0 曲线字段，同时给出 `W_LEGACY_RULE_MIGRATION` 警告。`back` 默认改为 12%，步长为 1，旧包或旧配置中已保存的百分比保持原值。

## 示例包与脚手架的区别

- 仓库的 `examples/packs/test/` 是完整示例：`test:blue_smoke` 为**钴蓝烟雾弹**，含自制钴蓝图标与实体贴图、`#438AFF` 固定烟色粒子、`M18 烟雾弹 + minecraft:blue_dye（蓝色染料）` 的无序合成配方，以及独立的 `test:blue_smoke_flight`。
- `btpack.exe create --root . --id test --from bedrock_throw:m18_smoke` 生成的是起步脚手架：只创建 `pack.json`、物品定义与 `display`，默认复用 M18 官方图标/贴图，**不生成配方，也不生成自定义图标或实体 PNG**。不要把它与 `examples/packs/test` 当成同一套资源；若仓库含示例，可直接复制 `examples/packs/test` 起步。

## 编译与验证

客户端和服务端发行归档的模组根目录都附带独立的 `btpack.exe`，无需安装 Python。进入该目录运行：

```powershell
Set-Location .\mods\BedrockThrow
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-check --json
.\btpack.exe build --pack .\packs\test --output .\test-pack.zip
```

`compile` 输出包含 `registry.json`、`behavior_pack/`、`resource_pack/`。手动输出目录不要覆盖 Host 保留的 `cache/preview` 或 `cache/compiled`；后两者由 `/bt packs validate` 与 `host::prepare()` 管理。

`behavior_pack/manifest.json` 与 `resource_pack/manifest.json` 在导出资源内容变化时会同步使用 16 位安全分段版本指纹，模块和跨包依赖版本也会同步。该指纹由编译器计算，不要手工修改。

`registry.json` 中的 `items` 是继承合并后的完整定义，并增加：

- `pack`：来源包 ID。
- `flight`：飞行实体 ID。
- `rules`：扁平化规范规则。
- `menu.fields`：规范化后的菜单字段。

## 安装、启用与生效

| 场景 | 操作 |
| --- | --- |
| 客户端本地存档使用包 | 放入客户端 `mods/BedrockThrow/packs/`，**完全重启客户端**；重进世界不够 |
| 本地包新增/删除/启用/停用/重新扫描 | 同样必须完全重启客户端 |
| 独立服分发包 | 只把包放入服务端 `mods/BedrockThrow/packs/` 并重启服务端；客户端保持同版核心，重新连接即可接收目录和资源 |
| 规则热重载 | 仅规则/菜单兼容更新且资源树未变时，管理员可使用 `/bt packs reload` |

独立服无需把 `test` 包或贴图复制到客户端。当前实测中，仅安装 `default` 的客户端连接包含服务端 `test` 的服务器后，可接收该包并正常投掷。`default` 是基线包，不能被禁用。

下一步请阅读[第一个 Throw Pack 教程](/development/tutorial-first-pack)、[资源替换完整示例](/development/resources)与[Throw Pack 清单参考](/reference/packs)。