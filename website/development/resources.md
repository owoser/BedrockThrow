# 模型、贴图、动画与声音替换示例

本页以继承 `bedrock_throw:m18_smoke` 的 `test:blue_smoke` 为例，给出可以直接复制到 `packs/test/` 的完整输入结构。示例目标是钴蓝烟雾弹：自定义手持/飞行几何、物品图标与实体贴图、第一/第三人称动画以及烟雾声音。仓库自带的 `examples/packs/test` 只演示自定义图标/实体贴图、固定钴蓝烟色和合成配方，仍继承 M18 模型/动画；下面的模型、动画和声音文件是在其基础上进一步替换的示例。

::: tip 资源输入目录
先在 `packs/test/` 放入 `pack.json` 与 `data/test/throwables/blue_smoke.json`；可以直接复制仓库 `examples/packs/test/` 作为起点，再用本页资源覆盖它的 `display`。以下所有路径都相对于模组根目录 `mods/BedrockThrow/`。`.bbmodel` 是 Blockbench 源工程，编译器不会直接读取它；需要先把几何导出为 `assets/<命名空间>/models/*.geo.json`。
:::

## 1. 目录结构

```text
packs/test/
├─ pack.json
├─ data/test/throwables/blue_smoke.json
└─ assets/test/
   ├─ display/blue_smoke.json
   ├─ models/
   │  ├─ blue_smoke.geo.json
   │  └─ blue_smoke_flight.geo.json
   ├─ textures/
   │  ├─ items/blue_smoke.png
   │  └─ entity/blue_smoke.png
   ├─ animations/blue_smoke.animation.json
   └─ sounds/blue_smoke/
      ├─ equip.ogg
      ├─ throw.ogg
      ├─ vent.ogg
      └─ impact.ogg
```

## 2. display 声明（完整可复制）

`packs/test/assets/test/display/blue_smoke.json`：

```json
{
  "id": "test:blue_smoke",
  "extends": "bedrock_throw:m18_smoke",
  "icon": "test:icon/blue_smoke",
  "texture": "test:entity/blue_smoke",
  "model": {
    "held": "geometry.test.blue_smoke",
    "flight": "geometry.test.blue_smoke_flight"
  },
  "animation": {
    "profile": "test:blue_smoke"
  },
  "sounds": {
    "equip": "test.blue_smoke.equip",
    "throw": "test.blue_smoke.throw",
    "vent": "test.blue_smoke.vent",
    "impact": "test.blue_smoke.impact"
  }
}
```

`icon`、`texture`、`model`、`animation.profile` 与 `sounds` 都指向本包命名空间。不要写本机绝对路径，也不要把 `display` 写成未解析的字符串模板。

## 3. 模型文件

### 手持几何

`packs/test/assets/test/models/blue_smoke.geo.json`：

```json
{
  "format_version": "1.12.0",
  "minecraft:geometry": [
    {
      "description": {
        "identifier": "geometry.test.blue_smoke",
        "texture_width": 64,
        "texture_height": 64,
        "visible_bounds_width": 2,
        "visible_bounds_height": 2.5,
        "visible_bounds_offset": [0, 0.75, 0]
      },
      "bones": [
        {
          "name": "bt_grip",
          "pivot": [0, 0, 0],
          "binding": "query.item_slot_to_bone_name(context.item_slot)"
        },
        {
          "name": "body",
          "parent": "bt_grip",
          "pivot": [0, 4, 0],
          "cubes": [
            {
              "origin": [-3, 0, -3],
              "size": [6, 8, 6],
              "uv": [0, 0]
            }
          ]
        }
      ]
    }
  ]
}
```

### 飞行几何

`packs/test/assets/test/models/blue_smoke_flight.geo.json`：

```json
{
  "format_version": "1.12.0",
  "minecraft:geometry": [
    {
      "description": {
        "identifier": "geometry.test.blue_smoke_flight",
        "texture_width": 64,
        "texture_height": 64,
        "visible_bounds_width": 2,
        "visible_bounds_height": 2.5,
        "visible_bounds_offset": [0, 0.75, 0]
      },
      "bones": [
        {
          "name": "body",
          "pivot": [0, 0, 0],
          "cubes": [
            {
              "origin": [-3, 0, -3],
              "size": [6, 8, 6],
              "uv": [0, 0]
            }
          ]
        }
      ]
    }
  ]
}
```

