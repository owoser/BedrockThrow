# 覆盖、补丁与优先级

“覆盖”在 BedrockThrow 中有四个不同层面：继承覆写、补丁合并、资源显示覆写与本地启用顺序。理解优先级可以避免出现“改了 JSON 但游戏没变”的情况。

## 1. 继承覆写：子定义覆盖父定义

```json
{
  "id": "test:blue_smoke",
  "extends": "bedrock_throw:m18_smoke"
}
```

合并顺序为：**父定义 → 子定义显式字段**。继承只补全未声明字段，不会复制父 `id`/`flight`。语法校验先于语义校验；未知父定义、循环继承或非法覆盖选择会在编译阶段报错。

## 2. 补丁 patches/*.json

补丁用于修改已解析目标而不复制整套定义：

```json
{
  "target": "test:blue_smoke",
  "replace": {
    "rules.smokeRadius": 5,
    "effects.smoke.color": "#32A0FF",
    "display.texture": "test:entity/blue_smoke_v2"
  }
}
```

- 只做深合并/替换显式路径；未声明字段保持原值。
- 数组通常整体替换，不做逐元素隐式拼接。
- 运行时结算核心的通用/Debug 字段禁止包修改。
- `type=resource` 的补丁只允许 `display` 分支。
- 补丁目标是编译后的规范 ID；若目标被禁用或编译失败，应报告缺失目标而不是静默跳过。

## 3. 资源显示覆盖

显示解析顺序（概念上）：

1. `display` 的 `extends` 继承基础 profile/model/texture/icon/sounds。
2. 当前包 `assets/<ns>/display` 的显式字段覆盖继承值。
3. 资源生成器为自定义内容生成并回写粒子/声音引用（如 `item.smoke_particle`、`item.sounds`）。
4. 客户端按照资源包堆栈加载实际文件；同名资源由更高优先级资源包决定。
5. SDK 对未知物品或附属条目注册的 `icon_key` 覆盖，可改变图标解析；它不改变规则或服务端物理。

::: warning 资源不支持热重载
资源与行为包内容**不能通过 `/bt packs reload` 热替换**。模型、贴图、动画、声音、粒子或物品集合变化后：客户端本地包需要完全退出并重启客户端；独立服只需更新服务端包并重启服务端，客户端保持同版核心并重新连接接收资源。若旧资源仍在，检查独立服连接是否已重连或本地客户端是否已真正重启。
:::

## 4. 包启用顺序

`config/packs.json`：

```json
{
  "disabled": ["test"],
  "order": ["default", "test"]
}
```

- `disabled` 与 `order` 只影响当前运行端加载与菜单展示：客户端本地配置修改后必须**完全重启客户端**；独立服配置修改后重启服务端，客户端重连接收。
- `order` 影响展示/解析优先级；`default` 是基线，禁止停用。
- 依赖关系必须显式满足；没有依赖声明时不要依赖“碰巧先加载”。

## 5. 保存与覆盖规则

- 本机 `controls.txt` 只覆盖表现偏好，不影响权威伤害/时长。
- `Alt+B` 修改物品规则时，UI 发送 `itemId`，服务端在版本修订匹配时更新该物品；不会顺带覆盖其他物品。
- 并发管理员同时编辑时，旧修订请求返回 `Conflict`；重新加载后再改，不会静默覆盖对方更新。
- 退出世界或切换维度时客户端清空视图/缓存；不要复用上一个会话的 `Catalog` 指针。

## 6. 覆盖排错顺序

1. 用 `.\btpack.exe validate --root . --json`（或只写 `cache/preview` 的 `/bt packs validate`）确认继承/补丁是否解析到目标。
2. 查看 `registry.json` 中的最终 `rules`、`display`、`sounds` 和 `smoke_particle`。
3. 确认包未被 `packs.json` 禁用，且依赖版本满足。
4. 检查资源包是否包含最终文件路径。
5. 最后再看 SDK 图标覆盖或本机表现偏好。