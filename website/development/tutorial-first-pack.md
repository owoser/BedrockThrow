# 第一个 Throw Pack：蓝色烟雾弹

本教程可从空目录开始，也可直接使用解压后的 `BedrockThrow-developer-v0.4.0.zip`，制作一个继承 M18 烟雾弹、带自定义烟色和半径属性的测试包。命令示例假设当前目录是含 `btpack.exe` 的工作根（开发者包解压目录或其他同结构目录）；独立工具不需要 Python。

解压开发者包后，根目录包含 `btpack.exe`、`快速开始.txt`、`schemas/` 和 `examples/packs/`。`快速开始.txt` 给出从创建到打包的短流程，字段定义在 `schemas/`，三份完整示例位于 `examples/packs/`，其中 `examples` 是它们的工作根。可直接在解压目录运行：

```powershell
.\btpack.exe validate .\examples --json
.\btpack.exe compile --root .\examples --output .\out-examples
```

`快速开始.txt` 中的 `create --root . --id demo` 会在包根生成 `packs/demo` 脚手架。`demo` 与教程的 `test` 是不同包 ID，可以同时使用。真正不能重复安装的是同一 ID 的两份内容，例如本教程 `create --id test` 生成的脚手架与 `examples/packs/test` 完整示例，或同一个包的展开目录与 ZIP。

::: tip 完整示例与脚手架不同
仓库的 `examples/packs/test/` 是完整演示包：`test:blue_smoke` 为**钴蓝烟雾弹**，含自制图标/实体贴图、固定钴蓝烟色粒子，以及 `M18 烟雾弹 + 蓝色染料（minecraft:blue_dye）` 的无序合成配方。`btpack.exe create` 只生成脚手架，默认复用 M18 官方贴图，不生成配方和自定义 PNG。
:::

## 1. 创建脚手架

```powershell
.\btpack.exe create --root . --id test --name "测试投掷包" --from bedrock_throw:m18_smoke
```

若 `packs/test` 已存在，命令会拒绝覆盖。确认要重建时才使用 `--force`，且先备份手工修改。此命令生成的是三文件脚手架：`pack.json`、`data/test/throwables/blue_smoke.json` 与 `assets/test/display/blue_smoke.json`。它复用 M18 官方贴图，没有配方与自定义 PNG；要直接查看完整钴蓝示例，可复制仓库的 `examples/packs/test/` 到测试模组根目录的 `packs/test/`。

生成目录大致如下：

```text
packs/test/
├─ pack.json
├─ data/test/throwables/blue_smoke.json
└─ assets/test/display/blue_smoke.json
```

## 2. 检查包清单

`pack.json` 声明包身份与宿主版本范围：

```json
{
  "format_version": 1,
  "id": "test",
  "name": "测试投掷包",
  "version": "1.0.0",
  "authors": ["BedrockThrow"],
  "type": "content",
  "requires": { "bedrock_throw": ">=0.4.0 <0.5.0" },
  "dependencies": { "default": "^1.1.0" }
}
```

- `id` 决定默认命名空间。若使用 `test`，所有内容 ID 应以 `test:` 开头。
- `requires` 不匹配时不应静默降级；更新宿主或调整范围后重编译。

## 3. 编写物品定义

编辑 `packs/test/data/test/throwables/blue_smoke.json`。继承定义通常只需要身份和差异：

```json
{
  "id": "test:blue_smoke",
  "extends": "bedrock_throw:m18_smoke",
  "name": "蓝色烟雾弹",
  "kind": "smoke",
  "item": {
    "max_stack_size": 8,
    "creative_group": "equipment"
  },
  "rules": {
    "smokeRadius": 6,
    "smokeLife": 18,
    "smokeVoxelSize": 0.5,
    "smokeHeight": 5,
    "smokeVoxels": 4096,
    "smokeActive": 8,
    "smokeCarveRadius": 0.5,
    "perceptionThickness": 1.0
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

### 烟色是保留还是自定义？

上面的 `effects.smoke.color: "#438AFF"` 会让编译器生成固定彩色粒子并锁定 Alt+B 的烟色预设，面板显示“自定义色 #438AFF”与色块。如果删除 `color` 且不指定 `smoke_particle`，M18 的 `tint` 仍可在灰白、红、绿、紫之间切换。两种方式都合法，按你要的是固定钴蓝还是可调预设选择。

生成的固定色烟雾复用内置多峰烟的 `textures/particle/bt_smoke_volume` 柔边图，不再套用旧的 `smoke_white`/`bt_soft` 模板。权威端每 6 刻才取样发射一次，所以默认生成效果在每次取样位置用 0.9 格半径散布 8 个烟团，衔接到下一批；寿命为 0.46 秒并使用淡入淡出，既维持覆盖，也会在默认 0.6 秒挖洞保持期结束前退场，避免长寿命粒子把弹孔封住。

如果显式写了 `effects.smoke.particle` 或 `display.smoke_particle`，编译器只校验并回写该粒子 ID，不生成固定色烟雾，也不覆盖自备粒子的发射节奏、寿命和透明曲线；`effects.smoke.color` 不会改写显式粒子。

### 烟雾高度怎么选？

`smokeHeight` 的默认值为 5 格，烟体以落点地面为底向上覆盖，烟顶随扩散和烟冠相位起伏。半径 6 格与 4096 体素预算保持不变。继承时可以省略该字段沿用 5 格，也可以显式写入 `3.5` 保留旧包高度。旧存档中已经显式保存的 `3.5` 同样保留，不会因默认值更新被覆盖。

`smokeActive` 的默认值当前为每作用域 **32**（标签“每作用域活跃烟团上限”）。本例保留 `"smokeActive": 8` 以展示旧显式值不会被默认值改写；新包省略该字段会使用 32。全局开关 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines`（默认 1）属于 `General` 页，包不能覆盖；现有 `pvpHideName` 控制烟外 PvP 名牌，隐藏不阻断穿烟攻击。

