# 架构与生命周期

## 双端共享边界

0.4.0 数据层继续使用“共享纯逻辑 + 端侧适配”的布局。两端编译 `src-common` 与 `src-runtime`，客户端额外编译 `src-client`，本地世界由内置服结算，独立服由服务端结算。规则表（141 项）、配置迁移与数据包编译器已有离线回归；烟雾、闪光、感知、对局作用域、逐观察者可见性与内部 TaCZ 运行时以实际构建和实机验证状态为准，R6 历史记录只对应 138 项/gen=2 基线。

```text
输入 → 客户端预测 → 动作请求 → 权威端校验与库存
                                      │
                                      ├─► Flight / 效果 / 音效 / 状态同步
                                      ▼
                              客户端快照与修正
```

共享状态以值类型、ID 和快照交换。渲染与回调不得把外部 DLL 的栈对象或短生命周期引擎对象长期保存。

## Throw Pack 编译管线

1. **发现包**：`packs/default` 与 `packs/<id>`，或安全展开的 ZIP；拒绝路径穿越与不规范命名。
2. **解析清单**：读取 `pack.json`，校验类型、版本、依赖、命名空间。
3. **解析定义**：读取 `data/<ns>/throwables/*.json`，应用 `extends` 继承，禁止沿用父 ID/飞行 ID。
4. **规范化**：`tools/btpack/fields.py` 的 `normalize(item)` 就地规范化 `rules` 与 `menu.fields`；编译器调用该入口并保留诊断。
5. **应用补丁**：`patches/*.json` 以 `target` 和 `replace` 深合并允许字段；资源补丁仅修改显示。
6. **生成资源**：`tools/btpack/resources.py` 的 `generate(base, roots, items, output)` 输出 `behavior_pack/`、`resource_pack/`；写回 `sounds` 与 `smoke_particle`，再生成注册表。
7. **清单版本指纹**：导出资源/行为包内容变化时，将稳定摘要编码为每个版本段 16 位安全整数 `[0, 4 + (high16 % 65531), low16]`，同步写入两个清单的 header、modules 与匹配依赖。
8. **原子发布**：成功构建才写入完整输出与 `registry.json`；失败返回非零并保留上一次完整结果。`MOD/cache/preview` 用于隔离校验，`MOD/cache/compiled` 才是活动结果。

总物品数上限为 64。容量、字符串、JSON 体积、ZIP 条目数和依赖深度都有防卫上限，目的是让不可信内容包不能耗尽内存或覆盖任意路径。

客户端与服务端发行归档都在模组根目录附带独立 `btpack.exe` 和许可文本。客户端在模组进程加载 `Client::load()` 时调用一次 `host::prepare()`，随后进入世界时不再重新执行；服务端在启动时执行。Host 调用该工具编译或复用缓存到 `MOD/cache/compiled` 并部署，作者不需要安装 Python。源码仓库的 `tools/btpack` 仅用于维护与测试，也可打包为 `build/v30/bin/btpack.exe`。

独立服目录与资源由服务端同步给客户端，客户端只需同版核心并重新连接，不需要安装服务端使用的同一份 Throw Pack。仅安装 `default` 的客户端已实测可接收服务端 `test` 并投掷。

### 隔离校验与热重载边界

```text
/bt packs validate → host::validate() → MOD/cache/preview（不触碰 compiled/active/world）
/bt packs reload   → validate → sameResources(preview, compiled)
                   → 资源一致：panel::reload()，仅规则/菜单更新并同步在线玩家
                   → 资源不同：拒绝；本地客户端完全重启，独立服重启服务端后客户端重连
```

`sameResources()` 比较 preview 与 compiled 的 `behavior_pack` / `resource_pack` 树。模型、贴图、动画、声音、粒子、行为包或物品集合变化都不能热重载。客户端本地包必须完全重启客户端进程，重进世界不会再次调用 `Client::load()`；独立服只需更新服务端包并重启服务端，客户端保持同版核心并重新连接即可接收目录和资源。`panel::reload()` 还会检查目录结构兼容性、迁移/清理规则并保留失败回退。

## 运行时注册表

`bt::pack::Catalog` 包含：

```cpp
struct Catalog {
    std::vector<Item> items;
    std::vector<Info> packs;
    std::vector<std::string> warnings;
};
```

- `authority()`：权威端当前 `Catalog`，用于结算与下发。
- `view()`：客户端当前只读快照，用于 UI、动作规则和图标解析。
- `receive(Settings::Data const&)`：在客户端 Settings 会话校验通过后更新 `view`。
- `find(Catalog const&, id)`：返回借用指针；保存快照期间才能使用，不能跨快照替换持有。
- `clearView()`：退出世界/清场时清空客户端视图。

`authority()` 与 `view()` 在首次加载前返回空但非空的表，UI 必须处理空表而非假定内置包一定已到齐。

## 设置同步与编辑

