# Throw Pack 清单参考

本页汇总 0.4.0 Throw Pack 的输入、输出与运行时结构。规则表、Schema 7 迁移和编译器已完成离线回归，运行时新能力与实机状态见[构建与测试](/development/testing)。字段较多时，优先从[入门](/guide/packs)和[教程](/development/tutorial-first-pack)开始。

## pack.json

| 字段 | 类型 | 必填 | 说明 |
| --- | --- | --- | --- |
| `format_version` | integer | 是 | 当前为 `1` |
| `id` | string | 是 | 小写包 ID，例如 `default`、`test` |
| `name` | string | 是 | 显示名称 |
| `version` | string | 是 | 包语义版本，例如 `1.0.0` |
| `authors` | string[] | 是 | 1–32 个作者名；不要写本机路径 |
| `description` | string | 否 | 包说明，最长 4096 字符 |
| `type` | enum | 是 | `content`、`patch`、`resource` |
| `requires` | object | 是 | 宿主版本范围；0.4.0 包使用 `{"bedrock_throw": ">=0.4.0 <0.5.0"}` |
| `dependencies` | object | 否 | 包间依赖，如 `{"default": "^1.1.0"}` |

官方 `default` 包使用命名空间 `bedrock_throw`；其他包默认用自己的 `id` 作为命名空间。

## 物品定义：`data/<ns>/throwables/<key>.json`

| 字段 | 说明 |
| --- | --- |
| `id` | 全局唯一 ID；自定义通常是 `<pack>:<key>` |
| `extends` | 可选父定义；继承时只需 `id` 与 `extends`，编译时合并其余字段 |
| `name` | 中文显示名称 |
| `kind` | `frag`、`smoke`、`flash`、`bottle` 之一 |
| `item` | 原版物品属性，如 `max_stack_size`、`creative_group` |
| `rules` | 141 项规范规则字段；允许当前 kind 模块与共享 `Perception` 页；`General` 全局开关由运行时规则页管理 |
| `trigger` | `timer`、`impact`、`rest` |
| `physics` | 速度、重力缩放、阻力、弹跳、摩擦等有限数值对象 |
| `effects` | `damage` / `explosion` / `smoke` / `flash` / `tinnitus` / `fire_area` / `status_effect` / `particle` / `sound` / `light` / `knockback` 等对象，可复合 |
| `display` | 解析后的显示描述，包含 `icon`、`model.held` / `model.flight`、`texture`、`animation.profile`、`sounds` 映射 |
| `menu` | `visible`、`order`、`fields` |

编译结果会为每个物品增加 `pack` 与 `flight`。`default` 四件保留历史飞行 ID；自定义默认生成 `<id>_flight`。

### 0.4.0 规则扩展与兼容

规范规则从 89 项扩展到 141 项，旧字段顺序不变，新字段全部追加在后面；其中末尾 3 项为 `General` 全局烟雾可见性开关。

| 模块 | 0.4.0 新增范围 |
| --- | --- |
| M18 | `smokeVoxelSize`、`smokeHeight`、`smokeVoxels`、`smokeActive`、`smokeCarve*` 射线挖洞、`smokeWalk*` 穿行扰动 |
| M67 | `dispelRadius`、`dispelStrength`、`dispelHold`、`dispelRefill` |
| M84 | `flashFullRadius`、`flashConcussRadius`、`blind*`、`deaf*`、`concuss*`、玻璃透射、烟雾视觉衰减、玩家与友军控制缩放 |
| Perception | 18 项共享感知规则（含 `pvpHideName` 烟外 PvP 名牌开关），供所有 `kind` 的物品菜单与包配置使用 |
| General（全局新增） | `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines`（默认 1）；全局权威开关，包不可覆盖，Alt+B 通用设置页可调 |

旧 `blind` 和 `ringing` 仍保留旧总时长语义。缺少新曲线字段时，编译器按旧值派生 `blindHold`/`blindFade` 与 `deafHold`/`deafRecover` 并产生 `W_LEGACY_RULE_MIGRATION` 警告。`back` 的默认值改为 12%、步长为 1，显式旧值继续保留。旧 Schema 1–6 若只有合法小 `flashRadius`，迁移会先收敛新半径默认值再校验，Schema 7 的显式冲突值直接拒绝。