- 两个几何的 `description.identifier` 必须分别与 `display.model.held`、`display.model.flight` 完全一致。
- 编译器会把输入文件复制到输出 `models/entity/test_blue_smoke.geo.json` 与 `test_blue_smoke_flight.geo.json`。
- 用完整模型替换时，可从安装归档的 `base/resource_pack/models/entity/`（源码仓库为 `resource_pack/models/entity/`）复制 `bedrock_throw_m18_smoke.geo.json` 和 `bedrock_throw_m18_flight.geo.json` 结构，再修改 `description.identifier`，不要把原内置 ID 留在新文件中。

## 4. 贴图与图标

准备两张 PNG：

| 输入路径 | 输出路径 | `display` 引用 | 建议尺寸 |
| --- | --- | --- | --- |
| `assets/test/textures/items/blue_smoke.png` | `textures/test/items/blue_smoke.png` | `test:icon/blue_smoke` | 64 × 64 RGBA |
| `assets/test/textures/entity/blue_smoke.png` | `textures/test/entity/blue_smoke.png` | `test:entity/blue_smoke` | 贴图集 64 × 64 或 128 × 128 |

图标会由编译器登记到 `textures/item_texture.json`，物品图集键为 `test_blue_smoke`；不需要手动改基础模板。实体贴图应沿用几何 UV 布局，钴蓝主体和浅蓝识别带须在图标与实体皮肤之间保持一致。

可以从官方模板复制后修改：

```powershell
$dst = 'packs/test/assets/test/textures'
$baseRp = if (Test-Path 'base/resource_pack') { 'base/resource_pack' } else { 'resource_pack' }
New-Item -ItemType Directory -Force "$dst/items", "$dst/entity" | Out-Null
Copy-Item "$baseRp/textures/items/bedrock_throw/m18_smoke.png" "$dst/items/blue_smoke.png"
Copy-Item "$baseRp/textures/entity/bedrock_throw/m18_smoke_default.png" "$dst/entity/blue_smoke.png"
```

随后在图像编辑器中重绘这两个文件。保留透明通道，并检查深浅背景、快捷栏小图与第三人称实体上的轮廓。

## 5. 第一/第三人称动作

`packs/test/assets/test/animations/blue_smoke.animation.json`：

```json
{
  "format_version": "1.8.0",
  "animations": {
    "animation.test.blue_smoke.first": {
      "loop": true,
      "animation_length": 1.6,
      "anim_time_update": "(v.bt_pose ?? 0.0)",
      "bones": {
        "bt_grip": {"rotation": [110.79, -36.86, 106.56], "position": [0.94, 27.1, -0.24], "scale": 0.515},
        "body": {
          "rotation": [0, "math.sin(q.anim_time * 180) * 1.5", "math.sin(q.anim_time * 360)"]
        }
      }
    },
    "animation.test.blue_smoke.third": {
      "loop": true,
      "animation_length": 1.6,
      "anim_time_update": "(v.bt_pose ?? 0.0)",
      "bones": {
        "bt_grip": {"rotation": {"0.0": [53, 0, 0], "0.22": [62, -38, 0], "0.31": [62, -38, 0], "0.5": [54, -12, 0], "0.65": [71, -5, 0], "1.52": [53, 0, 0]}, "position": [0, 18.75, -1.3], "scale": 0.395},
        "body": {
          "rotation": ["math.sin(q.anim_time * 180) * 1.5", 0, 0]
        }
      }
    },
    "animation.test.blue_smoke.air": {
      "loop": true,
      "animation_length": 1.0,
      "bones": {
        "body": {
          "rotation": [0, "q.anim_time * 360", 0]
        }
      }
    }
  }
}
```

- `display.animation.profile` 写 `test:blue_smoke`。
- 资源编译器按 profile 查找 `animation.test.blue_smoke.first`、`.third`，以及可选的 `.lever`、`.flicker` / `.movement`、`.air`。
- 第一人称使用 `.first`，第三人称使用 `.third`。有拉环/握片的道具可提供 `.lever`；需要飞行动画的类型可提供 `.air`。
- 动画中的骨骼名必须存在于对应几何中。手持示例的 `bt_grip` 绑定玩家手槽，沿用 M18 的双视角握点和动作时钟。子骨骼 `body` 只控制示例方块。飞行几何独立，不绑定手槽。若要保留完整拔销、拉环与握片动作，直接继承 M18 的几何和动作，或完整保留对应骨骼与轨道。