`Settings::Data` 携带全局规则、权限、会话、修订、目录大小、`registryRevision` 与有界 `catalog` 字节。当前 `Rules` 为 141 个浮点（564 字节），`Settings` 线上固定前缀 588 字节，`Change::Data` 704 字节；`Hello` 应用层代际为 gen=3，旧 gen=1/gen=2 不能混搭。目录使用专用二进制编码（含 magic `BTR1`），读取时验证长度、数量、字符串与 JSON 上限。

编辑流程：

1. UI 在权威状态上建立草稿。
2. 点击“应用并保存”发送 `Change::Data`：`session`、`revision`、`op`、`rules` 与新增的 `itemId[128]`。
3. 单个物品页填写 `itemId`；全局页为空串，可编辑 `General` 全局项（含 `smokeHidePlayers`/`smokeHideMobs`/`smokeHideOutlines`）。包不能改写全局或 Debug 规则。
4. 服务端复核编辑权限、修订、字段范围与规则关系；物品编辑只能改该物品规则与允许模块字段。
5. 成功递增修订并向相关玩家同步；冲突、权限不足、非法参数、写入失败分别返回不同 `Reply`。

## 客户端 UI 状态

`src-client/ui/MenuModel.*` 提供可独立测试的纯模型：

- `keyFromName`：把规范 Key 解析为 `Rules.h` 枚举。
- `editorFields`：从 `Item.fields` 与 kind 模块字段合并控件元数据，并过滤全局/Debug/legacy 字段。
- `buildNavigation`：按包顺序、`menu.order` 与 kind 生成分组导航；搜索匹配名称、ID、包与 kind。
- `parseNumber` / `stepValue`：校验范围与步长，处理开关/枚举/滑条步进。
- `parsePackConfig` / `packStates`：把本机 `config/packs.json` 转为状态列表。

`Overlay.cpp` 负责原生场景、焦点捕获、渲染、滚动、拖拽和网络回执。它不复制字段默认值或范围，所有可见物品和字段由 `Catalog` 驱动。

## 作用域与逐观察者可见性

- `bt::scope::Id` 是 64 位作用域编号：`0` 为默认世界且始终存活；`create()` 返回进程内唯一非零代次，`destroy()` 清空绑定且编号不复用，`clear()` 在服务器停用时清空。actor 使用真实有符号 `ActorUniqueID.rawID`，未绑定者为 `0`。
- `bindPlayer`、`bindMob`、`spectate` 将角色绑定到存活作用域；`spectate` 为只接收表现、不可投掷且不作为隐藏目标的观众。`unbind`/`forget` 在断线和移除时清理，SDK 通过 `GetBedrockThrowScopeApi` v1 读取 `stats`/`query_scope_stats`、`query_smoke_line`、`query_hidden` 与 `query_outline`。
- 烟雾按 `scopeId` 分房（再按维度）并在投掷开始前预留额度；`smokeActive` 默认每作用域 32，`limit` 按作用域计数，服务端保留全局安全上限 192。投掷物冻结 `effects::Payload.scopeId`，弹道首次观测冻结投掷者作用域，粒子、声音、火区、闪光、感知、驱散与唤醒都按作用域隔离；跨作用域目标始终不可见且轮廓不可见。
- `bt::visibility` 的游戏线程生命周期为 `enable`/`disable`/`clear`/`forget`/`tick`。同作用域同维度的玩家/生物目标只有在其 AABB 八角加中心共 9 点全部被 `aiCover=true` 烟团遮挡并连续 2 刻确认后才隐藏；任一点恢复可见立即恢复。全局 `smokeHidePlayers` 控制玩家实体、`smokeHideMobs` 控制生物实体、`smokeHideOutlines` 独立控制轮廓；`pvpHideName` 继续控制烟外 PvP 名牌。实体隐藏通过过滤/恢复出站生成、移动、装备、粒子与声音等包实现，不修改伤害或弹道，穿烟攻击保持允许。

## 动作与效果生命周期

1. **准备**：本地预测/服务端确认前摇；只有短按才使用快投路径。
2. **温雷**：在 `canCook` 与对应规则允许时由 R 启动手内计时；启动后进入不可普通取消的提交态。
3. **释放**：提交后生成权威飞行实例与归属；客户端按动作号匹配显示。
4. **效果**：各效果按来源与目标筛选；创造免伤、友军、方块与真实火焰分别控制。
5. **清理**：死亡、切维度、断开、重载和区域重置会进行静默或生效清场；旧代次回包被丢弃。烟雾四类下行头尾部带 `streamEpoch`，同会话内维度或作用域变化时递增，客户端丢弃旧代际并在新代际清空副本与名牌目标。

## 模块依赖建议

- UI 只依赖 `pack::Registry`、规则表、图标接口和 host 本机操作，不直接读包目录。
- 服务器不依赖客户端 UI 或 SDK 导出。
- 资源模板 `behavior_pack/` 与 `resource_pack/` 仅作为编译器基础；自定义包使用命名空间隔离。
- 模型/资源生成与运行逻辑分开，离线生成结果需由测试对比校验。