M18 的 `smokeHeight` 默认值为 5 格，`smokeRadius` 6 格与 `smokeVoxels` 4096 体素预算保持不变。烟雾由落点地面向上覆盖，烟顶随扩散和烟冠相位起伏。旧存档、预设或第三方包已经显式写入的 `3.5` 会原样保留，不随默认值更新改写。`smokeActive` 已调整为默认 **32**（每作用域活跃烟团上限，原默认 8），旧包、预设或存档显式写入的 `8` 同样原样保留。

### 烟色与 `smoke_particle`

| 物品声明 | 编译器/运行时行为 | Alt+B 烟色行 |
| --- | --- | --- |
| 未写 `effects.smoke.color`，也未指定 `effects.smoke.particle` / `display.smoke_particle` | `smoke_particle` 保持空串，运行时按 `tint` 选择内置烟色；未指定颜色的 M18 属于此类 | 可切换灰白、红、绿、紫 |
| 写 `effects.smoke.color: "#438AFF"` | 生成 `<ns>:<key>_smoke` 彩色粒子并回写 `smoke_particle` | 显示“自定义色 #438AFF”和色块，锁定预设切换 |
| 指定 `effects.smoke.particle` 或 `display.smoke_particle` | 使用指定粒子，不读取 `tint` | 显示“粒子定义色”，锁定预设切换 |

`display` 输入和 `sound` 文件会在生成资源时解析并回写；普通注册表输出中的 `display`、`sounds`、`smoke_particle` 是编译后的真实值，不要只看原始作者文件。

### menu.fields

```json
{
  "key": "smokeRadius",
  "label": "半径",
  "control": "slider",
  "min": 1,
  "max": 12,
  "step": 0.5
}
```

- 规范化后使用 `key`（规范 Rule Key）；作者输入中的路径字段在编译阶段解析。
- 编译器为未填写的 `label`、`control`、`min`、`max`、`step` 补默认值。
- 规范控件为 `toggle`、`slider`、`number`、`choice`；作者可写 `switch`、`bool`、`range`、`input`、`select`、`color` 等别名，规范化时会转换为对应的规范值，UI 再按范围与枚举做回退推导。
- 关键约束：`step > 0`、`min <= max`、范围/步长有限；Key 必须属于该 `kind` 模块或共享 `Perception` 页。

## 目录与资源

| 路径 | 作用 |
| --- | --- |
| `data/<ns>/throwables/` | 物品与规则定义 |
| `data/<ns>/recipes/` | 配方等行为包数据 |
| `assets/<ns>/display/` | 解析后的显示描述，可 `extends` |
| `assets/<ns>/models/` | 模型几何 |
| `assets/<ns>/textures/` | 贴图、物品图标 |
| `assets/<ns>/animations/` | 动画与动画控制器 |
| `assets/<ns>/sounds/` | 声音定义与音频 |
| `assets/<ns>/particles/` | 粒子定义（含自动烟色生成） |
| `assets/<ns>/lang/` | 本地化 |
| `patches/*.json` | 对已有目标的深合并补丁 |

ZIP 包会被安全展开；拒绝越界路径与危险条目。绝对路径、秘密和个人数据不应进入公开资源。

## 补丁结构

```json
{
  "target": "test:blue_smoke",
  "replace": {
    "rules.smokeRadius": 5,
    "display.texture": "test:entity/blue_smoke_alt"
  }
}
```

`target` 指向已存在的定义；`replace` 执行深合并。资源补丁只允许修改 `display` 分支。通用全局和 Debug 规则禁止被包/补丁篡改。

## registry.json 输出（关键字段节选）

以下省略 `defaults` 与完整 `sounds` 映射；实际产物由资源编译器按输入资源回写。

```json
{
  "format_version": 1,
  "packs": [
    {
      "id": "test",
      "name": "测试包",
      "version": "1.0.0",
      "authors": ["示例作者"],
      "description": "...",
      "dependencies": { "default": "^1.0.0" }
    }
  ],
  "items": [
    {
      "id": "test:blue_smoke",
      "pack": "test",
      "name": "蓝色烟雾弹",
      "kind": "smoke",
      "flight": "test:blue_smoke_flight",
      "item": { "max_stack_size": 8, "creative_group": "equipment" },
      "trigger": "impact",
      "rules": { "smokeRadius": 6, "smokeLife": 18 },
      "physics": { "speed": 1 },
      "effects": { "smoke": { "radius": 6, "duration": 18, "color": "#438AFF" } },
      "smoke_particle": "test:blue_smoke_smoke",
      "display": {
        "icon": "test_blue_smoke",
        "model": { "held": "geometry.bedrock_throw.m18_smoke", "flight": "geometry.bedrock_throw.m18_flight" },
        "texture": "textures/test/entity/blue_smoke",
        "animation": { "profile": "smoke" }
      },
      "menu": {
        "visible": true,
        "order": 10,
        "fields": [
          { "key": "smokeRadius", "label": "半径", "control": "slider", "min": 1, "max": 12, "step": 0.5 }
        ]
      }
    }
  ],
  "warnings": []
}
```

