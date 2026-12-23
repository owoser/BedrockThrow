# Throw Pack 示例

本目录中的每个子目录都是一个可直接放入 `MOD/packs/` 的完整包：

| 目录 | 类型 | 作用 |
| --- | --- | --- |
| `test/` | `content` | `test:blue_smoke` 蓝色烟雾弹，继承 `bedrock_throw:m18_smoke`，含真实图标、贴图、配方、蓝色烟雾粒子与独立手持/飞行身份 |
| `rule_override/` | `patch` | 覆盖蓝色烟雾弹的引信、烟量和持续时长，演示规则与效果参数覆盖 |
| `resource_override/` | `resource` | 只覆盖 `display.icon` 与 `display.texture`，演示资源包不能修改规则 |

## 直接使用

将需要的子目录复制到 `MOD/packs/`，不要把本 README 或 `examples/` 整个目录当作包：

```powershell
Copy-Item -Recurse examples/packs/test MOD/packs/test
Copy-Item -Recurse examples/packs/rule_override MOD/packs/rule_override
Copy-Item -Recurse examples/packs/resource_override MOD/packs/resource_override
python -m tools.btpack compile --root MOD --output build/example
```

`rule_override` 和 `resource_override` 都依赖 `default ^1.0.0` 与 `test ^1.0.0`。可以只复制 `test`，得到不带覆盖的蓝色烟雾弹。在 `MOD/config/packs.json` 中可调整加载顺序，例如：

```json
{
  "disabled": [],
  "order": ["default", "test", "rule_override", "resource_override"]
}
```

## 各示例要点

- `test/data/test/throwables/blue_smoke.json`：继承时只写差异。`rules` 只写本物品的 M18 字段，其余规则由 `fields.normalize` 补全。`effects.smoke.color` 会让资源编译器生成 `test:blue_smoke_smoke`，并把粒子身份回写到注册表。
- `test/assets/test/display/blue_smoke.json`：继承默认烟雾弹的模型与动画，只覆盖图标和实体贴图。文件位于 `assets/test/textures/...`，编译后对应 `textures/test/...`。
- `rule_override/patches/blue_smoke.json`：只修改允许覆盖的 `rules.*` 与 `effects.*`，不能改 ID、父级、包归属、飞行身份或 Debug 规则。
- `resource_override/patches/blue_smoke.json`：类型为 `resource`，只能写 `display.*`，同时用包内 PNG 提供新图标和新实体贴图。

## 验证

离线检查解析、继承、补丁和资源产物：

```powershell
python -m tools.btpack compile --root MOD --output build/example --json
python -m unittest tests.test_pack_resources -v
```

发布单个包为 ZIP 时可运行 `python -m tools.btpack build --pack examples/packs/test --output build/test.zip`。编译或打包失败不会替换上一次完整产物。