### 为什么不要写 `flight`？

编译器会为自定义定义生成独立飞行 ID（`test:blue_smoke_flight`），并确保它不与父定义或内置四件冲突。只有内置四件保留历史飞行 ID。

### 为什么不能覆盖全局规则？

`rules` 允许当前 `kind` 模块字段与共享的 `Perception` 页字段。通用全局、Debug 与测试保护字段由权威端设置控制，包规则会拒绝篡改。0.4.0 新包使用宿主范围 `>=0.4.0 <0.5.0`，旧范围不会被静默提升为新语义。

## 4. 声明显示与资源

脚手架会生成 `assets/test/display/blue_smoke.json`。默认复用 M18 的图标、贴图与动画 profile，只把显示目标解析为 `test:blue_smoke`：

```json
{
  "id": "test:blue_smoke",
  "extends": "bedrock_throw:m18_smoke",
  "icon": "bedrock_throw:icon/m18_smoke",
  "texture": "bedrock_throw:entity/m18_smoke"
}
```

若你提供自己的模型、贴图、动画或声音，可覆盖 `icon`、`texture`、`model.held` / `model.flight`、`animation.profile` 与 `sounds`。完整的可复制文件路径、几何 JSON、动画 ID、贴图命名和 OGG 声音映射见[资源替换完整示例](/development/resources)。所有文件放在 `assets/test/` 对应子目录；不要写本机绝对路径。

如果要替换现成定义而不复制整套物品，使用补丁包并在 `patches/*.json` 写 `target` 与 `replace`，详见[覆盖与优先级](/reference/overrides)。

## 5. 验证与编译

```powershell
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-tutorial --json
```

检查输出的 `registry.json`：

- `packs` 中有 `test`，`items` 中存在 `test:blue_smoke`；
- `pack` 为 `test`，`flight` 为 `test:blue_smoke_flight`；
- `rules` 与规范化后的 `menu.fields` 存在；
- `warnings` 为空，或至少理解每条警告。

## 6. 在 Alt+B 中看到它

手动 `compile` 输出仅用于检查。实际生效位置取决于运行方式：

- **客户端本地存档**：把包放入客户端 `mods/BedrockThrow/packs/`，然后**完全退出并重启客户端**。只退出存档再重进世界不会重新运行客户端 `host::prepare()`，因此不会应用新增、启停、扫描或资源变更。
- **独立服**：只把包放入服务端 `mods/BedrockThrow/packs/` 并重启服务端。客户端保持同版核心并重新连接即可接收目录与资源，不需要把 `test` 复制到客户端；仅安装默认包的客户端也能接收服务端 `test` 并投掷。
- 仅规则/菜单兼容更新且资源树未变时，管理员可使用 `/bt packs validate` 查看预览，再用 `/bt packs reload` 热重载规则。模型、贴图、动画、声音、粒子或物品集合变化会被 `sameResources()` 拒绝热重载。

生效后：

1. 进入世界按 `Alt+B`。
2. 左侧搜索 `blue`、`蓝色` 或 `test`，应看到烟雾弹条目。
3. 打开物品页，确认“半径”标签和 `1–12 / 0.5` 滑条来自定义。
4. 拖动滑条并点击“应用并保存”，确认状态栏显示已同步。
5. 退出后再次打开，值应保持；修改冲突时应看到重新加载提示。
6. 替换贴图/模型后按相应进程方式重启或重连，确认输出中的 `display`、`sounds` 和自定义资源生效。

## 下一步

- 添加自己的贴图与模型：[模型与动画工作流](/development/models)。
- 用补丁覆盖已有定义：[覆盖与优先级](/reference/overrides)。
- 了解编译与资源生成内部：[架构与生命周期](/development/architecture)。

## 对照实验：固定爆点和跟随弹体

完整示例 `test:blue_smoke` 故意省略释放模式，沿用旧包的固定爆点。先单独装它，与官方 M18 对比。想让蓝烟也边滚边喷，可在它的 `effects.smoke` 内添加 `"releaseMode": "follow_projectile"` 并保留原来的 `color`。若希望在空中提前开始喷烟，另将 `trigger` 改为 `"timer"` 并检查 `smokeFuse`。两种修改相互独立。示例清单已经要求 `>=0.4.0 <0.5.0`，修改后直接校验并编译即可。

编译后查 `registry.json` 中该物品的 `rules.smokeFollow` 是否为 1。已保存过该物品的世界还需要在 Alt+B 核对当前生效值。更多设置见[烟源和罐体](/reference/packs#烟源和罐体)。