实际输出保留原定义的物理、效果、声音和其他必要字段，并包含规范化后的 `menu.fields`。不得写入本地绝对路径。

## 编译器、版本指纹与产物

发行归档在模组根目录提供独立 `btpack.exe` 与 `btpack-LICENSE.txt`，作者不需要 Python。在模组根目录使用：

```powershell
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-check --json
.\btpack.exe inspect --root . --json
```

编译器将 `registry.json`、`behavior_pack/`、`resource_pack/` 写入指定输出目录。失败时返回非零并保留之前的完整结果。

### 安装与重启范围

| 使用位置 | 放置与生效 |
| --- | --- |
| 客户端本地存档 | 包放入客户端 `mods/BedrockThrow/packs/`，**完全退出并重启客户端**；新增、删除、启用/停用、重新扫描与资源替换都不能只靠重进世界生效 |
| 独立服分发 | 包只放入服务端 `mods/BedrockThrow/packs/` 并重启服务端；客户端保持同版核心并重新连接即可接收目录与资源，不需要安装同一份包 |

已实测仅安装 `default` 的客户端可接收服务端 `test` 并投掷。`default` 包是官方基线，不能被禁用。

### 内容版本指纹

基岩版清单的每个版本段都是单段 **16 位**整数（`0–65535`）。编译器在导出后对规范的 `behavior_pack/` 与 `resource_pack/` 载荷计算稳定摘要，并同步行为包与资源包的清单版本：

- 若导出内容与基础模板一致，版本保持当前基线 `[0, 4, 0]`。
- 若导出内容发生变化，取摘要前 32 位编码为三个安全段：
  `[0, 4 + (high16 % 65531), low16]`，其中 `high16` 与 `low16` 是 16 位片段，三段都严格位于 `0–65535`。
- 相同的版本列表会写入两个清单的 `header.version`、各 `modules[].version` 以及匹配对端 UUID 的 `dependencies[].version`。
- 指纹只描述导出的行为包/资源包内容；仅修改规则且导出资源未变化不会误改资源版本。不要手工编辑该版本号。
- 编译器缓存键包含编译器标签（当前 `btpack-compiler-v5`）、规范化输入、宿主版本与工具输入，不复用不相容版本缓存。

## 运行配置

`MOD/config/packs.json`：

```json
{
  "disabled": ["test"],
  "order": ["default", "test"]
}
```

`default` 始终启用且不能被停用。客户端本地包的 `disabled` / `order` 修改需**完全重启客户端**；独立服的配置修改需重启服务端，客户端重连接收结果。`order` 只影响优先级与展示顺序，不替代显式依赖校验。

## 资源与容量上限

| 项目 | 上限 / 约束 |
| --- | --- |
| 物品总数 | 64 |
| 规范规则 | 141 项，旧 89 项顺序不变；含 3 项 `General` 全局烟雾可见性开关 |
| 目录/包数量 | 64（运行时快照） |
| 物品菜单字段 | 256 |
| 物品声音映射 | 128 |
| Settings 目录快照 | 256 KiB（`MaxCatalogBytes`） |
| 字符串长度 | 物品/飞行/包 ID 最长 127；显示名 128；规则 Key 64 |
| JSON 数值 | 必须有限且处于允许范围，禁止 NaN/Infinity |

以上运行时上限与编译期规范化共同构成安全边界；超出时应得到诊断并失败，而不是截断或静默忽略。

## 示例包 `test` 与脚手架

仓库 `examples/packs/test` 是完整的钴蓝烟雾弹示例：自制图标和实体贴图、固定 `#438AFF` 烟雾粒子，以及 `bedrock_throw:m18_smoke + minecraft:blue_dye` 合成 `test:blue_smoke` 的配方。`btpack.exe create` 生成的是复用 M18 官方贴图的骨架，不含这两张 PNG 和配方。可复制资源替换格式见[资源替换完整示例](/development/resources)。

