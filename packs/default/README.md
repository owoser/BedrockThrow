# 官方默认包

`packs/default` 是四件官方投掷物的唯一教学定义来源，包含各物品本页规则、物理、启用效果、必要菜单排序与可替换的表现引用。

- `data/bedrock_throw/throwables/*.json`：只声明本物品 `Kind` 对应页的规则、物理和启用效果；`fields.normalize` 会在编译时补全全局/调试字段，不在源文件重复铺表。
- `assets/bedrock_throw/display/*.json`：图标、手持/飞行模型、贴图与动画配置引用。
- 运行时由资源编译器把 `sounds` 与 `smoke_particle` 回写到注册表物品。
- 默认包 UUID/版本沿用 `pack.json` 与编译模型；不要把本目录移动到根 `behavior_pack` 或 `resource_pack`。

## 燃烧瓶示例

打开 `data/bedrock_throw/throwables/molotov.json`。在附属中继承 `bedrock_throw:molotov` 后，按需覆盖 `effects.light` 的 `low`（打火机 10）、`level`（瓶口 15）和 `flight`（飞行 15）。每项范围为 0–15。设 `"light": false` 可关闭这个物品的移动光。落地火区由本机火焰设置另行控制。

显示定义中 `sounds.blow` 对应收回时吹灭瓶口的声音。未覆盖时使用三段真人吹气变体，`out` 用于地面火区熄灭。火焰骨骼与打火机火星使用独立发光材质，玻璃、液体、布条与余烟沿用各自材质。

## 0.4.0 示例入口

默认包 1.1.0 需要核心 0.4.0 或同一兼容范围的后续版本。对照三种定时投掷物的 `physics`，看反弹和摩擦如何随物品变化。M18 的 `effects.smoke.releaseMode` 取 `follow_projectile`，改为 `fixed` 可以固定烟源。旧附属直接继承 M18 且未声明模式时保留固定爆点。M18 还示范 `smokeVoxelSize`、`smokeHeight`、`smokeVoxels`、`smokeActive`、射线挖洞、穿行与共享 `Perception` 字段。M67 示范烟雾驱散字段，M84 的 `back` 使用新的 12% 默认值和整数步长。燃烧瓶仍演示四个 `ceiling*` 字段与分场景爆炸。编辑时优先制作独立附属或补丁，便于更新默认包。

M18 的 `smokeHeight` 默认值为 5 格，`smokeRadius` 6 格与 `smokeVoxels` 4096 体素预算保持不变。烟雾以落点地形为底向上覆盖，烟顶随扩散和烟冠相位起伏。已经显式写入 `3.5` 的存档、预设或第三方包覆盖继续保留原值，不会随默认值更新被改写。

规则表、Schema 7 迁移和编译器是当前已验证的 0.4.0 数据层。体素烟雾、三通道闪光、生物感知、内部 TaCZ 适配及双端实机表现仍在集成验证，不把离线编译结果当作实机验收。
