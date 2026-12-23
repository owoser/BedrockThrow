# 官方默认包

`packs/default` 是四件官方投掷物的唯一教学定义来源，包含各物品本页规则、物理、启用效果、必要菜单排序与可替换的表现引用。

- `data/bedrock_throw/throwables/*.json`：只声明本物品 `Kind` 对应页的规则、物理和启用效果；`fields.normalize` 会在编译时补全全局/调试字段，不在源文件重复铺表。
- `assets/bedrock_throw/display/*.json`：图标、手持/飞行模型、贴图与动画配置引用。
- 运行时由资源编译器把 `sounds` 与 `smoke_particle` 回写到注册表物品。
- 默认包 UUID/版本沿用 `pack.json` 与编译模型；不要把本目录移动到根 `behavior_pack` 或 `resource_pack`。

## 燃烧瓶示例

打开 `data/bedrock_throw/throwables/molotov.json`。在附属中继承 `bedrock_throw:molotov` 后，按需覆盖 `effects.light` 的 `low`（打火机 10）、`level`（瓶口 15）和 `flight`（飞行 15）。每项范围为 0–15。设 `"light": false` 可关闭这个物品的移动光。落地火区由本机火焰设置另行控制。

显示定义中 `sounds.blow` 对应收回时吹灭瓶口的声音。未覆盖时使用三段真人吹气变体，`out` 用于地面火区熄灭。火焰骨骼与打火机火星使用独立发光材质，玻璃、液体、布条与余烟沿用各自材质。