## 燃烧瓶的移动光与吹灭声

在继承 `bedrock_throw:molotov` 的物品定义中可以覆盖以下片段。数值是 0–15 的整数。

```json
{
  "effects": {
    "light": { "low": 10, "level": 15, "flight": 15 }
  }
}
```

- `low` 从打火机出火开始生效，`level` 用于瓶口点燃后，`flight` 用于飞行。设 `"light": false` 关闭移动光。修改亮度后重编包并重新进世界验证。
- 显示时钟达到 0.25 和 0.365 时分别进入两档。收回动画进度到 0.59 时熄灯。客户端按当前维度合并临时光源，同格取较亮者，不会在服务端放置光源。地面火区沿用火焰与爆炸页的亮度设置。
- 在显示定义的 `sounds` 添加 `blow` 即可覆盖收回时的真人吹气声。它与打火机 `strike`、火星 `spark` 和地面熄火 `out` 分开。音频文件与路径规则见 [自定义资源](../development/resources.md)。

## 弹跳与水阻

0.4.0 新字段要求宿主下限 `>=0.4.0`。下表的值放入物品的 `physics` 对象。已有包里的重力、空气阻力和速度仍生效。若 `rules` 中也写了同名物理参数，以 `physics` 为准。Alt+B 给可弹跳的非瓶类物品显示这些选项，碰撞触发的物品不显示这一组。

| 字段 | 默认值 | 范围及含义 |
| --- | --- | --- |
| `bounce` | M67 / M18 / M84 为 0.24 / 0.12 / 0.18 | 0–2，法向反弹系数 |
| `friction` | 0.38 / 0.48 / 0.42 | 0–1，切向速度损失 |
| `waterDrag` | 0.35 | 0–1，入水和水中步进时削弱水平与上升速度 |
| `waterBounce` | 0 | 0–2，水中碰撞单独取值。默认碰底不弹起 |
| `materialResponse` | 1 | 0–2，0 关闭材质差异。软地面吸收更多能量，冰面更滑 |
| `bounceDecay` | 0.65 | 0–1，每次有效反弹后保留的回弹倍率，0 表示只弹一次 |

水中下沉每刻至多 0.085 格。旧包的浮点系数在范围内可以保留，例如 0.2175。燃烧瓶仍走撞击破碎和入水熄灭。

## 烟源和罐体

以下是 `kind=smoke` 物品的局部定义。合并到原有 `effects` 时保留其他模块。

```json
{
  "effects": {
    "smoke": {
      "releaseMode": "follow_projectile",
      "emitter": true,
      "retainModel": true,
      "residualTime": 3
    },
    "particle": true
  }
}
```

- `trigger` 选择何时启动。`releaseMode` 选择启动后从哪里放烟。`fixed` 在触发点持续冒烟并移除罐体。`follow_projectile` 让烟源随飞行和滚动的罐体移动，旧烟团原地消散。失去载体后使用最后位置。
- `emitter` 控制跟随模式的小股喷口烟流，依赖粒子开关。`retainModel` 决定烟尽后是否短暂留下空罐。`residualTime` 取 0–15 秒，步长 0.5 秒，额外停留不延长烟区。
- 菜单对应 `smokeFollow`、`smokeEmitter`、`smokeRetain` 和 `smokeResidual`。普通烟色和显式颜色的规则不变。未声明释放模式且直接继承官方 M18 的旧包保持固定爆点。

## 底面火与爆炸

在燃烧瓶的 `effects.fire_area` 对象内设置以下四项。底面火按相邻的下表面扩散，缺少支撑处不悬挂。每格计时从该格点燃开始，整个火区结束时一起清场。

```json
{ "ceilingFire": true, "ceilingRadius": 2, "ceilingLife": 4, "ceilingLight": true }
```

半径范围为 0–4 格，0 只保留命中格。持续时间为 0.5–45 秒，实际不超过 `burnLife`。`ceilingLight` 还受客户端本机光照偏好限制。滴落、墙面流火以及点燃方块各自独立。

破片弹使用 `effects.particle: true` 时，默认显示地面、空中或水下的爆炸。自定义 `particle` 或 `explosion.particle` 优先，避免两套爆心重叠。水下在原地发出气泡，向上最多检查四格连续水体，遇到敞开的水面时才在水面显示飞溅。客户端表现不增加伤害、击退或方块破坏。
