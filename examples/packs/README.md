# Throw Pack 示例

本目录中的每个子目录都是一个可直接放入 `MOD/packs/` 的完整包：

| 目录 | 类型 | 作用 |
| --- | --- | --- |
| `test/` | `content` | `test:blue_smoke` 蓝色烟雾弹，继承 `bedrock_throw:m18_smoke`，含钴蓝主体/浅蓝识别带图标与实体贴图、M18 烟雾弹加蓝色染料配方、蓝色烟雾粒子与独立手持/飞行身份 |
| `rule_override/` | `patch` | 覆盖蓝色烟雾弹的引信、烟量和持续时长，演示规则与效果参数覆盖 |
| `resource_override/` | `resource` | 只覆盖 `display.icon` 与 `display.texture`，提供靛紫主体/青绿识别带的第二套图标与实体贴图，演示资源包不能修改规则 |

## 直接使用

将需要的子目录复制到 `MOD/packs/`，不要把本 README 或 `examples/` 整个目录当作包：

```powershell
Copy-Item -Recurse examples/packs/test MOD/packs/test
Copy-Item -Recurse examples/packs/rule_override MOD/packs/rule_override
Copy-Item -Recurse examples/packs/resource_override MOD/packs/resource_override
python -m tools.btpack compile --root MOD --output build/example
```

`rule_override` 和 `resource_override` 都依赖 `default ^1.1.0` 与 `test ^1.1.0`，并声明宿主范围 `>=0.4.0 <0.5.0`。可以只复制 `test`，得到不带覆盖的蓝色烟雾弹。在 `MOD/config/packs.json` 中可调整加载顺序，例如：

```json
{
  "disabled": [],
  "order": ["default", "test", "rule_override", "resource_override"]
}
```

## 各示例要点

- `test/data/test/throwables/blue_smoke.json`：继承时只写差异。`rules` 只写本物品的 M18 字段，其余规则由 `fields.normalize` 补全。`effects.smoke.color` 会让资源编译器生成 `test:blue_smoke_smoke`，并把粒子身份回写到注册表。生成的粒子复用多峰烟的 `bt_smoke_volume` 柔边图，每 6 刻采样用 8 个、小范围散布的短寿命烟团衔接覆盖，并为挖洞留出退场时间；显式 `effects.smoke.particle` / `display.smoke_particle` 仍直接采用自备定义。
- `test/data/test/recipes/blue_smoke.json`：工作台无序配方为 `bedrock_throw:m18_smoke`（M18 烟雾弹）加 `minecraft:blue_dye`（蓝色染料），产出 1 个 `test:blue_smoke`，不与原版烟火之星的配方冲突。
- `test/assets/test/display/blue_smoke.json`：继承默认烟雾弹的模型与动画，只覆盖图标和实体贴图。源文件位于 `assets/test/textures/...`，编译后对应 `textures/test/...`。两套自制贴图均以 M18 贴图为底稿，保留金属灰硬件、透明通道、阴影与高光。
- `resource_override/patches/blue_smoke.json`：类型为 `resource`，只能写 `display.*`。包内 `blue_alt.png` 使用与 `test` 明显不同的靛紫主体与青绿识别带，图标和实体皮肤共用同一套配色，便于直接核对覆盖是否生效。
- `rule_override/patches/blue_smoke.json`：只修改允许覆盖的 `rules.*` 与 `effects.*`，不能改 ID、父级、包归属、飞行身份或 Debug 规则。

## 验证

离线检查解析、继承、补丁和资源产物：

```powershell
python -m tools.btpack compile --root MOD --output build/example --json
python -m unittest tests.test_pack_resources -v
```

发布单个包为 ZIP 时可运行 `python -m tools.btpack build --pack examples/packs/test --output build/test.zip`。编译或打包失败不会替换上一次完整产物。

0.4.0 的官方 M18 跟随弹体放烟。蓝烟示例保留固定爆点，便于对比和验证旧包兼容性。想改为跟随时，在物品的 `effects.smoke` 添加 `"releaseMode": "follow_projectile"`，再校验并编译；清单已经声明 `>=0.4.0 <0.5.0`。触发时机由 `trigger` 单独控制。示例还展示了 `smokeVoxelSize`、`smokeHeight`、`smokeVoxels`、`smokeActive` 与 `perceptionThickness` 的 0.4.0 写法。`test:blue_smoke` 使用新的 5 格默认高度，烟体从落点地面向上覆盖，烟顶随扩散起伏；`rule_override` 仍显式写 `rules.smokeHeight: 3.0`，用于验证显式包覆盖不会被默认值更新改写。