## 6. 声音替换

把音频文件（`.ogg`、`.wav`、`.fsb` 或 `.mp3`，下面以 OGG 为例）放到以下目录即可自动登记声音定义：

```text
packs/test/assets/test/sounds/blue_smoke/
├─ equip.ogg
├─ throw.ogg
├─ vent.ogg
└─ impact.ogg
```

编译器会输出到 `sounds/test/blue_smoke/*.ogg`，自动生成事件：

| 文件 | 生成事件 | `display.sounds` 键 |
| --- | --- | --- |
| `equip.ogg` | `test.blue_smoke.equip` | `equip` |
| `throw.ogg` | `test.blue_smoke.throw` | `throw` |
| `vent.ogg` | `test.blue_smoke.vent` | `vent` |
| `impact.ogg` | `test.blue_smoke.impact` | `impact` |

只需要替换其中一个声音时，可只放对应文件并在 `display.sounds` 中写该键。声音键也可使用 `stow`、`explosion`、`flash`、`tinnitus`、`glass`、`fire`、`spark`、`bounce` 等运行时别名；事件值必须最终存在于编译后的 `sound_definitions.json`。

如需以现有声音为起点：

```powershell
$snd = 'packs/test/assets/test/sounds/blue_smoke'
$baseRp = if (Test-Path 'base/resource_pack') { 'base/resource_pack' } else { 'resource_pack' }
New-Item -ItemType Directory -Force $snd | Out-Null
Copy-Item "$baseRp/sounds/bedrock_throw/draw_smoke.ogg" "$snd/equip.ogg"
Copy-Item "$baseRp/sounds/bedrock_throw/toss.ogg" "$snd/throw.ogg"
Copy-Item "$baseRp/sounds/bedrock_throw/vent.ogg" "$snd/vent.ogg"
Copy-Item "$baseRp/sounds/bedrock_throw/soft.ogg" "$snd/impact.ogg"
```

## 7. 只替换现有示例的贴图

如果只需要像仓库 `examples/packs/resource_override/` 那样覆盖已有物品的两个贴图，可以不改模型、动画或定义文件：

```text
packs/resource_override/
├─ pack.json
├─ assets/resource_override/textures/items/blue_alt.png
├─ assets/resource_override/textures/entity/blue_alt.png
└─ patches/blue_smoke.json
```

`patches/blue_smoke.json`：

```json
{
  "target": "test:blue_smoke",
  "replace": {
    "display.icon": "resource_override:icon/blue_alt",
    "display.texture": "resource_override:entity/blue_alt"
  }
}
```

`pack.json` 的 `type` 必须是 `"resource"`，依赖 `default` 与 `test`。资源包补丁只能写 `display.*`，不能修改 `rules`。

## 8. 编译检查与生效

```powershell
Set-Location .\mods\BedrockThrow
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-resource-check --json
```

检查手动输出目录（或 `cache/compiled`）中的：

1. `behavior_pack/items/test_blue_smoke.json` 与 `behavior_pack/entities/test_blue_smoke_flight.json` 存在。
2. `resource_pack/attachables/test_blue_smoke.json`、`resource_pack/entity/test_blue_smoke_flight.entity.json` 存在。
3. `resource_pack/models/entity/test_blue_smoke.geo.json` 与 `test_blue_smoke_flight.geo.json` 的几何 ID 正确。
4. `resource_pack/textures/item_texture.json` 有 `test_blue_smoke`，`textures/test/items/blue_smoke.png` 与 `textures/test/entity/blue_smoke.png` 存在。
5. `resource_pack/sounds/sound_definitions.json` 中包含 `test.blue_smoke.*`，`registry.json` 的 `display`、`sounds` 与 `smoke_particle` 已解析。由 `effects.smoke.color` 生成的粒子应引用 `textures/particle/bt_smoke_volume`，带淡入淡出和短寿命；显式 `smoke_particle` 则应原样指向自备粒子，不出现额外生成的 `<物品>_smoke` 覆盖文件。

生效方式取决于运行端：

- **客户端本地包**：关闭游戏，把包放到 `mods/BedrockThrow/packs/`，完全重启客户端。重进世界不够。
- **独立服**：只更新服务端 `mods/BedrockThrow/packs/` 并重启服务端。客户端保持同版核心，重新连接即可接收新资源，不需要手工复制这份包。