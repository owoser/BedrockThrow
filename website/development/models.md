# 模型与动画工作流

本页面向需要制作新投掷物或修改内置四件外观的作者。完整建模原则与项目工具见公开的[美术、动画与资源包规范](https://github.com/owoser/BedrockThrow/blob/main/docs/MODELING.md)。

## 资源与命名边界

Throw Pack 资源放在自己的命名空间：

```text
assets/<namespace>/
├─ display/<key>.json
├─ models/
├─ textures/
├─ animations/
├─ sounds/
├─ particles/
└─ lang/
```

- 官方四件沿用 `bedrock_throw` 与 `Kind` 对应的基础资源；其他包使用自己的包 ID。
- 自定义部件使用自己的资源 ID，不覆盖父包文件。
- 显示的 `display` 描述支持 `extends`；可继承父模型与动画 profile，再覆写 `icon`、`texture` 或动画项。
- 资源生成阶段会按 `effects.smoke.particle`、`display.smoke_particle`、`effects.smoke.color` 的优先级解析或生成 `smoke_particle`，并回写 `sounds` 映射。不要手工依赖未生成的内部文件名，也不要把旧单段 `smoke_white/red/green/purple` 当作标准形态模板。

### display 描述示例

以下引用均由资源编译器实际解析。`model` 使用几何 JSON 中的 `description.identifier`，`animation.profile` 会匹配 `animation.test.blue_smoke.*` 片段：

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

| 输入位置（`packs/test/assets/test/` 下） | 手动输出目录中的结果 | `display` / 资源标识 |
| --- | --- | --- |
| `models/blue_smoke.geo.json` | `resource_pack/models/entity/test_blue_smoke.geo.json` | 几何 ID `geometry.test.blue_smoke` |
| `models/blue_smoke_flight.geo.json` | `resource_pack/models/entity/test_blue_smoke_flight.geo.json` | 几何 ID `geometry.test.blue_smoke_flight` |
| `textures/items/blue_smoke.png` | `resource_pack/textures/test/items/blue_smoke.png` | `icon: test:icon/blue_smoke` |
| `textures/entity/blue_smoke.png` | `resource_pack/textures/test/entity/blue_smoke.png` | `texture: test:entity/blue_smoke` |
| `animations/blue_smoke.animation.json` | `resource_pack/animations/test_blue_smoke.animation.json` | `profile: test:blue_smoke` |
| `sounds/blue_smoke/vent.ogg` | `resource_pack/sounds/test/blue_smoke/vent.ogg` | 自动事件 `test.blue_smoke.vent` |

完整可复制的几何、图标/贴图、动画和声音 JSON 与文件路径见[资源替换完整示例](/development/resources)。

### 烟雾粒子的两条路径

- 标准路径不写 `smoke_particle`。客户端从权威烟雾副本采样七种形态，`cloud` 主体、`root` 根部、`edge` 烟冠、`inner` 内部、`wisp` 卷丝、`thin` 薄烟与完全回填、`vortex` 洞口与局部回填，再配合白、红、绿、紫四色形成 28 个内置粒子 ID。四张 32×32 贴图和粒子定义由仓库 `scripts/smoke_art.py` 生成，普通包作者无需重建。所有画质共享 56 格细节采样距离，每个可见烟团另有确定性核心样本作为远距基础烟（每团 12–48 个、随占据体素规模缩放，不占 64/112/144 细节预算，避开眼前 1.45 格），画质只改变细节层密度。
- 逐观察者隐藏玩家/生物实体与轮廓由服务端权威判定并过滤出站包，受全局 `smokeHidePlayers`、`smokeHideMobs`、`smokeHideOutlines` 控制；现有 `pvpHideName` 继续控制烟外 PvP 名牌。客户端不提供透视开关，隐藏不阻断穿烟攻击。
- 自定义路径可让 `effects.smoke.particle` 或 `display.smoke_particle` 指向本包已有的粒子，也可以只写 `effects.smoke.color`，由编译器生成 `<namespace>:<key>_smoke` 并回写 `item.smoke_particle`。显式粒子优先于颜色生成，两者都为空才使用内置四色。
- 示例 `examples/packs/test` 的 `test:blue_smoke` 走 `effects.smoke.color=#438AFF` 路径，编译得到 `test:blue_smoke_smoke`。运行时该烟团带 `CustomParticle=1`，客户端跳过标准七形态采样，改由服务端按权威体素触发自定义粒子。自定义粒子文件缺失时只缺少该类视觉，不会叠加标准白烟，也不会改变服务端厚度、遮挡或伤害。

## 建模前：确认模型身份与动作

1. 从 `rules` 与 `effects` 确认 `kind`、触发方式（`timer` / `impact` / `rest`）、是否温雷和是否有特殊部件。
2. 查看四个内置工程与 `docs/MODELING.md`，明确当前任务是“全新模型”“只改贴图”“继承并替换手持模型”还是“仅做资源覆盖”。
3. 先备份 Blockbench 工程和生成器输入。确认当前工程与未保存编辑，保留可恢复副本。
4. 确定资源命名空间、显示 ID、模型 ID、动画 ID 与材质名，保证它们在 `display` 描述中可追踪。

## Blockbench 中的结构建议

| 用途 | 推荐骨骼 / 部件 | 注意事项 |
| --- | --- | --- |
| 握点与手掌贴合 | `bt_grip`、主手附件父级 | 只让手部轨迹控制握点，物品跟随父骨骼 |
| 拉环与销 | `safety_pin`、`pull_ring` | 按视角确认方向、旋转正负号与可见侧面 |
| 握片 / 压柄 | `spoon` / 对应部件 | 准备末弹出，R 温雷时保持已移除状态 |
| 透明容器 | `bt_shell`、`glass_body`、`liquid` | 拆材质；透明外壳 `render_order` 设为 `in_front` |
| 瓶内布条 | `rag_inside` | 固定在瓶身，分段穿过瓶颈并进入液面 |
| 外部布条 | `rag_tail`、`rag_base`、`rag_tip` | 独立摆动，不在飞行几何中残留 |
| 发光部件 | `fire_*`、`cinder_*`、`lighter_flame`、`lighter_spark` | 官方瓶类控制器按骨骼选择 `Material.light` |

只保留影响轮廓、遮挡或运动所需的组件。分层弹体要逐层检查相邻切片的覆盖：中间最宽的切片通常必须保留两侧面。

## 动画配对与时钟

- 使用 Blockbench 内置的基岩玩家预览，分别配对 `first_person_player` 与 `first_person_item`、`third_person_player` 与 `third_person_item`。
- 动画片段建议覆盖：`idle`、`equip`、`charging`、`throw_release`、`air_spin`、`rest_ground`；有销类另有 `pull_pin`、`cook_hold`；燃烧瓶使用 `ignite` 与循环 `burn_hold`。
- 显示时钟与权威时钟分开：弯曲/火焰/打火机循环不能随静止的蓄满动画一起冻结。
- 自定义管线与原生 attachable 按视角互斥；只有自定义显示成功接管后才抑制原生绘制，失败时同帧恢复回退路径。
- 未获授权的皮肤、玩家贴图与本地私有素材不要进入公开资源。

## 透明、发光与视角

- 透明玻璃与不透明液体拆材质。玻璃与余烟使用透明混合，液体用普通材质，火焰和火星用 `entity_emissive_alpha`。
- 默认瓶子图集为 64×64，左下三个 16×16 色块属于火苗。编辑时用普通颜色，导出时把透明区域的 RGBA 全写零，可见区域的 Alpha 按色块写成 16、32、60。打火机火星复用金色火焰区，不能共用液面高光的 UV。自制图集需自行编码，编译器不会重绘自定义 PNG。
- 检查玻璃后面的液体、布条和火焰是否会因深度写入消失。
- 第三人称检查动作同步与握点，第一人称检查手持模型不挡住准星/提示；切换视角时重新核对播放列表。
- 暗处分别检查火苗形状和周围方块受光。前者由材质决定，后者由 [移动光](../reference/packs.md#燃烧瓶的移动光与吹灭声) 和本机开关控制。光影兼容性见 [常见问题](../guide/faq.md#开启-photon-后火焰周围仍然很暗)。

## 制作连续的场景火焰

沿用官方燃烧瓶的 `effects.fire_area` 即可使用新火焰，旧包无需新增字段。通过[火区参数](../reference/packs.md)调整范围和时间。修改手持瓶口的发光贴图不会改变场景火带。

![隔离实机图，燃烧瓶顶面的火滴与地面火焰，仅对应这一轮场景](../../docs/fire-ribbon.png)

1. **确定外形。** 先按地面、墙面和顶面分别画出运动方向。保留石面和空隙，确认颜色与轮廓后再制帧。概念图与实机截图分开保存。
2. **修改基础资源。** 核心维护者依次运行 `python -B scripts/fire_art.py` 和 `python -B scripts/ceiling_art.py`。两者共用色板、火膜和火舌绘制方法，输出横排 16 帧的透明像素图集。普通附属包作者无需运行它们。
3. **复核连接。** 火根固定在表面，只有同面等高的相邻火格相连。完整四格共享中心过渡，空隙、斜对角或上下层分开。墙脚需要下方火格和墙体支撑。顶部滴液随火区状态产生，落地范围取决于实际点燃的位置。
4. **验收和分发。** 运行 `python -B tests/test_fire_art.py` 检查透明边、不同动画相位的接缝与重建结果。更新两端及配套的 `btpack.exe`，重启后分别观察正对、斜看和熄灭状态。

## 最小验证流程

```powershell
Set-Location .\mods\BedrockThrow
.\btpack.exe validate --root . --json
.\btpack.exe compile --root . --output .\cache\manual-model-check --json
```

检查输出中的 `attachables`、`entity`、`models/entity`、`textures`、`animations`、`sounds` 和 `registry.json` 是否指向自定义 `test:*` 资源。需要运行仓库资源检查时可使用 `python -B tests/check_assets.py`、`python -B tests/test_smoke_art.py` 和 `python -B tests/test_fire_art.py` 等维护者脚本。

验证证据分为两组。离线资源检查包括 `scripts/smoke_art.py` 的透明贴图与帧条带、`scripts/fire_art.py` 与 `scripts/ceiling_art.py` 的图集、编辑器预览和单测接触表，只能证明像素、形状、UV 与重建一致，不能代替游戏内透明排序、光影和性能。隔离实机图必须来自同一检出双端和隔离世界或独立服，记录提交、版本、画质、机位、曝光与光影。上面的 `fire-ribbon.png` 是燃烧瓶场景的隔离实机图，不证明最新烟雾外观或 Arke/Photon 组合已经通过。

然后在隔离的本地世界与独立服测试：

1. 准备、蓄力、松手、R 温雷、切槽与取消。
2. 第一/第三人称姿态、透明排序、拉环方向、布条接触和光照。
3. 贴图在深浅背景、快捷栏和小尺寸下的辨识度。
4. 自定义烟色、声音和粒子是否存在且没有叠画。自定义粒子缺失时只缺少对应视觉，不应回退标准白烟。
5. 核对标准七形态四色、蓝烟自定义路径、穿行扰动回填和画质切换的实机表现，并记录未测范围。
6. 将该定义导出并重新导入 Blockbench / 资源校验器，确认无丢失引用。

## Throw Pack 接入清单

- [ ] `pack.json` 的 `requires` 覆盖当前宿主，包 ID 与命名空间一致。
- [ ] `data/<ns>/throwables/<key>.json` 的 `id`、`kind`、`extends` 合法，且没有沿用父 `id`/`flight`。
- [ ] `display` 资源均位于 `assets/<ns>/...`，没有绝对路径、目录穿越或私有文件。
- [ ] 新资源的模型、贴图、动画、声音和粒子 ID 与生成输出一致。
- [ ] `menu.fields` 只引用当前 kind 的规范规则 Key；若不在 `menu.fields` 声明，面板仍会补齐该 kind 的模块属性。
- [ ] 编译后检查 `registry.json` 的 `display`、`flight`、`smoke_particle`、`sounds`。
- [ ] 客户端本地包放入 `mods/BedrockThrow/packs/` 后完全重启客户端；独立服只更新服务端包并重启服务端，客户端重新连接接收资源。
- [ ] 未指定烟色的 M18 可切换 `tint` 预设；填写 `effects.smoke.color` 或显式 `smoke_particle` 后烟色行显示真实固定色并锁定预设，快照按自定义粒子处理且客户端不叠加标准七形态。
